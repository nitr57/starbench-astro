// SPDX-License-Identifier: GPL-3.0-or-later

// The colour channels of colour frames aligned each by itself (RegistrationOptions::
// align_channels, ChannelAlignment in starbench/registration.h), on synthetic colour frames whose
// channels are shifted and scaled against each other by invented amounts that differ from frame
// to frame, as the dispersion of the atmosphere and the lateral colour of optics move them: the
// fit of each channel against the truth with many and with few stars, and against a full
// transformation per channel; the registered frames and their stack without colour fringes; the
// fallback of a channel with too few stars; the registration record with channels and old
// records; drizzle with channels for debayered frames and colour mosaics; the resampling of each
// channel with its own transformation; and the results with the option off unchanged bit for
// bit.

#include "drizzle_support.h"
#include "frame_test_support.h"
#include "star_field_support.h"
#include "test_support.h"

#include <starbench/colour_filter_array.h>
#include <starbench/drizzle.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/process.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>
#include <starbench/star_measurement.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <span>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ChannelAlignment;
using starbench::FrameTransform;
using starbench::Image;
using starbench::RegisteredFrame;
using starbench::test::FieldStar;
using starbench::test::FrameSettings;

namespace {

constexpr std::size_t width = 640;
constexpr std::size_t height = 480;
constexpr double centre_x = static_cast<double>(width) / 2.0;
constexpr double centre_y = static_cast<double>(height) / 2.0;

using Point = std::array<double, 2>;
using Map = std::function<Point(double, double)>;

/// An invented shift and scale of a channel in the frame, about the frame's centre.
struct Shift {
    double dx = 0.0;
    double dy = 0.0;
    double scale = 1.0;
};
using Channels = std::array<Shift, 3>;

Point shifted(const Shift& s, const Point& q) {
    return {centre_x + s.scale * (q[0] - centre_x) + s.dx,
            centre_y + s.scale * (q[1] - centre_y) + s.dy};
}

Point unshifted(const Shift& s, const Point& r) {
    return {centre_x + (r[0] - centre_x - s.dx) / s.scale,
            centre_y + (r[1] - centre_y - s.dy) / s.scale};
}

/// The light of the stars in red, green and blue.
constexpr std::array<double, 3> star_colour{0.8, 1.0, 0.6};

/// A colour frame of the field seen through the frame's matrix, each channel then shifted and
/// scaled by its own amount.
Image colour_frame(const std::vector<FieldStar>& stars, const std::array<double, 9>& frame,
                   const Channels& channels, unsigned seed,
                   const std::array<double, 3>& colour = star_colour) {
    Image image(width, height, 3);
    const auto map = starbench::test::matrix_transform(frame);
    for (std::size_t c = 0; c < 3; ++c) {
        std::vector<FieldStar> tinted = stars;
        for (FieldStar& star : tinted) {
            star.flux *= colour[c];
        }
        FrameSettings settings;
        settings.width = width;
        settings.height = height;
        const Shift shift = channels[c];
        settings.transform = [map, shift](double x, double y) { return shifted(shift, map(x, y)); };
        settings.seed = seed * 3U + static_cast<unsigned>(c);
        const Image plane = starbench::test::render_frame(tinted, settings);
        std::copy(plane.plane(0).begin(), plane.plane(0).end(), image.plane(c).begin());
    }
    return image;
}

/// The true map of a channel from the reference's green channel: the point r where the
/// reference's green channel shows a star to where the channel shows it.
Map truth_from_green(const Shift& reference_green, const std::array<double, 9>& frame,
                     const Shift& channel) {
    const auto map = starbench::test::matrix_transform(frame);
    return [=](double x, double y) {
        const Point p = unshifted(reference_green, {x, y});
        return shifted(channel, map(p[0], p[1]));
    };
}

/// Points of a grid 16 pixels apart within 20 pixels of the edges.
template <typename Work> void over_grid(const Work& work) {
    for (double y = 20.0; y <= static_cast<double>(height) - 20.0; y += 16.0) {
        for (double x = 20.0; x <= static_cast<double>(width) - 20.0; x += 16.0) {
            work(x, y);
        }
    }
}

/// The largest distance between a fitted and the true map.
double map_error(const FrameTransform& fitted, const Map& truth) {
    double largest = 0.0;
    over_grid([&](double x, double y) {
        const auto a = fitted.apply(x, y);
        const auto b = truth(x, y);
        largest = std::max(largest, std::hypot(a[0] - b[0], a[1] - b[1]));
    });
    return largest;
}

/// The largest error of the offset between two channels against its truth: the colour fringe a
/// pair of fitted maps leaves.
double fringe_error(const FrameTransform& a, const FrameTransform& b, const Map& truth_a,
                    const Map& truth_b) {
    double largest = 0.0;
    over_grid([&](double x, double y) {
        const auto fa = a.apply(x, y);
        const auto fb = b.apply(x, y);
        const auto ta = truth_a(x, y);
        const auto tb = truth_b(x, y);
        largest = std::max(largest, std::hypot((fa[0] - fb[0]) - (ta[0] - tb[0]),
                                               (fa[1] - fb[1]) - (ta[1] - tb[1])));
    });
    return largest;
}

Image plane_image(const Image& image, std::size_t channel) {
    Image single(image.width(), image.height(), 1);
    std::copy(image.plane(channel).begin(), image.plane(channel).end(), single.plane(0).begin());
    return single;
}

/// The invented channels of the frames: blue and red moved apart along a direction by an amount
/// that changes from frame to frame (the dispersion at another altitude), green a little, and red
/// and blue scaled against green (lateral colour).
const std::vector<Channels>& frame_channels() {
    static const std::vector<Channels> channels{
        {{{0.35, -0.45, 1.0004}, {0.08, -0.1, 1.0}, {-0.55, 0.7, 0.9994}}},
        {{{0.8, -1.05, 1.0004}, {0.15, -0.2, 1.0}, {-1.2, 1.55, 0.9994}}},
        {{{0.15, -0.2, 1.0004}, {0.0, 0.0, 1.0}, {-0.25, 0.35, 0.9994}}},
        {{{1.2, -0.5, 1.0004}, {0.25, -0.1, 1.0}, {-1.7, 0.7, 0.9994}}},
    };
    return channels;
}

/// The poses of the frames: the reference, a dither, a turn and a meridian flip.
const std::vector<std::array<double, 9>>& frame_poses() {
    static const std::vector<std::array<double, 9>> poses{
        starbench::test::similarity_matrix(width, height, 0.0, 1.0, 0.0, 0.0),
        starbench::test::similarity_matrix(width, height, 0.7, 1.0, 9.3, -5.1),
        starbench::test::similarity_matrix(width, height, -1.4, 1.0, -6.6, 3.8),
        starbench::test::similarity_matrix(width, height, 179.6, 1.0, 4.2, 7.7),
    };
    return poses;
}

const std::vector<FieldStar>& field(std::size_t count) {
    static const std::vector<FieldStar> many = starbench::test::star_field(width, height, 600, 31);
    static const std::vector<FieldStar> few = starbench::test::star_field(width, height, 30, 32);
    return count > 100 ? many : few;
}

#if defined(__linux__) && defined(__x86_64__)
/// FNV-1a over the bits of every sample.
std::uint64_t hash_of(const Image& image) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (const float value : image.plane(c)) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof bits);
            for (int k = 0; k < 4; ++k) {
                hash ^= (bits >> (8 * k)) & 0xFFU;
                hash *= 1099511628211ULL;
            }
        }
    }
    return hash;
}
#endif

