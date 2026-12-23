// SPDX-License-Identifier: GPL-3.0-or-later

// Debayering (starbench/debayer.h) on synthetic truth: a colour scene of smooth gradients, edges
// and stars made into a mosaic of each of the four Bayer patterns, debayered with each method and
// compared with the scene: the error on smooth areas, at edges and in stars, the colour fringes
// of white stars, the flux of each channel; the pattern from BAYERPAT with offsets and both row
// orders and after a crop at an odd offset; NaN samples; the noise keywords; the batch with its
// refusals, cancellation and the same files for any number of threads.

#include "frame_test_support.h"
#include "multiscale_reference.h"
#include "test_support.h"

#include <starbench/colour_filter_array.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/debayer.h>
#include <starbench/frame_combination.h>
#include <starbench/frame_weight.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/psf_signal.h>
#include <starbench/star_field.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::CfaPattern;
using starbench::Debayering;
using starbench::DebayerMethod;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ProcessError;

namespace {

constexpr std::array<const char*, 4> pattern_names{"RGGB", "BGGR", "GRBG", "GBRG"};
constexpr std::array<DebayerMethod, 4> all_methods{
    DebayerMethod::superpixel, DebayerMethod::bilinear, DebayerMethod::vng, DebayerMethod::rcd};

CfaPattern pattern_of(const char* text) {
    const auto pattern = starbench::parse_cfa_pattern(text);
    REQUIRE(pattern.has_value());
    return *pattern;
}

ExecutionContext threads(unsigned count) {
    ExecutionContext context;
    context.thread_limit = count;
    return context;
}

struct Star {
    double x;
    double y;
    double peak;
    std::array<double, 3> colour;
};

/// A colour scene: a smooth background of different gradients in each colour, and optionally
/// round stars of Gaussian profile of the given width (standard deviation) and a sharp vertical
/// edge.
struct Scene {
    std::size_t width = 96;
    std::size_t height = 80;
    std::vector<Star> stars;
    double star_sigma = 1.3;
    bool edge = false;

    [[nodiscard]] double value(std::size_t c, double x, double y) const {
        double v = 0.1 + 0.03 * static_cast<double>(c) +
                   0.04 * std::sin(x / (11.0 + 3.0 * static_cast<double>(c))) +
                   0.03 * std::cos(y / (13.0 - 2.0 * static_cast<double>(c))) + 0.0005 * (x + y);
        if (edge && x >= 60.0) {
            v += 0.3 + 0.1 * static_cast<double>(c);
        }
        for (const Star& star : stars) {
            const double r2 = (x - star.x) * (x - star.x) + (y - star.y) * (y - star.y);
            v += star.peak * star.colour[c] * std::exp(-r2 / (2.0 * star_sigma * star_sigma));
        }
        return v;
    }

    [[nodiscard]] Image truth() const {
        Image image(width, height, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    image.at(x, y, c) = static_cast<float>(
                        value(c, static_cast<double>(x), static_cast<double>(y)));
                }
            }
        }
        return image;
    }

    /// The truth sampled through the pattern.
    [[nodiscard]] Image mosaic(const CfaPattern& pattern) const {
        Image image(width, height, 1);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const std::size_t c = pattern.colour_index(CfaPattern::place(x, y));
                image.at(x, y) =
                    static_cast<float>(value(c, static_cast<double>(x), static_cast<double>(y)));
            }
        }
        return image;
    }
};

/// The truth of a superpixel: each colour's mean over its samples of the cell.
Image superpixel_truth(const Scene& scene, const CfaPattern& pattern) {
    Image image(scene.width / 2, scene.height / 2, 3);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            std::array<double, 3> sum{};
            std::array<int, 3> count{};
            for (std::size_t p = 0; p < 4; ++p) {
                const std::size_t c = pattern.colour_index(p);
                const double sx = static_cast<double>(2 * x + p % 2);
                const double sy = static_cast<double>(2 * y + p / 2);
                sum[c] += scene.value(c, sx, sy);
                ++count[c];
            }
            for (std::size_t c = 0; c < 3; ++c) {
                image.at(x, y, c) = static_cast<float>(sum[c] / count[c]);
            }
        }
    }
    return image;
}

/// The largest absolute difference of a and b over the pixels for which inside(x, y) holds, at
/// least margin from the borders.
template <typename Inside>
double max_error(const Image& a, const Image& b, std::size_t margin, Inside inside) {
    double worst = 0.0;
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = margin; y + margin < a.height(); ++y) {
            for (std::size_t x = margin; x + margin < a.width(); ++x) {
                if (inside(x, y)) {
                    worst = std::max(worst,
                                     static_cast<double>(std::fabs(a.at(x, y, c) - b.at(x, y, c))));
                }
            }
        }
    }
    return worst;
}

bool everywhere(std::size_t /*x*/, std::size_t /*y*/) { return true; }

Image debayer(const Image& mosaic, const CfaPattern& pattern, DebayerMethod method,
              const ExecutionContext& context = {}) {
    Debayering report;
    return starbench::debayer_image(mosaic, pattern, method, report, true, context);
}

