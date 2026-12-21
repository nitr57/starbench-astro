// SPDX-License-Identifier: GPL-3.0-or-later

#include "drizzle_support.h"

#include "frame_test_support.h"
#include "star_field_support.h"

#include "frames/distortion.h"

#include <starbench/image_io.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>
#include <stdexcept>

namespace starbench::test {

double Scene::brightness(double x, double y, std::size_t channel) const {
    double value = sky;
    for (const TruthStar& star : stars) {
        const double dx = x - star.x;
        const double dy = y - star.y;
        const double r2 = (dx * dx + dy * dy) / (star.sigma * star.sigma);
        if (r2 > 64.0) {
            continue;
        }
        value += star.flux * star.colour[channel] /
                 (2.0 * std::numbers::pi * star.sigma * star.sigma) * std::exp(-r2 / 2.0);
    }
    for (const TruthBlob& blob : blobs) {
        const double dx = x - blob.x;
        const double dy = y - blob.y;
        const double r2 = (dx * dx + dy * dy) / (blob.sigma * blob.sigma);
        if (r2 > 64.0) {
            continue;
        }
        value += blob.amplitude * blob.colour[channel] * std::exp(-r2 / 2.0);
    }
    return value;
}

double gaussian(std::mt19937& generator) {
    const auto uniform = [&] { return (static_cast<double>(generator()) + 0.5) / 4294967296.0; };
    const double u = uniform();
    const double v = uniform();
    return std::sqrt(-2.0 * std::log(u)) * std::cos(2.0 * std::numbers::pi * v);
}

Image render_scene(const Scene& scene, const SceneFrame& frame) {
    const std::size_t width = frame.width;
    const std::size_t height = frame.height;
    const std::size_t channels = frame.mosaic ? 1 : frame.channels;
    // The reference points of the pixels' corners.
    std::vector<std::array<double, 2>> corners((width + 1) * (height + 1));
    for (std::size_t j = 0; j <= height; ++j) {
        for (std::size_t i = 0; i <= width; ++i) {
            const auto point =
                frame.transform.invert(static_cast<double>(i), static_cast<double>(j));
            if (!point) {
                throw std::runtime_error("the test's transformation cannot be inverted");
            }
            corners[j * (width + 1) + i] = *point;
        }
    }
    Image image(width, height, channels);
    std::mt19937 generator(frame.seed);
    const std::size_t n = frame.subsamples;
    for (std::size_t j = 0; j < height; ++j) {
        for (std::size_t i = 0; i < width; ++i) {
            const auto& a = corners[j * (width + 1) + i];
            const auto& b = corners[j * (width + 1) + i + 1];
            const auto& c = corners[(j + 1) * (width + 1) + i + 1];
            const auto& d = corners[(j + 1) * (width + 1) + i];
            for (std::size_t channel = 0; channel < channels; ++channel) {
                const std::size_t colour =
                    frame.mosaic ? frame.mosaic->colour_index(CfaPattern::place(i, j)) : channel;
                double sum = 0.0;
                for (std::size_t sy = 0; sy < n; ++sy) {
                    const double v = (static_cast<double>(sy) + 0.5) / static_cast<double>(n);
                    for (std::size_t sx = 0; sx < n; ++sx) {
                        const double u = (static_cast<double>(sx) + 0.5) / static_cast<double>(n);
                        const double x = (1 - u) * (1 - v) * a[0] + u * (1 - v) * b[0] +
                                         u * v * c[0] + (1 - u) * v * d[0];
                        const double y = (1 - u) * (1 - v) * a[1] + u * (1 - v) * b[1] +
                                         u * v * c[1] + (1 - u) * v * d[1];
                        sum += scene.brightness(x, y, colour);
                    }
                }
                const double value =
                    sum / static_cast<double>(n * n) + frame.noise * gaussian(generator);
                image.plane(channel)[j * width + i] = static_cast<float>(value);
            }
        }
    }
    return image;
}

FrameTransform similarity(std::size_t width, std::size_t height, double degrees, double dx,
                          double dy) {
    FrameTransform transform;
    transform.model = TransformModel::similarity;
    transform.matrix = similarity_matrix(width, height, degrees, 1.0, dx, dy);
    return transform;
}

std::shared_ptr<const DistortionModel> smooth_distortion(std::size_t width, std::size_t height,
                                                         double largest) {
    // A field of the kind optics leave: a cubic of the distance from the centre plus a gentle
    // quadratic tilt, sampled at scattered points as matched stars would sample it.
    const double cx = static_cast<double>(width) / 2.0;
    const double cy = static_cast<double>(height) / 2.0;
    const double half = std::hypot(cx, cy);
    const auto field = [&](double x, double y) {
        const double u = (x - cx) / half;
        const double v = (y - cy) / half;
        const double r2 = u * u + v * v;
        return std::array<double, 2>{u * r2 + 0.3 * v * v, v * r2 - 0.2 * u * v};
    };
    double most = 0.0;
    for (std::size_t y = 0; y <= height; y += 4) {
        for (std::size_t x = 0; x <= width; x += 4) {
            const auto d = field(static_cast<double>(x), static_cast<double>(y));
            most = std::max(most, std::hypot(d[0], d[1]));
        }
    }
    std::mt19937 generator(5);
    std::vector<detail::DistortionSample> samples;
    for (int k = 0; k < 200; ++k) {
        const double x = static_cast<double>(generator() % (width * 16)) / 16.0;
        const double y = static_cast<double>(generator() % (height * 16)) / 16.0;
        const auto d = field(x, y);
        samples.push_back({x, y, largest * d[0] / most, largest * d[1] / most, 1e-4});
    }
    auto model = detail::fit_distortion(samples);
    if (!model) {
        throw std::runtime_error("the test distortion could not be fitted");
    }
    return model;
}

std::filesystem::path write_scene_record(const std::filesystem::path& folder,
                                         const std::vector<Image>& frames,
                                         const std::vector<FrameTransform>& transforms,
                                         std::size_t reference) {
    std::filesystem::create_directories(folder);
    RegistrationRecord record;
    record.reference_width = frames[reference].width();
    record.reference_height = frames[reference].height();
    for (std::size_t k = 0; k < frames.size(); ++k) {
        const auto path =
            std::filesystem::absolute(folder / ("frame_" + std::to_string(k) + ".fits"));
        save_frame(frames[k], path);
        RecordedFrame entry;
        entry.input = path;
        entry.status = RegisteredFrame::Status::registered;
        entry.is_reference = k == reference;
        entry.width = frames[k].width();
        entry.height = frames[k].height();
        entry.transform = transforms[k];
        record.frames.push_back(entry);
        if (k == reference) {
            record.reference = path;
        }
    }
    const auto path = folder / "registration.json";
    write_registration_record(record, path);
    return path;
}

} // namespace starbench::test