bool same_bits(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    for (std::size_t c = 0; c < a.channels(); ++c) {
        if (std::memcmp(a.plane(c).data(), b.plane(c).data(), a.plane(c).size_bytes()) != 0) {
            return false;
        }
    }
    return true;
}

/// The colour frames of frame_poses and frame_channels saved into the folder.
std::vector<std::filesystem::path> save_colour_frames(const std::filesystem::path& folder,
                                                      std::size_t stars) {
    std::vector<std::filesystem::path> paths;
    for (std::size_t k = 0; k < frame_poses().size(); ++k) {
        paths.push_back(starbench::test::save_frame(
            colour_frame(field(stars), frame_poses()[k], frame_channels()[k],
                         60U + static_cast<unsigned>(k)),
            folder / ("colour_" + std::to_string(k) + ".fits")));
    }
    return paths;
}

/// The offsets of the stars of red and blue from those of green in an image (median over the
/// stars found in green with a partner within 2 pixels), and the median FWHM of each channel.
struct ChannelStars {
    std::array<Point, 3> offset{};
    std::array<double, 3> fwhm{};
};

ChannelStars channel_stars(const Image& image) {
    std::array<std::vector<starbench::MeasuredStar>, 3> stars;
    ChannelStars result;
    for (std::size_t c = 0; c < 3; ++c) {
        stars[c] = starbench::measure_stars(plane_image(image, c)).stars;
        std::vector<double> widths;
        for (const auto& star : stars[c]) {
            if (star.signal_to_noise > 20.0 && !star.saturated && !star.edge) {
                widths.push_back(star.fwhm);
            }
        }
        result.fwhm[c] = starbench::test::median_of(widths);
    }
    for (const std::size_t c : {std::size_t{0}, std::size_t{2}}) {
        std::vector<double> dx;
        std::vector<double> dy;
        for (const auto& g : stars[1]) {
            if (g.signal_to_noise < 20.0 || g.edge) {
                continue;
            }
            for (const auto& s : stars[c]) {
                if (std::hypot(s.x - g.x, s.y - g.y) < 2.0) {
                    dx.push_back(s.x - g.x);
                    dy.push_back(s.y - g.y);
                    break;
                }
            }
        }
        result.offset[c] = {starbench::test::median_of(dx), starbench::test::median_of(dy)};
    }
    return result;
}

double length(const Point& p) { return std::hypot(p[0], p[1]); }

} // namespace

