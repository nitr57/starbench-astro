// SPDX-License-Identifier: GPL-3.0-or-later

// Selection by similarity (starbench/similarity.h, Document::select_similar): contiguous regions
// against everywhere, the edges of the tolerance and the soft edge, the distance of colours, the
// measures as sample values and as shown stretched, NaN and infinite values, the borders of the
// image, the connectivity, regions shaped as a spiral and a comb that a recursive fill could not
// follow, the combinations with the selection there is, feathering, the composite as what is
// measured, the history, independence of the number of threads, and the time for an image of
// 6000 x 4000 pixels; the smoothing of the measured values: the rule without it written out, the
// engine's Gaussian blur, a faint object in noise, pixels without a value, and its parameter.

#include "document_test_support.h"
#include "multiscale_reference.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/selection_shape.h>
#include <starbench/similarity.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <queue>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::LayerId;
using starbench::SelectionCombination;
using starbench::SelectionShape;
using starbench::similar_pixel_weights;
using starbench::similar_pixels_problem;
using starbench::SimilarityMeasure;
using starbench::SimilarPixels;
using starbench::StepKind;
using starbench::test::identical;

namespace {

Image filled(std::size_t width, std::size_t height, std::size_t channels, float value) {
    Image image(width, height, channels);
    std::fill(image.samples().begin(), image.samples().end(), value);
    return image;
}

/// The pixels similar to (x, y); without smoothing unless smoothing is given.
SimilarPixels similar(double x, double y, double tolerance, bool contiguous = true,
                      SimilarityMeasure measure = SimilarityMeasure::samples, double softness = 0.0,
                      double smoothing = 0.0) {
    return SimilarPixels{.seed = {x, y},
                         .tolerance = tolerance,
                         .softness = softness,
                         .contiguous = contiguous,
                         .measure = measure,
                         .smoothing = smoothing};
}

/// Paints a rectangle of a value into every channel.
void paint(Image& image, std::size_t left, std::size_t top, std::size_t right, std::size_t bottom,
           float value) {
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t y = top; y < bottom; ++y) {
            for (std::size_t x = left; x < right; ++x) {
                image.at(x, y, c) = value;
            }
        }
    }
}

std::size_t count_selected(const Image& weights) {
    return static_cast<std::size_t>(std::count_if(
        weights.samples().begin(), weights.samples().end(), [](float w) { return w > 0.0F; }));
}

/// What the timing test may take. The times are printed; on a desktop computer the slowest
/// takes a few tenths of a second. The limit is wide because the test also runs on shared
/// machines with few and slow cores: it catches a step that takes many times too long, not one
/// that got a little slower.
constexpr double time_limit = 60.0;

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

/// A linear image: a background of about 0.01 with noise and a faint object of about 0.02.
Image linear_field(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image(width, height, channels);
    std::mt19937 random(seed);
    std::normal_distribution<float> noise(0.0F, 0.0008F);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double dx = static_cast<double>(x) - static_cast<double>(width) / 2.0;
                const double dy = static_cast<double>(y) - static_cast<double>(height) / 2.0;
                const bool object = dx * dx + dy * dy < static_cast<double>(width * height) / 16.0;
                image.at(x, y, c) = (object ? 0.02F : 0.01F) + noise(random);
            }
        }
    }
    return image;
}

/// The rule of starbench/similarity.h without smoothing, written out for the sample values of an
/// image of one or three channels: the distance in double precision, the weight, and the
/// connected region by a breadth-first search.
Image reference_weights(const Image& image, const SimilarPixels& rule) {
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    const std::size_t channels = image.channels();
    const auto seed_x = static_cast<std::size_t>(rule.seed.x);
    const auto seed_y = static_cast<std::size_t>(rule.seed.y);
    Image weights(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            double sum = 0.0;
            bool finite = true;
            for (std::size_t c = 0; c < channels; ++c) {
                const float sample = image.at(x, y, c);
                finite = finite && std::isfinite(sample);
                const double difference =
                    static_cast<double>(sample) - static_cast<double>(image.at(seed_x, seed_y, c));
                sum += difference * difference;
            }
            const double distance =
                channels == 1 ? std::sqrt(sum) : std::sqrt(sum / static_cast<double>(channels));
            double weight = 0.0;
            if (finite && distance <= rule.tolerance) {
                weight = 1.0;
            } else if (finite && rule.softness > 0.0 && distance < rule.tolerance + rule.softness) {
                const double u = 1.0 - (distance - rule.tolerance) / rule.softness;
                weight = u * u * (3.0 - 2.0 * u);
            }
            weights.at(x, y) = static_cast<float>(weight);
        }
    }
    weights.at(seed_x, seed_y) = 1.0F;
    if (!rule.contiguous) {
        return weights;
    }
    std::vector<std::uint8_t> reached(width * height, 0);
    std::queue<std::pair<std::size_t, std::size_t>> next;
    next.emplace(seed_x, seed_y);
    reached[seed_y * width + seed_x] = 1;
    while (!next.empty()) {
        const auto [x, y] = next.front();
        next.pop();
        const auto visit = [&](std::size_t u, std::size_t v) {
            if (reached[v * width + u] == 0 && weights.at(u, v) > 0.0F) {
                reached[v * width + u] = 1;
                next.emplace(u, v);
            }
        };
        if (x > 0) {
            visit(x - 1, y);
        }
        if (x + 1 < width) {
            visit(x + 1, y);
        }
        if (y > 0) {
            visit(x, y - 1);
        }
        if (y + 1 < height) {
            visit(x, y + 1);
        }
    }
    for (std::size_t i = 0; i < width * height; ++i) {
        if (reached[i] == 0) {
            weights.samples()[i] = 0.0F;
        }
    }
    return weights;
}

