// SPDX-License-Identifier: GPL-3.0-or-later

// line_pattern_removal and remove_line_pattern (starbench/line_pattern.h) on synthetic truth: a
// sky with a gradient, stars, a bright galaxy and a faint nebula, Gaussian noise, and an invented
// pattern of row and column offsets (white and periodic) with a partly defective column and row.
// The difference of the result from the same sky without the pattern is what is left of the
// pattern; the rows of the galaxy are compared with what a plain median per row does to them; the
// gradient across the rows, a frame without a pattern, the levels of the colours of a mosaic
// frame and the noise are checked; the pattern kept as a layer gives the result bit for bit. The
// removal within Cosmetic Correction is tested with its frame files, its noise keywords and its
// behaviour with the option off.

#include "frame_test_support.h"
#include "test_support.h"

#include <starbench/cosmetic_correction.h>
#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/line_pattern.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <numbers>
#include <random>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::LinePatternOptions;
using starbench::LinePatternReport;
using starbench::ParameterSet;
using starbench::Process;

namespace {

const Process& removal() {
    const Process* process = starbench::find_process("line_pattern_removal");
    REQUIRE(process != nullptr);
    return *process;
}

/// Normal deviates from a fixed generator (Box-Muller on 53-bit uniforms), the same everywhere.
class Normal {
  public:
    explicit Normal(std::uint64_t seed) : engine_(seed) {}

    double operator()() {
        const double u1 = uniform();
        const double u2 = uniform();
        return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
    }

    double uniform() { return (static_cast<double>(engine_() >> 11U) + 0.5) * 0x1.0p-53; }

  private:
    std::mt19937_64 engine_;
};

/// The sky and the invented pattern.
struct Sky {
    static constexpr std::size_t width = 480;
    static constexpr std::size_t height = 360;
    static constexpr double noise = 0.002;
    /// The galaxy: centre and widths.
    static constexpr double galaxy_x = 330.0;
    static constexpr double galaxy_y = 180.0;
    Image clean;   // sky, objects and noise
    Image pattern; // what is added to it
    Image frame;   // clean + pattern
};

struct SkyOptions {
    double row_rms = 0.8;     // white row offsets, in noise units
    double row_wave = 0.5;    // amplitude of a wave of 7 rows, in noise units
    double column_rms = 0.4;  // white column offsets
    double column_wave = 0.0; // amplitude of a wave of 5 columns
    bool partial = true;      // a column from row 200 on, a row from column 300 on
    bool bayer = false;       // an RGGB mosaic frame with colours of different levels
    std::uint64_t seed = 1;
};

double wave(std::size_t line, double period) {
    return std::sin(2.0 * std::numbers::pi * static_cast<double>(line) / period);
}

Sky make_sky(const SkyOptions& options) {
    constexpr std::size_t w = Sky::width;
    constexpr std::size_t h = Sky::height;
    constexpr double n = Sky::noise;
    constexpr auto wd = static_cast<double>(w);
    constexpr auto hd = static_cast<double>(h);
    Normal normal(options.seed);
    // The colours of a mosaic: the level of each place and the flat that divided its pattern.
    const std::array<double, 4> level{0.6, 1.0, 1.0, 0.5};
    std::vector<double> sky(w * h);
    for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
            const double gradient = 0.05 + 4.0 * n * static_cast<double>(x) / wd +
                                    6.0 * n * static_cast<double>(y) / hd;
            const double dx = (static_cast<double>(x) - Sky::galaxy_x) / 45.0;
            const double dy = (static_cast<double>(y) - Sky::galaxy_y) / 18.0;
            const double galaxy = 40.0 * n * std::exp(-0.5 * (dx * dx + dy * dy));
            const double nx = (static_cast<double>(x) - 120.0) / 70.0;
            const double ny = (static_cast<double>(y) - 260.0) / 70.0;
            const double nebula = 1.5 * n * std::exp(-0.5 * (nx * nx + ny * ny));
            sky[y * w + x] = gradient + galaxy + nebula;
        }
    }
    for (int s = 0; s < 150; ++s) {
        const double sx = normal.uniform() * wd;
        const double sy = normal.uniform() * hd;
        const double peak = n * std::pow(10.0, 0.5 + 2.5 * normal.uniform());
        const auto x0 = static_cast<std::ptrdiff_t>(sx);
        const auto y0 = static_cast<std::ptrdiff_t>(sy);
        for (std::ptrdiff_t y = std::max<std::ptrdiff_t>(0, y0 - 12);
             y < std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(h), y0 + 13); ++y) {
            for (std::ptrdiff_t x = std::max<std::ptrdiff_t>(0, x0 - 12);
                 x < std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(w), x0 + 13); ++x) {
                const double dx = static_cast<double>(x) - sx;
                const double dy = static_cast<double>(y) - sy;
                sky[static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)] +=
                    peak * std::exp(-(dx * dx + dy * dy) / (2.0 * 1.3 * 1.3));
            }
        }
    }
    std::vector<double> rows(h);
    std::vector<double> columns(w);
    for (std::size_t y = 0; y < h; ++y) {
        rows[y] = n * (options.row_rms * normal() + options.row_wave * wave(y, 7.0));
    }
    for (std::size_t x = 0; x < w; ++x) {
        columns[x] = n * (options.column_rms * normal() + options.column_wave * wave(x, 5.0));
    }
    Sky result;
    result.clean = Image(w, h, 1);
    result.pattern = Image(w, h, 1);
    result.frame = Image(w, h, 1);
    for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
            const std::size_t place = (y % 2) * 2 + x % 2;
            const double colour = options.bayer ? level[place] : 1.0;
            double offset = rows[y] + columns[x];
            if (options.partial && x == 137 && y >= 200) {
                offset += 4.0 * n;
            }
            if (options.partial && y == 91 && x >= 300) {
                offset += 3.0 * n;
            }
            // A flat divided the offsets of each colour by its level.
            offset /= colour;
            const double clean = colour * sky[y * w + x] + n * normal();
            const std::size_t i = y * w + x;
            result.clean.plane(0)[i] = static_cast<float>(clean);
            result.pattern.plane(0)[i] = static_cast<float>(offset);
            result.frame.plane(0)[i] = static_cast<float>(clean + offset);
        }
    }
    if (options.bayer) {
        for (Image* image : {&result.clean, &result.frame}) {
            image->metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
        }
    }
    return result;
}