const starbench::HeaderKeyword* find_keyword(const Image& image, const std::string& name) {
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == name) {
            return &keyword;
        }
    }
    return nullptr;
}

double keyword_number(const Image& image, const std::string& name) {
    const auto* keyword = find_keyword(image, name);
    REQUIRE(keyword != nullptr);
    if (const auto* real = std::get_if<double>(&keyword->value)) {
        return *real;
    }
    return static_cast<double>(std::get<std::int64_t>(keyword->value));
}

void set_text(Image& image, const std::string& name, const std::string& value) {
    std::erase_if(image.metadata().keywords,
                  [&](const starbench::HeaderKeyword& keyword) { return keyword.name == name; });
    image.metadata().keywords.push_back({name, value, ""});
}

/// The mosaic of a scene with BAYERPAT and offsets, saved as FITS; with bottom_up the rows are
/// stored bottom row first and ROWORDER says so.
std::filesystem::path save_mosaic(Image mosaic, const std::filesystem::path& path,
                                  const std::string& bayerpat, int x_offset, int y_offset,
                                  bool bottom_up = false) {
    set_text(mosaic, "BAYERPAT", bayerpat);
    if (x_offset != 0) {
        starbench::test::set_keyword(mosaic, "XBAYROFF", x_offset);
    }
    if (y_offset != 0) {
        starbench::test::set_keyword(mosaic, "YBAYROFF", y_offset);
    }
    if (!bottom_up) {
        return starbench::test::save_frame(mosaic, path);
    }
    // Stored upside down as TOP-DOWN, then the record changed to BOTTOM-UP: read back, the rows
    // are the right way up and BAYERPAT names the colours of the bottom row.
    Image flipped = mosaic;
    for (std::size_t y = 0; y < mosaic.height(); ++y) {
        for (std::size_t x = 0; x < mosaic.width(); ++x) {
            flipped.at(x, y) = mosaic.at(x, mosaic.height() - 1 - y);
        }
    }
    starbench::test::save_frame(flipped, path);
    std::string bytes = starbench::test::read_file(path);
    const std::size_t at = bytes.find("ROWORDER= 'TOP-DOWN'");
    REQUIRE(at != std::string::npos);
    std::string record = "ROWORDER= 'BOTTOM-UP'";
    record.resize(80, ' ');
    bytes.replace(at, 80, record);
    starbench::test::write_file(path, bytes);
    return path;
}

starbench::DebayerOutput output_in(const std::filesystem::path& directory) {
    starbench::DebayerOutput output;
    output.directory = directory;
    return output;
}

} // namespace

TEST_CASE("Debayering reproduces smooth areas for every pattern and method", "[debayer]") {
    const Scene scene;
    const Image truth = scene.truth();
    for (const char* name : pattern_names) {
        const CfaPattern pattern = pattern_of(name);
        const Image mosaic = scene.mosaic(pattern);
        for (const DebayerMethod method : all_methods) {
            INFO(name << " " << starbench::debayer_method_identifier(method));
            const Image result = debayer(mosaic, pattern, method);
            REQUIRE(result.channels() == 3);
            if (method == DebayerMethod::superpixel) {
                REQUIRE(result.width() == scene.width / 2);
                REQUIRE(result.height() == scene.height / 2);
                CHECK(max_error(result, superpixel_truth(scene, pattern), 0, everywhere) < 1e-6);
                continue;
            }
            REQUIRE(result.width() == scene.width);
            REQUIRE(result.height() == scene.height);
            // The measured samples stay as they were.
            bool kept = true;
            for (std::size_t y = 0; y < scene.height; ++y) {
                for (std::size_t x = 0; x < scene.width; ++x) {
                    kept = kept && result.at(x, y, pattern.colour_index(CfaPattern::place(x, y))) ==
                                       mosaic.at(x, y);
                }
            }
            CHECK(kept);
            // Samples of about 0.1 to 0.3 whose colours follow different gradients: the methods
            // that follow colour differences err a little more than bilinear interpolation,
            // which is exact on straight gradients.
            CHECK(max_error(result, truth, 2, everywhere) < 2.5e-3);
            CHECK(max_error(result, truth, 0, everywhere) < 1e-2);
        }
    }
}