/// A background of 0.2 with Gaussian noise of standard deviation 0.05, the same on every system
/// (starbench::test::with_noise), and a faint disc of radius 50 around the centre that is 0.04
/// brighter: fainter than the noise of a single pixel.
Image faint_object(std::size_t channels) {
    constexpr std::size_t width = 300;
    constexpr std::size_t height = 200;
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        std::vector<double> plane(width * height);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double r =
                    std::hypot(static_cast<double>(x) - 150.0, static_cast<double>(y) - 100.0);
                plane[y * width + x] = r < 50.0 ? 0.24 : 0.2;
            }
        }
        const std::vector<float> noisy =
            starbench::test::with_noise(plane, 0.05, 29U + static_cast<unsigned>(c));
        std::copy(noisy.begin(), noisy.end(), image.plane(c).begin());
    }
    return image;
}

/// The share of the pixels of the faint object's image that are selected, among those at a
/// distance from its centre from from up to to.
double share_selected(const Image& weights, double from, double to) {
    std::size_t count = 0;
    std::size_t selected = 0;
    for (std::size_t y = 0; y < weights.height(); ++y) {
        for (std::size_t x = 0; x < weights.width(); ++x) {
            const double r =
                std::hypot(static_cast<double>(x) - 150.0, static_cast<double>(y) - 100.0);
            if (r >= from && r < to) {
                ++count;
                selected += weights.at(x, y) > 0.0F ? 1U : 0U;
            }
        }
    }
    return static_cast<double>(selected) / static_cast<double>(count);
}

} // namespace

TEST_CASE("similar pixels: contiguous selects the region of the seed, everywhere all",
          "[document][similarity]") {
    // Two squares of 0.5 on a background of 0.25, and a third of 0.6.
    Image image = filled(40, 30, 1, 0.25F);
    paint(image, 2, 2, 10, 10, 0.5F);
    paint(image, 20, 15, 30, 25, 0.5F);
    paint(image, 32, 2, 38, 8, 0.6F);
    const Image contiguous = similar_pixel_weights(image, similar(5.5, 5.5, 0.05));
    CHECK(count_selected(contiguous) == 64);
    CHECK(contiguous.at(2, 2) == 1.0F);
    CHECK(contiguous.at(9, 9) == 1.0F);
    CHECK(contiguous.at(25, 20) == 0.0F);
    const Image everywhere = similar_pixel_weights(image, similar(5.5, 5.5, 0.05, false));
    CHECK(count_selected(everywhere) == 64 + 100);
    CHECK(everywhere.at(25, 20) == 1.0F);
    CHECK(everywhere.at(35, 5) == 0.0F);
    // With a tolerance that reaches 0.6 the third square joins, but only everywhere.
    CHECK(count_selected(similar_pixel_weights(image, similar(5.5, 5.5, 0.11, false))) ==
          64 + 100 + 36);
    CHECK(count_selected(similar_pixel_weights(image, similar(5.5, 5.5, 0.11))) == 64);
    // The background around them: everything that is not a square.
    CHECK(count_selected(similar_pixel_weights(image, similar(0.0, 0.0, 0.05))) ==
          40 * 30 - 64 - 100 - 36);
}

TEST_CASE("similar pixels: the tolerance includes its edge, the softness falls off smoothly",
          "[document][similarity]") {
    // Values with exact binary fractions, so that the distances are exact.
    Image image(8, 1, 1);
    const float values[] = {0.5F, 0.625F, 0.75F, 0.8125F, 0.875F, 0.9375F, 1.0F, 0.25F};
    for (std::size_t x = 0; x < 8; ++x) {
        image.at(x, 0) = values[x];
    }
    const Image hard = similar_pixel_weights(image, similar(0.5, 0.5, 0.25, false));
    const float expected_hard[] = {1.0F, 1.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F};
    for (std::size_t x = 0; x < 8; ++x) {
        INFO("x " << x);
        CHECK(hard.at(x, 0) == expected_hard[x]);
    }
    // A distance just above the tolerance is outside.
    CHECK(similar_pixel_weights(image, similar(0.5, 0.5, 0.2499, false)).at(2, 0) == 0.0F);
    // Softness 0.25 beyond a tolerance of 0.125: S(1 - (d - 0.125) / 0.25), S(u) = u^2 (3 - 2 u).
    const Image soft = similar_pixel_weights(
        image, similar(0.5, 0.5, 0.125, false, SimilarityMeasure::samples, 0.25));
    const auto smooth = [](double d) {
        const double u = 1.0 - (d - 0.125) / 0.25;
        return static_cast<float>(u <= 0.0 ? 0.0 : u >= 1.0 ? 1.0 : u * u * (3.0 - 2.0 * u));
    };
    for (std::size_t x = 0; x < 8; ++x) {
        INFO("x " << x);
        CHECK(soft.at(x, 0) == smooth(std::abs(static_cast<double>(values[x]) - 0.5)));
    }
    CHECK(soft.at(1, 0) == 1.0F);
    CHECK(soft.at(3, 0) == smooth(0.3125));
    CHECK(soft.at(3, 0) > 0.0F);
    CHECK(soft.at(3, 0) < 1.0F);
    CHECK(soft.at(4, 0) == 0.0F);
    // Contiguous with a soft edge: the soft pixels connect too, a gap of weight 0 does not.
    const Image soft_contiguous = similar_pixel_weights(
        image, similar(0.5, 0.5, 0.125, true, SimilarityMeasure::samples, 0.25));
    CHECK(soft_contiguous.at(3, 0) == soft.at(3, 0));
    CHECK(soft_contiguous.at(7, 0) == 0.0F);
    // Tolerance 0 selects exactly equal values.
    image.at(5, 0) = 0.5F;
    const Image exact = similar_pixel_weights(image, similar(0.5, 0.5, 0.0, false));
    CHECK(count_selected(exact) == 2);
    CHECK(exact.at(5, 0) == 1.0F);
}