/// out - clean of one plane (or one place of the Bayer cell: step 2), as rows of doubles.
struct Left {
    std::size_t width = 0;
    std::size_t height = 0;
    std::vector<double> values;

    [[nodiscard]] double at(std::size_t x, std::size_t y) const { return values[y * width + x]; }
};

Left left_over(const Image& out, const Image& clean, std::size_t px = 0, std::size_t py = 0,
               std::size_t step = 1) {
    Left left;
    left.width = (out.width() - px + step - 1) / step;
    left.height = (out.height() - py + step - 1) / step;
    for (std::size_t y = 0; y < left.height; ++y) {
        for (std::size_t x = 0; x < left.width; ++x) {
            const std::size_t i = (py + step * y) * out.width() + px + step * x;
            left.values.push_back(static_cast<double>(out.plane(0)[i]) - clean.plane(0)[i]);
        }
    }
    // Without its mean: the level that the pattern itself added stays.
    double mean = 0.0;
    for (const double value : left.values) {
        mean += value;
    }
    mean /= static_cast<double>(left.values.size());
    for (double& value : left.values) {
        value -= mean;
    }
    return left;
}

/// The means of the rows (columns) of left.
std::vector<double> line_means(const Left& left, bool column) {
    const std::size_t lines = column ? left.width : left.height;
    const std::size_t length = column ? left.height : left.width;
    std::vector<double> means(lines, 0.0);
    for (std::size_t line = 0; line < lines; ++line) {
        for (std::size_t t = 0; t < length; ++t) {
            means[line] += column ? left.at(line, t) : left.at(t, line);
        }
        means[line] /= static_cast<double>(length);
    }
    return means;
}

/// The root mean square of the means of the rows (columns), in noise units, leaving out the
/// line skip. With reach > 0 each mean is taken less the mean of the lines within reach of it:
/// what is left of the pattern narrower than the reference of the method (16 lines with the
/// default Background scale); the pattern broader than that stays, as broad sky does.
double line_rms(const Left& left, bool column, std::size_t skip, std::size_t reach) {
    const std::vector<double> means = line_means(left, column);
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t line = 0; line < means.size(); ++line) {
        if (line == skip) {
            continue;
        }
        double value = means[line];
        if (reach > 0) {
            double around = 0.0;
            std::size_t n = 0;
            for (std::size_t other = line > reach ? line - reach : 0;
                 other <= std::min(line + reach, means.size() - 1); ++other) {
                if (other != line && other != skip) {
                    around += means[other];
                    ++n;
                }
            }
            value -= around / static_cast<double>(n);
        }
        sum += value * value;
        ++count;
    }
    return std::sqrt(sum / static_cast<double>(count)) / Sky::noise;
}