TEST_CASE("Debayering keeps stars round, white and with their flux, and edges sharp", "[debayer]") {
    Scene scene;
    scene.width = 120;
    scene.height = 100;
    scene.edge = true;
    // White stars (the same light in each colour) at whole, half and quarter pixel positions,
    // and a coloured one; a width of 1.3 pixels (a FWHM of 3 pixels) is sharp for a colour
    // sensor, which samples red and blue at every second pixel only.
    scene.stars = {{20.0, 20.0, 0.6, {1.0, 1.0, 1.0}},
                   {35.5, 22.25, 0.5, {1.0, 1.0, 1.0}},
                   {21.25, 45.5, 0.4, {1.0, 1.0, 1.0}},
                   {40.75, 60.0, 0.7, {1.0, 1.0, 1.0}},
                   {25.0, 75.0, 0.5, {1.0, 0.7, 0.4}}};
    const Image truth = scene.truth();
    Scene background = scene;
    background.stars.clear();
    const auto light = [&](const Image& image, std::size_t c, std::size_t x, std::size_t y) {
        return static_cast<double>(image.at(x, y, c)) -
               background.value(c, static_cast<double>(x), static_cast<double>(y));
    };
    struct Bounds {
        DebayerMethod method;
        double fringe; // the largest false colour in a white star, relative to its peak
        double flux;   // the largest relative error of the flux of a colour in a white star
        double colour; // the same in the coloured star, whose colour the methods dilute
        double centre; // the largest shift of the centre of a star, in pixels
        double width;  // the largest relative error of the width of a star
        double edge;   // the error next to a sharp edge, root mean square
    };
    for (const char* name : pattern_names) {
        const CfaPattern pattern = pattern_of(name);
        const Image mosaic = scene.mosaic(pattern);
        for (const Bounds& bounds :
             {Bounds{DebayerMethod::bilinear, 0.3, 0.01, 0.01, 0.02, 0.15, 0.08},
              Bounds{DebayerMethod::vng, 0.15, 0.08, 0.3, 0.02, 0.03, 0.05},
              Bounds{DebayerMethod::rcd, 0.05, 0.02, 0.13, 0.02, 0.012, 0.03}}) {
            INFO(name << " " << starbench::debayer_method_identifier(bounds.method));
            const Image result = debayer(mosaic, pattern, bounds.method);
            double fringe = 0.0;
            double centre = 0.0;
            double width = 0.0;
            for (std::size_t s = 0; s < 4; ++s) {
                const Star& star = scene.stars[s];
                const auto x0 = static_cast<std::size_t>(star.x) - 6;
                const auto y0 = static_cast<std::size_t>(star.y) - 6;
                // Moments of the light summed over the colours, of the result and of the truth.
                std::array<std::array<double, 5>, 2> moments{};
                for (std::size_t y = y0; y <= y0 + 13; ++y) {
                    for (std::size_t x = x0; x <= x0 + 13; ++x) {
                        const double r = light(result, 0, x, y);
                        const double g = light(result, 1, x, y);
                        const double b = light(result, 2, x, y);
                        fringe = std::max(
                            {fringe, std::fabs(r - g) / star.peak, std::fabs(b - g) / star.peak});
                        for (std::size_t k = 0; k < 2; ++k) {
                            const Image& image = k == 0 ? result : truth;
                            const double w = light(image, 0, x, y) + light(image, 1, x, y) +
                                             light(image, 2, x, y);
                            const double dx = static_cast<double>(x) - star.x;
                            const double dy = static_cast<double>(y) - star.y;
                            moments[k][0] += w;
                            moments[k][1] += w * dx;
                            moments[k][2] += w * dy;
                            moments[k][3] += w * dx * dx;
                            moments[k][4] += w * dy * dy;
                        }
                    }
                }
                for (auto& m : moments) {
                    for (std::size_t i = 1; i < 5; ++i) {
                        m[i] /= m[0];
                    }
                }
                centre = std::max({centre, std::fabs(moments[0][1] - moments[1][1]),
                                   std::fabs(moments[0][2] - moments[1][2])});
                for (std::size_t i = 3; i < 5; ++i) {
                    width =
                        std::max(width, std::fabs(std::sqrt(moments[0][i] / moments[1][i]) - 1.0));
                }
            }
            double flux = 0.0;
            double colour = 0.0;
            for (const Star& star : scene.stars) {
                for (std::size_t c = 0; c < 3; ++c) {
                    double measured = 0.0;
                    double expected = 0.0;
                    for (std::size_t y = static_cast<std::size_t>(star.y) - 7;
                         y <= static_cast<std::size_t>(star.y) + 7; ++y) {
                        for (std::size_t x = static_cast<std::size_t>(star.x) - 7;
                             x <= static_cast<std::size_t>(star.x) + 7; ++x) {
                            measured += light(result, c, x, y);
                            expected += light(truth, c, x, y);
                        }
                    }
                    double& worst = star.colour[2] == 1.0 ? flux : colour;
                    worst = std::max(worst, std::fabs(measured / expected - 1.0));
                }
            }
            double edge_sum = 0.0;
            double edge_count = 0.0;
            for (std::size_t c = 0; c < 3; ++c) {
                for (std::size_t y = 3; y + 3 < scene.height; ++y) {
                    for (std::size_t x = 57; x <= 62; ++x) {
                        const double d = result.at(x, y, c) - truth.at(x, y, c);
                        edge_sum += d * d;
                        edge_count += 1.0;
                    }
                }
            }
            const double edge = std::sqrt(edge_sum / edge_count);
            CHECK(fringe < bounds.fringe);
            CHECK(flux < bounds.flux);
            CHECK(colour < bounds.colour);
            CHECK(centre < bounds.centre);
            CHECK(width < bounds.width);
            CHECK(edge < bounds.edge);
        }
    }
}