TEST_CASE("each channel is brought onto the reference's green channel, with many and few stars",
          "[registration][channel_alignment]") {
    // The fit of fit_channel (the frame's transformation, then a shift and a scale per channel)
    // against the truth and against the alternative of a full transformation per channel
    // matched by itself; docs/developer/recorded-figures.md has the table this
    // prints ("Stars and matching").
    for (const std::size_t count : {std::size_t{600}, std::size_t{30}}) {
        CAPTURE(count);
        const Image reference =
            colour_frame(field(count), frame_poses()[0], frame_channels()[0], 5);
        const starbench::StarMeasurement reference_all = starbench::measure_stars(reference);
        const starbench::StarMeasurement target =
            starbench::measure_stars(plane_image(reference, 1));
        double worst_single = 0.0;
        double worst_channel = 0.0;
        double worst_full = 0.0;
        double worst_fringe = 0.0;
        double worst_full_fringe = 0.0;
        double least_invented = 1e9;
        for (std::size_t k = 1; k < frame_poses().size(); ++k) {
            const Image frame = colour_frame(field(count), frame_poses()[k], frame_channels()[k],
                                             10U + static_cast<unsigned>(k));
            const starbench::StarMatch match =
                starbench::match_stars(reference_all, starbench::measure_stars(frame));
            std::array<FrameTransform, 3> own;
            std::array<FrameTransform, 3> full;
            std::array<Map, 3> truth;
            for (std::size_t c = 0; c < 3; ++c) {
                truth[c] = truth_from_green(frame_channels()[0][1], frame_poses()[k],
                                            frame_channels()[k][c]);
                const starbench::StarMeasurement stars =
                    starbench::measure_stars(plane_image(frame, c));
                const ChannelAlignment alignment =
                    starbench::fit_channel(target, stars, match.transform, width, height);
                CHECK(alignment.fit == ChannelAlignment::Fit::shift_and_scale);
                own[c] = starbench::channel_transform(match.transform, alignment, width, height);
                full[c] = starbench::match_stars(target, stars).transform;
                worst_single = std::max(worst_single, map_error(match.transform, truth[c]));
                worst_channel = std::max(worst_channel, map_error(own[c], truth[c]));
                worst_full = std::max(worst_full, map_error(full[c], truth[c]));
            }
            least_invented = std::min(
                least_invented, length({frame_channels()[k][0].dx - frame_channels()[k][2].dx,
                                        frame_channels()[k][0].dy - frame_channels()[k][2].dy}));
            for (const std::size_t c : {std::size_t{0}, std::size_t{2}}) {
                worst_fringe =
                    std::max(worst_fringe, fringe_error(own[c], own[1], truth[c], truth[1]));
                worst_full_fringe =
                    std::max(worst_full_fringe, fringe_error(full[c], full[1], truth[c], truth[1]));
            }
        }
        std::cout << "channel alignment, " << count << " stars: largest error of the frame's "
                  << "transformation " << worst_single << " px, of the channel's " << worst_channel
                  << " px (fringe " << worst_fringe << " px), of a full transformation per "
                  << "channel " << worst_full << " px (fringe " << worst_full_fringe << " px)\n";
        // The single transformation leaves the invented shifts; the channel's brings each channel
        // onto the reference's green channel.
        CHECK(worst_single > 0.5 * least_invented);
        CHECK(worst_channel < (count > 100 ? 0.04 : 0.15));
        CHECK(worst_fringe < (count > 100 ? 0.04 : 0.15));
        CHECK(worst_fringe <= worst_full_fringe);
    }
}

TEST_CASE("Star Alignment with the channels aligned each by itself stacks without colour fringes",
          "[registration][channel_alignment]") {
    const auto folder = starbench::test::fresh_directory("channel_alignment_stack");
    const std::vector<std::filesystem::path> frames = save_colour_frames(folder, 600);
    starbench::RegistrationOptions options;
    options.reference = frames[0];
    std::array<starbench::RegistrationReport, 2> reports;
    std::array<double, 2> seconds{};
    std::array<ChannelStars, 2> stacks;
    for (const bool aligned : {false, true}) {
        CAPTURE(aligned);
        options.align_channels = aligned;
        starbench::RegistrationOutput output;
        output.directory = folder / (aligned ? "aligned" : "plain");
        output.record = "registration.json";
        const auto start = std::chrono::steady_clock::now();
        starbench::RegistrationReport& report = reports[aligned ? 1 : 0];
        report = starbench::register_frames(frames, options, output);
        seconds[aligned ? 1 : 0] =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        REQUIRE(report.registered == frames.size());
        std::vector<std::filesystem::path> registered;
        for (const RegisteredFrame& frame : report.frames) {
            registered.push_back(frame.output);
            CHECK(frame.channels.size() == (aligned ? 3U : 0U));
        }
        starbench::IntegrationOptions integration;
        integration.rejection = starbench::IntegrationRejection::none;
        stacks[aligned ? 1 : 0] =
            channel_stars(starbench::integrate_frames(registered, integration).image);
    }
    const starbench::RegistrationReport& report = reports[1];

    // Every channel of every frame on the reference's green channel, the transformation of the
    // frame alone off by the invented shifts.
    for (std::size_t k = 0; k < frames.size(); ++k) {
        CAPTURE(k);
        const RegisteredFrame& frame = report.frames[k];
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            const ChannelAlignment& channel = frame.channels[c];
            CHECK(channel.fit == ChannelAlignment::Fit::shift_and_scale);
            CHECK(channel.pairs > 300);
            CHECK(channel.shift_error < 0.01);
            CHECK(channel.scale_error < 2e-5);
            const Map truth =
                truth_from_green(frame_channels()[0][1], frame_poses()[k], frame_channels()[k][c]);
            CHECK(map_error(starbench::channel_transform(frame.transform, channel, width, height),
                            truth) < 0.04);
        }
        // The reference's green channel is the target: nothing moves it.
        if (k == 0) {
            CHECK(frame.channels[1].shift_x == 0.0);
            CHECK(frame.channels[1].shift_y == 0.0);
            CHECK(frame.channels[1].scale == 1.0);
        }
        // Without the option the report is the same but for the channels.
        CHECK(reports[0].frames[k].transform.matrix == frame.transform.matrix);
    }
    // The registered reference: green as it was, red and blue moved onto it.
    {
        const Image original = starbench::load_image(frames[0]);
        const Image aligned = starbench::load_image(report.frames[0].output);
        CHECK(std::equal(original.plane(1).begin(), original.plane(1).end(),
                         aligned.plane(1).begin()));
        CHECK_FALSE(std::equal(original.plane(0).begin(), original.plane(0).end(),
                               aligned.plane(0).begin()));
    }

    // The stack: the channels' stars on each other, and narrower in red and blue.
    for (const bool aligned : {false, true}) {
        const ChannelStars& stack = stacks[aligned ? 1 : 0];
        std::cout << "stack of " << frames.size() << " colour frames, channels "
                  << (aligned ? "aligned each by itself" : "with the frame's transformation")
                  << ": red off green by " << length(stack.offset[0]) << " px, blue by "
                  << length(stack.offset[2]) << " px; median FWHM red " << stack.fwhm[0]
                  << ", green " << stack.fwhm[1] << ", blue " << stack.fwhm[2] << " px\n";
    }
    CHECK(length(stacks[1].offset[0]) < 0.03);
    CHECK(length(stacks[1].offset[2]) < 0.03);
    CHECK(length(stacks[0].offset[0]) > 0.2);
    CHECK(length(stacks[0].offset[2]) > 0.5);
    CHECK(stacks[1].fwhm[0] < stacks[0].fwhm[0] - 0.1);
    CHECK(stacks[1].fwhm[2] < stacks[0].fwhm[2] - 0.5);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(std::abs(stacks[1].fwhm[c] - stacks[1].fwhm[1]) < 0.05);
    }
    std::cout << "channel alignment: " << frames.size() << " frames of " << width << " x " << height
              << " pixels registered in " << seconds[0] << " s without, " << seconds[1]
              << " s with the channels aligned each by itself\n";

    // The record keeps the channels (version 2) and gives back their transformations bit for
    // bit; without the option it is version 1, as before.
    const starbench::RegistrationRecord record =
        starbench::read_registration_record(folder / "aligned" / "registration.json");
    std::string text;
    {
        std::ifstream file(folder / "aligned" / "registration.json", std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
    CHECK_THAT(text, ContainsSubstring("\"version\": 2"));
    CHECK_THAT(text, ContainsSubstring("\"channels\": ["));
    CHECK(starbench::registration_record_text(record) == text);
    for (std::size_t k = 0; k < frames.size(); ++k) {
        const auto transforms = starbench::channel_transforms(record.frames[k]);
        REQUIRE(transforms.size() == 3);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(record.frames[k].channels[c].shift_x == report.frames[k].channels[c].shift_x);
            CHECK(record.frames[k].channels[c].fit == report.frames[k].channels[c].fit);
            CHECK(transforms[c].matrix == starbench::channel_transform(report.frames[k].transform,
                                                                       report.frames[k].channels[c],
                                                                       width, height)
                                              .matrix);
        }
    }
    {
        std::ifstream file(folder / "plain" / "registration.json", std::ios::binary);
        const std::string plain((std::istreambuf_iterator<char>(file)),
                                std::istreambuf_iterator<char>());
        CHECK_THAT(plain, ContainsSubstring("\"version\": 1"));
        CHECK(plain.find("channels") == std::string::npos);
    }
}