TEST_CASE("similar pixels: colours by the root mean square of the channel differences",
          "[document][similarity]") {
    Image image = filled(4, 1, 3, 0.5F);
    // Red 0.3 brighter: d = 0.3 / sqrt(3) = 0.1732; a grey 0.1 brighter: d = 0.1; green and blue
    // 0.2 darker: d = sqrt(0.08 / 3) = 0.1633.
    image.at(1, 0, 0) = 0.8F;
    paint(image, 2, 0, 3, 1, 0.6F);
    image.at(3, 0, 1) = 0.3F;
    image.at(3, 0, 2) = 0.3F;
    const auto weights = [&](double tolerance) {
        return similar_pixel_weights(image, similar(0.5, 0.5, tolerance, false));
    };
    const Image wide = weights(0.175);
    CHECK(wide.at(1, 0) == 1.0F);
    CHECK(wide.at(2, 0) == 1.0F);
    CHECK(wide.at(3, 0) == 1.0F);
    const Image middle = weights(0.17);
    CHECK(middle.at(1, 0) == 0.0F);
    CHECK(middle.at(3, 0) == 1.0F);
    const Image narrow = weights(0.16);
    CHECK(narrow.at(2, 0) == 1.0F);
    CHECK(narrow.at(3, 0) == 0.0F);
    CHECK(weights(0.099).at(2, 0) == 0.0F);
    // An image with four channels is measured on the first three, one with two on the first.
    Image four = filled(2, 1, 4, 0.5F);
    four.at(1, 0, 3) = 0.0F;
    CHECK(similar_pixel_weights(four, similar(0.5, 0.5, 0.0, false)).at(1, 0) == 1.0F);
    Image two = filled(2, 1, 2, 0.5F);
    two.at(1, 0, 1) = 0.0F;
    CHECK(similar_pixel_weights(two, similar(0.5, 0.5, 0.0, false)).at(1, 0) == 1.0F);
    two.at(1, 0, 0) = 0.4F;
    CHECK(similar_pixel_weights(two, similar(0.5, 0.5, 0.0999, false)).at(1, 0) == 0.0F);
}

TEST_CASE("similar pixels: as shown stretched measures what auto_stretch shows",
          "[document][similarity]") {
    const starbench::Process* stretch = starbench::find_process("auto_stretch");
    REQUIRE(stretch != nullptr);
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        INFO(channels << " channels");
        const Image linear = linear_field(120, 90, channels, 3);
        Image shown(linear);
        stretch->apply(shown, stretch->default_parameters());
        for (const bool contiguous : {true, false}) {
            const SimilarPixels stretched =
                similar(60.5, 45.5, 0.15, contiguous, SimilarityMeasure::stretched, 0.05);
            SimilarPixels samples = stretched;
            samples.measure = SimilarityMeasure::samples;
            // The stretched measure on the linear image is the sample measure on what the
            // display shows, bit for bit.
            CHECK(identical(similar_pixel_weights(linear, stretched),
                            similar_pixel_weights(shown, samples)));
        }
        // On the samples of the linear image the same tolerance takes everything: the object and
        // the background differ by 0.01.
        const Image raw = similar_pixel_weights(linear, similar(60.5, 45.5, 0.15));
        CHECK(count_selected(raw) == 120 * 90);
        const Image as_shown = similar_pixel_weights(
            linear, similar(60.5, 45.5, 0.15, true, SimilarityMeasure::stretched));
        CHECK(count_selected(as_shown) < 120 * 90 / 2);
        CHECK(count_selected(as_shown) > 120 * 90 / 8);
    }
    // An image that is stretched already is measured as it is.
    Image bright = linear_field(50, 40, 1, 5);
    for (float& sample : bright.samples()) {
        sample += 0.4F;
    }
    CHECK(identical(similar_pixel_weights(
                        bright, similar(10.5, 10.5, 0.002, false, SimilarityMeasure::stretched)),
                    similar_pixel_weights(bright, similar(10.5, 10.5, 0.002, false))));
}