TEST_CASE("Debayering takes NaN samples out and marks their pixels", "[debayer]") {
    const Scene scene;
    const CfaPattern pattern = pattern_of("GBRG");
    Image mosaic = scene.mosaic(pattern);
    const Image clean = debayer(mosaic, pattern, DebayerMethod::rcd);
    mosaic.at(40, 30) = std::numeric_limits<float>::quiet_NaN();
    mosaic.at(41, 30) = std::numeric_limits<float>::infinity();
    mosaic.at(0, 0) = std::numeric_limits<float>::quiet_NaN();
    for (const DebayerMethod method : all_methods) {
        INFO(starbench::debayer_method_identifier(method));
        Debayering report;
        const Image result = starbench::debayer_image(mosaic, pattern, method, report);
        CHECK(report.non_finite == 3);
        // The HISTORY says what the method makes of them.
        std::size_t entries = 0;
        for (const starbench::HeaderKeyword& keyword : result.metadata().keywords) {
            entries += keyword.name == "HISTORY" &&
                               keyword.comment ==
                                   (method == DebayerMethod::superpixel
                                        ? "3 samples without a value: NaN where a cell has none of "
                                          "a colour"
                                        : "3 samples without a value: their pixels are NaN in "
                                          "every channel")
                           ? 1U
                           : 0U;
        }
        CHECK(entries == 1);
        if (method == DebayerMethod::superpixel) {
            // Cell (20, 15) lost one green and its blue (GBRG: top right is blue).
            CHECK(std::isfinite(result.at(20, 15, 0)));
            CHECK(std::isfinite(result.at(20, 15, 1)));
            CHECK(std::isnan(result.at(20, 15, 2)));
            CHECK(std::isnan(result.at(0, 0, 1)) == false); // the other green of the cell
            continue;
        }
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::isnan(result.at(40, 30, c)));
            CHECK(std::isnan(result.at(41, 30, c)));
            CHECK(std::isnan(result.at(0, 0, c)));
        }
        // The neighbours stay finite and near their values without the missing samples.
        std::size_t finite = 0;
        double worst = 0.0;
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t y = 0; y < scene.height; ++y) {
                for (std::size_t x = 0; x < scene.width; ++x) {
                    const float value = result.at(x, y, c);
                    if (std::isfinite(value)) {
                        ++finite;
                        worst = std::max(worst,
                                         static_cast<double>(std::fabs(value - clean.at(x, y, c))));
                    }
                }
            }
        }
        CHECK(finite == 3 * (scene.width * scene.height - 3));
        CHECK(worst < 0.01);
    }
}

TEST_CASE("Debayering records the noise of each colour, the method and the pattern", "[debayer]") {
    // A flat scene with noise of 0.01 in red, 0.02 in green and 0.03 in blue.
    const std::size_t width = 200;
    const std::size_t height = 160;
    const CfaPattern pattern = pattern_of("RGGB");
    Image mosaic(width, height, 1);
    auto samples = mosaic.plane(0);
    const std::vector<float> noise =
        starbench::test::with_noise(std::vector<double>(width * height, 0.0), 1.0, 7);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const std::size_t c = pattern.colour_index(CfaPattern::place(x, y));
            const std::size_t i = y * width + x;
            samples[i] = static_cast<float>(0.2 + 0.01 * static_cast<double>(c + 1) * noise[i]);
        }
    }
    set_text(mosaic, "BAYERPAT", "RGGB");
    starbench::test::set_keyword(mosaic, "XBAYROFF", 0);
    starbench::test::set_keyword(mosaic, "NOISE00", 0.5);
    starbench::test::set_keyword(mosaic, "XPIXSZ", 3.76);
    mosaic.metadata().keywords.push_back({"CRPIX1", 100.0, ""});
    mosaic.metadata().keywords.push_back({"CTYPE1", std::string("RA---TAN"), ""});

    const Image result = debayer(mosaic, pattern, DebayerMethod::rcd);
    for (std::size_t c = 0; c < 3; ++c) {
        const double expected = 0.01 * static_cast<double>(c + 1);
        CHECK(std::fabs(keyword_number(result, "NOISE0" + std::to_string(c)) / expected - 1.0) <
              0.05);
    }
    CHECK(find_keyword(result, "BAYERPAT") == nullptr);
    CHECK(find_keyword(result, "XBAYROFF") == nullptr);
    CHECK(keyword_number(result, "XPIXSZ") == 3.76);
    CHECK(find_keyword(result, "CRPIX1") != nullptr);
    bool history = false;
    for (const auto& keyword : result.metadata().keywords) {
        if (keyword.name == "HISTORY" && keyword.comment.find("RCD") != std::string::npos &&
            keyword.comment.find("RGGB") != std::string::npos) {
            history = true;
        }
    }
    CHECK(history);

    // Superpixel: the green of two samples has the noise of their mean, the pixels are twice as
    // large, and the astrometric solution no longer fits.
    Debayering report;
    const Image half = starbench::debayer_image(mosaic, pattern, DebayerMethod::superpixel, report);
    CHECK(std::fabs(keyword_number(half, "NOISE01") / (0.02 / std::sqrt(2.0)) - 1.0) < 0.05);
    CHECK(keyword_number(half, "XPIXSZ") == 2.0 * 3.76);
    CHECK(find_keyword(half, "CRPIX1") == nullptr);
    CHECK(find_keyword(half, "CTYPE1") == nullptr);
    CHECK(report.warnings.size() == 1);

    // Without measuring, no noise keyword stays.
    Debayering quiet;
    const Image unmeasured =
        starbench::debayer_image(mosaic, pattern, DebayerMethod::bilinear, quiet, false);
    CHECK(find_keyword(unmeasured, "NOISE00") == nullptr);
    CHECK(quiet.noise.empty());
}