double row_rms(const Left& left, std::size_t skip = SIZE_MAX, std::size_t reach = 0) {
    return line_rms(left, false, skip, reach);
}

double column_rms(const Left& left, std::size_t skip = SIZE_MAX, std::size_t reach = 0) {
    return line_rms(left, true, skip, reach);
}

/// The mean of left over a box, in noise units.
double box_mean(const Left& left, std::size_t x0, std::size_t x1, std::size_t y0, std::size_t y1) {
    double sum = 0.0;
    for (std::size_t y = y0; y < y1; ++y) {
        for (std::size_t x = x0; x < x1; ++x) {
            sum += left.at(x, y);
        }
    }
    return sum / static_cast<double>((x1 - x0) * (y1 - y0)) / Sky::noise;
}

/// A plain median per row: each row moved to the median of the image by its own median.
Image naive_rows(const Image& frame) {
    Image result = frame;
    const std::size_t w = frame.width();
    std::vector<float> all(frame.plane(0).begin(), frame.plane(0).end());
    std::nth_element(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(all.size() / 2),
                     all.end());
    const double overall = all[all.size() / 2];
    for (std::size_t y = 0; y < frame.height(); ++y) {
        std::vector<float> row(frame.plane(0).begin() + static_cast<std::ptrdiff_t>(y * w),
                               frame.plane(0).begin() + static_cast<std::ptrdiff_t>((y + 1) * w));
        std::nth_element(row.begin(), row.begin() + static_cast<std::ptrdiff_t>(w / 2), row.end());
        const double median = row[w / 2];
        for (std::size_t x = 0; x < w; ++x) {
            float& sample = result.plane(0)[y * w + x];
            sample = static_cast<float>(static_cast<double>(sample) - median + overall);
        }
    }
    return result;
}

ExecutionContext threads(unsigned count) {
    ExecutionContext context;
    context.thread_limit = count;
    return context;
}

} // namespace

TEST_CASE("Line pattern removal takes rows, columns and partial lines off to a fraction of the "
          "noise",
          "[line_pattern]") {
    const Sky sky = make_sky({});
    const Left before = left_over(sky.frame, sky.clean);
    Image out = sky.frame;
    const LinePatternReport report = starbench::remove_line_pattern(out, {});
    const Left left = left_over(out, sky.clean);
    // The pattern was about 0.9 noise widths in the rows and 0.4 in the columns.
    CHECK(row_rms(before, 91) > 0.8);
    CHECK(column_rms(before, 137) > 0.35);
    // What is left of the pattern narrower than 16 lines: the noise of the measurement of each
    // line. The process takes a clipped mean over the pixels free of objects. The bound is what a
    // plain median over the whole line would have, sqrt(pi / 2) / sqrt(n) of the noise with n
    // pixels, and a fifth more, since the rms over some hundred lines scatters by 4 % itself and
    // objects take pixels from some lines: 0.069 with the 480 pixels of a row, 0.079 with the 360
    // of a column.
    const auto median_noise = [](std::size_t n) {
        return std::sqrt(0.5 * std::numbers::pi / static_cast<double>(n));
    };
    CHECK(row_rms(left, 91, 16) < 1.2 * median_noise(Sky::width));
    CHECK(column_rms(left, 137, 16) < 1.2 * median_noise(Sky::height));
    // Of the white offsets the part broader than 16 lines stays, a sixth of the offsets, 0.13 in
    // the rows and 0.07 in the columns: 0.15 and 0.09 with the noise of the measurement. That part
    // holds some twenty independent values and scatters by a sixth.
    CHECK(row_rms(left, 91) < 0.2);
    CHECK(column_rms(left, 137) < 0.12);
    REQUIRE(report.planes.size() == 1);
    CHECK(report.planes[0].rows_found);
    CHECK(report.planes[0].columns_found);
    // The partial column and row: found, and both parts brought to the truth.
    CHECK(report.planes[0].partial_lines == 2);
    // Each part against the lines beside it (four on each side). The noise of the measurement of
    // the shortest part, 160 pixels, is 0.10.
    const auto column_part = [&](std::size_t y0, std::size_t y1) {
        return box_mean(left, 137, 138, y0, y1) -
               0.5 * (box_mean(left, 133, 137, y0, y1) + box_mean(left, 138, 142, y0, y1));
    };
    const auto row_part = [&](std::size_t x0, std::size_t x1) {
        return box_mean(left, x0, x1, 91, 92) -
               0.5 * (box_mean(left, x0, x1, 87, 91) + box_mean(left, x0, x1, 92, 96));
    };
    CHECK(std::abs(column_part(0, 200)) < 0.25);
    CHECK(std::abs(column_part(200, Sky::height)) < 0.25);
    CHECK(std::abs(row_part(0, 300)) < 0.25);
    CHECK(std::abs(row_part(300, Sky::width)) < 0.25);
    // The noise about the background, measured by the process: lower after, and close to the
    // noise of the sky.
    CHECK(report.planes[0].noise_after < report.planes[0].noise_before);
    CHECK(report.planes[0].noise_after / Sky::noise > 0.95);
    CHECK(report.planes[0].noise_after / Sky::noise < 1.1);
    CHECK(report.planes[0].noise_before / Sky::noise > 1.2);
    CHECK_THAT(starbench::line_pattern_summary(report), ContainsSubstring("2 partial lines"));
}

