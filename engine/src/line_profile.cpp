// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/line_profile.h>
#include <starbench/process.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace starbench {

namespace {

/// The lengths of the segments of the path; throws for a path that cannot be sampled.
std::vector<double> segment_lengths(std::span<const ProfilePoint> path) {
    if (path.size() < 2 || path.size() > profile_points_maximum) {
        throw ParameterError("path", "a path has 2 to " + std::to_string(profile_points_maximum) +
                                         " points, not " + std::to_string(path.size()));
    }
    std::vector<double> lengths;
    double total = 0.0;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (!std::isfinite(path[i].x) || !std::isfinite(path[i].y)) {
            throw ParameterError("path", "point " + std::to_string(i + 1) +
                                             " has a coordinate that is not a finite number");
        }
        if (i > 0) {
            lengths.push_back(std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y));
            total += lengths.back();
        }
    }
    if (!(total > 0.0)) {
        throw ParameterError("path", "the path has the length 0: its points coincide");
    }
    if (!std::isfinite(total)) {
        throw ParameterError("path", "the path is too long: its length is not a finite number");
    }
    return lengths;
}

/// The place at a distance along a path with these segment lengths.
PathPlace place_with(std::span<const ProfilePoint> path, const std::vector<double>& lengths,
                     double distance) {
    double start = 0.0;
    // The last segment with a length, for the direction at the end.
    std::size_t last = 0;
    for (std::size_t i = 0; i < lengths.size(); ++i) {
        if (lengths[i] > 0.0) {
            last = i;
        }
    }
    for (std::size_t i = 0; i < lengths.size(); ++i) {
        const double length = lengths[i];
        if (length <= 0.0) {
            continue;
        }
        if (distance < start + length || i == last) {
            const double t = std::clamp((distance - start) / length, 0.0, 1.0);
            const ProfilePoint& a = path[i];
            const ProfilePoint& b = path[i + 1];
            return PathPlace{ProfilePoint{a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)},
                             (b.x - a.x) / length, (b.y - a.y) / length};
        }
        start += length;
    }
    return PathPlace{path.front(), 1.0, 0.0};
}

/// The value of a channel at a point by bilinear interpolation between pixel centres, the
/// coordinate clamped to the centres; NaN where a pixel with a weight holds no number.
double interpolated(const Image& image, std::size_t channel, double x, double y) {
    const double w = static_cast<double>(image.width());
    const double h = static_cast<double>(image.height());
    const double cx = std::clamp(x - 0.5, 0.0, w - 1.0);
    const double cy = std::clamp(y - 0.5, 0.0, h - 1.0);
    const auto x0 = static_cast<std::size_t>(std::floor(cx));
    const auto y0 = static_cast<std::size_t>(std::floor(cy));
    const std::size_t x1 = std::min(x0 + 1, image.width() - 1);
    const std::size_t y1 = std::min(y0 + 1, image.height() - 1);
    const double fx = cx - static_cast<double>(x0);
    const double fy = cy - static_cast<double>(y0);
    double sum = 0.0;
    const std::array<std::size_t, 2> xs{x0, x1};
    const std::array<std::size_t, 2> ys{y0, y1};
    const std::array<double, 2> wx{1.0 - fx, fx};
    const std::array<double, 2> wy{1.0 - fy, fy};
    for (std::size_t j = 0; j < 2; ++j) {
        for (std::size_t i = 0; i < 2; ++i) {
            const double weight = wx[i] * wy[j];
            if (weight == 0.0) {
                continue;
            }
            const double value = image.at(xs[i], ys[j], channel);
            if (!std::isfinite(value)) {
                return std::numeric_limits<double>::quiet_NaN();
            }
            sum += weight * value;
        }
    }
    return sum;
}

} // namespace

PathPlace place_on_path(std::span<const ProfilePoint> path, double distance) {
    return place_with(path, segment_lengths(path), distance);
}