TEST_CASE("a channel with too few stars keeps the frame's transformation",
          "[registration][channel_alignment]") {
    const auto folder = starbench::test::fresh_directory("channel_alignment_fallback");
    // A field of 600 stars with no light in blue (through a narrowband filter), and a field of
    // 16 stars, too few for the scale.
    const std::vector<std::filesystem::path> narrow{
        starbench::test::save_frame(
            colour_frame(field(600), frame_poses()[0], frame_channels()[0], 81, {1.0, 0.8, 0.0}),
            folder / "narrow_0.fits"),
        starbench::test::save_frame(
            colour_frame(field(600), frame_poses()[1], frame_channels()[1], 82, {1.0, 0.8, 0.0}),
            folder / "narrow_1.fits")};
    starbench::RegistrationOptions options;
    options.reference = narrow[0];
    options.align_channels = true;
    starbench::RegistrationOutput output;
    output.directory = folder / "narrow";
    const starbench::RegistrationReport report =
        starbench::register_frames(narrow, options, output);
    REQUIRE(report.registered == 2);
    for (const RegisteredFrame& frame : report.frames) {
        REQUIRE(frame.channels.size() == 3);
        CHECK(frame.channels[0].fit == ChannelAlignment::Fit::shift_and_scale);
        CHECK(frame.channels[2].fit == ChannelAlignment::Fit::none);
        CHECK(frame.channels[2].shift_x == 0.0);
        CHECK(frame.channels[2].scale == 1.0);
        CHECK(starbench::channel_transform(frame.transform, frame.channels[2], width, height)
                  .matrix == frame.transform.matrix);
        bool warned = false;
        for (const std::string& warning : frame.warnings) {
            warned = warned || warning.find("blue channel") != std::string::npos;
        }
        CHECK(warned);
    }
    // The blue of the registered frame is what the frame's transformation gives.
    const Image frame = starbench::load_image(narrow[1]);
    const Image registered = starbench::load_image(report.frames[1].output);
    const Image plain = starbench::resample_frame(plane_image(frame, 2), report.frames[1].transform,
                                                  width, height, starbench::ResamplingOptions{});
    CHECK(std::equal(plain.plane(0).begin(), plain.plane(0).end(), registered.plane(2).begin(),
                     [](float a, float b) { return a == b || (std::isnan(a) && std::isnan(b)); }));

    // Few stars: from 6 pairs (the least pairs) the shift, from 8 the scale too, fewer nothing.
    const auto stars_at = [](const std::vector<Point>& points, const Shift& shift) {
        starbench::StarMeasurement measurement;
        for (const Point& p : points) {
            starbench::MeasuredStar star;
            const Point q = shifted(shift, p);
            star.x = q[0];
            star.y = q[1];
            star.signal_to_noise = 50.0;
            measurement.stars.push_back(star);
        }
        return measurement;
    };
    const std::vector<Point> spread{{60.0, 50.0},   {580.0, 70.0},  {330.0, 230.0},
                                    {90.0, 420.0},  {560.0, 400.0}, {250.0, 120.0},
                                    {420.0, 330.0}, {180.0, 300.0}, {480.0, 180.0}};
    const Shift moved{0.7, -1.1, 1.0008};
    for (const std::size_t count : {std::size_t{5}, std::size_t{7}, std::size_t{9}}) {
        CAPTURE(count);
        const std::vector<Point> some(spread.begin(),
                                      spread.begin() + static_cast<std::ptrdiff_t>(count));
        const ChannelAlignment fitted = starbench::fit_channel(
            stars_at(some, {}), stars_at(some, moved), FrameTransform::identity(), width, height);
        CHECK(fitted.pairs == (count < 6 ? 0 : count));
        if (count < 6) {
            CHECK(fitted.fit == ChannelAlignment::Fit::none);
        } else if (count < 8) {
            CHECK(fitted.fit == ChannelAlignment::Fit::shift);
            CHECK(fitted.scale == 1.0);
            CHECK(fitted.shift_error > 0.0);
        } else {
            CHECK(fitted.fit == ChannelAlignment::Fit::shift_and_scale);
            CHECK(std::abs(fitted.shift_x - moved.dx) < 1e-9);
            CHECK(std::abs(fitted.shift_y - moved.dy) < 1e-9);
            CHECK(std::abs(fitted.scale - moved.scale) < 1e-12);
        }
    }
    const std::vector<FieldStar> sparse(field(600).begin(), field(600).begin() + 30);
    const Image reference = colour_frame(sparse, frame_poses()[0], frame_channels()[0], 83);
    const Image other = colour_frame(sparse, frame_poses()[1], frame_channels()[1], 84);
    const starbench::StarMatch match = starbench::match_stars(starbench::measure_stars(reference),
                                                              starbench::measure_stars(other));
    // No stars at all: nothing fitted.
    const ChannelAlignment none =
        starbench::fit_channel(starbench::measure_stars(plane_image(reference, 1)),
                               starbench::StarMeasurement{}, match.transform, width, height);
    CHECK(none.fit == ChannelAlignment::Fit::none);
    CHECK(none.pairs == 0);
    // Mono frames are not concerned.
    const std::vector<std::filesystem::path> mono{
        starbench::test::save_frame(plane_image(reference, 1), folder / "mono_0.fits"),
        starbench::test::save_frame(plane_image(other, 1), folder / "mono_1.fits")};
    options.reference = mono[0];
    output.directory = folder / "mono";
    const starbench::RegistrationReport mono_report =
        starbench::register_frames(mono, options, output);
    REQUIRE(mono_report.registered == 2);
    CHECK(mono_report.frames[1].channels.empty());
}