TEST_CASE("similar pixels: NaN and infinities, and seeds at the borders",
          "[document][similarity]") {
    Image image = filled(10, 6, 1, 0.5F);
    image.at(3, 0) = std::numeric_limits<float>::quiet_NaN();
    image.at(4, 0) = std::numeric_limits<float>::infinity();
    // NaN and infinite pixels are never similar, and they part the rows like a wall would not:
    // the region goes round them.
    for (const bool contiguous : {true, false}) {
        const Image weights = similar_pixel_weights(image, similar(0.0, 0.0, 1.0, contiguous));
        CHECK(weights.at(3, 0) == 0.0F);
        CHECK(weights.at(4, 0) == 0.0F);
        CHECK(count_selected(weights) == 58);
    }
    // As shown stretched an infinity is white, a NaN still nothing.
    const Image shown =
        similar_pixel_weights(image, similar(0.0, 0.0, 1.0, true, SimilarityMeasure::stretched));
    CHECK(shown.at(3, 0) == 0.0F);
    CHECK(shown.at(4, 0) == 1.0F);
    // A seed without a value is refused.
    CHECK_THROWS_AS(similar_pixel_weights(image, similar(3.5, 0.5, 0.1)), std::domain_error);
    CHECK_THROWS_AS(similar_pixel_weights(image, similar(4.5, 0.5, 0.1)), std::domain_error);
    CHECK_NOTHROW(
        similar_pixel_weights(image, similar(4.5, 0.5, 0.1, true, SimilarityMeasure::stretched)));
    Document document{Image(image)};
    CHECK_THROWS_WITH(
        document.select_similar(similar(3.5, 0.5, 0.1), 0.0, SelectionCombination::replace),
        ContainsSubstring("no value"));
    CHECK(document.history().empty());

    // Every corner as a seed, and the last point inside the image; points outside are refused.
    const Image plain = filled(10, 6, 1, 0.5F);
    for (const auto& [x, y] : {std::pair{0.0, 0.0}, std::pair{9.999, 0.0}, std::pair{0.0, 5.999},
                               std::pair{9.999, 5.999}}) {
        CHECK(count_selected(similar_pixel_weights(plain, similar(x, y, 0.0))) == 60);
    }
    for (const auto& [x, y] :
         {std::pair{10.0, 0.0}, std::pair{0.0, 6.0}, std::pair{-0.001, 1.0},
          std::pair{std::nan(""), 1.0}, std::pair{1.0, std::numeric_limits<double>::infinity()}}) {
        INFO("seed " << x << ", " << y);
        REQUIRE(similar_pixels_problem(similar(x, y, 0.1), 10, 6).has_value());
        CHECK_THAT(*similar_pixels_problem(similar(x, y, 0.1), 10, 6),
                   ContainsSubstring("outside the image"));
        CHECK_THROWS_AS(similar_pixel_weights(plain, similar(x, y, 0.1)), std::invalid_argument);
    }
    for (const double tolerance : {-0.1, 1.5, std::nan("")}) {
        CHECK(similar_pixels_problem(similar(1.0, 1.0, tolerance), 10, 6).has_value());
        CHECK(similar_pixels_problem(
                  similar(1.0, 1.0, 0.1, true, SimilarityMeasure::samples, tolerance), 10, 6)
                  .has_value());
    }
    CHECK_FALSE(similar_pixels_problem(similar(1.0, 1.0, 1.0), 10, 6).has_value());
}

TEST_CASE("similar pixels: neighbours share an edge; spirals and combs fill without recursion",
          "[document][similarity]") {
    // A checkerboard: no two equal pixels share an edge, so each region is one pixel.
    Image board(9, 9, 1);
    for (std::size_t y = 0; y < 9; ++y) {
        for (std::size_t x = 0; x < 9; ++x) {
            board.at(x, y) = (x + y) % 2 == 0 ? 1.0F : 0.0F;
        }
    }
    CHECK(count_selected(similar_pixel_weights(board, similar(4.5, 4.5, 0.1))) == 1);
    CHECK(count_selected(similar_pixel_weights(board, similar(4.5, 4.5, 0.1, false))) == 41);

    // A square spiral of a path one pixel wide between walls one pixel wide, 2001 x 2001 pixels:
    // the path is about two million pixels long, a recursion that deep would overflow any stack.
    const std::size_t side = 2001;
    Image spiral = filled(side, side, 1, 0.0F);
    std::size_t path = 0;
    {
        // Walk inwards along the path, leaving a wall between the rounds.
        long long left = 0;
        long long top = 0;
        long long right = static_cast<long long>(side) - 1;
        long long bottom = static_cast<long long>(side) - 1;
        const auto set = [&](long long x, long long y) {
            float& sample = spiral.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y));
            path += sample == 0.0F ? 1 : 0;
            sample = 1.0F;
        };
        while (left <= right && top <= bottom) {
            for (long long x = left; x <= right; ++x) {
                set(x, top);
            }
            for (long long y = top; y <= bottom; ++y) {
                set(right, y);
            }
            if (bottom - top < 2 || right - left < 2) {
                break;
            }
            for (long long x = right; x >= left; --x) {
                set(x, bottom);
            }
            for (long long y = bottom; y >= top + 2; --y) {
                set(left, y);
            }
            // The next round starts two pixels further in, after the wall.
            set(left + 1, top + 2);
            left += 2;
            top += 2;
            right -= 2;
            bottom -= 2;
        }
    }
    INFO("the spiral is " << path << " pixels long");
    CHECK(path > 1'900'000);
    const auto start = std::chrono::steady_clock::now();
    const Image along = similar_pixel_weights(spiral, similar(0.5, 0.5, 0.1));
    WARN("a spiral of " << path << " pixels: " << seconds_since(start) << " s");
    CHECK(count_selected(along) == path);
    // From the wall: the walls form a spiral of their own.
    const Image walls = similar_pixel_weights(spiral, similar(0.5, 1.5, 0.1));
    CHECK(count_selected(walls) == side * side - path);

    // A comb: teeth one pixel wide and 3000 pixels long, joined at the bottom.
    Image comb = filled(1001, 3001, 1, 0.0F);
    for (std::size_t x = 0; x < 1001; x += 2) {
        paint(comb, x, 0, x + 1, 3001, 1.0F);
    }
    paint(comb, 0, 3000, 1001, 3001, 1.0F);
    const Image teeth = similar_pixel_weights(comb, similar(0.5, 0.5, 0.1));
    CHECK(count_selected(teeth) == 501 * 3001 + 500);
    const Image gaps = similar_pixel_weights(comb, similar(1.5, 0.5, 0.1));
    CHECK(count_selected(gaps) == 3000);
}