TEST_CASE("Line pattern removal does not darken the rows of a bright object", "[line_pattern]") {
    // A pattern without a part broader than the reference (which would stay in any case).
    const Sky sky = make_sky(
        {.row_rms = 0.0, .row_wave = 1.0, .column_rms = 0.0, .column_wave = 0.5, .partial = false});
    Image out = sky.frame;
    (void)starbench::remove_line_pattern(out, {});
    const Left left = left_over(out, sky.clean);
    const Left naive = left_over(naive_rows(sky.frame), sky.clean);
    // The rows of the galaxy (within one width of its centre), beside it.
    const auto band = [](const Left& l) { return box_mean(l, 20, 250, 162, 198); };
    // A plain median per row takes the galaxy for an offset of its rows.
    CHECK(band(naive) < -1.0);
    CHECK(std::abs(band(left)) < 0.05);
    // And the galaxy itself keeps its light.
    CHECK(std::abs(box_mean(left, 300, 360, 170, 190)) < 0.1);
}

TEST_CASE("Line pattern removal keeps the gradient across the lines", "[line_pattern]") {
    const Sky sky = make_sky(
        {.row_rms = 0.0, .row_wave = 1.0, .column_rms = 0.0, .column_wave = 0.5, .seed = 2});
    Image out = sky.frame;
    (void)starbench::remove_line_pattern(out, {});
    const Left left = left_over(out, sky.clean);
    const Left naive = left_over(naive_rows(sky.frame), sky.clean);
    // The mean of what is left in blocks of 60 x 60: the gradient was 6 noise widths from the
    // top to the bottom and 4 from left to right.
    double worst = 0.0;
    double naive_worst = 0.0;
    for (std::size_t by = 0; by < 6; ++by) {
        for (std::size_t bx = 0; bx < 8; ++bx) {
            if ((by == 2 || by == 3) && bx >= 4 && bx <= 6) {
                continue; // the galaxy's blocks
            }
            worst = std::max(
                worst, std::abs(box_mean(left, bx * 60, bx * 60 + 60, by * 60, by * 60 + 60)));
            naive_worst =
                std::max(naive_worst,
                         std::abs(box_mean(naive, bx * 60, bx * 60 + 60, by * 60, by * 60 + 60)));
        }
    }
    CHECK(worst < 0.15);
    CHECK(naive_worst > 2.0);
}

TEST_CASE("Line pattern removal leaves a frame without a pattern as it is", "[line_pattern]") {
    for (const bool bayer : {false, true}) {
        CAPTURE(bayer);
        const Sky sky = make_sky({.row_rms = 0.0,
                                  .row_wave = 0.0,
                                  .column_rms = 0.0,
                                  .partial = false,
                                  .bayer = bayer,
                                  .seed = 5});
        Image out = sky.clean;
        const LinePatternReport report = starbench::remove_line_pattern(out, {});
        CHECK_FALSE(report.changed());
        CHECK(starbench::test::identical(out, sky.clean));
        CHECK_THAT(starbench::line_pattern_summary(report),
                   ContainsSubstring("rows not found, columns not found, 0 partial lines"));
    }
}

