// SPDX-License-Identifier: GPL-3.0-or-later

// The defects that recur in a series of frames (SeriesDefectFinder, starbench/defects.h, and its
// use in cosmetic_correct_frames and calibrate_frames), on synthetic truth: star fields of a FWHM
// of 1.2, 1.5, 2 and 3 pixels, monochrome and raw colour (RGGB), dithered and undithered, with
// sky levels, gradients and exposures that differ from frame to frame, cosmic-ray hits in every
// frame, hot pixels of 3 noise units of a frame and cold pixels at fixed places of the sensor. The
// series finds the faint hot pixels that the test of a single frame cannot tell from a star,
// keeps every star, ignores what happens in one frame, does not mind a pedestal in some frames,
// does nothing below fewest_series_frames, gives the same map in any order, and a run without it
// is the run of before. Frames in few positions (two positions, a meridian flip, undithered
// narrowband raw colour, too few stars) lose no star; pixels without a value in some frames,
// cancellation, frames added from several threads, CFA patterns on the pixels, stop on error,
// the merge with a defect map, the pixels written and the memory budget have their cases.

#include "frames/calibration_hook.h"
#include "process/first_failure.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/colour_filter_array.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/defects.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::DefectNeighbours;
using starbench::Image;
using starbench::SeriesDefectFinder;
using starbench::SeriesDefects;

namespace {

constexpr double noise = 0.004;
constexpr double sky = 0.1;
// The grid of the stars; hot pixels lie between four of them, cold pixels between two of them
// on the same rows, away from the columns of the stars (on which the column test of the average
// would leave them unjudged).
constexpr std::size_t spacing = 24;

struct Star {
    double x;
    double y;
    double flux;
};

/// A synthetic series: the stars on the sky, the defects on the sensor and the shift of each
/// frame (even for raw colour frames, so that the colours stay on their places).
struct Series {
    std::size_t size = 192;
    double fwhm = 1.5;
    bool cfa = false;
    bool dithered = true;
    std::size_t frames = 35;
    std::vector<Star> stars;
    std::set<std::size_t> hot;  // sensor indices, 3 noise units
    std::set<std::size_t> cold; // sensor indices, -8 noise units
    std::vector<std::pair<int, int>> shifts;
    std::vector<double> seeing;
    std::vector<double> levels;
    std::vector<double> pedestals;

    Series(double fwhm_, bool cfa_, bool dithered_, std::size_t frames_, unsigned seed)
        : fwhm(fwhm_), cfa(cfa_), dithered(dithered_), frames(frames_) {
        std::mt19937 random(seed);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        const double sigma = fwhm / (2.0 * std::sqrt(2.0 * std::log(2.0)));
        for (std::size_t gy = spacing / 2; gy < size; gy += spacing) {
            for (std::size_t gx = spacing / 2; gx < size; gx += spacing) {
                // Peaks of 5 to 2000 noise units, evenly in their logarithm; the brightest
                // saturate.
                const double peak = noise * 5.0 * std::pow(400.0, unit(random));
                stars.push_back({static_cast<double>(gx) + 6.0 * (unit(random) - 0.5),
                                 static_cast<double>(gy) + 6.0 * (unit(random) - 0.5),
                                 peak * 2.0 * std::numbers::pi * sigma * sigma});
            }
        }
        for (std::size_t gy = spacing; gy < size; gy += spacing) {
            for (std::size_t gx = spacing; gx < size; gx += spacing) {
                hot.insert(gy * size + gx + (gy / spacing) % 2);
                if ((gx / spacing + gy / spacing) % 3 == 0) {
                    cold.insert((gy + spacing / 2) * size + gx);
                }
            }
        }
        std::uniform_int_distribution<int> shift(-4, 4);
        for (std::size_t k = 0; k < frames; ++k) {
            int dx = 0;
            int dy = 0;
            if (dithered) {
                dx = shift(random);
                dy = shift(random);
                if (cfa) {
                    dx -= dx % 2;
                    dy -= dy % 2;
                }
            }
            shifts.emplace_back(dx, dy);
            seeing.push_back(fwhm * (0.9 + 0.2 * unit(random)));
            levels.push_back(0.8 + 0.7 * unit(random));
            pedestals.push_back(0.0);
        }
    }

    /// The light of the stars of frame k in pixel x, y of the sensor (before the colours).
    [[nodiscard]] double starlight(std::size_t k, std::size_t x, std::size_t y) const {
        const double sigma = seeing[k] / (2.0 * std::sqrt(2.0 * std::log(2.0)));
        const auto share = [&](double from, double to) {
            return 0.5 * (std::erf(to / (std::sqrt(2.0) * sigma)) -
                          std::erf(from / (std::sqrt(2.0) * sigma)));
        };
        double light = 0.0;
        for (const Star& star : stars) {
            const double cx = star.x + shifts[k].first;
            const double cy = star.y + shifts[k].second;
            const double fx = static_cast<double>(x) - cx;
            const double fy = static_cast<double>(y) - cy;
            if (std::abs(fx) > 8.0 * sigma + 1.0 || std::abs(fy) > 8.0 * sigma + 1.0) {
                continue;
            }
            light += star.flux * share(fx - 0.5, fx + 0.5) * share(fy - 0.5, fy + 0.5);
        }
        return light;
    }

    /// Frame k: sky with a gradient and an exposure of its own, the stars (in raw colour data of
    /// RGGB colours 1, 0.8, 0.6), noise, cosmic-ray hits, the defects and the pedestal, limited
    /// to 1.
    [[nodiscard]] Image frame(std::size_t k, unsigned seed = 0) const {
        std::mt19937 random(static_cast<unsigned>(k * 7919U + seed * 104729U + 17U));
        std::normal_distribution<double> gauss(0.0, 1.0);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        Image image(size, size, 1);
        auto samples = image.plane(0);
        const double level = levels[k];
        for (std::size_t y = 0; y < size; ++y) {
            for (std::size_t x = 0; x < size; ++x) {
                const std::size_t place = cfa ? (y % 2) * 2 + x % 2 : 0;
                const double colour = place == 0 ? 1.0 : place == 3 ? 0.6 : 0.8;
                const double background =
                    sky * level * (cfa ? colour : 1.0) *
                    (1.0 + 0.2 * static_cast<double>(x) / static_cast<double>(size));
                double value = background + level * colour * starlight(k, x, y) +
                               noise * gauss(random) + pedestals[k];
                const std::size_t index = y * size + x;
                if (hot.contains(index)) {
                    value += 3.0 * noise;
                }
                if (cold.contains(index)) {
                    value -= 8.0 * noise;
                }
                samples[index] = static_cast<float>(std::min(value, 1.0));
            }
        }
        // Cosmic-ray hits of 1 to 3 pixels, 20 to 500 noise units.
        for (int hit = 0; hit < 20; ++hit) {
            const auto x = static_cast<std::size_t>(unit(random) * static_cast<double>(size - 2));
            const auto y = static_cast<std::size_t>(unit(random) * static_cast<double>(size - 2));
            const double height = noise * 20.0 * std::pow(25.0, unit(random));
            const int pixels = 1 + static_cast<int>(unit(random) * 3.0);
            for (int p = 0; p < pixels; ++p) {
                float& sample = samples[(y + static_cast<std::size_t>(p / 2)) * size + x +
                                        static_cast<std::size_t>(p % 2)];
                sample = static_cast<float>(std::min(sample + height, 1.0));
            }
        }
        if (cfa) {
            image.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
        }
        return image;
    }

    [[nodiscard]] DefectNeighbours neighbours() const {
        return cfa ? DefectNeighbours::cfa : DefectNeighbours::adjacent;
    }