TEST_CASE("select_similar measures the composite and combines like the shapes",
          "[document][similarity]") {
    // The bottom layer is grey; a layer above covers the left half with a bright square.
    Image bottom = filled(40, 30, 3, 0.2F);
    Image top = filled(40, 30, 3, 0.2F);
    paint(top, 5, 5, 15, 15, 0.8F);
    Document document{std::move(bottom)};
    const LayerId upper = document.add_pixel_layer(std::move(top), "Square", 1);
    const SimilarPixels square = similar(10.5, 10.25, 0.1, true, SimilarityMeasure::samples);
    document.select_similar(square, 0.0, SelectionCombination::replace);
    REQUIRE(document.selection().has_value());
    CHECK(count_selected(*document.selection()->image()) == 100);
    const starbench::HistoryStep& step = document.history().back();
    CHECK(step.kind == StepKind::set_selection);
    CHECK_FALSE(step.replayable);
    CHECK_FALSE(step.target.has_value());
    CHECK(step.description == "Select similar to (10, 10) (tolerance 0.1, sample values)");
    // Hiding the square: now the whole image is alike.
    document.set_layer_visible(upper, false);
    document.select_similar(square, 0.0, SelectionCombination::replace);
    CHECK(count_selected(*document.selection()->image()) == 1200);

    // The combinations, each from a rectangle with soft edges, exactly as select_shape combines a
    // shape (the same mixing of the stored samples).
    document.set_layer_visible(upper, true);
    const Image made = similar_pixel_weights(*document.render(), square);
    const struct {
        SelectionCombination combination;
        const char* description;
    } cases[] = {
        {SelectionCombination::add,
         "Add similar to (10, 10) to the selection (tolerance 0.1, sample values)"},
        {SelectionCombination::subtract,
         "Subtract similar to (10, 10) from the selection (tolerance 0.1, sample values)"},
        {SelectionCombination::intersect,
         "Intersect the selection with similar to (10, 10) (tolerance 0.1, sample values)"},
    };
    for (const auto& entry : cases) {
        for (const bool inverted : {false, true}) {
            INFO(entry.description << (inverted ? ", inverted" : ""));
            Document combined = document;
            combined.select_shape(SelectionShape::rectangle(8.3, 2.0, 30.0, 20.7), 0.0,
                                  SelectionCombination::replace);
            if (inverted) {
                combined.invert_selection();
            }
            Document expected = combined;
            combined.select_similar(square, 0.0, entry.combination);
            CHECK(combined.history().back().description == entry.description);
            // The same weights given as a polygon cannot be made; compare with the rule written
            // out: w + (1 - w) r, w (1 - r), w r on the weights w.
            const starbench::Selection& before = *expected.selection();
            const starbench::Selection& after = *combined.selection();
            CHECK(after.enabled());
            CHECK(after.inverted() == inverted);
            std::size_t wrong = 0;
            for (std::size_t y = 0; y < 30; ++y) {
                for (std::size_t x = 0; x < 40; ++x) {
                    const double w = before.weight(x, y);
                    const double r = made.at(x, y);
                    double want = 0.0;
                    switch (entry.combination) {
                    case SelectionCombination::add:
                        want = w + (1.0 - w) * r;
                        break;
                    case SelectionCombination::subtract:
                        want = w * (1.0 - r);
                        break;
                    case SelectionCombination::intersect:
                    case SelectionCombination::replace:
                        want = w * r;
                        break;
                    }
                    wrong += std::abs(after.weight(x, y) - want) < 1e-6 ? 0U : 1U;
                }
            }
            CHECK(wrong == 0);
        }
    }

    // Feathered: the description says so and the edge is soft.
    Document feathered = document;
    feathered.select_similar(similar(10.5, 10.5, 0.1, false, SimilarityMeasure::stretched, 0.05),
                             2.0, SelectionCombination::replace);
    CHECK(feathered.history().back().description ==
          "Select similar to (10, 10) (tolerance 0.1, softness 0.05, everywhere, feather 2 px)");
    const Image& soft = *feathered.selection()->image();
    CHECK(soft.at(10, 10) > 0.95F);
    CHECK(soft.at(15, 10) > 0.2F);
    CHECK(soft.at(15, 10) < 0.8F);
    CHECK_THROWS_AS(feathered.select_similar(square, 0.1, SelectionCombination::replace),
                    DocumentError);

    // Undo and redo restore the selections exactly.
    const Image last = *feathered.selection()->image();
    const std::size_t position = feathered.history_position();
    feathered.undo();
    CHECK(count_selected(*feathered.selection()->image()) == 1200);
    feathered.redo();
    CHECK(feathered.history_position() == position);
    CHECK(identical(*feathered.selection()->image(), last));
}