TEST_CASE("Line pattern removal judges lines with samples in one half only by those samples",
          "[line_pattern]") {
    // Without values in the left half of the rows from first on, in half the rows and in all.
    const auto cut = [](Image image, std::size_t first) {
        for (std::size_t y = first; y < Sky::height; ++y) {
            const auto row = image.plane(0).subspan(y * Sky::width, Sky::width / 2);
            std::fill(row.begin(), row.end(), std::numeric_limits<float>::quiet_NaN());
        }
        return image;
    };
    for (const std::size_t first : {Sky::height / 2, std::size_t{0}}) {
        CAPTURE(first);
        const Sky plain = make_sky(
            {.row_rms = 0.0, .row_wave = 0.0, .column_rms = 0.0, .partial = false, .seed = 5});
        const Image input = cut(plain.clean, first);
        Image out = input;
        const LinePatternReport none = starbench::remove_line_pattern(out, {});
        CHECK_FALSE(none.changed());
        CHECK(starbench::test::identical(out, input));

        // A pattern in such rows is still found.
        const Sky banded = make_sky({.column_rms = 0.0, .partial = false, .seed = 5});
        out = cut(banded.frame, first);
        CHECK_THAT(starbench::line_pattern_summary(starbench::remove_line_pattern(out, {})),
                   !ContainsSubstring("rows not found") && ContainsSubstring("columns not found"));
    }
}

TEST_CASE("Line pattern removal measures each colour of a mosaic frame on its own",
          "[line_pattern]") {
    const Sky sky = make_sky({.bayer = true, .seed = 3});
    Image out = sky.frame;
    const LinePatternReport report = starbench::remove_line_pattern(out, {});
    REQUIRE(report.planes.size() == 4);
    for (std::size_t place = 0; place < 4; ++place) {
        CAPTURE(place);
        CHECK(report.planes[place].place == place);
        const std::size_t px = place % 2;
        const std::size_t py = place / 2;
        const Left left = left_over(out, sky.clean, px, py, 2);
        const Left before = left_over(sky.frame, sky.clean, px, py, 2);
        // The pattern of each colour, scaled by its flat, is removed to a fraction.
        CHECK(row_rms(left, 45, 8) < 0.2 * row_rms(before, 45, 8));
        // The level of each colour stays: the mean of the result's place against the clean
        // frame's, with the pattern's own mean.
        double out_mean = 0.0;
        double frame_mean = 0.0;
        for (std::size_t y = py; y < Sky::height; y += 2) {
            for (std::size_t x = px; x < Sky::width; x += 2) {
                out_mean += out.plane(0)[y * Sky::width + x];
                frame_mean += sky.frame.plane(0)[y * Sky::width + x];
            }
        }
        const double count = static_cast<double>(Sky::width * Sky::height / 4);
        CHECK(std::abs(out_mean - frame_mean) / count / Sky::noise < 0.02);
    }
    // Measured as one image, the colours' different levels are taken for a column pattern.
    Image whole = sky.frame;
    LinePatternOptions options;
    options.per_cfa_place = false;
    (void)starbench::remove_line_pattern(whole, options);
    const Left mixed = left_over(whole, sky.clean, 0, 0, 2);
    const Left placed = left_over(out, sky.clean, 0, 0, 2);
    CHECK(column_rms(placed) < column_rms(mixed));
}

TEST_CASE("Line pattern removal corrects each channel of a colour image", "[line_pattern]") {
    const Sky red = make_sky({.seed = 11});
    const Sky green = make_sky(
        {.row_rms = 0.0, .row_wave = 0.0, .column_rms = 0.0, .partial = false, .seed = 12});
    Image image(Sky::width, Sky::height, 3);
    Image clean(Sky::width, Sky::height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        const Sky& source = c == 1 ? green : red;
        std::copy(source.frame.plane(0).begin(), source.frame.plane(0).end(),
                  image.plane(c).begin());
        std::copy(source.clean.plane(0).begin(), source.clean.plane(0).end(),
                  clean.plane(c).begin());
    }
    const LinePatternReport report = starbench::remove_line_pattern(image, {});
    REQUIRE(report.planes.size() == 3);
    CHECK(report.planes[0].rows_found);
    CHECK_FALSE(report.planes[1].rows_found);
    CHECK_FALSE(report.planes[1].columns_found);
    CHECK(report.planes[2].rows_found);
    // The green channel, without a pattern, is left as it was.
    CHECK(std::equal(image.plane(1).begin(), image.plane(1).end(), clean.plane(1).begin()));
}