TEST_CASE("Superpixel doubles the pixel size and the pixel scale", "[debayer]") {
    const CfaPattern pattern = pattern_of("RGGB");
    Image mosaic(32, 24, 1);
    for (const char* name : {"XPIXSZ", "YPIXSZ", "PIXSIZE1", "PIXSIZE2", "PIXSCALE", "SCALE"}) {
        starbench::test::set_keyword(mosaic, name, 1.5);
    }
    const Image half = debayer(mosaic, pattern, DebayerMethod::superpixel);
    const Image full = debayer(mosaic, pattern, DebayerMethod::bilinear);
    for (const char* name : {"XPIXSZ", "YPIXSZ", "PIXSIZE1", "PIXSIZE2", "PIXSCALE", "SCALE"}) {
        CAPTURE(name);
        CHECK(keyword_number(half, name) == 3.0);
        CHECK(keyword_number(full, name) == 1.5);
    }
    // The scale Plate Solve starts from.
    CHECK(starbench::find_pixel_scale(half.metadata())->arcsec_per_pixel == 3.0);
}

TEST_CASE("Debayering gives each colour the stored weight of the mosaic", "[debayer]") {
    const CfaPattern pattern = pattern_of("RGGB");
    Image mosaic(32, 24, 1);
    starbench::set_image_weights(mosaic.metadata(), std::array{0.5});
    starbench::Debayering report;
    const DebayerMethod method = GENERATE(DebayerMethod::superpixel, DebayerMethod::rcd);
    const Image weighted = starbench::debayer_image(mosaic, pattern, method, report, false);
    CHECK(starbench::image_weights(weighted.metadata(), 3, false) ==
          std::vector<double>{0.5, 0.5, 0.5});
    // SSWEIGHT alone applies to every channel as it is.
    Image scalar(32, 24, 1);
    starbench::test::set_keyword(scalar, "SSWEIGHT", 0.75);
    const Image kept = starbench::debayer_image(scalar, pattern, method, report, false);
    CHECK(starbench::image_weights(kept.metadata(), 3, false).empty());
    CHECK(starbench::image_weights(kept.metadata(), 3) == std::vector<double>{0.75, 0.75, 0.75});
}

TEST_CASE("The pattern comes from BAYERPAT, its offsets and the row order of the file",
          "[debayer]") {
    const auto directory = starbench::test::fresh_directory("debayer_pattern");
    const Scene scene; // an even height: a bottom-up file moves the pattern by one row
    const CfaPattern rggb = pattern_of("RGGB");
    const Image mosaic = scene.mosaic(rggb);
    const Image expected = debayer(mosaic, rggb, DebayerMethod::rcd);
    struct Case {
        const char* bayerpat;
        int x_offset;
        int y_offset;
        bool bottom_up;
    };
    // Each names the pattern RGGB of the image as loaded.
    const std::vector<Case> cases{
        {"RGGB", 0, 0, false}, {"GRBG", 1, 0, false}, {"GBRG", 0, 1, false}, {"BGGR", 1, 1, false},
        {"GBRG", 0, 0, true},  {"RGGB", 0, 1, true},  {"BGGR", 1, 0, true}};
    std::vector<std::filesystem::path> frames;
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const Case& c = cases[i];
        frames.push_back(save_mosaic(mosaic, directory / ("frame_" + std::to_string(i) + ".fits"),
                                     c.bayerpat, c.x_offset, c.y_offset, c.bottom_up));
    }
    const auto report = starbench::debayer_frames(frames, {}, output_in(directory / "out"));
    REQUIRE(report.debayered == frames.size());
    for (std::size_t i = 0; i < frames.size(); ++i) {
        INFO(i);
        CHECK(report.frames[i].debayering.pattern == rggb);
        CHECK(report.frames[i].debayering.pattern_source == Debayering::PatternSource::bayerpat);
        const Image result = starbench::load_image(report.frames[i].outputs.at(0));
        CHECK(max_error(result, expected, 0, everywhere) == 0.0);
    }

    // A pattern given in the options wins over the header.
    starbench::DebayerOptions given;
    given.pattern = pattern_of("BGGR");
    const auto forced = starbench::debayer_frames(std::span(frames).first(1), given,
                                                  output_in(directory / "forced"));
    REQUIRE(forced.debayered == 1);
    CHECK(forced.frames[0].debayering.pattern == pattern_of("BGGR"));
    CHECK(forced.frames[0].debayering.pattern_source == Debayering::PatternSource::given);
}