TEST_CASE("similar pixels do not depend on the number of threads", "[document][similarity]") {
    const Image image = linear_field(503, 301, 3, 11);
    ExecutionContext one;
    one.thread_limit = 1;
    ExecutionContext three;
    three.thread_limit = 3;
    // With pixels without a value, which the smoothing leaves out.
    Image holes = image;
    holes.at(17, 33, 1) = std::numeric_limits<float>::quiet_NaN();
    holes.at(260, 140, 0) = std::numeric_limits<float>::infinity();
    const Image* const pictures[] = {&image, &holes};
    for (const Image* picture : pictures) {
        for (const bool contiguous : {true, false}) {
            for (const SimilarityMeasure measure :
                 {SimilarityMeasure::stretched, SimilarityMeasure::samples}) {
                for (const double smoothing : {0.0, 2.5}) {
                    INFO((picture == &holes ? "with holes, " : "")
                         << (contiguous ? "contiguous, " : "everywhere, ") << "smoothing "
                         << smoothing);
                    const double tolerance = measure == SimilarityMeasure::samples ? 0.002 : 0.1;
                    const SimilarPixels rule =
                        similar(250.5, 150.5, tolerance, contiguous, measure, 0.03, smoothing);
                    const Image single = similar_pixel_weights(*picture, rule, one);
                    CHECK(identical(single, similar_pixel_weights(*picture, rule, three)));
                    CHECK(identical(single, similar_pixel_weights(*picture, rule)));
                }
            }
        }
    }
}

TEST_CASE("similar pixels on an image of 6000 x 4000 pixels are quick", "[document][similarity]") {
    const Image image = linear_field(6000, 4000, 3, 17);
    const struct {
        const char* name;
        SimilarPixels rule;
    } runs[] = {
        {"contiguous, as shown stretched (the object)",
         similar(3000.5, 2000.5, 0.15, true, SimilarityMeasure::stretched)},
        {"contiguous, as shown stretched (the background)",
         similar(10.5, 10.5, 0.15, true, SimilarityMeasure::stretched)},
        {"contiguous, sample values, soft (the background)",
         similar(10.5, 10.5, 0.004, true, SimilarityMeasure::samples, 0.002)},
        {"everywhere, as shown stretched",
         similar(10.5, 10.5, 0.15, false, SimilarityMeasure::stretched)},
        {"everywhere, sample values", similar(10.5, 10.5, 0.004, false)},
        {"contiguous, as shown stretched, the default smoothing (the background)",
         similar(10.5, 10.5, 0.1, true, SimilarityMeasure::stretched, 0.0,
                 starbench::default_similarity_smoothing)},
        {"contiguous, as shown stretched, smoothing 10 px (the object)",
         similar(3000.5, 2000.5, 0.1, true, SimilarityMeasure::stretched, 0.0, 10.0)},
    };
    for (const auto& run : runs) {
        const auto start = std::chrono::steady_clock::now();
        const Image weights = similar_pixel_weights(image, run.rule);
        const double seconds = seconds_since(start);
        WARN(run.name << " on 6000 x 4000 RGB pixels: " << seconds << " s, "
                      << count_selected(weights) << " pixels selected");
        CHECK(count_selected(weights) > 1'000'000);
        CHECK(seconds < time_limit);
    }
    starbench::HistorySettings settings;
    settings.memory_budget = std::size_t{1} << 40U;
    const starbench::HistoryStorage storage(settings);
    Document document(Image(image), storage);
    document.select_shape(SelectionShape::ellipse(1000.0, 1000.0, 5000.0, 3000.0), 0.0,
                          SelectionCombination::replace);
    const auto start = std::chrono::steady_clock::now();
    document.select_similar(similar(10.5, 10.5, 0.15, true, SimilarityMeasure::stretched), 0.0,
                            SelectionCombination::add);
    const double seconds = seconds_since(start);
    WARN("select_similar, contiguous, as shown stretched, added to a selection: " << seconds
                                                                                  << " s");
    CHECK(seconds < time_limit);
    // The defaults, smoothing included.
    const auto smoothed_start = std::chrono::steady_clock::now();
    document.select_similar(SimilarPixels{.seed = {10.5, 10.5}}, 0.0, SelectionCombination::add);
    const double smoothed_seconds = seconds_since(smoothed_start);
    WARN("select_similar with the defaults (smoothing "
         << starbench::default_similarity_smoothing
         << " px), added to a selection: " << smoothed_seconds << " s");
    CHECK(smoothed_seconds < time_limit);
}