    [[nodiscard]] std::optional<starbench::CfaPattern> pattern() const {
        return cfa ? starbench::parse_cfa_pattern("RGGB") : std::nullopt;
    }
};

SeriesDefects find(const Series& series, const starbench::SeriesDefectOptions& options = {}) {
    SeriesDefectFinder finder(options);
    for (std::size_t k = 0; k < series.frames; ++k) {
        finder.add(series.frame(k), series.neighbours(), series.pattern());
    }
    return finder.finish();
}

struct Judged {
    double hot_share = 0.0;
    std::size_t cold_found = 0;
    std::size_t false_marks = 0;
    std::size_t false_in_stars = 0;
};

/// The marks of the map against the truth: the share of the faint hot pixels found, the cold
/// ones found, marks of no defect, and those of them that lie within a FWHM and a pixel of the
/// centre of a star in any frame (which would cut it there).
Judged judge(const Series& series, const Image& map) {
    Judged judged;
    REQUIRE(map.width() == series.size);
    const auto marks = map.plane(0);
    std::size_t hot_found = 0;
    for (std::size_t i = 0; i < marks.size(); ++i) {
        if (marks[i] == 0.0F) {
            continue;
        }
        if (series.hot.contains(i)) {
            hot_found += marks[i] == starbench::defect_map_hot ? 1U : 0U;
            continue;
        }
        if (series.cold.contains(i)) {
            judged.cold_found += marks[i] == starbench::defect_map_cold ? 1U : 0U;
            continue;
        }
        ++judged.false_marks;
        const double x = static_cast<double>(i % series.size);
        const double y = static_cast<double>(i / series.size);
        bool in_star = false;
        for (std::size_t k = 0; k < series.frames && !in_star; ++k) {
            for (const Star& star : series.stars) {
                if (std::hypot(x - star.x - series.shifts[k].first,
                               y - star.y - series.shifts[k].second) <= series.fwhm + 1.0) {
                    in_star = true;
                    break;
                }
            }
        }
        judged.false_in_stars += in_star ? 1U : 0U;
    }
    judged.hot_share = static_cast<double>(hot_found) / static_cast<double>(series.hot.size());
    return judged;
}

std::string described(const Series& series) {
    return std::to_string(series.fwhm) + " px, " + (series.cfa ? "RGGB" : "mono") + ", " +
           (series.dithered ? "dithered" : "undithered") + ", " + std::to_string(series.frames) +
           " frames";
}

/// A star field seen in frames whose poses on the sensor the test chooses: a shift of any part
/// of a pixel and a turn by 180 degrees about the centre of the frame (a meridian flip). The
/// stars are Gaussians of the field's FWHM (the seeing of each frame 0.95 to 1.05 times it),
/// integrated over the pixels; in raw colour data (RGGB) each colour carries its share of a
/// star's light (star_colour). Faint hot pixels of 3 noise units sit at fixed places of the
/// sensor between the stars.
struct Field {
    struct Pose {
        bool turned = false;
        double dx = 0.0;
        double dy = 0.0;
    };
    std::size_t size = 192;
    double fwhm = 1.5;
    bool cfa = false;
    std::array<double, 4> star_colour{1.0, 0.8, 0.8, 0.6};
    std::vector<Star> stars; // flux in units of the samples
    std::set<std::size_t> hot;
    // Defects of control_level noise units (hot above 0, cold below) that the series must find,
    // where hot cannot show it.
    std::set<std::size_t> controls;
    double control_level = 0.0;
    std::vector<Pose> poses;
    std::vector<double> seeing;
    std::vector<double> levels;
    int hits = 10; // cosmic-ray hits per frame

    Field(double fwhm_, bool cfa_, std::vector<Pose> poses_, unsigned seed)
        : fwhm(fwhm_), cfa(cfa_), poses(std::move(poses_)) {
        std::mt19937 random(seed);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        for (std::size_t k = 0; k < poses.size(); ++k) {
            seeing.push_back(fwhm * (0.95 + 0.1 * unit(random)));
            levels.push_back(0.8 + 0.7 * unit(random));
        }
    }

    [[nodiscard]] double sigma_of(double width) const {
        return width / (2.0 * std::sqrt(2.0 * std::log(2.0)));
    }

    /// A star at x, y of the sky with a peak of the given noise units of a frame (that of the
    /// profile before it is integrated over the pixels).
    void add_star(double x, double y, double peak) {
        const double sigma = sigma_of(fwhm);
        stars.push_back({x, y, peak * noise * 2.0 * std::numbers::pi * sigma * sigma});
    }

    /// The grid of stars of Series: peaks of 5 to 2000 noise units, with hot pixels between.
    void add_grid(unsigned seed, std::size_t margin = 0) {
        std::mt19937 random(seed);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        for (std::size_t gy = spacing / 2 + margin; gy + margin < size; gy += spacing) {
            for (std::size_t gx = spacing / 2 + margin; gx + margin < size; gx += spacing) {
                add_star(static_cast<double>(gx) + 6.0 * (unit(random) - 0.5),
                         static_cast<double>(gy) + 6.0 * (unit(random) - 0.5),
                         5.0 * std::pow(400.0, unit(random)));
            }
        }
    }

    void add_hot_pixels() {
        for (std::size_t gy = spacing; gy < size; gy += spacing) {
            for (std::size_t gx = spacing; gx < size; gx += spacing) {
                hot.insert(gy * size + gx + (gy / spacing) % 2);
            }
        }
    }

    /// Controls of the given level half a spacing below the hot pixels: between the stars of
    /// the grid, at least 9 pixels from them along x.
    void add_controls(double level) {
        control_level = level;
        for (std::size_t gy = spacing; gy + spacing / 2 < size; gy += spacing) {
            for (std::size_t gx = spacing; gx < size; gx += spacing) {
                controls.insert((gy + spacing / 2) * size + gx);
            }
        }
    }

    /// Where the point x, y of the sky lies on the sensor in frame k.
    [[nodiscard]] std::pair<double, double> on_sensor(std::size_t k, double x, double y) const {
        const Pose& pose = poses[k];
        const double centre = (static_cast<double>(size) - 1.0) / 2.0;
        if (pose.turned) {
            x = 2.0 * centre - x;
            y = 2.0 * centre - y;
        }
        return {x + pose.dx, y + pose.dy};
    }

    /// The light of star s in pixel x, y of frame k, before the colours.
    [[nodiscard]] double starlight(std::size_t k, std::size_t s, std::size_t x,
                                   std::size_t y) const {
        const double sigma = sigma_of(seeing[k]);
        const auto [cx, cy] = on_sensor(k, stars[s].x, stars[s].y);
        const double fx = static_cast<double>(x) - cx;
        const double fy = static_cast<double>(y) - cy;
        if (std::abs(fx) > 8.0 * sigma + 1.0 || std::abs(fy) > 8.0 * sigma + 1.0) {
            return 0.0;
        }
        const auto share = [&](double from, double to) {
            return 0.5 * (std::erf(to / (std::sqrt(2.0) * sigma)) -
                          std::erf(from / (std::sqrt(2.0) * sigma)));
        };
        // The peak of the profile stays that of the field's FWHM as the seeing changes.
        const double flux = stars[s].flux * (sigma * sigma) / std::pow(sigma_of(fwhm), 2.0);
        return flux * share(fx - 0.5, fx + 0.5) * share(fy - 0.5, fy + 0.5);
    }

    [[nodiscard]] double colour(std::size_t x, std::size_t y) const {
        return cfa ? star_colour[(y % 2) * 2 + x % 2] : 1.0;
    }

    /// Frame k: sky with a gradient, the stars, noise, cosmic-ray hits and the hot pixels.
    [[nodiscard]] Image frame(std::size_t k) const {
        std::mt19937 random(static_cast<unsigned>(k * 7919U + 31U));
        std::normal_distribution<double> gauss(0.0, 1.0);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        Image image(size, size, 1);
        auto samples = image.plane(0);
        const double level = levels[k];
        for (std::size_t y = 0; y < size; ++y) {
            for (std::size_t x = 0; x < size; ++x) {
                double light = 0.0;
                for (std::size_t s = 0; s < stars.size(); ++s) {
                    light += starlight(k, s, x, y);
                }
                const double background =
                    sky * level * (1.0 + 0.2 * static_cast<double>(x) / static_cast<double>(size));
                double value = background + level * colour(x, y) * light + noise * gauss(random);
                if (hot.contains(y * size + x)) {
                    value += 3.0 * noise;
                }
                if (controls.contains(y * size + x)) {
                    value += control_level * noise;
                }
                samples[y * size + x] = static_cast<float>(std::min(value, 1.0));
            }
        }
        for (int hit = 0; hit < hits; ++hit) {
            const auto x = static_cast<std::size_t>(unit(random) * static_cast<double>(size - 2));
            const auto y = static_cast<std::size_t>(unit(random) * static_cast<double>(size - 2));
            float& sample = samples[y * size + x];
            sample = static_cast<float>(
                std::min(sample + noise * 20.0 * std::pow(25.0, unit(random)), 1.0));
        }
        if (cfa) {
            image.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
        }
        return image;
    }

    [[nodiscard]] DefectNeighbours neighbours() const {
        return cfa ? DefectNeighbours::cfa : DefectNeighbours::adjacent;
    }
};

std::optional<starbench::CfaPattern> rggb() { return starbench::parse_cfa_pattern("RGGB"); }

/// Writes a frame of one channel as an XISF file whose CFA pattern only its ColorFilterArray
/// element names (no BAYERPAT): the header in 4096 bytes, the samples behind it as 32-bit floats,
/// little-endian.
void write_xisf_with_cfa(const Image& frame, const std::string& pattern,
                         const std::filesystem::path& path) {
    std::string data(frame.plane(0).size() * sizeof(float), '\0');
    std::memcpy(data.data(), frame.plane(0).data(), data.size());
    const std::string xml =
        R"(<?xml version="1.0" encoding="UTF-8"?><xisf version="1.0"><Image geometry=")" +
        std::to_string(frame.width()) + ":" + std::to_string(frame.height()) +
        R"(:1" sampleFormat="Float32" bounds="0:1" colorSpace="Gray" location="attachment:4096:)" +
        std::to_string(data.size()) + R"("><ColorFilterArray pattern=")" + pattern +
        R"(" width="2" height="2"/></Image></xisf>)";
    std::string file = "XISF0100";
    const std::uint32_t length = 4096 - 16;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        file += static_cast<char>((length >> shift) & 0xFFU);
    }
    file.append(4, '\0');
    file += xml;
    file.append(4096 - file.size(), '\0');
    file += data;
    starbench::test::write_file(path, file);
}