TEST_CASE("A crop by an odd offset keeps the pattern on its pixels", "[debayer]") {
    const Scene scene;
    const CfaPattern rggb = pattern_of("RGGB");
    Image mosaic = scene.mosaic(rggb);
    set_text(mosaic, "BAYERPAT", "RGGB");
    const starbench::Process* crop = starbench::find_process("crop");
    REQUIRE(crop != nullptr);
    for (const auto& [left, top] :
         std::vector<std::pair<std::int64_t, std::int64_t>>{{1, 0}, {0, 1}, {3, 5}, {2, 4}}) {
        INFO(left << " " << top);
        starbench::ParameterSet set = crop->default_parameters();
        set.set("left", left);
        set.set("top", top);
        set.set("width", std::int64_t{40});
        set.set("height", std::int64_t{30});
        Image cropped = mosaic;
        crop->apply(cropped, set);
        const auto reading = starbench::read_cfa_pattern(cropped.metadata(), 1, cropped.height());
        REQUIRE(reading.pattern.has_value());
        CHECK(*reading.pattern ==
              rggb.shifted(static_cast<std::size_t>(left), static_cast<std::size_t>(top)));
        // Cropped again by an odd offset, the pattern still follows.
        starbench::ParameterSet again = crop->default_parameters();
        again.set("left", std::int64_t{1});
        again.set("top", std::int64_t{1});
        Image twice = cropped;
        crop->apply(twice, again);
        const auto second = starbench::read_cfa_pattern(twice.metadata(), 1, twice.height());
        REQUIRE(second.pattern.has_value());
        CHECK(*second.pattern ==
              rggb.shifted(static_cast<std::size_t>(left + 1), static_cast<std::size_t>(top + 1)));
    }
}

TEST_CASE("Debayering refuses what it cannot debayer, with a message", "[debayer]") {
    const Scene scene;
    const CfaPattern rggb = pattern_of("RGGB");
    Image mosaic = scene.mosaic(rggb);
    CHECK_THROWS_WITH(starbench::debayer_pattern(mosaic, std::nullopt, "light.fits"),
                      ContainsSubstring("light.fits records no colour filter pattern"));
    set_text(mosaic, "BAYERPAT", "GBGGRGRRGRBGGBGGBGGRGRRGRBGGBGGBGGRG"); // X-Trans
    CHECK_THROWS_WITH(starbench::debayer_pattern(mosaic, std::nullopt, "light.fits"),
                      ContainsSubstring("X-Trans"));
    CHECK_THROWS_WITH(starbench::debayer_pattern(scene.truth(), rggb, "colour.fits"),
                      ContainsSubstring("colour.fits has 3 channels"));
    Debayering report;
    CHECK_THROWS_AS(starbench::debayer_image(scene.truth(), rggb, DebayerMethod::rcd, report),
                    ProcessError);
    CHECK_THROWS_AS(starbench::debayer_image(Image(1, 5, 1), rggb, DebayerMethod::rcd, report),
                    ProcessError);

    // The batch refuses before reading any frame, and reports a frame it cannot debayer.
    const auto directory = starbench::test::fresh_directory("debayer_refusals");
    const auto plain = starbench::test::save_frame(scene.mosaic(rggb), directory / "plain.fits");
    const auto colour = starbench::test::save_frame(scene.truth(), directory / "colour.fits");
    starbench::DebayerOptions options;
    CHECK_THROWS_WITH(starbench::debayer_frames({}, options, output_in(directory / "out")),
                      ContainsSubstring("empty"));
    auto output = output_in(directory);
    output.suffix = "";
    const std::vector<std::filesystem::path> frames{plain, colour};
    CHECK_THROWS_WITH(starbench::debayer_frames(frames, options, output),
                      ContainsSubstring("suffix"));
    output.suffix = "_d";
    output.format = starbench::FileFormat::tiff;
    CHECK_THROWS_WITH(starbench::debayer_frames(frames, options, output),
                      ContainsSubstring("FITS or XISF"));
    // A result that would replace an input.
    const auto named = starbench::test::save_frame(scene.mosaic(rggb), directory / "a_d.fits");
    output.format.reset();
    const std::vector<std::filesystem::path> clash{directory / "a.fits", named};
    starbench::test::save_frame(scene.mosaic(rggb), directory / "a.fits");
    CHECK_THROWS_WITH(starbench::debayer_frames(clash, options, output),
                      ContainsSubstring("would be written over the input"));

    const auto failures = starbench::debayer_frames(frames, options, output_in(directory / "out"));
    CHECK(failures.debayered == 0);
    CHECK(failures.failed == 2);
    CHECK_THAT(failures.frames[0].error, ContainsSubstring("records no colour filter pattern"));
    CHECK_THAT(failures.frames[1].error, ContainsSubstring("has 3 channels"));
    CHECK(starbench::test::directory_entries(directory / "out").empty());
}