TEST_CASE("similar pixels without smoothing follow the rule written out",
          "[document][similarity][smoothing]") {
    // Noise, two squares and pixels without a value, in one and in three channels.
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        INFO(channels << " channels");
        Image image = faint_object(channels);
        paint(image, 20, 20, 60, 50, 0.5F);
        paint(image, 200, 150, 260, 190, 0.52F);
        image.at(5, 5, 0) = std::numeric_limits<float>::quiet_NaN();
        image.at(6, 5, channels - 1) = -std::numeric_limits<float>::infinity();
        for (const bool contiguous : {true, false}) {
            for (const double softness : {0.0, 0.02}) {
                for (const auto& [x, y] : {std::pair{30.5, 30.5}, std::pair{100.5, 10.5}}) {
                    const SimilarPixels rule =
                        similar(x, y, 0.05, contiguous, SimilarityMeasure::samples, softness, 0.0);
                    INFO("seed " << x << ", " << y << (contiguous ? ", contiguous" : "")
                                 << ", softness " << softness);
                    CHECK(identical(similar_pixel_weights(image, rule),
                                    reference_weights(image, rule)));
                }
            }
        }
    }
    // The defaults smooth; a rule without smoothing says nothing of it in the history.
    CHECK(SimilarPixels{}.smoothing == starbench::default_similarity_smoothing);
    CHECK(starbench::default_similarity_smoothing == 2.0);
    Document document{faint_object(1)};
    document.select_similar(similar(30.5, 30.5, 0.05), 0.0, SelectionCombination::replace);
    CHECK(document.history().back().description ==
          "Select similar to (30, 30) (tolerance 0.05, sample values)");
    document.select_similar(similar(30.5, 30.5, 0.05, true, SimilarityMeasure::stretched, 0.0, 2.5),
                            0.0, SelectionCombination::replace);
    CHECK(document.history().back().description ==
          "Select similar to (30, 30) (tolerance 0.05, smoothing 2.5 px)");
}

TEST_CASE("similar pixels with smoothing measure the image as the Gaussian blur smooths it",
          "[document][similarity][smoothing]") {
    // The smoothing is the process gaussian_blur, bit for bit: on the samples, and as shown on
    // what auto_stretch shows. The pixels without a value lie in every channel here, since the
    // blur leaves out the samples of each channel on its own.
    const starbench::Process* blur = starbench::find_process("gaussian_blur");
    const starbench::Process* stretch = starbench::find_process("auto_stretch");
    REQUIRE(blur != nullptr);
    REQUIRE(stretch != nullptr);
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        Image image = faint_object(channels);
        for (std::size_t c = 0; c < channels; ++c) {
            image.at(150, 100, c) = std::numeric_limits<float>::quiet_NaN();
            image.at(0, 0, c) = std::numeric_limits<float>::quiet_NaN();
            image.at(299, 37, c) = std::numeric_limits<float>::quiet_NaN();
        }
        Image shown(image);
        stretch->apply(shown, stretch->default_parameters());
        for (const double smoothing : {0.3, 2.0, 7.5}) {
            INFO(channels << " channels, smoothing " << smoothing);
            starbench::ParameterSet radius = blur->default_parameters();
            radius.set("radius", smoothing);
            Image blurred(image);
            blur->apply(blurred, radius);
            Image shown_blurred(shown);
            blur->apply(shown_blurred, radius);
            for (const bool contiguous : {true, false}) {
                const SimilarPixels samples =
                    similar(20.5, 20.5, 0.01, contiguous, SimilarityMeasure::samples, 0.005);
                SimilarPixels smoothed = samples;
                smoothed.smoothing = smoothing;
                CHECK(identical(similar_pixel_weights(image, smoothed),
                                similar_pixel_weights(blurred, samples)));
                SimilarPixels stretched = smoothed;
                stretched.measure = SimilarityMeasure::stretched;
                stretched.tolerance = 0.05;
                SimilarPixels on_shown = samples;
                on_shown.tolerance = 0.05;
                CHECK(identical(similar_pixel_weights(image, stretched),
                                similar_pixel_weights(shown_blurred, on_shown)));
            }
        }
    }
}

TEST_CASE("similar pixels with smoothing select a faint object in noise as one region",
          "[document][similarity][smoothing]") {
    // Inside the disc up to 40 pixels from its centre, and the background beyond 62: away from
    // its edge, which the smoothing blurs.
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        const Image image = faint_object(channels);
        for (const SimilarityMeasure measure :
             {SimilarityMeasure::samples, SimilarityMeasure::stretched}) {
            INFO(channels << " channels, "
                          << (measure == SimilarityMeasure::samples ? "samples" : "as shown"));
            // The noise of the background as shown is wider than that of the samples.
            const double tolerance = measure == SimilarityMeasure::samples ? 0.015 : 0.03;
            const auto rule = [&](double x, double y, double smoothing) {
                return similar(x, y, tolerance, true, measure, 0.0, smoothing);
            };
            for (const auto& [x, y] :
                 {std::pair{10.5, 10.5}, std::pair{290.5, 190.5}, std::pair{150.5, 190.5}}) {
                INFO("background seed " << x << ", " << y);
                const Image plain = similar_pixel_weights(image, rule(x, y, 0.0));
                const Image smoothed = similar_pixel_weights(image, rule(x, y, 4.0));
                INFO("background " << share_selected(plain, 62.0, 1e9) << " without, "
                                   << share_selected(smoothed, 62.0, 1e9)
                                   << " with smoothing; object "
                                   << share_selected(smoothed, 0.0, 40.0));
                // Without smoothing the region ends at the noise around the seed.
                CHECK(share_selected(plain, 62.0, 1e9) < 0.05);
                // With it, the whole background, and nothing of the object.
                CHECK(share_selected(smoothed, 62.0, 1e9) > 0.95);
                CHECK(share_selected(smoothed, 0.0, 40.0) == 0.0);
            }
            const Image plain = similar_pixel_weights(image, rule(150.5, 100.5, 0.0));
            const Image object = similar_pixel_weights(image, rule(150.5, 100.5, 4.0));
            INFO("object " << share_selected(plain, 0.0, 40.0) << " without, "
                           << share_selected(object, 0.0, 40.0) << " with smoothing; background "
                           << share_selected(object, 62.0, 1e9));
            CHECK(share_selected(plain, 0.0, 40.0) < 0.05);
            CHECK(share_selected(object, 0.0, 40.0) > 0.97);
            CHECK(share_selected(object, 62.0, 1e9) == 0.0);
        }
    }
}