TEST_CASE("a channel that cannot be fitted says how many pairs were found",
          "[registration][channel_alignment]") {
    const auto stars_at = [](const std::vector<Point>& points) {
        starbench::StarMeasurement measurement;
        for (const Point& p : points) {
            starbench::MeasuredStar star;
            star.x = p[0];
            star.y = p[1];
            star.signal_to_noise = 50.0;
            measurement.stars.push_back(star);
        }
        return measurement;
    };
    const std::vector<Point> target{{60.0, 50.0},   {580.0, 70.0},  {330.0, 230.0}, {90.0, 420.0},
                                    {560.0, 400.0}, {250.0, 120.0}, {420.0, 330.0}, {180.0, 300.0}};
    // Four stars of the channel at their places, the others 30 pixels off: no star near by.
    std::vector<Point> far = target;
    // Or 8 pixels off to either side: found by the first search, but no pairs.
    std::vector<Point> near = target;
    for (std::size_t i = 4; i < target.size(); ++i) {
        far[i][0] += 30.0;
        near[i][0] += i % 2 == 0 ? 8.0 : -8.0;
    }
    for (const std::vector<Point>& points : {far, near}) {
        const ChannelAlignment fitted = starbench::fit_channel(
            stars_at(target), stars_at(points), FrameTransform::identity(), width, height);
        CHECK(fitted.fit == ChannelAlignment::Fit::none);
        CHECK(fitted.pairs == 4);
        CHECK(fitted.shift_x == 0.0);
        CHECK(fitted.scale == 1.0);
    }
}

TEST_CASE("each channel resampled with its own transformation is interpolated once",
          "[registration][channel_alignment]") {
    const Image frame = colour_frame(field(30), frame_poses()[1], frame_channels()[1], 91);
    const FrameTransform transform = starbench::test::similarity(width, height, 0.4, 2.3, -1.7);
    ChannelAlignment red;
    red.fit = ChannelAlignment::Fit::shift_and_scale;
    red.shift_x = 0.6;
    red.shift_y = -0.4;
    red.scale = 1.0005;
    ChannelAlignment blue;
    blue.fit = ChannelAlignment::Fit::shift;
    blue.shift_x = -0.9;
    blue.shift_y = 0.7;
    const std::array<FrameTransform, 3> transforms{
        starbench::channel_transform(transform, red, width, height), transform,
        starbench::channel_transform(transform, blue, width, height)};
    starbench::ResamplingOptions resampling;
    resampling.ringing_limit = 0.3;
    const Image result = starbench::resample_channels(frame, transforms, width, height, resampling);
    for (std::size_t c = 0; c < 3; ++c) {
        const Image alone = starbench::resample_frame(plane_image(frame, c), transforms[c], width,
                                                      height, resampling);
        CHECK(std::memcmp(alone.plane(0).data(), result.plane(c).data(),
                          alone.plane(0).size_bytes()) == 0);
    }
    // One transformation for all: the same as resample_frame, bit for bit.
    const std::array<FrameTransform, 3> same{transform, transform, transform};
    CHECK(same_bits(starbench::resample_channels(frame, same, width, height, resampling),
                    starbench::resample_frame(frame, transform, width, height, resampling)));
    // The channel's transformation is the frame's followed by the shift and scale, also with
    // perspective and a distortion model.
    FrameTransform bent = transform;
    bent.model = starbench::TransformModel::projective;
    bent.matrix[6] = 2e-6;
    bent.matrix[7] = -1e-6;
    bent.distortion = starbench::test::smooth_distortion(width, height, 1.5);
    const FrameTransform own = starbench::channel_transform(bent, red, width, height);
    double largest = 0.0;
    over_grid([&](double x, double y) {
        const auto expected = shifted({red.shift_x, red.shift_y, red.scale}, bent.apply(x, y));
        const auto found = own.apply(x, y);
        largest = std::max(largest, std::hypot(found[0] - expected[0], found[1] - expected[1]));
    });
    CHECK(largest < 1e-9);
    CHECK_THROWS_AS(starbench::resample_channels(frame, std::span(transforms).first(2), width,
                                                 height, resampling),
                    starbench::ParameterError);
}