SeriesDefects find(const Field& field) {
    SeriesDefectFinder finder;
    for (std::size_t k = 0; k < field.poses.size(); ++k) {
        finder.add(field.frame(k), field.neighbours(), field.cfa ? rggb() : std::nullopt);
    }
    return finder.finish();
}

/// What the series' marks take from the stars: each frame is corrected with the map alone (as a
/// defect map, without detection in the frame), and a star loses in the stack the mean over the
/// frames of the most that the correction took from one of its pixels (within 2.5 pixels of its
/// centre, the hot pixels and the controls left out) as a share of its brightest pixel in that
/// frame.
struct StarLoss {
    double worst = 0.0;
    std::size_t worst_star = 0;
    std::size_t cut = 0; // stars that lose more than 1 %
};

StarLoss star_loss(const Field& field, const Image& map) {
    std::vector<double> loss(field.stars.size(), 0.0);
    starbench::DefectCorrectionOptions options;
    options.neighbours = field.neighbours();
    const std::size_t size = field.size;
    for (std::size_t k = 0; k < field.poses.size(); ++k) {
        const Image original = field.frame(k);
        Image corrected = original;
        if (!map.empty()) {
            (void)starbench::correct_defects(corrected, &map, options);
        }
        for (std::size_t s = 0; s < field.stars.size(); ++s) {
            const auto [cx, cy] = field.on_sensor(k, field.stars[s].x, field.stars[s].y);
            double peak = 0.0;
            double taken = 0.0;
            for (long y = std::lround(cy) - 3; y <= std::lround(cy) + 3; ++y) {
                for (long x = std::lround(cx) - 3; x <= std::lround(cx) + 3; ++x) {
                    if (x < 0 || y < 0 || x >= static_cast<long>(size) ||
                        y >= static_cast<long>(size) ||
                        std::hypot(static_cast<double>(x) - cx, static_cast<double>(y) - cy) >
                            2.5) {
                        continue;
                    }
                    const auto ux = static_cast<std::size_t>(x);
                    const auto uy = static_cast<std::size_t>(y);
                    peak = std::max(peak, field.levels[k] * field.colour(ux, uy) *
                                              field.starlight(k, s, ux, uy));
                    const std::size_t i = uy * size + ux;
                    if (!field.hot.contains(i) && !field.controls.contains(i)) {
                        taken = std::max(taken, static_cast<double>(original.plane(0)[i] -
                                                                    corrected.plane(0)[i]));
                    }
                }
            }
            if (peak > 0.0) {
                loss[s] += taken / peak / static_cast<double>(field.poses.size());
            }
        }
    }
    StarLoss result;
    for (std::size_t s = 0; s < loss.size(); ++s) {
        if (loss[s] > result.worst) {
            result.worst = loss[s];
            result.worst_star = s;
        }
        result.cut += loss[s] > 0.01 ? 1U : 0U;
    }
    return result;
}

double hot_found(const Field& field, const Image& map) {
    if (field.hot.empty() || map.empty()) {
        return 0.0;
    }
    std::size_t found = 0;
    for (const std::size_t i : field.hot) {
        found += map.plane(0)[i] == starbench::defect_map_hot ? 1U : 0U;
    }
    return static_cast<double>(found) / static_cast<double>(field.hot.size());
}

/// The share of the field's controls that the map marks, hot or cold as they are.
double controls_found(const Field& field, const Image& map) {
    if (field.controls.empty() || map.empty()) {
        return 0.0;
    }
    const float mark =
        field.control_level > 0.0 ? starbench::defect_map_hot : starbench::defect_map_cold;
    std::size_t found = 0;
    for (const std::size_t i : field.controls) {
        found += map.plane(0)[i] == mark ? 1U : 0U;
    }
    return static_cast<double>(found) / static_cast<double>(field.controls.size());
}

std::vector<Field::Pose> two_positions(std::size_t frames, std::size_t second, double shift) {
    std::vector<Field::Pose> poses(frames);
    for (std::size_t k = 0; k < frames; ++k) {
        if (k % 10 < second) {
            poses[k] = {false, 0.8 * shift, 0.6 * shift};
        }
    }
    return poses;
}

} // namespace

TEST_CASE("The series finds hot pixels of 3 noise units in 35 dithered frames",
          "[defects][series]") {
    // The test of a single frame finds none of them: 3 noise units are far below the 5 of its
    // limit. In the average of 35 frames they stand 17 noise units of the average high, and the
    // stars that dithering moves are blurred there. The shares are those of the study of the
    // series (docs/architecture.md, "Defects that recur in the series") less a margin.
    const double fwhm = GENERATE(1.2, 1.5, 2.0, 3.0);
    const bool cfa = GENERATE(false, true);
    const Series series(fwhm, cfa, true, 35, 3);
    INFO(described(series));
    const SeriesDefects found = find(series);
    REQUIRE(found.report.judged);
    CHECK(found.report.frames == 35);
    const Judged judged = judge(series, found.map);
    CHECK(judged.hot_share >= 0.75);
    // One cold pixel lies under a cosmic-ray hit that saturates it in one frame, which lifts it
    // in the mean by 5 noise units of a frame: it stays below its neighbours in nine frames of
    // ten, but no longer far enough below the ring around it.
    CHECK(judged.cold_found + 1 >= series.cold.size());
    CHECK(judged.false_in_stars == 0);
    CHECK(judged.false_marks <= 3);
    CHECK(found.report.hot >= series.hot.size() * 3 / 4);

    // A single frame finds none of the faint hot pixels.
    Image one = series.frame(0);
    starbench::DefectCorrectionOptions single;
    single.detect = true;
    single.neighbours = series.neighbours();
    Image before = one;
    (void)starbench::correct_defects(one, nullptr, single);
    std::size_t replaced = 0;
    for (const std::size_t i : series.hot) {
        replaced += one.plane(0)[i] != before.plane(0)[i] ? 1U : 0U;
    }
    CHECK(replaced <= series.hot.size() / 10);
}

TEST_CASE("The series keeps every star, dithered or not", "[defects][series]") {
    // Undithered stars stay where they are and keep their shape in the average; the test of the
    // average keeps them as the test of a frame does, at the width measured on the average.
    const double fwhm = GENERATE(1.2, 1.5, 2.0, 3.0);
    const bool cfa = GENERATE(false, true);
    const bool dithered = GENERATE(false, true);
    const Series series(fwhm, cfa, dithered, 20, 5);
    INFO(described(series));
    const SeriesDefects found = find(series);
    REQUIRE(found.report.judged);
    const Judged judged = judge(series, found.map);
    CHECK(judged.false_in_stars == 0);
    CHECK(judged.false_marks <= 3);
    CHECK(found.report.star_width.source != starbench::StarWidthSource::none);
}

TEST_CASE("The series ignores what happens in one frame", "[defects][series]") {
    // A bright hit and a satellite trail in one frame of 20, at places of no defect: each stands
    // out in the average, but in one frame of 20 only.
    const Series series(1.5, false, true, 20, 7);
    SeriesDefectFinder finder;
    const std::size_t hit = 60 * series.size + 61;
    for (std::size_t k = 0; k < series.frames; ++k) {
        Image frame = series.frame(k);
        if (k == 4) {
            frame.plane(0)[hit] += static_cast<float>(400.0 * noise);
            for (std::size_t x = 0; x < series.size; ++x) {
                frame.plane(0)[(100 + x / 8) * series.size + x] += static_cast<float>(60.0 * noise);
            }
        }
        finder.add(frame, series.neighbours(), series.pattern());
    }
    const SeriesDefects found = finder.finish();
    CHECK(found.map.plane(0)[hit] == 0.0F);
    for (std::size_t x = 0; x < series.size; ++x) {
        const std::size_t i = (100 + x / 8) * series.size + x;
        if (!series.hot.contains(i) && !series.cold.contains(i)) {
            CHECK(found.map.plane(0)[i] == 0.0F);
        }
    }
    CHECK(judge(series, found.map).false_marks <= 3);
}

TEST_CASE("A pedestal in some frames does not change the series", "[defects][series]") {
    // Each frame's level is taken off before it is added: frames 3 and 7 with a pedestal of 0.05
    // find what the same frames without it find, but where the pedestal rounds a sample
    // differently.
    Series plain(1.5, false, true, 20, 11);
    Series raised = plain;
    raised.pedestals[3] = 0.05;
    raised.pedestals[7] = 0.05;
    const SeriesDefects a = find(plain);
    const SeriesDefects b = find(raised);
    std::size_t differing = 0;
    for (std::size_t i = 0; i < a.map.plane(0).size(); ++i) {
        differing += a.map.plane(0)[i] != b.map.plane(0)[i] ? 1U : 0U;
    }
    CHECK(differing <= 2);
    CHECK(judge(raised, b.map).hot_share >= 0.7);
}