LineProfile line_profile(const Image& image, std::span<const ProfilePoint> path,
                         const LineProfileOptions& options) {
    if (image.width() == 0 || image.height() == 0 || image.channels() == 0) {
        throw ParameterError("there is no image to take a profile of");
    }
    const std::vector<double> lengths = segment_lengths(path);
    if (!(options.width > 0.0) || options.width > profile_width_maximum) {
        throw ParameterError("width", "the width must be above 0 and at most " +
                                          std::to_string(static_cast<int>(profile_width_maximum)) +
                                          " pixels");
    }
    if (!(options.spacing > 0.0) || !std::isfinite(options.spacing)) {
        throw ParameterError("spacing", "the spacing must be a number above 0");
    }
    if (options.most_samples < 2 || options.most_samples > profile_samples_maximum) {
        throw ParameterError("most_samples", "the most samples are 2 to " +
                                                 std::to_string(profile_samples_maximum));
    }
    const Image* selection = options.selection;
    if (selection != nullptr &&
        (selection->channels() != 1 || selection->width() != image.width() ||
         selection->height() != image.height())) {
        throw ParameterError("selection", "the selection must be one channel of the image's size");
    }

    LineProfile profile;
    for (const double length : lengths) {
        profile.length += length;
    }
    // Samples at k s for k s <= L; widened so that there are at most most_samples.
    double spacing = options.spacing;
    const double steps = std::floor(profile.length / spacing + 1e-9);
    if (steps + 1.0 > static_cast<double>(options.most_samples)) {
        spacing = profile.length / static_cast<double>(options.most_samples - 1);
    }
    profile.spacing = spacing;
    const auto count =
        std::min(options.most_samples,
                 static_cast<std::size_t>(std::floor(profile.length / spacing + 1e-9)) + 1);
    profile.across = static_cast<std::size_t>(std::ceil(options.width - 1e-9));
    profile.across = std::max<std::size_t>(profile.across, 1);
    const double step_across = options.width / static_cast<double>(profile.across);

    const std::size_t channels = image.channels();
    const double w = static_cast<double>(image.width());
    const double h = static_cast<double>(image.height());
    std::vector<double> sums(channels);
    profile.samples.reserve(count);
    for (std::size_t k = 0; k < count; ++k) {
        const double distance = std::min(static_cast<double>(k) * spacing, profile.length);
        const PathPlace place = place_with(path, lengths, distance);
        // Across: the direction turned by 90 degrees.
        const double nx = -place.dy;
        const double ny = place.dx;
        std::fill(sums.begin(), sums.end(), 0.0);
        std::size_t counted = 0;
        for (std::size_t a = 0; a < profile.across; ++a) {
            const double offset =
                (static_cast<double>(a) - 0.5 * static_cast<double>(profile.across - 1)) *
                step_across;
            const double x = place.point.x + offset * nx;
            const double y = place.point.y + offset * ny;
            if (x < 0.0 || y < 0.0 || x >= w || y >= h) {
                continue;
            }
            if (selection != nullptr) {
                const float weight =
                    selection->at(static_cast<std::size_t>(x), static_cast<std::size_t>(y));
                const bool chosen = options.selection_inverted ? weight < 1.0f : weight > 0.0f;
                if (!chosen) {
                    continue;
                }
            }
            std::vector<double> values(channels);
            bool finite = true;
            for (std::size_t c = 0; c < channels && finite; ++c) {
                values[c] = interpolated(image, c, x, y);
                finite = std::isfinite(values[c]);
            }
            if (!finite) {
                continue;
            }
            for (std::size_t c = 0; c < channels; ++c) {
                sums[c] += values[c];
            }
            ++counted;
        }
        ProfileSample sample;
        sample.distance = distance;
        sample.point = place.point;
        sample.count = counted;
        sample.values.resize(channels, std::numeric_limits<double>::quiet_NaN());
        if (counted > 0) {
            for (std::size_t c = 0; c < channels; ++c) {
                sample.values[c] = sums[c] / static_cast<double>(counted);
            }
        }
        profile.samples.push_back(std::move(sample));
    }
    return profile;
}

std::array<ProfilePoint, 2> cross_line(std::span<const ProfilePoint> path, double distance,
                                       double length) {
    const std::vector<double> lengths = segment_lengths(path);
    if (!(length > 0.0) || !std::isfinite(length)) {
        throw ParameterError("length", "the length of a cross profile must be a number above 0");
    }
    double total = 0.0;
    for (const double each : lengths) {
        total += each;
    }
    const PathPlace place = place_with(path, lengths, std::clamp(distance, 0.0, total));
    // Left of the direction of travel, with y downwards: (dy, -dx).
    const double lx = place.dy;
    const double ly = -place.dx;
    const double half = 0.5 * length;
    return {ProfilePoint{place.point.x + half * lx, place.point.y + half * ly},
            ProfilePoint{place.point.x - half * lx, place.point.y - half * ly}};
}

} // namespace starbench