TEST_CASE("the registration record keeps the channels and reads old records",
          "[registration][channel_alignment]") {
    starbench::RegistrationRecord record;
    record.reference = "reference.fits";
    record.reference_width = width;
    record.reference_height = height;
    starbench::RecordedFrame frame;
    frame.input = "frame.fits";
    frame.status = RegisteredFrame::Status::registered;
    frame.width = width;
    frame.height = height;
    frame.transform = starbench::test::similarity(width, height, 1.1, 3.0, -2.0);
    frame.channels.resize(3);
    frame.channels[0] = {
        ChannelAlignment::Fit::shift_and_scale, 0.31, -0.42, 1.00041, 0.002, 3e-6, 812, 640, 0.071};
    frame.channels[1] = {ChannelAlignment::Fit::shift, 0.05, -0.02, 1.0, 0.004, 0.0, 30, 9, 0.12};
    frame.channels[2] = {ChannelAlignment::Fit::none, 0.0, 0.0, 1.0, 0.0, 0.0, 2, 0, 0.0};
    record.frames.push_back(frame);
    const std::string text = starbench::registration_record_text(record);
    CHECK_THAT(text, ContainsSubstring("\"version\": 2"));
    const starbench::RegistrationRecord read = starbench::parse_registration_record(text);
    REQUIRE(read.frames.size() == 1);
    REQUIRE(read.frames[0].channels.size() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        const ChannelAlignment& a = read.frames[0].channels[c];
        const ChannelAlignment& b = frame.channels[c];
        CHECK(a.fit == b.fit);
        CHECK(a.shift_x == b.shift_x);
        CHECK(a.shift_y == b.shift_y);
        CHECK(a.scale == b.scale);
        CHECK(a.shift_error == b.shift_error);
        CHECK(a.scale_error == b.scale_error);
        CHECK(a.stars == b.stars);
        CHECK(a.pairs == b.pairs);
        CHECK(a.rms_residual == b.rms_residual);
    }
    CHECK(starbench::registration_record_text(read) == text);

    // A record of version 1, as written before the channels existed, reads as before: no
    // channels, the frame's transformation for all.
    const std::string old = R"({
  "format": "starbench-registration",
  "version": 1,
  "reference": {"path": "reference.fits", "width": 640, "height": 480},
  "frames": [
    {
      "input": "frame.fits", "output": null, "status": "registered", "error": null,
      "reference": false, "width": 640, "height": 480, "stars": 400, "median_fwhm": 3.0,
      "median_elongation": 1.02, "pairs": 380, "rms_residual": 0.05, "model": "affine",
      "matrix": [1, 0, 2.5, 0, 1, -1.5, 0, 0, 1], "distortion": null
    }
  ]
})";
    const starbench::RegistrationRecord before = starbench::parse_registration_record(old);
    REQUIRE(before.frames.size() == 1);
    CHECK(before.frames[0].channels.empty());
    CHECK(starbench::channel_transforms(before.frames[0]).empty());
    CHECK(before.frames[0].transform.matrix[2] == 2.5);

    // A newer version and channels that make no sense are refused.
    try {
        (void)starbench::parse_registration_record(
            R"({"format": "starbench-registration", "version": 3})");
        FAIL("a newer version was read");
    } catch (const starbench::ProcessError& error) {
        CHECK_THAT(std::string(error.what()), ContainsSubstring("newer"));
    }
    std::string bad = text;
    bad.replace(bad.find("\"shift_and_scale\""), 17, "\"rotation\"");
    CHECK_THROWS_AS(starbench::parse_registration_record(bad), starbench::ProcessError);
}

TEST_CASE("with the option off colour frames are registered as before, bit for bit",
          "[registration][channel_alignment]") {
    // The hashes were taken with the program before the option existed, the first again when
    // the clamp's light was first given back (sampling/clamped_light.h). They depend on the
    // mathematical library of the platform (exp, sin), so they are checked where they were
    // taken: Linux on x86-64.
#if defined(__linux__) && defined(__x86_64__)
    const auto folder = starbench::test::fresh_directory("channel_alignment_unchanged");
    const std::vector<std::filesystem::path> frames = save_colour_frames(folder, 600);
    starbench::RegistrationOptions options;
    options.ringing_limit = 0.3;
    starbench::RegistrationOutput output;
    output.directory = folder / "out";
    const starbench::RegistrationReport report =
        starbench::register_frames(frames, options, output);
    REQUIRE(report.registered == frames.size());
    std::uint64_t combined = 0;
    for (const RegisteredFrame& frame : report.frames) {
        CHECK(frame.channels.empty());
        combined = combined * 31U + hash_of(starbench::load_image(frame.output));
        for (const double value : frame.transform.matrix) {
            std::uint64_t bits = 0;
            std::memcpy(&bits, &value, sizeof bits);
            combined = combined * 31U + bits;
        }
    }
    UNSCOPED_INFO("hash " << combined);
    CHECK(combined == 7397532378375755406ULL);

    // Drizzle of colour frames whose record has no channels, with the rejection's first result.
    starbench::test::Scene scene;
    for (int k = 0; k < 12; ++k) {
        starbench::test::TruthStar star;
        star.x = 12.5 + 7.1 * k;
        star.y = 10.2 + 5.3 * k + (k % 3) * 9.0;
        star.flux = 0.8 + 0.05 * k;
        star.sigma = 0.9;
        star.colour = {0.7, 1.0, 0.5};
        scene.stars.push_back(star);
    }
    std::vector<Image> scene_frames;
    std::vector<FrameTransform> transforms;
    for (std::size_t k = 0; k < 5; ++k) {
        const double t = static_cast<double>(k);
        starbench::test::SceneFrame frame;
        frame.transform = k == 0 ? FrameTransform::identity()
                                 : starbench::test::similarity(96, 80, 0.4 * t - 1.0, 1.1 * t - 2.4,
                                                               2.2 - 0.7 * t);
        frame.channels = 3;
        frame.seed = 700U + static_cast<unsigned>(k);
        scene_frames.push_back(starbench::test::render_scene(scene, frame));
        transforms.push_back(frame.transform);
    }
    const auto record =
        starbench::test::write_scene_record(folder / "drizzle", scene_frames, transforms, 0);
    const starbench::Drizzle drizzled = starbench::drizzle_frames(record);
    REQUIRE(drizzled.report.first_pass);
    REQUIRE(drizzled.weight_map);
    const std::uint64_t drizzle_hash =
        hash_of(drizzled.image) * 31U + hash_of(*drizzled.weight_map);
    UNSCOPED_INFO("drizzle hash " << drizzle_hash);
    // Taken again when drizzle's rejection got its curvature term and the tolerance 0.8: the
    // rule changed, not the registration this test guards.
    CHECK(drizzle_hash == 1984536899731080318ULL);
#endif
}