TEST_CASE("A batch writes colour images or channels, the same for any threads and budget",
          "[debayer]") {
    const auto directory = starbench::test::fresh_directory("debayer_batch");
    Scene scene;
    scene.stars = {{30.0, 30.0, 0.5, {1.0, 0.9, 0.8}}};
    std::vector<std::filesystem::path> frames;
    for (std::size_t k = 0; k < 4; ++k) {
        Image mosaic = scene.mosaic(pattern_of(pattern_names[k]));
        mosaic.at(10 + k, 12) += 0.2F;
        frames.push_back(save_mosaic(mosaic, directory / ("light_" + std::to_string(k) + ".fits"),
                                     pattern_names[k], 0, 0));
    }
    std::vector<Image> reference;
    for (const auto& [budget, count] :
         std::vector<std::pair<std::size_t, unsigned>>{{std::size_t{1} << 30U, 1U},
                                                       {1, 0},
                                                       {std::size_t{1} << 30U, 3},
                                                       {96 * 80 * 4 * 13, 0}}) {
        auto output =
            output_in(directory / ("out_" + std::to_string(budget) + "_" + std::to_string(count)));
        output.memory_budget = budget;
        output.kind = starbench::DebayerOutputKind::both;
        const auto report = starbench::debayer_frames(frames, {}, output, threads(count));
        REQUIRE(report.debayered == frames.size());
        for (std::size_t i = 0; i < frames.size(); ++i) {
            const auto& paths = report.frames[i].outputs;
            REQUIRE(paths.size() == 4);
            CHECK(paths[0].filename() == "light_" + std::to_string(i) + "_debayered.fits");
            CHECK(paths[1].filename() == "light_" + std::to_string(i) + "_debayered_R.fits");
            CHECK(paths[3].filename() == "light_" + std::to_string(i) + "_debayered_B.fits");
            const Image colour = starbench::load_image(paths[0]);
            for (std::size_t c = 0; c < 3; ++c) {
                const Image channel = starbench::load_image(paths[1 + c]);
                REQUIRE(channel.channels() == 1);
                CHECK(std::equal(channel.plane(0).begin(), channel.plane(0).end(),
                                 colour.plane(c).begin()));
                CHECK(keyword_number(channel, "NOISE00") ==
                      keyword_number(colour, "NOISE0" + std::to_string(c)));
            }
            if (reference.size() < frames.size()) {
                reference.push_back(colour);
            } else {
                CHECK(starbench::test::identical(colour, reference[i]));
            }
        }
    }
    // An existing result is not replaced unless allowed.
    auto output = output_in(directory / "out_1_0");
    const auto again = starbench::debayer_frames(frames, {}, output);
    CHECK(again.failed == frames.size());
    CHECK_THAT(again.frames[0].error, ContainsSubstring("exists already"));
    output.overwrite = true;
    output.format = starbench::FileFormat::xisf;
    output.kind = starbench::DebayerOutputKind::channels;
    const auto xisf = starbench::debayer_frames(frames, {}, output);
    CHECK(xisf.debayered == frames.size());
    CHECK(xisf.frames[0].outputs.at(0).filename() == "light_0_debayered_R.xisf");
    CHECK(xisf.frames[0].limited.empty());

    // Integer outputs count what they limit, over all files of a frame.
    Image bright = scene.mosaic(pattern_of(pattern_names[0]));
    bright.at(40, 40) = 3.0F;
    const std::vector<std::filesystem::path> bright_frames{
        save_mosaic(bright, directory / "bright.fits", pattern_names[0], 0, 0)};
    auto integers = output_in(directory / "integers");
    integers.sample_format = starbench::SampleFormat::uint16;
    const auto colour_only = starbench::debayer_frames(bright_frames, {}, integers);
    REQUIRE(colour_only.debayered == 1);
    const starbench::SampleRangeCount& one = colour_only.frames[0].limited;
    CHECK(one.above > 0);
    CHECK(one.highest > 1.0);
    integers.directory = directory / "integers_both";
    integers.kind = starbench::DebayerOutputKind::both;
    const auto both = starbench::debayer_frames(bright_frames, {}, integers);
    REQUIRE(both.debayered == 1);
    // The channels hold the colour image's samples once more.
    CHECK(both.frames[0].limited.above == 2 * one.above);
    CHECK(both.frames[0].limited.highest == one.highest);

    // A later file that cannot be written: the frame fails, and names the files written before,
    // which stay, and what they limited, not the files it did not write.
    integers.directory = directory / "integers_blocked";
    integers.overwrite = true;
    const std::filesystem::path blocked = integers.directory / "bright_debayered_G.fits";
    std::filesystem::create_directories(blocked / "in the way");
    const auto failed = starbench::debayer_frames(bright_frames, {}, integers);
    REQUIRE(failed.failed == 1);
    const starbench::DebayeredFrame& frame = failed.frames[0];
    CHECK(frame.status == starbench::DebayeredFrame::Status::failed);
    REQUIRE(frame.outputs.size() == 2);
    CHECK(frame.outputs[0].filename() == "bright_debayered.fits");
    CHECK(frame.outputs[1].filename() == "bright_debayered_R.fits");
    for (const auto& path : frame.outputs) {
        CHECK(std::filesystem::is_regular_file(path));
    }
    CHECK_FALSE(std::filesystem::exists(integers.directory / "bright_debayered_B.fits"));
    CHECK(frame.limited.above >= one.above);
    CHECK(frame.limited.above <= both.frames[0].limited.above);
}