TEST_CASE("Line pattern removal: pieces follow an offset that changes along the row",
          "[line_pattern]") {
    // Offsets that grow from the left edge to the right one, as a flat-field division with
    // strong vignetting leaves them.
    Sky sky = make_sky({.partial = false, .seed = 7});
    for (std::size_t y = 0; y < Sky::height; ++y) {
        const double offset = 2.0 * Sky::noise * std::sin(0.7 * static_cast<double>(y));
        for (std::size_t x = 0; x < Sky::width; ++x) {
            const double along =
                0.4 + 1.2 * static_cast<double>(x) / static_cast<double>(Sky::width);
            sky.frame.plane(0)[y * Sky::width + x] += static_cast<float>(offset * along);
        }
    }
    Image one = sky.frame;
    (void)starbench::remove_line_pattern(one, {});
    Image four = sky.frame;
    LinePatternOptions options;
    options.pieces = 4;
    (void)starbench::remove_line_pattern(four, options);
    // The left and right ends of the rows.
    const auto ends = [&](const Image& out) {
        const Left left = left_over(out, sky.clean);
        Left part;
        part.width = 120;
        part.height = Sky::height;
        for (std::size_t y = 0; y < Sky::height; ++y) {
            for (std::size_t x = 0; x < 120; ++x) {
                part.values.push_back(left.at(x, y));
            }
        }
        return row_rms(part);
    };
    CHECK(ends(four) < 0.5 * ends(one));
}

TEST_CASE("Line pattern removal finds no partial lines in noise", "[line_pattern]") {
    for (const bool bayer : {false, true}) {
        for (const std::uint64_t seed : {21U, 22U, 23U}) {
            CAPTURE(bayer, seed);
            const Sky sky = make_sky({.partial = false, .bayer = bayer, .seed = seed});
            Image out = sky.frame;
            const LinePatternReport report = starbench::remove_line_pattern(out, {});
            CHECK(report.partial_lines() == 0);
        }
    }
}

TEST_CASE("Line pattern removal gives the same image for any number of threads", "[line_pattern]") {
    const Sky sky = make_sky({.bayer = true, .seed = 9});
    Image one = sky.frame;
    Image many = sky.frame;
    LinePatternOptions options;
    options.pieces = 3;
    (void)starbench::remove_line_pattern(one, options, nullptr, threads(1));
    (void)starbench::remove_line_pattern(many, options, nullptr, threads(7));
    CHECK(starbench::test::identical(one, many));
}

TEST_CASE("Line pattern removal refuses options outside their ranges", "[line_pattern]") {
    LinePatternOptions options;
    options.pieces = 0;
    CHECK_THROWS_AS(starbench::check_line_pattern(options), starbench::ParameterError);
    options = {};
    options.partial_limit = 2.0;
    CHECK_THROWS_AS(starbench::check_line_pattern(options), starbench::ParameterError);
    options = {};
    options.background_scale = std::nan("");
    CHECK_THROWS_AS(starbench::check_line_pattern(options), starbench::ParameterError);
    CHECK(starbench::pattern_lines_from_identifier("rows") == starbench::PatternLines::rows);
    CHECK_FALSE(starbench::pattern_lines_from_identifier("diagonal").has_value());
}

TEST_CASE("line_pattern_removal shows the pattern, which as a layer gives the result exactly",
          "[line_pattern][document]") {
    const Sky sky = make_sky({.seed = 4});
    ParameterSet set = removal().default_parameters();
    Image corrected = sky.frame;
    removal().apply(corrected, set);
    ParameterSet shown = set;
    shown.set("result", std::string("pattern"));
    Image pattern = sky.frame;
    removal().apply(pattern, shown);
    CHECK(pattern.metadata() == sky.frame.metadata());
    // The pattern is what was invented, within what is left of it.
    const Left difference = left_over(pattern, sky.pattern);
    CHECK(row_rms(difference, 91, 16) < 0.1);

    Image image = sky.frame;
    const Image model = removal().apply_keeping_model(image, set);
    CHECK(starbench::test::identical(image, corrected));
    CHECK(starbench::test::identical(model, pattern));

    starbench::Document document(sky.frame);
    const auto kept = document.apply_keeping_model(removal(), set, starbench::ModelKept::layer);
    CHECK_FALSE(kept.has_value());
    const Image& rendered = *document.render();
    CHECK(std::equal(rendered.plane(0).begin(), rendered.plane(0).end(), corrected.plane(0).begin(),
                     [](float a, float b) {
                         return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
                     }));
}