namespace {

constexpr std::size_t small_width = 96;
constexpr std::size_t small_height = 80;

void set_text(Image& image, const std::string& name, const std::string& value) {
    auto& keywords = image.metadata().keywords;
    std::erase_if(keywords, [&](const starbench::HeaderKeyword& k) { return k.name == name; });
    keywords.push_back({name, starbench::HeaderValue{value}, ""});
}

/// Frames of a scene of stars whose channels are shifted and scaled by their own amounts, as
/// debayered colour frames or as RGGB mosaics, written with their record twice: with the
/// channels (registration.json) and without (plain.json).
struct ChannelScene {
    starbench::test::Scene scene;
    std::filesystem::path with_channels;
    std::filesystem::path plain;
};

ChannelScene channel_scene(const std::filesystem::path& folder, bool mosaic) {
    ChannelScene result;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 4; ++column) {
            starbench::test::TruthStar star;
            star.x = 14.3 + 22.0 * column + 0.37 * row;
            star.y = 14.6 + 25.0 * row + 0.21 * column;
            star.flux = 1.2 + 0.1 * (row * 4 + column);
            star.sigma = 1.0;
            result.scene.stars.push_back(star);
        }
    }
    const starbench::CfaPattern pattern;
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    std::vector<std::array<ChannelAlignment, 3>> channels;
    for (std::size_t k = 0; k < 6; ++k) {
        const double t = static_cast<double>(k);
        const FrameTransform transform =
            k == 0 ? FrameTransform::identity()
                   : starbench::test::similarity(small_width, small_height, 0.3 * t - 0.8,
                                                 1.3 * t - 3.1, 2.7 - 0.9 * t);
        std::array<ChannelAlignment, 3> own{};
        for (std::size_t c = 0; c < 3; ++c) {
            const double side = static_cast<double>(c) - 1.0;
            own[c].fit = ChannelAlignment::Fit::shift_and_scale;
            own[c].shift_x = side * (0.3 + 0.12 * t);
            own[c].shift_y = -side * (0.4 + 0.1 * t);
            own[c].scale = 1.0 + side * 8e-4;
        }
        Image image(small_width, small_height, mosaic ? 1 : 3);
        for (std::size_t c = 0; c < 3; ++c) {
            starbench::test::SceneFrame frame;
            frame.width = small_width;
            frame.height = small_height;
            frame.transform =
                starbench::channel_transform(transform, own[c], small_width, small_height);
            frame.channels = 3;
            frame.seed = 500U + static_cast<unsigned>(10 * k + c);
            const Image seen = starbench::test::render_scene(result.scene, frame);
            for (std::size_t y = 0; y < small_height; ++y) {
                for (std::size_t x = 0; x < small_width; ++x) {
                    if (!mosaic) {
                        image.at(x, y, c) = seen.at(x, y, c);
                    } else if (pattern.colour_index(starbench::CfaPattern::place(x, y)) == c) {
                        image.at(x, y) = seen.at(x, y, c);
                    }
                }
            }
        }
        if (mosaic) {
            set_text(image, "BAYERPAT", pattern.text());
        }
        frames.push_back(std::move(image));
        transforms.push_back(transform);
        channels.push_back(own);
    }
    result.plain = starbench::test::write_scene_record(folder, frames, transforms, 0);
    std::filesystem::rename(result.plain, folder / "plain.json");
    result.plain = folder / "plain.json";
    starbench::RegistrationRecord record = starbench::read_registration_record(result.plain);
    for (std::size_t k = 0; k < record.frames.size(); ++k) {
        record.frames[k].channels.assign(channels[k].begin(), channels[k].end());
    }
    result.with_channels = folder / "registration.json";
    starbench::write_registration_record(record, result.with_channels);
    return result;
}

/// The largest median offset over the channels of the stars of a drizzled image from the truth.
double drizzle_offset(const starbench::test::Scene& scene, const Image& image, double scale) {
    double largest = 0.0;
    for (std::size_t c = 0; c < 3; ++c) {
        const auto stars = starbench::measure_stars(plane_image(image, c)).stars;
        std::vector<double> dx;
        std::vector<double> dy;
        for (const auto& truth : scene.stars) {
            for (const auto& star : stars) {
                if (std::hypot(star.x - scale * truth.x, star.y - scale * truth.y) < 3.0) {
                    dx.push_back(star.x / scale - truth.x);
                    dy.push_back(star.y / scale - truth.y);
                    break;
                }
            }
        }
        REQUIRE(dx.size() >= 10);
        largest = std::max(
            largest, length({starbench::test::median_of(dx), starbench::test::median_of(dy)}));
    }
    return largest;
}

} // namespace