TEST_CASE("similar pixels with smoothing: pixels without a value do not spread",
          "[document][similarity][smoothing]") {
    // An even image with a pixel without a value in one channel, and a row of 20 of them, more
    // than the reach of the Gaussian (12 pixels) apart: smoothed, every other pixel keeps exactly
    // its value, so that a tolerance of 0 selects all of them around the holes; the holes
    // themselves are never selected.
    Image image = filled(40, 30, 3, 0.25F);
    image.at(10, 3, 1) = std::numeric_limits<float>::quiet_NaN();
    for (std::size_t x = 0; x < 20; ++x) {
        image.at(x, 28, 0) = std::numeric_limits<float>::infinity();
    }
    for (const bool contiguous : {true, false}) {
        INFO((contiguous ? "contiguous" : "everywhere"));
        const Image samples = similar_pixel_weights(
            image, similar(30.5, 5.5, 0.0, contiguous, SimilarityMeasure::samples, 0.0, 3.0));
        CHECK(count_selected(samples) == 40 * 30 - 21);
        CHECK(samples.at(10, 3) == 0.0F);
        CHECK(samples.at(5, 28) == 0.0F);
        CHECK(samples.at(11, 3) == 1.0F);
        CHECK(samples.at(10, 4) == 1.0F);
        CHECK(samples.at(5, 27) == 1.0F);
        CHECK(samples.at(5, 29) == 1.0F);
        // As shown an infinity is white, a value like any other that is smoothed with the rest;
        // only the NaN is left out.
        const Image shown = similar_pixel_weights(
            image, similar(30.5, 5.5, 0.0, contiguous, SimilarityMeasure::stretched, 0.0, 3.0));
        CHECK(shown.at(10, 3) == 0.0F);
        CHECK(shown.at(11, 3) == 1.0F);
        CHECK(shown.at(10, 4) == 1.0F);
        CHECK(shown.at(5, 27) == 0.0F);
    }
    // A seed without a value is refused with smoothing too; its neighbour is not.
    CHECK_THROWS_AS(similar_pixel_weights(
                        image, similar(10.5, 3.5, 0.1, true, SimilarityMeasure::samples, 0.0, 2.0)),
                    std::domain_error);
    CHECK(similar_pixel_weights(image,
                                similar(11.5, 3.5, 0.0, true, SimilarityMeasure::samples, 0.0, 2.0))
              .at(11, 3) == 1.0F);
    // A single pixel, and a smoothing that reaches far beyond a small image.
    CHECK(similar_pixel_weights(filled(1, 1, 1, 0.5F),
                                similar(0.5, 0.5, 0.0, true, SimilarityMeasure::samples, 0.0, 25.0))
              .at(0, 0) == 1.0F);
    CHECK(count_selected(similar_pixel_weights(
              filled(7, 3, 3, 0.5F),
              similar(0.5, 0.5, 0.0, true, SimilarityMeasure::stretched, 0.0, 25.0))) == 21);
}

TEST_CASE("similar pixels: the range of the smoothing", "[document][similarity][smoothing]") {
    for (const double smoothing : {0.0, 0.1, 2.0, starbench::largest_similarity_smoothing}) {
        CHECK_FALSE(
            similar_pixels_problem(
                similar(1.0, 1.0, 0.1, true, SimilarityMeasure::samples, 0.0, smoothing), 10, 6)
                .has_value());
    }
    for (const double smoothing :
         {-0.5, 25.5, std::nan(""), std::numeric_limits<double>::infinity()}) {
        INFO("smoothing " << smoothing);
        const SimilarPixels rule =
            similar(1.0, 1.0, 0.1, true, SimilarityMeasure::samples, 0.0, smoothing);
        const auto problem = similar_pixels_problem(rule, 10, 6);
        REQUIRE(problem.has_value());
        CHECK_THAT(*problem, ContainsSubstring("smoothing"));
        CHECK_THAT(*problem, ContainsSubstring("from 0 to 25 px"));
        Document document{filled(10, 6, 1, 0.5F)};
        CHECK_THROWS_AS(document.select_similar(rule, 0.0, SelectionCombination::replace),
                        DocumentError);
        CHECK(document.history().empty());
    }
}