TEST_CASE("Cosmetic correction removes the line pattern of frame files in the same pass",
          "[line_pattern][cosmetic]") {
    const auto folder = starbench::test::fresh_directory("line_pattern_frames");
    const Sky sky = make_sky({.bayer = true, .seed = 13});
    Image frame = sky.frame;
    starbench::test::set_keyword(frame, "NOISE00", 0.5);
    const auto input = starbench::test::save_frame(frame, folder / "light_1.fits");
    const Sky quiet = make_sky({.row_rms = 0.0,
                                .row_wave = 0.0,
                                .column_rms = 0.0,
                                .partial = false,
                                .bayer = true,
                                .seed = 14});
    const auto plain = starbench::test::save_frame(quiet.clean, folder / "light_2.fits");

    starbench::CosmeticCorrectionOptions options;
    options.detect = false;
    options.line_pattern = LinePatternOptions{};
    starbench::CosmeticOutput output;
    output.directory = folder / "out";
    const std::vector<std::filesystem::path> frames{input, plain};
    const starbench::CosmeticReport report =
        starbench::cosmetic_correct_frames(frames, options, output);
    REQUIRE(report.corrected == 2);
    REQUIRE(report.frames[0].correction.line_pattern.has_value());
    CHECK(report.frames[0].correction.line_pattern->changed());
    CHECK_FALSE(report.frames[1].correction.line_pattern->changed());

    const Image result = starbench::load_image(report.frames[0].output);
    const Left left = left_over(result, sky.clean, 1, 0, 2);
    const Left before = left_over(sky.frame, sky.clean, 1, 0, 2);
    CHECK(row_rms(left, 45, 8) < 0.2 * row_rms(before, 45, 8));
    // The HISTORY says what was found, and the noise keyword was measured again.
    bool history = false;
    double noise = 0.0;
    for (const starbench::HeaderKeyword& keyword : result.metadata().keywords) {
        if (keyword.name == "HISTORY" &&
            keyword.comment.find("Starbench line pattern removal: rows") != std::string::npos) {
            history = true;
        }
        if (keyword.name == "NOISE00") {
            noise = std::get<double>(keyword.value);
        }
    }
    CHECK(history);
    // The noise of the four colours, each the sky's noise (at most 1 / 0.5 of it for blue).
    CHECK(noise > 0.9 * Sky::noise);
    CHECK(noise < 1.6 * Sky::noise);
    // A frame without a pattern keeps its samples.
    const Image unchanged = starbench::load_image(report.frames[1].output);
    CHECK(std::equal(unchanged.plane(0).begin(), unchanged.plane(0).end(),
                     quiet.clean.plane(0).begin()));

    // The line pattern alone is something to correct.
    CHECK_NOTHROW(starbench::check_cosmetic_sources(options));
}

TEST_CASE("Cosmetic correction without the line pattern is what it was",
          "[line_pattern][cosmetic]") {
    const Sky sky = make_sky({.bayer = true, .seed = 15});
    starbench::CosmeticCorrectionOptions options;
    Image without = sky.frame;
    const starbench::CosmeticCorrection plain =
        starbench::cosmetic_correct_image(without, nullptr, options);
    CHECK_FALSE(plain.line_pattern.has_value());
    // The same defects with the line pattern on, and then the pattern's removal alone.
    options.line_pattern = LinePatternOptions{};
    Image with = sky.frame;
    const starbench::CosmeticCorrection both =
        starbench::cosmetic_correct_image(with, nullptr, options);
    CHECK(both.defects.replaced == plain.defects.replaced);
    Image expected = without;
    (void)starbench::remove_line_pattern(expected, *options.line_pattern);
    CHECK(std::equal(with.plane(0).begin(), with.plane(0).end(), expected.plane(0).begin()));
}