TEST_CASE("A file of one channel has the PSF signal of that channel", "[debayer]") {
    const auto directory = starbench::test::fresh_directory("debayer_channel_psf_signal");
    Scene scene;
    scene.width = 240;
    scene.height = 200;
    for (std::size_t k = 0; k < 20; ++k) {
        scene.stars.push_back({30.0 + 45.0 * static_cast<double>(k % 5),
                               25.0 + 48.0 * static_cast<double>(k / 5),
                               0.5,
                               {1.0, 0.6, 0.3}});
    }
    const std::vector<std::filesystem::path> frames{
        save_mosaic(scene.mosaic(pattern_of("RGGB")), directory / "light.fits", "RGGB", 0, 0)};
    auto output = output_in(directory / "out");
    output.kind = starbench::DebayerOutputKind::both;
    const auto report = starbench::debayer_frames(frames, {}, output);
    REQUIRE(report.debayered == 1);
    const auto& paths = report.frames[0].outputs;
    REQUIRE(paths.size() == 4);
    const Image colour = starbench::load_image(paths[0]);
    const auto all = starbench::read_psf_signal(colour.metadata(), 3);
    REQUIRE(all.has_value());
    REQUIRE(all->channels[0].flux > 1.2 * all->channels[1].flux);
    REQUIRE(all->channels[1].flux > 1.2 * all->channels[2].flux);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        const Image channel = starbench::load_image(paths[1 + c]);
        const auto own = starbench::read_psf_signal(channel.metadata(), 1);
        REQUIRE(own.has_value());
        CHECK(own->channels[0].flux == all->channels[c].flux);
        CHECK(own->channels[0].mean_flux == all->channels[c].mean_flux);
        CHECK(own->channels[0].background == all->channels[c].background);
        CHECK(own->channels[0].background_noise == all->channels[c].background_noise);
        CHECK(own->channels[0].stars == all->channels[c].stars);
        CHECK(own->profile == all->profile);
        CHECK(find_keyword(channel, "PSFFLX01") == nullptr);
        CHECK(find_keyword(channel, "PSFSGN02") == nullptr);
    }
}

TEST_CASE("A cancelled debayer batch leaves no partial results", "[debayer]") {
    const auto directory = starbench::test::fresh_directory("debayer_cancel");
    Scene scene;
    scene.width = 200;
    scene.height = 150;
    std::vector<std::filesystem::path> frames;
    for (std::size_t k = 0; k < 8; ++k) {
        frames.push_back(save_mosaic(scene.mosaic(pattern_of("RGGB")),
                                     directory / ("light_" + std::to_string(k) + ".fits"), "RGGB",
                                     0, 0));
    }
    const auto output = output_in(directory / "out");
    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(starbench::debayer_frames(frames, {}, output, context),
                    starbench::ProcessCancelled);
    CHECK((!std::filesystem::exists(output.directory) ||
           starbench::test::directory_entries(output.directory).empty()));

    cancel = false;
    context.thread_limit = 1;
    context.progress = [&](double fraction) {
        if (fraction > 0.2) {
            cancel = true;
        }
    };
    CHECK_THROWS_AS(starbench::debayer_frames(frames, {}, output, context),
                    starbench::ProcessCancelled);
    const auto written = starbench::test::directory_entries(output.directory);
    CHECK(written.size() == 2);
    for (const std::string& name : written) {
        CAPTURE(name);
        CHECK(name.ends_with("_debayered.fits"));
        CHECK(starbench::load_image(output.directory / name).channels() == 3);
    }
}

TEST_CASE("The memory budget of a debayer or cosmetic batch is that of the other commands",
          "[debayer][cosmetic]") {
    CHECK(starbench::DebayerOutput{}.memory_budget == starbench::default_frame_memory_budget());
    CHECK(starbench::CosmeticOutput{}.memory_budget == starbench::default_frame_memory_budget());
}

TEST_CASE("Debayering gives the same image for any number of threads", "[debayer]") {
    Scene scene;
    scene.width = 301; // odd sizes and more than two bands of rows
    scene.height = 277;
    scene.stars = {{100.0, 100.0, 0.5, {1.0, 1.0, 1.0}}, {200.5, 250.5, 0.5, {1.0, 1.0, 1.0}}};
    const CfaPattern pattern = pattern_of("GRBG");
    const Image mosaic = scene.mosaic(pattern);
    for (const DebayerMethod method : all_methods) {
        INFO(starbench::debayer_method_identifier(method));
        const Image one = debayer(mosaic, pattern, method, threads(1));
        for (const unsigned count : {2U, 5U, 0U}) {
            CHECK(
                starbench::test::identical(debayer(mosaic, pattern, method, threads(count)), one));
        }
    }
}

TEST_CASE("Debayer protects a late destination", "[debayer]") {
    const auto root = starbench::test::fresh_directory("debayer_late");
    const auto input = save_mosaic(Scene{}.mosaic(pattern_of(pattern_names[0])),
                                   root / "input.fits", pattern_names[0], 0, 0);
    auto output = output_in(root / "out");
    output.before_publish = [](const auto&, const auto& file) {
        starbench::test::write_file(file, "other");
    };
    CHECK(starbench::debayer_frames(std::span(&input, 1), {}, output).failed == 1);
    REQUIRE(starbench::test::read_file(output.directory / "input_debayered.fits") == "other");
}