TEST_CASE("drizzle drops each channel with its own transformation",
          "[drizzle][channel_alignment]") {
    for (const bool mosaic : {false, true}) {
        CAPTURE(mosaic);
        const auto folder =
            starbench::test::fresh_directory(mosaic ? "channel_drizzle_mosaic" : "channel_drizzle");
        const ChannelScene scene = channel_scene(folder, mosaic);
        starbench::DrizzleOptions options;
        options.scale = 1.5;
        options.integration.output_normalisation = starbench::IntegrationNormalisation::additive;
        options.integration.weighting = starbench::IntegrationWeighting::none;
        const starbench::Drizzle with = starbench::drizzle_frames(scene.with_channels, options);
        const starbench::Drizzle without = starbench::drizzle_frames(scene.plain, options);
        REQUIRE(with.report.included == 6);
        CHECK(with.report.colour_mosaic == mosaic);
        CHECK(with.report.first_pass);
        const double aligned = drizzle_offset(scene.scene, with.image, 1.5);
        const double plain = drizzle_offset(scene.scene, without.image, 1.5);
        std::uint64_t rejected = 0;
        std::uint64_t dropped = 0;
        for (const auto& frame : with.report.frames) {
            for (std::size_t c = 0; c < 3; ++c) {
                rejected += frame.rejected_low[c] + frame.rejected_high[c];
            }
            dropped += frame.dropped_samples;
        }
        std::cout << "drizzle of " << (mosaic ? "mosaics" : "colour frames")
                  << ": stars off the truth by " << aligned << " px with the channels' "
                  << "transformations, " << plain << " px with the frame's; " << rejected << " of "
                  << dropped << " samples rejected\n";
        CHECK(aligned < 0.05);
        CHECK(plain > 0.3);
        CHECK(static_cast<double>(rejected) < 0.01 * static_cast<double>(dropped));
        // Every sample once, as without the channels (those at the edges land or not by their
        // channel's shift).
        std::uint64_t dropped_plain = 0;
        for (const auto& frame : without.report.frames) {
            dropped_plain += frame.dropped_samples;
        }
        CHECK(std::abs(static_cast<double>(dropped) - static_cast<double>(dropped_plain)) <
              0.02 * static_cast<double>(dropped_plain));
    }
}

TEST_CASE("the colours of raw mosaics are measured each by itself for drizzle",
          "[registration][drizzle][channel_alignment]") {
    const auto folder = starbench::test::fresh_directory("channel_alignment_mosaic");
    const starbench::CfaPattern pattern;
    std::vector<std::filesystem::path> frames;
    for (std::size_t k = 0; k < frame_poses().size(); ++k) {
        const Image colour = colour_frame(field(600), frame_poses()[k], frame_channels()[k],
                                          120U + static_cast<unsigned>(k));
        Image mosaic(width, height, 1);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                mosaic.at(x, y) =
                    colour.at(x, y, pattern.colour_index(starbench::CfaPattern::place(x, y)));
            }
        }
        set_text(mosaic, "BAYERPAT", pattern.text());
        frames.push_back(starbench::test::save_frame(
            mosaic, folder / ("mosaic_" + std::to_string(k) + ".fits")));
    }
    starbench::RegistrationOptions options;
    options.reference = frames[0];
    options.align_channels = true;
    starbench::RegistrationOutput output;
    output.directory = folder / "out";
    output.write_images = false;
    output.record = "registration.json";
    const starbench::RegistrationReport report =
        starbench::register_frames(frames, options, output);
    REQUIRE(report.registered == frames.size());
    double worst = 0.0;
    for (std::size_t k = 0; k < frames.size(); ++k) {
        const RegisteredFrame& frame = report.frames[k];
        REQUIRE(frame.channels.size() == 3);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(frame.channels[c].fit == ChannelAlignment::Fit::shift_and_scale);
            worst =
                std::max(worst, map_error(starbench::channel_transform(
                                              frame.transform, frame.channels[c], width, height),
                                          truth_from_green(frame_channels()[0][1], frame_poses()[k],
                                                           frame_channels()[k][c])));
        }
    }
    std::cout << "colour mosaics: the channels' transformations off the truth by " << worst
              << " px at most\n";
    CHECK(worst < 0.08);

    // Drizzled with the channels the stars' colours lie on each other; with the record stripped
    // of them they do not.
    starbench::RegistrationRecord record = starbench::read_registration_record(report.record);
    starbench::DrizzleOptions drizzle;
    drizzle.scale = 1.0;
    drizzle.integration.rejection = starbench::IntegrationRejection::none;
    const ChannelStars aligned =
        channel_stars(starbench::drizzle_frames(record, folder / "out", drizzle).image);
    for (starbench::RecordedFrame& frame : record.frames) {
        frame.channels.clear();
    }
    const ChannelStars plain =
        channel_stars(starbench::drizzle_frames(record, folder / "out", drizzle).image);
    std::cout << "drizzle of mosaics: red off green by " << length(aligned.offset[0]) << " px, "
              << "blue by " << length(aligned.offset[2]) << " px with the channels; "
              << length(plain.offset[0]) << " and " << length(plain.offset[2]) << " px without\n";
    CHECK(length(aligned.offset[0]) < 0.05);
    CHECK(length(aligned.offset[2]) < 0.05);
    CHECK(length(plain.offset[2]) > 0.5);
}