TEST_CASE("The series does nothing below its least number of frames", "[defects][series]") {
    const Series series(1.5, false, true, starbench::fewest_series_frames - 1, 13);
    const SeriesDefects found = find(series);
    CHECK_FALSE(found.report.judged);
    CHECK(found.report.frames == starbench::fewest_series_frames - 1);
    CHECK(found.map.empty());
    CHECK(found.report.hot == 0);
    CHECK_THAT(starbench::series_defects_text(found.report), ContainsSubstring("fewer than 8"));
    CHECK(starbench::series_frames_agreeing(35) == 32);
    CHECK(starbench::series_frames_agreeing(8) == 8);
    CHECK(starbench::series_frames_agreeing(20) == 18);
}

TEST_CASE("The series does not depend on the order of the frames or the threads",
          "[defects][series]") {
    const Series series(2.0, true, true, 12, 17);
    const SeriesDefects forward = find(series);
    SeriesDefectFinder finder;
    starbench::ExecutionContext one_thread;
    one_thread.thread_limit = 1;
    for (std::size_t k = series.frames; k-- > 0;) {
        finder.add(series.frame(k), series.neighbours(), series.pattern(), one_thread);
    }
    const SeriesDefects backward = finder.finish(one_thread);
    CHECK(starbench::test::identical(forward.map, backward.map));
    CHECK(forward.report.hot == backward.report.hot);
}

TEST_CASE("The series refuses frames that differ from its first", "[defects][series]") {
    SeriesDefectFinder finder;
    finder.add(Image(64, 48, 1), DefectNeighbours::adjacent, std::nullopt);
    CHECK_THROWS_AS(finder.add(Image(64, 40, 1), DefectNeighbours::adjacent, std::nullopt),
                    starbench::ProcessError);
    CHECK_THROWS_AS(finder.add(Image(64, 48, 1), DefectNeighbours::cfa, rggb()),
                    starbench::ProcessError);
    CHECK_THROWS_AS(finder.add(Image(64, 48, 3), DefectNeighbours::cfa, rggb()),
                    starbench::ProcessError);
    CHECK(finder.frames() == 1);
    starbench::SeriesDefectOptions wrong;
    wrong.hot_sigma = 0.0;
    SeriesDefectFinder refusing(wrong);
    CHECK_THROWS_AS(refusing.finish(), starbench::ParameterError);
}

TEST_CASE("Cosmetic Correction replaces the defects of the series in every frame",
          "[defects][series][cosmetic]") {
    const auto directory = starbench::test::fresh_directory("series_cosmetic");
    const Series series(1.5, false, true, 12, 19);
    std::vector<std::filesystem::path> frames;
    for (std::size_t k = 0; k < series.frames; ++k) {
        frames.push_back(directory / ("light_" + std::to_string(k) + ".fits"));
        starbench::save_image(series.frame(k), frames.back());
    }
    starbench::CosmeticCorrectionOptions options;
    starbench::CosmeticOutput output;
    output.directory = directory / "on";

    SECTION("with the series") {
        const starbench::CosmeticReport report =
            starbench::cosmetic_correct_frames(frames, options, output);
        REQUIRE(report.series);
        CHECK(report.series->judged);
        CHECK(report.series->frames == series.frames);
        CHECK(report.series->hot >= series.hot.size() / 3);
        CHECK(report.corrected == series.frames);
        const Image result = starbench::load_image(report.frames[0].output);
        bool named = false;
        for (const auto& keyword : result.metadata().keywords) {
            if (keyword.name == "HISTORY" &&
                keyword.comment.find("a series of 12 frames") != std::string::npos) {
                named = true;
            }
        }
        CHECK(named);
        // The hot pixels the series found are replaced in every frame.
        const SeriesDefects found = find(series);
        for (const auto& frame : report.frames) {
            CHECK(frame.correction.defects.from_map >= report.series->hot);
        }
        CHECK(found.report.hot == report.series->hot);
    }
    SECTION("without the series, each frame as by itself") {
        options.series = false;
        const starbench::CosmeticReport report =
            starbench::cosmetic_correct_frames(frames, options, output);
        CHECK_FALSE(report.series);
        for (std::size_t k = 0; k < frames.size(); ++k) {
            Image alone = starbench::load_image(frames[k]);
            (void)starbench::cosmetic_correct_image(alone, nullptr, options);
            const Image written = starbench::load_image(report.frames[k].output);
            CHECK(std::equal(alone.samples().begin(), alone.samples().end(),
                             written.samples().begin()));
        }
    }
    SECTION("too few frames: as without it") {
        const std::vector<std::filesystem::path> few(frames.begin(), frames.begin() + 7);
        const starbench::CosmeticReport with =
            starbench::cosmetic_correct_frames(few, options, output);
        REQUIRE(with.series);
        CHECK_FALSE(with.series->judged);
        options.series = false;
        starbench::CosmeticOutput other = output;
        other.directory = directory / "off";
        const starbench::CosmeticReport without =
            starbench::cosmetic_correct_frames(few, options, other);
        for (std::size_t k = 0; k < few.size(); ++k) {
            CHECK(starbench::test::identical(starbench::load_image(with.frames[k].output),
                                             starbench::load_image(without.frames[k].output)));
        }
    }
    SECTION("a frame of another size fails, the others go on") {
        frames.push_back(directory / "small.fits");
        starbench::save_image(Image(64, 64, 1), frames.back());
        const starbench::CosmeticReport report =
            starbench::cosmetic_correct_frames(frames, options, output);
        CHECK(report.frames.back().status == starbench::CosmeticFrame::Status::failed);
        CHECK_THAT(report.frames.back().error,
                   ContainsSubstring("but the first frame of the series is"));
        CHECK(report.corrected == series.frames);
        CHECK(report.series->frames == series.frames);
    }
}

TEST_CASE("Calibration finds the defects of the series of its lights",
          "[defects][series][calibration]") {
    const auto directory = starbench::test::fresh_directory("series_calibration");
    const Series series(1.5, false, true, 10, 23);
    std::vector<std::filesystem::path> lights;
    for (std::size_t k = 0; k < series.frames; ++k) {
        lights.push_back(directory / ("light_" + std::to_string(k) + ".fits"));
        starbench::save_image(series.frame(k), lights.back());
    }
    starbench::CalibrationOptions options;
    options.measure_noise = false;
    starbench::CalibrationOutput output;
    output.directory = directory / "out";
    output.existing = starbench::ExistingResults::replace;

    SECTION("within the cosmetic correction") {
        options.cosmetic_correction = starbench::CosmeticCorrectionOptions{};
        const starbench::CalibrationReport report =
            starbench::calibrate_frames(lights, options, output);
        REQUIRE(report.series);
        CHECK(report.series->judged);
        CHECK(report.series->frames == series.frames);
        CHECK(report.series->hot >= series.hot.size() / 3);
        CHECK(report.calibrated == series.frames);
        for (const auto& frame : report.frames) {
            CHECK(frame.calibration.defects.from_map >= report.series->hot);
        }
        const Image result = starbench::load_image(report.frames[0].output);
        bool named = false;
        for (const auto& keyword : result.metadata().keywords) {
            named = named || (keyword.name == "HISTORY" &&
                              keyword.comment.find("a series of 10 frames") != std::string::npos);
        }
        CHECK(named);
    }
    SECTION("as the calibration's own option") {
        options.series_defects = true;
        const starbench::CalibrationReport report =
            starbench::calibrate_frames(lights, options, output);
        REQUIRE(report.series);
        CHECK(report.series->judged);
        CHECK(report.series->hot >= series.hot.size() / 3);
        for (const auto& frame : report.frames) {
            CHECK(frame.calibration.defects.from_map >= report.series->hot);
        }
    }
    SECTION("off, or with too few lights, the run of before") {
        const std::vector<std::filesystem::path> few(lights.begin(), lights.begin() + 7);
        const starbench::CalibrationReport without =
            starbench::calibrate_frames(few, options, output);
        CHECK_FALSE(without.series);
        options.series_defects = true;
        starbench::CalibrationOutput other = output;
        other.directory = directory / "few";
        const starbench::CalibrationReport with = starbench::calibrate_frames(few, options, other);
        REQUIRE(with.series);
        CHECK_FALSE(with.series->judged);
        for (std::size_t k = 0; k < few.size(); ++k) {
            CHECK(starbench::test::identical(starbench::load_image(with.frames[k].output),
                                             starbench::load_image(without.frames[k].output)));
        }
    }
    SECTION("the cosmetic correction refuses the calibration's own series") {
        options.cosmetic_correction = starbench::CosmeticCorrectionOptions{};
        options.series_defects = true;
        CHECK_THROWS_AS(starbench::calibrate_frames(lights, options, output),
                        starbench::ParameterError);
    }
}

TEST_CASE("The series averages each pixel over the frames that gave it a value",
          "[defects][series]") {
    // Three bands of the sensor, the left 300 noise units below the median of the frame, the
    // right 300 above. A cold pixel of the left band and a hot one of the right band have no value
    // in one frame of ten each: averaged over all ten frames they would lie 30 noise units of a
    // frame on the other side of their neighbours and be lost.
    constexpr std::size_t size = 64;
    constexpr std::size_t frames = 10;
    const std::size_t cold = 30 * size + 8;
    const std::size_t hot = 30 * size + 54;
    // Without a value in six frames: judged nowhere, though it stands out in the four others.
    const std::size_t sparse = 10 * size + 30;
    starbench::SeriesDefectOptions options;
    options.star_fwhm = 3.0;
    SeriesDefectFinder finder(options);
    for (std::size_t k = 0; k < frames; ++k) {
        std::mt19937 random(static_cast<unsigned>(k + 1));
        std::normal_distribution<double> gauss(0.0, 1.0);
        Image frame(size, size, 1);
        auto samples = frame.plane(0);
        const double level = 0.5 + 0.01 * static_cast<double>(k);
        for (std::size_t y = 0; y < size; ++y) {
            for (std::size_t x = 0; x < size; ++x) {
                const double band = x < 20 ? -300.0 : x < 44 ? 0.0 : 300.0;
                samples[y * size + x] = static_cast<float>(level + noise * (band + gauss(random)));
            }
        }
        samples[cold] -= static_cast<float>(8.0 * noise);
        samples[hot] += static_cast<float>(3.0 * noise);
        samples[sparse] += static_cast<float>(3.0 * noise);
        if (k == 3) {
            samples[cold] = std::numeric_limits<float>::quiet_NaN();
        }
        if (k == 6) {
            samples[hot] = std::numeric_limits<float>::quiet_NaN();
        }
        if (k < 6) {
            samples[sparse] = std::numeric_limits<float>::quiet_NaN();
        }
        finder.add(frame, DefectNeighbours::adjacent, std::nullopt);
    }
    const SeriesDefects found = finder.finish();
    REQUIRE(found.report.judged);
    const auto marks = found.map.plane(0);
    CHECK(marks[cold] == starbench::defect_map_cold);
    CHECK(marks[hot] == starbench::defect_map_hot);
    CHECK(marks[sparse] == 0.0F);
    CHECK(found.report.hot == 1);
    CHECK(found.report.cold == 1);
    // The map's HISTORY says the rule per pixel: no single count of frames, since the hot and
    // the cold pixel agree in nine of their nine frames.
    std::vector<std::string> history;
    for (const auto& keyword : found.map.metadata().keywords) {
        if (keyword.name == "HISTORY") {
            history.push_back(keyword.comment);
        }
    }
    CHECK(std::find(history.begin(), history.end(),
                    "marks kept where at least nine of ten (rounded up) of the frames that gave "
                    "the pixel a finite sample agree; pixels with fewer than 8 such frames not "
                    "judged") != history.end());
    for (const std::string& entry : history) {
        CHECK(entry.find("agreeing in 9 frames") == std::string::npos);
        CHECK(entry.find("agreeing in 10 frames") == std::string::npos);
    }
}

TEST_CASE("A frame of the series that is cancelled leaves no trace", "[defects][series]") {
    const Series series(1.5, false, true, 12, 29);
    const auto without_ninth = [&] {
        SeriesDefectFinder finder;
        for (std::size_t k = 0; k < series.frames; ++k) {
            if (k != 8) {
                finder.add(series.frame(k), series.neighbours(), series.pattern());
            }
        }
        return finder.finish();
    }();
    std::atomic<bool> cancel{false};
    starbench::ExecutionContext cancelling;
    cancelling.cancel = &cancel;

    SECTION("cancelled while the ninth frame is measured") {
        // Cancelled as the frame begins: its measurement stops.
        cancelling.progress = [&](double) { cancel = true; };
        SeriesDefectFinder finder;
        for (std::size_t k = 0; k < series.frames; ++k) {
            if (k == 8) {
                CHECK_THROWS_AS(
                    finder.add(series.frame(k), series.neighbours(), series.pattern(), cancelling),
                    starbench::ProcessCancelled);
                cancel = false;
                CHECK(finder.frames() == 8);
                continue;
            }
            finder.add(series.frame(k), series.neighbours(), series.pattern());
        }
        const SeriesDefects found = finder.finish();
        CHECK(found.report.frames == series.frames - 1);
        CHECK(starbench::test::identical(found.map, without_ninth.map));
        CHECK(found.report.hot == without_ninth.report.hot);
    }
    SECTION("cancelled once it is measured: added whole") {
        // The last report of progress ends the measurement; the adding after it is not
        // cancelled.
        cancelling.progress = [&](double fraction) {
            if (fraction >= 1.0) {
                cancel = true;
            }
        };
        SeriesDefectFinder finder;
        for (std::size_t k = 0; k < series.frames; ++k) {
            finder.add(series.frame(k), series.neighbours(), series.pattern(),
                       k == 8 ? cancelling : starbench::ExecutionContext{});
        }
        CHECK(cancel);
        const SeriesDefects found = finder.finish();
        CHECK(starbench::test::identical(found.map, find(series).map));
    }
    SECTION("a report of progress that throws leaves the series as it was") {
        // The callback throws at its last report, after which the samples are added, and at
        // one before it; another exception than a cancellation too.
        for (const double last : {0.9, 1.0}) {
            for (const bool cancelled : {true, false}) {
                CAPTURE(last, cancelled);
                starbench::ExecutionContext throwing;
                throwing.progress = [&](double fraction) {
                    if (fraction >= last) {
                        if (cancelled) {
                            throw starbench::ProcessCancelled();
                        }
                        throw std::runtime_error("the progress cannot be shown");
                    }
                };
                SeriesDefectFinder finder;
                for (std::size_t k = 0; k < series.frames; ++k) {
                    if (k == 8) {
                        if (cancelled) {
                            CHECK_THROWS_AS(finder.add(series.frame(k), series.neighbours(),
                                                       series.pattern(), throwing),
                                            starbench::ProcessCancelled);
                        } else {
                            CHECK_THROWS_AS(finder.add(series.frame(k), series.neighbours(),
                                                       series.pattern(), throwing),
                                            std::runtime_error);
                        }
                        CHECK(finder.frames() == 8);
                        continue;
                    }
                    finder.add(series.frame(k), series.neighbours(), series.pattern());
                }
                const SeriesDefects found = finder.finish();
                CHECK(found.report.frames == series.frames - 1);
                CHECK(starbench::test::identical(found.map, without_ninth.map));
            }
        }
    }
    SECTION("a frame that may not join leaves the series as it was") {
        SeriesDefectFinder finder;
        for (std::size_t k = 0; k < series.frames; ++k) {
            const bool joins = finder.add(series.frame(k), series.neighbours(), series.pattern(),
                                          {}, [k] { return k != 8; });
            CHECK(joins == (k != 8));
        }
        CHECK(finder.frames() == series.frames - 1);
        const SeriesDefects found = finder.finish();
        CHECK(starbench::test::identical(found.map, without_ninth.map));
    }
    SECTION("a cancelled finish releases the series") {
        SeriesDefectFinder finder;
        for (std::size_t k = 0; k < series.frames; ++k) {
            finder.add(series.frame(k), series.neighbours(), series.pattern());
        }
        REQUIRE(finder.memory_size() > 0);
        cancel = true;
        CHECK_THROWS_AS(finder.finish(cancelling), starbench::ProcessCancelled);
        CHECK(finder.memory_size() == 0);
        cancel = false;
        CHECK_THROWS_AS(finder.finish(), starbench::ProcessError);
        CHECK_THROWS_AS(finder.add(series.frame(0), series.neighbours(), series.pattern()),
                        starbench::ProcessError);
    }
    SECTION("the first frame cancelled sets nothing") {
        cancel = true;
        SeriesDefectFinder finder;
        CHECK_THROWS_AS(
            finder.add(Image(64, 48, 1), DefectNeighbours::adjacent, std::nullopt, cancelling),
            starbench::ProcessCancelled);
        CHECK(finder.frames() == 0);
        CHECK(finder.memory_size() == 0);
        // A frame of another size is the first now.
        for (std::size_t k = 0; k < series.frames; ++k) {
            if (k != 8) {
                finder.add(series.frame(k), series.neighbours(), series.pattern());
            }
        }
        const SeriesDefects found = finder.finish();
        CHECK(starbench::test::identical(found.map, without_ninth.map));
    }
}

TEST_CASE("Frames added to the series from several threads at once", "[defects][series]") {
    const Series series(2.0, true, true, 12, 37);
    const SeriesDefects sequential = find(series);
    SeriesDefectFinder finder;
    std::vector<std::thread> threads;
    for (std::size_t t = 0; t < 4; ++t) {
        threads.emplace_back([&, t] {
            for (std::size_t k = t; k < series.frames; k += 4) {
                finder.add(series.frame(k), series.neighbours(), series.pattern());
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    const SeriesDefects together = finder.finish();
    CHECK(together.report.frames == series.frames);
    CHECK(starbench::test::identical(together.map, sequential.map));
    CHECK(together.report.hot == sequential.report.hot);
    // A finder is finished once.
    CHECK_THROWS_AS(finder.finish(), starbench::ProcessError);
    CHECK_THROWS_AS(finder.add(series.frame(0), series.neighbours(), series.pattern()),
                    starbench::ProcessError);
}

TEST_CASE("The marks of a series join a defect map as correct_defects reads it",
          "[defects][series]") {
    Image series(4, 1, 1);
    series.plane(0)[0] = starbench::defect_map_hot;
    series.plane(0)[1] = starbench::defect_map_cold;
    series.plane(0)[2] = starbench::defect_map_hot;
    Image map(4, 1, 1);
    // NaN marks nothing: the series' hot pixel is kept. 0.6 reads as cold, 0.3 as cold, 0.1 as
    // none.
    map.plane(0)[0] = std::numeric_limits<float>::quiet_NaN();
    map.plane(0)[1] = 0.3F;
    map.plane(0)[2] = 0.6F;
    map.plane(0)[3] = std::numeric_limits<float>::quiet_NaN();
    starbench::add_series_defects(map, series);
    CHECK(map.plane(0)[0] == starbench::defect_map_hot);
    CHECK(map.plane(0)[1] == starbench::defect_map_cold);
    CHECK(map.plane(0)[2] == starbench::defect_map_hot);
    CHECK(map.plane(0)[3] == 0.0F);
}

TEST_CASE("The series refuses limits before a frame is read", "[defects][series]") {
    // The frames do not exist: a refusal for them would come after the options'.
    const std::vector<std::filesystem::path> frames{"missing_0.fits", "missing_1.fits"};
    starbench::CosmeticCorrectionOptions cosmetic;
    cosmetic.detect = false;
    cosmetic.detection.hot_sigma = 0.0;
    starbench::CosmeticOutput output;
    output.directory = starbench::test::fresh_directory("series_limits");
    CHECK_THROWS_AS(starbench::cosmetic_correct_frames(frames, cosmetic, output),
                    starbench::ParameterError);
    starbench::CalibrationOptions calibration;
    calibration.series_defects = true;
    calibration.defect_detection.cold_sigma = 0.0;
    starbench::CalibrationOutput calibrated;
    calibrated.directory = output.directory;
    CHECK_THROWS_AS(starbench::calibrate_frames(frames, calibration, calibrated),
                    starbench::ParameterError);
    calibration.series_defects = false;
    calibration.cosmetic_correction = cosmetic;
    CHECK_THROWS_AS(starbench::calibrate_frames(frames, calibration, calibrated),
                    starbench::ParameterError);
}

TEST_CASE("The series compares the CFA patterns on the pixels", "[defects][series][cosmetic]") {
    const auto directory = starbench::test::fresh_directory("series_patterns");
    const Series series(1.5, true, true, 10, 31);
    // BAYERPAT of each frame, and XBAYROFF (none for 0).
    const auto write = [&](const std::string& name, const std::vector<std::string>& patterns,
                           const std::vector<int>& offsets) {
        std::vector<std::filesystem::path> frames;
        for (std::size_t k = 0; k < series.frames; ++k) {
            Image frame = series.frame(k);
            for (auto& keyword : frame.metadata().keywords) {
                if (keyword.name == "BAYERPAT") {
                    keyword.value = patterns[k];
                }
            }
            if (offsets[k] != 0) {
                frame.metadata().keywords.push_back(
                    {"XBAYROFF", static_cast<std::int64_t>(offsets[k]), ""});
            }
            frames.push_back(directory / (name + std::to_string(k) + ".fits"));
            starbench::save_image(frame, frames.back());
        }
        return frames;
    };
    // The series alone is no source: a defect map without marks stands for one.
    starbench::CosmeticCorrectionOptions options;
    options.detect = false;
    options.defect_map = directory / "map.fits";
    starbench::save_image(Image(series.size, series.size, 1), *options.defect_map);
    starbench::CosmeticOutput output;
    output.directory = directory / "out";
    output.overwrite = true;

    SECTION("the same name on other pixels differs") {
        std::vector<int> offsets(series.frames, 0);
        offsets[4] = 1;
        const auto frames =
            write("shifted_", std::vector<std::string>(series.frames, "RGGB"), offsets);
        const starbench::CosmeticReport report =
            starbench::cosmetic_correct_frames(frames, options, output);
        CHECK(report.frames[4].status == starbench::CosmeticFrame::Status::failed);
        CHECK_THAT(report.frames[4].error, ContainsSubstring("CFA pattern"));
        REQUIRE(report.series);
        CHECK(report.series->frames == series.frames - 1);
    }
    SECTION("other names of the same pixels agree") {
        std::vector<std::string> patterns;
        std::vector<int> offsets;
        for (std::size_t k = 0; k < series.frames; ++k) {
            patterns.emplace_back(k % 2 == 0 ? "RGGB" : "GRBG");
            offsets.push_back(k % 2 == 0 ? 0 : 1);
        }
        const auto frames = write("named_", patterns, offsets);
        const starbench::CosmeticReport report =
            starbench::cosmetic_correct_frames(frames, options, output);
        CHECK(report.failed == 0);
        REQUIRE(report.series);
        CHECK(report.series->frames == series.frames);
        CHECK(report.series->judged);
    }
}

TEST_CASE("The series takes the CFA pattern of an XISF frame as that of BAYERPAT",
          "[defects][series][cosmetic]") {
    // Automatic neighbours: a frame whose pattern only the XISF ColorFilterArray element names is
    // raw colour data as one whose BAYERPAT names it, as calibration resolves them. A series of
    // both kinds, and one of XISF frames alone, finds what one of FITS frames finds, and the
    // frames are corrected with the neighbours of the series.
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("this build has no XISF support");
    }
    const auto directory = starbench::test::fresh_directory("series_xisf_pattern");
    const Series series(1.5, true, true, 10, 47);
    std::vector<std::filesystem::path> fits;
    std::vector<std::filesystem::path> xisf;
    std::vector<std::filesystem::path> mixed;
    for (std::size_t k = 0; k < series.frames; ++k) {
        fits.push_back(directory / ("fits_" + std::to_string(k) + ".fits"));
        starbench::save_image(series.frame(k), fits.back());
        xisf.push_back(directory / ("xisf_" + std::to_string(k) + ".xisf"));
        write_xisf_with_cfa(series.frame(k), "RGGB", xisf.back());
        mixed.push_back(k % 2 == 0 ? fits.back() : xisf.back());
    }
    REQUIRE(starbench::inspect_image(xisf.front()).cfa_pattern == "RGGB");
    REQUIRE(starbench::resolve_defect_neighbours(DefectNeighbours::automatic,
                                                 starbench::load_image(xisf.front())) ==
            DefectNeighbours::adjacent);
    const auto run = [&](const std::vector<std::filesystem::path>& frames) {
        std::vector<starbench::SeriesFrame> outcome;
        SeriesDefects found = starbench::find_series_defects(
            frames, {}, DefectNeighbours::automatic, std::size_t{1} << 30U, {}, &outcome);
        for (const starbench::SeriesFrame& frame : outcome) {
            CHECK(frame.status == starbench::SeriesFrame::Status::added);
            CHECK(frame.error.empty());
        }
        return found;
    };
    const SeriesDefects from_fits = run(fits);
    REQUIRE(from_fits.report.neighbours == DefectNeighbours::cfa);
    REQUIRE(from_fits.report.hot > 0);
    for (const auto* frames : {&mixed, &xisf}) {
        const SeriesDefects found = run(*frames);
        CHECK(found.report.frames == series.frames);
        CHECK(found.report.neighbours == DefectNeighbours::cfa);
        CHECK(found.report.hot == from_fits.report.hot);
        CHECK(starbench::test::identical(found.map, from_fits.map));
    }
    // The correction of each frame takes the neighbours of the series.
    starbench::CosmeticCorrectionOptions options;
    starbench::CosmeticOutput output;
    output.directory = directory / "corrected";
    const starbench::CosmeticReport report =
        starbench::cosmetic_correct_frames(xisf, options, output);
    CHECK(report.failed == 0);
    for (const starbench::CosmeticFrame& frame : report.frames) {
        CHECK(frame.correction.neighbours == DefectNeighbours::cfa);
    }
}

TEST_CASE("A run with the series stops at the first frame that fails, with stop_on_error",
          "[defects][series][cosmetic][calibration]") {
    // With one thread and with several: the frames after the failing one, which are read at
    // once with it, join the series and are written only if they come before it.
    const unsigned threads = GENERATE(1U, 4U);
    CAPTURE(threads);
    const auto directory = starbench::test::fresh_directory("series_stop");
    const Series series(1.5, false, true, 10, 41);
    std::vector<std::filesystem::path> frames;
    for (std::size_t k = 0; k < series.frames; ++k) {
        frames.push_back(directory / ("light_" + std::to_string(k) + ".fits"));
        if (k == 1) {
            starbench::test::write_file(frames.back(), "no image");
        } else {
            starbench::save_image(series.frame(k), frames.back());
        }
    }
    starbench::ExecutionContext context;
    context.thread_limit = threads;

    SECTION("Cosmetic Correction") {
        starbench::CosmeticCorrectionOptions options;
        starbench::CosmeticOutput output;
        output.directory = directory / "cosmetic";
        output.stop_on_error = true;
        const starbench::CosmeticReport report =
            starbench::cosmetic_correct_frames(frames, options, output, context);
        CHECK(report.frames[0].status == starbench::CosmeticFrame::Status::corrected);
        CHECK(report.frames[1].status == starbench::CosmeticFrame::Status::failed);
        for (std::size_t k = 2; k < frames.size(); ++k) {
            CHECK(report.frames[k].status == starbench::CosmeticFrame::Status::not_started);
            CHECK_FALSE(std::filesystem::exists(report.frames[k].output));
        }
        REQUIRE(report.series);
        CHECK(report.series->frames == 1);
        CHECK(report.corrected == 1);
        CHECK(report.failed == 1);
    }
    SECTION("Calibration: the lights kept before the series stay kept") {
        starbench::CalibrationOptions options;
        options.measure_noise = false;
        options.series_defects = true;
        starbench::CalibrationOutput output;
        output.directory = directory / "calibration";
        output.stop_on_error = true;
        output.existing = starbench::ExistingResults::skip;
        std::filesystem::create_directories(output.directory);
        const auto kept = starbench::calibration_result_path(frames[5], output);
        starbench::test::write_file(kept, "kept");
        const starbench::CalibrationReport report =
            starbench::calibrate_frames(frames, options, output, context);
        using Status = starbench::CalibratedFrame::Status;
        CHECK(report.frames[0].status == Status::calibrated);
        CHECK(report.frames[1].status == Status::failed);
        CHECK(report.frames[5].status == Status::kept);
        CHECK(starbench::test::read_file(kept) == "kept");
        for (const std::size_t k : {2U, 3U, 4U, 6U, 7U, 8U, 9U}) {
            CHECK(report.frames[k].status == Status::not_started);
        }
        REQUIRE(report.series);
        CHECK(report.series->frames == 1);
    }
    SECTION("Without the series no result is written after the first failure") {
        starbench::CosmeticCorrectionOptions cosmetic;
        cosmetic.series = false;
        starbench::CosmeticOutput cosmetic_output;
        cosmetic_output.directory = directory / "cosmetic_alone";
        cosmetic_output.stop_on_error = true;
        const starbench::CosmeticReport corrected =
            starbench::cosmetic_correct_frames(frames, cosmetic, cosmetic_output, context);
        starbench::CalibrationOptions options;
        options.measure_noise = false;
        starbench::CalibrationOutput output;
        output.directory = directory / "calibration_alone";
        output.stop_on_error = true;
        const starbench::CalibrationReport calibrated =
            starbench::calibrate_frames(frames, options, output, context);
        CHECK(corrected.frames[0].status == starbench::CosmeticFrame::Status::corrected);
        CHECK(corrected.frames[1].status == starbench::CosmeticFrame::Status::failed);
        CHECK(calibrated.frames[0].status == starbench::CalibratedFrame::Status::calibrated);
        CHECK(calibrated.frames[1].status == starbench::CalibratedFrame::Status::failed);
        for (std::size_t k = 2; k < frames.size(); ++k) {
            CHECK(corrected.frames[k].status == starbench::CosmeticFrame::Status::not_started);
            CHECK_FALSE(std::filesystem::exists(corrected.frames[k].output));
            CHECK(calibrated.frames[k].status == starbench::CalibratedFrame::Status::not_started);
            CHECK_FALSE(std::filesystem::exists(calibrated.frames[k].output));
        }
        CHECK(corrected.corrected == 1);
        CHECK(calibrated.calibrated == 1);
    }
}

TEST_CASE("A run that stops at its first failure decides in the order of its items",
          "[defects][series]") {
    // Item 2 is at its turn while item 1 is still at work: it waits, and item 1's failure
    // leaves it out, however the threads go. Item 0 never waits; inactive, nothing waits.
    starbench::detail::FirstFailure run(4, true);
    const starbench::ExecutionContext context;
    CHECK(run.wait_turn(0, context));
    run.decide(0, false);
    std::atomic<int> second{-1};
    std::thread waiting([&] { second = run.wait_turn(2, context) ? 1 : 0; });
    CHECK_FALSE(run.failed_before(2));
    run.decide(1, true);
    waiting.join();
    CHECK(second == 0);
    CHECK(run.failed_before(2));
    CHECK_FALSE(run.failed_before(1));
    {
        // An item that ends without a decision (an exception) counts as failed.
        starbench::detail::FirstFailure abandoned(2, true);
        { const starbench::detail::FirstFailure::Turn turn(abandoned, 0); }
        CHECK_FALSE(abandoned.wait_turn(1, context));
    }
    {
        // A cancelled run does not wait.
        starbench::detail::FirstFailure stalled(2, true);
        std::atomic<bool> cancel{true};
        starbench::ExecutionContext cancelled;
        cancelled.cancel = &cancel;
        CHECK_THROWS_AS((void)stalled.wait_turn(1, cancelled), starbench::ProcessCancelled);
    }
    starbench::detail::FirstFailure inactive(3, false);
    inactive.decide(0, true);
    CHECK(inactive.wait_turn(2, context));
    CHECK_FALSE(inactive.failed_before(2));
}

TEST_CASE("Calibration with the series: a result that appears during the run fails its light",
          "[defects][series][calibration]") {
    const auto directory = starbench::test::fresh_directory("series_appearing");
    const Series series(1.5, false, true, 9, 43);
    std::vector<std::filesystem::path> lights;
    for (std::size_t k = 0; k < series.frames; ++k) {
        lights.push_back(directory / ("light_" + std::to_string(k) + ".fits"));
        starbench::save_image(series.frame(k), lights.back());
    }
    starbench::CalibrationOptions options;
    options.measure_noise = false;
    options.series_defects = true;
    starbench::CalibrationOutput output;
    output.directory = directory / "out";
    output.existing = starbench::ExistingResults::skip;
    const auto second = starbench::calibration_result_path(lights[1], output);
    // The light took part in the series: it is not kept, since the series counted it.
    starbench::detail::set_calibration_result_hook([&](const std::filesystem::path& result) {
        if (result == second) {
            starbench::test::write_file(second, "another program's");
        }
    });
    struct WithoutHook {
        ~WithoutHook() { starbench::detail::set_calibration_result_hook({}); }
    } without_hook;
    const starbench::CalibrationReport report =
        starbench::calibrate_frames(lights, options, output);
    starbench::detail::set_calibration_result_hook({});
    CHECK(report.frames[1].status == starbench::CalibratedFrame::Status::failed);
    CHECK_THAT(report.frames[1].error, ContainsSubstring("appeared during the run"));
    CHECK(starbench::test::read_file(second) == "another program's");
    CHECK(report.calibrated == series.frames - 1);
    CHECK(report.kept == 0);
}

TEST_CASE("Calibration merges a defect map without marks with the series",
          "[defects][series][calibration]") {
    const auto directory = starbench::test::fresh_directory("series_nan_map");
    const Series series(1.5, false, true, 10, 47);
    std::vector<std::filesystem::path> lights;
    for (std::size_t k = 0; k < series.frames; ++k) {
        lights.push_back(directory / ("light_" + std::to_string(k) + ".fits"));
        starbench::save_image(series.frame(k), lights.back());
    }
    Image empty_map(series.size, series.size, 1);
    std::fill(empty_map.plane(0).begin(), empty_map.plane(0).end(),
              std::numeric_limits<float>::quiet_NaN());
    starbench::CalibrationOptions options;
    options.measure_noise = false;
    options.series_defects = true;
    options.defect_map = directory / "map.fits";
    starbench::save_image(empty_map, *options.defect_map);
    starbench::CalibrationOutput output;
    output.directory = directory / "out";
    const starbench::CalibrationReport report =
        starbench::calibrate_frames(lights, options, output);
    REQUIRE(report.series);
    REQUIRE(report.series->hot > 0);
    for (const auto& frame : report.frames) {
        CHECK(frame.calibration.defects.from_map >= report.series->hot);
    }
}

TEST_CASE("Cosmetic Correction gives the series' defects the median of their neighbours",
          "[defects][series][cosmetic]") {
    const auto directory = starbench::test::fresh_directory("series_pixels");
    const Series series(1.5, false, true, 10, 53);
    std::vector<std::filesystem::path> frames;
    for (std::size_t k = 0; k < series.frames; ++k) {
        frames.push_back(directory / ("light_" + std::to_string(k) + ".fits"));
        starbench::save_image(series.frame(k), frames.back());
    }
    // The series alone is no source: a defect map without marks stands for one.
    starbench::CosmeticCorrectionOptions options;
    options.detect = false;
    options.defect_map = directory / "map.fits";
    starbench::save_image(Image(series.size, series.size, 1), *options.defect_map);
    starbench::CosmeticOutput output;
    output.directory = directory / "out";
    const starbench::CosmeticReport report =
        starbench::cosmetic_correct_frames(frames, options, output);
    REQUIRE(report.series);
    REQUIRE(report.series->hot > 0);
    const SeriesDefects found = find(series);
    REQUIRE(found.report.hot == report.series->hot);
    const auto marks = found.map.plane(0);
    const std::size_t size = series.size;
    for (std::size_t k = 0; k < frames.size(); ++k) {
        const Image input = starbench::load_image(frames[k]);
        const Image written = starbench::load_image(report.frames[k].output);
        const auto before = input.plane(0);
        const auto after = written.plane(0);
        std::size_t replaced = 0;
        std::size_t kept = 0;
        for (std::size_t i = 0; i < before.size(); ++i) {
            if (marks[i] == 0.0F) {
                if (std::memcmp(&before[i], &after[i], sizeof(float)) != 0) {
                    FAIL("frame " << k << ": sample " << i << " changed without a mark");
                }
                continue;
            }
            // The median of the adjacent pixels that are finite and not marked.
            const std::size_t x = i % size;
            const std::size_t y = i / size;
            std::vector<float> around;
            for (std::size_t ny = y == 0 ? 0 : y - 1; ny <= std::min(size - 1, y + 1); ++ny) {
                for (std::size_t nx = x == 0 ? 0 : x - 1; nx <= std::min(size - 1, x + 1); ++nx) {
                    const std::size_t n = ny * size + nx;
                    if (n != i && marks[n] == 0.0F && std::isfinite(before[n])) {
                        around.push_back(before[n]);
                    }
                }
            }
            REQUIRE_FALSE(around.empty());
            std::sort(around.begin(), around.end());
            const std::size_t m = around.size();
            const auto median = static_cast<float>(
                m % 2 == 1 ? static_cast<double>(around[m / 2])
                           : (static_cast<double>(around[m / 2 - 1]) + around[m / 2]) / 2.0);
            if (after[i] == median) {
                ++replaced;
            } else {
                // A hot pixel of the map in a star of this frame is kept.
                CHECK(std::memcmp(&before[i], &after[i], sizeof(float)) == 0);
                ++kept;
            }
        }
        CHECK(replaced + kept == found.report.hot + found.report.cold);
        CHECK(kept == report.frames[k].correction.defects.kept_in_stars);
        CHECK(replaced == report.frames[k].correction.defects.replaced);
    }
}

TEST_CASE("The series says when its memory budget is too small", "[defects][series][cosmetic]") {
    const auto directory = starbench::test::fresh_directory("series_memory");
    const Series series(1.5, false, true, 9, 59);
    std::vector<std::filesystem::path> frames;
    for (std::size_t k = 0; k < series.frames; ++k) {
        frames.push_back(directory / ("light_" + std::to_string(k) + ".fits"));
        starbench::save_image(series.frame(k), frames.back());
    }
    const SeriesDefects ample = starbench::find_series_defects(
        frames, {}, DefectNeighbours::automatic, std::size_t{1} << 32U);
    CHECK(ample.report.warnings.empty());
    const SeriesDefects tight =
        starbench::find_series_defects(frames, {}, DefectNeighbours::automatic, 1);
    REQUIRE(tight.report.warnings.size() == 1);
    CHECK_THAT(tight.report.warnings[0],
               ContainsSubstring("is less than the series of defects needs"));
    CHECK(starbench::test::identical(ample.map, tight.map));

    starbench::CalibrationOptions options;
    options.measure_noise = false;
    options.series_defects = true;
    starbench::CalibrationOutput output;
    output.directory = directory / "out";
    output.memory_budget = 1;
    const starbench::CalibrationReport report =
        starbench::calibrate_frames(frames, options, output);
    CHECK(report.calibrated == series.frames);
    const bool said =
        std::any_of(report.warnings.begin(), report.warnings.end(), [](const std::string& warning) {
            return warning.find("series of defects needs with the "
                                "masters") != std::string::npos;
        });
    CHECK(said);
    // What the series holds: 10 bytes a sample while frames are added; judging it holds more.
    SeriesDefectFinder finder;
    finder.add(series.frame(0), DefectNeighbours::adjacent, std::nullopt);
    const std::size_t samples = series.size * series.size;
    CHECK(finder.memory_size() == starbench::series_bytes_per_sample * samples);
    CHECK(finder.finishing_memory_size() ==
          starbench::series_finishing_bytes(series.size, series.size, 1, false));
    CHECK(finder.finishing_memory_size() > finder.memory_size());
}

namespace {

/// The flip of the study: the second group of frames (from first_group of 20) turned by 180
/// degrees about the centre of the frame and moved by offset, with stars near the centre.
Field flip_field(double fwhm, bool cfa, std::size_t first_group, double offset, unsigned seed) {
    std::vector<Field::Pose> poses(20);
    for (std::size_t k = first_group; k < 20; ++k) {
        poses[k] = {true, offset, -0.75 * offset};
    }
    Field field(fwhm, cfa, poses, 47 + seed);
    field.add_grid(53 + seed);
    const double centre = (static_cast<double>(field.size) - 1.0) / 2.0;
    field.add_star(centre + 0.2, centre - 0.3, 60.0);
    field.add_star(centre - 0.6, centre + 0.4, 8.0);
    field.add_star(centre + 11.0, centre + 4.0, 200.0);
    field.add_star(centre - 11.0, centre - 4.0, 150.0);
    field.add_star(centre + 30.0, centre - 17.0, 10.0);
    field.add_star(centre - 30.0, centre + 17.0, 12.0);
    field.add_hot_pixels();
    return field;
}

/// Undithered narrowband raw colour: bright undersampled stars on red photosites, almost no
/// light in green and blue.
Field narrowband_field(double fwhm, std::size_t stars, bool hits, unsigned seed) {
    Field field(fwhm, true, std::vector<Field::Pose>(20), 59 + seed);
    field.star_colour = {1.0, 0.01, 0.01, 0.005};
    field.hits = hits ? field.hits : 0;
    std::mt19937 random(61 + seed);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (std::size_t s = 0; s < stars; ++s) {
        const double x = 2.0 * std::floor((8.0 + unit(random) * 176.0) / 2.0);
        const double y = 2.0 * std::floor((8.0 + unit(random) * 176.0) / 2.0);
        field.add_star(x, y, 10.0 * std::pow(80.0, unit(random)));
    }
    field.add_hot_pixels();
    return field;
}

} // namespace

TEST_CASE("The series keeps the stars of frames in few positions", "[defects][series]") {
    // docs/architecture.md, "Defects that recur in the series": a star may lose at most 1 % of
    // its peak in the stack (StarLoss) where frames are not dithered but taken in two positions,
    // turned by a meridian flip, or of narrowband raw colour with too few stars to measure. The
    // cases are those of the study that lost a star before the protections, with the cases of
    // the same kind beside them. Where the hot pixels of 3 noise units need not be found, the
    // field has controls that must be, so that a map that marks nothing does not pass: hot
    // pixels of 15 noise units in monochrome frames, cold pixels of 8 below in raw colour,
    // where a hot pixel that strong is left to the test of each frame.
    const auto check = [](Field field, double least_found) {
        if (least_found == 0.0) {
            field.add_controls(field.cfa ? -8.0 : 15.0);
        }
        const SeriesDefects found = find(field);
        const StarLoss loss = star_loss(field, found.map);
        INFO("worst loss " << loss.worst << " of star " << loss.worst_star);
        CHECK(loss.cut == 0);
        CHECK(hot_found(field, found.map) >= least_found);
        if (!field.controls.empty()) {
            CHECK(controls_found(field, found.map) >= 0.8);
        }
    };
    const unsigned seed = GENERATE(0U, 1U, 2U, 3U);
    INFO("seed " << seed);
    SECTION("two positions 1 pixel apart, half the frames in each, FWHM 3") {
        Field field(3.0, true, two_positions(20, 5, 1.0), 41 + seed);
        field.add_grid(43 + seed);
        field.add_hot_pixels();
        check(field, 0.9);
    }
    SECTION("two positions 0.3 pixels apart, nine frames of ten in one, FWHM 1.5") {
        Field field(1.5, false, two_positions(20, 1, 0.3), 41 + seed);
        field.add_grid(43 + seed);
        field.add_hot_pixels();
        check(field, 0.0);
    }
    SECTION("a meridian flip with a small offset, raw colour, FWHM 1.2 and 1.5") {
        check(flip_field(1.2, true, 10, 0.6, seed), 0.0);
        check(flip_field(1.5, true, 10, 0.6, seed), 0.0);
    }
    SECTION("a meridian flip without an offset, FWHM 2") {
        check(flip_field(2.0, false, 18, 0.0, seed), 0.8);
    }
    SECTION("narrowband raw colour, undithered, FWHM 3") {
        check(narrowband_field(3.0, 40, true, seed), 0.8);
    }
    SECTION("narrowband raw colour with too few stars, undithered, FWHM 1.2") {
        check(narrowband_field(1.2, 6, false, seed), 0.0);
    }
    SECTION("monochrome with too few stars, undithered, FWHM 2") {
        Field field(2.0, false, std::vector<Field::Pose>(20), 67 + seed);
        std::mt19937 random(71 + seed);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        for (std::size_t s = 0; s < 6; ++s) {
            field.add_star(8.0 + unit(random) * 176.0, 8.0 + unit(random) * 176.0,
                           10.0 * std::pow(80.0, unit(random)));
        }
        field.add_hot_pixels();
        check(field, 0.0);
    }
}
