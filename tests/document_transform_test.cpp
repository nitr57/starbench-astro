// SPDX-License-Identifier: GPL-3.0-or-later

// Transforms of layers (starbench/layer_transform.h, Document::transform_layer): the exact cases
// bit for bit, values against the kernels written out by hand, what the layer no longer covers
// (masks above the bottom layer, black on the bottom layer, adjustment layers), the clamp against
// ringing, area filtering when scaling down, a star's flux under sub-pixel moves and rotations,
// transforms followed by their inverse, NaN and infinities, refusals, descriptions, undo and
// redo, independence of the number of threads, cancellation and progress, and the time for an
// image of 6000 x 4000 pixels.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/layer_transform.h>
#include <starbench/process.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::Interpolation;
using starbench::LayerId;
using starbench::LayerTransform;
using starbench::ProcessCancelled;
using starbench::SelectionCombination;
using starbench::SelectionShape;
using starbench::ShapePoint;
using starbench::StepKind;
using starbench::Target;
using starbench::TargetPart;
using starbench::test::identical;

namespace {

constexpr Interpolation every_interpolation[] = {Interpolation::nearest, Interpolation::bilinear,
                                                 Interpolation::bicubic, Interpolation::lanczos3};

/// What the timing test may take; see tests/document_gradient_test.cpp for why it is wide.
constexpr double time_limit = 60.0;

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

std::uint32_t bits(float value) { return std::bit_cast<std::uint32_t>(value); }

Image filled(std::size_t width, std::size_t height, std::size_t channels, float value) {
    Image image(width, height, channels);
    std::fill(image.samples().begin(), image.samples().end(), value);
    return image;
}

/// A varied image with every special value, without metadata (as a layer holds it).
Image special_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image = starbench::test::varied_image(width, height, channels, seed);
    starbench::test::add_special_values(image, seed);
    image.metadata() = {};
    return image;
}

/// Finite samples that vary from pixel to pixel.
Image finite_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const std::size_t n = ((x * 7919U + y * 104729U + c * 1299709U) ^ seed) % 1000U;
                image.at(x, y, c) = static_cast<float>(n) / 997.0F;
            }
        }
    }
    return image;
}

/// A mask with weights from 0 to 1 that vary from pixel to pixel.
Image mask_image(std::size_t width, std::size_t height, unsigned seed) {
    Image mask = finite_image(width, height, 1, seed);
    for (float& sample : mask.samples()) {
        sample = std::min(sample, 1.0F);
    }
    return mask;
}

/// A smooth picture: a gentle slope and a few wide round blobs.
Image smooth_image(std::size_t width, std::size_t height) {
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double fx = static_cast<double>(x);
            const double fy = static_cast<double>(y);
            double value = 0.1 + 0.001 * fx + 0.0005 * fy;
            for (const auto& [cx, cy] :
                 {std::pair{30.0, 40.0}, std::pair{70.0, 55.0}, std::pair{50.0, 25.0}}) {
                const double r2 = (fx - cx) * (fx - cx) + (fy - cy) * (fy - cy);
                value += 0.5 * std::exp(-r2 / (2.0 * 6.0 * 6.0));
            }
            image.at(x, y) = static_cast<float>(value);
        }
    }
    return image;
}

/// A Gaussian star of the given amplitude and standard deviation at (cx, cy) on a background.
Image star_image(std::size_t width, std::size_t height, double cx, double cy, double sigma,
                 double amplitude, double background) {
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double dx = static_cast<double>(x) + 0.5 - cx;
            const double dy = static_cast<double>(y) + 0.5 - cy;
            image.at(x, y) = static_cast<float>(
                background + amplitude * std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma)));
        }
    }
    return image;
}

/// A document with a bottom layer and a pixel layer "Stars" above it, which is returned.
struct TwoLayers {
    Document document;
    LayerId bottom;
    LayerId top;
};

TwoLayers two_layers(Image bottom, Image top) {
    Document document(std::move(bottom));
    const LayerId first = document.active_layer();
    const LayerId second = document.add_pixel_layer(std::move(top), "Stars", 1);
    return {std::move(document), first, second};
}

/// Expects that the call throws DocumentError with the words in its message and leaves the
/// history of document as it was.
void refused(const Document& document, const std::function<void()>& call, const char* words) {
    INFO(words);
    const std::size_t steps = document.history().size();
    try {
        call();
        FAIL("not refused");
    } catch (const DocumentError& error) {
        CHECK_THAT(error.what(), ContainsSubstring(words));
    }
    CHECK(document.history().size() == steps);
}

/// Checks that result is before moved by the whole-number source mapping: the pixel (i, j) of
/// the result holds the bits of the pixel source(i, j) of before, or 0 where that lies outside.
template <typename Source>
void check_copied(const Image& before, const Image& result, const Source& source) {
    REQUIRE(result.width() == before.width());
    REQUIRE(result.height() == before.height());
    REQUIRE(result.channels() == before.channels());
    std::size_t mismatches = 0;
    for (std::size_t c = 0; c < before.channels(); ++c) {
        for (std::size_t j = 0; j < before.height(); ++j) {
            for (std::size_t i = 0; i < before.width(); ++i) {
                const auto [x, y] = source(static_cast<long long>(i), static_cast<long long>(j));
                const bool inside = x >= 0 && y >= 0 &&
                                    x < static_cast<long long>(before.width()) &&
                                    y < static_cast<long long>(before.height());
                const float expected =
                    inside ? before.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y), c)
                           : 0.0F;
                if (bits(result.at(i, j, c)) != bits(expected)) {
                    ++mismatches;
                }
            }
        }
    }
    CHECK(mismatches == 0);
}

/// The sum of v - background over the square of half side reach around (cx, cy).
double flux(const Image& image, double cx, double cy, int reach, double background) {
    double sum = 0.0;
    const auto x0 = static_cast<int>(std::floor(cx));
    const auto y0 = static_cast<int>(std::floor(cy));
    for (int y = y0 - reach; y <= y0 + reach; ++y) {
        for (int x = x0 - reach; x <= x0 + reach; ++x) {
            sum += static_cast<double>(
                       image.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y))) -
                   background;
        }
    }
    return sum;
}

/// The largest difference between two images over the pixels at least margin from the edge.
double interior_difference(const Image& a, const Image& b, std::size_t margin) {
    double largest = 0.0;
    for (std::size_t y = margin; y + margin < a.height(); ++y) {
        for (std::size_t x = margin; x + margin < a.width(); ++x) {
            largest = std::max(largest, std::abs(static_cast<double>(a.at(x, y)) -
                                                 static_cast<double>(b.at(x, y))));
        }
    }
    return largest;
}

} // namespace

TEST_CASE("the map of a transform and its pivot follow the header", "[document][transform]") {
    // A rotation by 90 degrees about the centre of a square image.
    LayerTransform turn = LayerTransform::rotation_by(90.0);
    CHECK(starbench::transform_pivot(turn, 10, 10) == ShapePoint{5.0, 5.0});
    // Clockwise as shown: the top left corner goes to the top right.
    CHECK(starbench::transform_point(turn, {0.0, 0.0}, 10, 10) == ShapePoint{10.0, 0.0});
    CHECK(starbench::transform_is_exact(turn, 10, 10));
    // W - H odd: the pivot moves down to whole pixels, so that the turn stays exact.
    CHECK(starbench::transform_pivot(turn, 5, 4) == ShapePoint{2.0, 2.0});
    CHECK(starbench::transform_is_exact(turn, 5, 4));
    turn.pivot = ShapePoint{2.5, 2.0};
    CHECK_FALSE(starbench::transform_is_exact(turn, 5, 4));
    // Flips and half turns keep the centre.
    CHECK(starbench::transform_pivot(LayerTransform::flip(true), 5, 4) == ShapePoint{2.5, 2.0});
    CHECK(starbench::transform_is_exact(LayerTransform::flip(true), 5, 4));
    CHECK(starbench::transform_is_exact(LayerTransform::rotation_by(180.0), 5, 4));
    CHECK(starbench::transform_is_exact(LayerTransform::rotation_by(-270.0), 6, 4));
    CHECK(starbench::transform_is_exact(LayerTransform::translation(3.0, -7.0), 5, 4));
    CHECK_FALSE(starbench::transform_is_exact(LayerTransform::translation(0.5, 0.0), 5, 4));
    CHECK_FALSE(starbench::transform_is_exact(LayerTransform::rotation_by(45.0), 5, 4));

    // Scale, then rotate, then move: (q - c) scaled by (2, 0.5), turned by 90 degrees.
    LayerTransform transform;
    transform.scale_x = 2.0;
    transform.scale_y = 0.5;
    transform.rotation = 90.0;
    transform.dx = 1.0;
    transform.dy = -3.0;
    transform.pivot = ShapePoint{10.0, 20.0};
    // q - c = (4, 2) -> scaled (8, 1) -> turned (-1, 8) -> + c + d = (10, 25).
    CHECK(starbench::transform_point(transform, {14.0, 22.0}, 100, 100) == ShapePoint{10.0, 25.0});
    const auto frame = starbench::transformed_frame(LayerTransform::translation(2.0, 3.0), 4, 6);
    CHECK(frame[0] == ShapePoint{2.0, 3.0});
    CHECK(frame[1] == ShapePoint{6.0, 3.0});
    CHECK(frame[2] == ShapePoint{6.0, 9.0});
    CHECK(frame[3] == ShapePoint{2.0, 9.0});

    CHECK(starbench::is_identity(LayerTransform{}));
    CHECK(starbench::is_identity(LayerTransform::rotation_by(720.0)));
    CHECK_FALSE(starbench::is_identity(LayerTransform::rotation_by(1.0)));
    CHECK_FALSE(starbench::is_identity(LayerTransform::flip(false)));

    for (const Interpolation interpolation : starbench::all_interpolations()) {
        const auto identifier = starbench::interpolation_identifier(interpolation);
        CHECK(starbench::find_interpolation(identifier) == interpolation);
        CHECK_FALSE(starbench::interpolation_name(interpolation).empty());
    }
    CHECK(starbench::all_interpolations().size() == 4);
    CHECK_FALSE(starbench::find_interpolation("cubic"));
    CHECK(starbench::default_interpolation == Interpolation::lanczos3);
}

TEST_CASE("translations by whole pixels copy the samples bit for bit", "[document][transform]") {
    const Image top = special_image(23, 17, 3, 3);
    for (const Interpolation interpolation : every_interpolation) {
        INFO(starbench::interpolation_identifier(interpolation));
        TwoLayers layers = two_layers(special_image(23, 17, 3, 2), top);
        Document& document = layers.document;
        CHECK(document.transform_layer(layers.top, LayerTransform::translation(5.0, -3.0),
                                       interpolation));
        const auto& layer = document.layer(layers.top);
        check_copied(top, *layer.pixels(),
                     [](long long i, long long j) { return std::pair{i - 5, j + 3}; });
        // The layer stops covering where it left: a mask of 1 where it covers, 0 elsewhere.
        REQUIRE(layer.mask());
        check_copied(filled(23, 17, 1, 1.0F), *layer.mask(),
                     [](long long i, long long j) { return std::pair{i - 5, j + 3}; });
        const auto& step = document.history().back();
        CHECK(step.kind == StepKind::transform_layer);
        CHECK(step.description == "Move the layer 'Stars' by (5, -3)");
        CHECK(step.target == Target{layers.top, TargetPart::pixels});
        CHECK_FALSE(step.replayable);
        CHECK_FALSE(step.process);
    }
}

TEST_CASE("flips and quarter turns copy the samples bit for bit", "[document][transform]") {
    for (const auto& [width, height] :
         {std::pair<std::size_t, std::size_t>{12, 12}, std::pair<std::size_t, std::size_t>{13, 8},
          std::pair<std::size_t, std::size_t>{9, 14}}) {
        INFO(width << " x " << height);
        const Image top = special_image(width, height, 2, 5);
        const auto w = static_cast<long long>(width);
        const auto h = static_cast<long long>(height);
        // Each with its source pixel written out from the map of the header.
        const struct {
            const char* name;
            LayerTransform transform;
            std::function<std::pair<long long, long long>(long long, long long)> source;
        } cases[] = {
            {"flip horizontally", LayerTransform::flip(true),
             [w](long long i, long long j) { return std::pair{w - 1 - i, j}; }},
            {"flip vertically", LayerTransform::flip(false),
             [h](long long i, long long j) { return std::pair{i, h - 1 - j}; }},
            {"half turn", LayerTransform::rotation_by(180.0),
             [w, h](long long i, long long j) { return std::pair{w - 1 - i, h - 1 - j}; }},
            // q = c + R(-90)(p - c): x = c.x + (p.y - c.y), y = c.y - (p.x - c.x), with the
            // pivot (floor(w / 2), floor(h / 2)) when w - h is odd, else (w / 2, h / 2) in
            // halves.
            {"quarter turn clockwise", LayerTransform::rotation_by(90.0),
             [w, h](long long i, long long j) {
                 const long long cx2 = (w - h) % 2 != 0 ? 2 * (w / 2) : w;
                 const long long cy2 = (w - h) % 2 != 0 ? 2 * (h / 2) : h;
                 return std::pair{(2 * j + 1 + cx2 - cy2 - 1) / 2, (cx2 + cy2 - 2 * i - 2) / 2};
             }},
            {"quarter turn anticlockwise and moved",
             [] {
                 LayerTransform t = LayerTransform::rotation_by(-90.0);
                 t.dx = 2.0;
                 t.dy = -1.0;
                 return t;
             }(),
             [w, h](long long i, long long j) {
                 // x = c.x - (p.y - d.y - c.y), y = c.y + (p.x - d.x - c.x).
                 const long long cx2 = (w - h) % 2 != 0 ? 2 * (w / 2) : w;
                 const long long cy2 = (w - h) % 2 != 0 ? 2 * (h / 2) : h;
                 const long long px2 = 2 * i + 1 - 4;
                 const long long py2 = 2 * j + 1 + 2;
                 return std::pair{(cx2 - (py2 - cy2) - 1) / 2, (cy2 + (px2 - cx2) - 1) / 2};
             }},
        };
        for (const auto& c : cases) {
            INFO(c.name);
            REQUIRE(starbench::transform_is_exact(c.transform, width, height));
            for (const Interpolation interpolation : every_interpolation) {
                INFO(starbench::interpolation_identifier(interpolation));
                TwoLayers layers = two_layers(special_image(width, height, 2, 4), top);
                layers.document.transform_layer(layers.top, c.transform, interpolation);
                const auto& layer = layers.document.layer(layers.top);
                check_copied(top, *layer.pixels(), c.source);
                if (width == height || c.transform.rotation == 180.0 ||
                    c.transform.rotation == 0.0) {
                    if (c.transform.dx == 0.0) {
                        // The layer covers the image as before: no mask is needed.
                        CHECK_FALSE(layer.mask());
                    }
                }
                if (layer.mask()) {
                    check_copied(filled(width, height, 1, 1.0F), *layer.mask(), c.source);
                }
            }
        }
    }
}

TEST_CASE("masks move with the pixels, also exactly", "[document][transform]") {
    const Image top = special_image(20, 15, 3, 7);
    const Image mask = mask_image(20, 15, 9);
    TwoLayers layers = two_layers(special_image(20, 15, 3, 6), top);
    Document& document = layers.document;
    document.set_layer_mask(layers.top, mask);
    document.transform_layer(layers.top, LayerTransform::flip(false));
    check_copied(mask, *document.layer(layers.top).mask(),
                 [](long long i, long long j) { return std::pair{i, 14 - j}; });
    check_copied(top, *document.layer(layers.top).pixels(),
                 [](long long i, long long j) { return std::pair{i, 14 - j}; });

    // Half a pixel to the right, bilinear: the mean of two neighbours in both, the mask times
    // the coverage, which is a half in the first column.
    TwoLayers half = two_layers(finite_image(20, 15, 3, 1), finite_image(20, 15, 3, 2));
    const Image pixels = *half.document.layer(half.top).pixels();
    half.document.set_layer_mask(half.top, mask);
    half.document.transform_layer(half.top, LayerTransform::translation(0.5, 0.0),
                                  Interpolation::bilinear);
    const auto& moved = half.document.layer(half.top);
    std::size_t mismatches = 0;
    for (std::size_t j = 0; j < 15; ++j) {
        for (std::size_t i = 0; i < 20; ++i) {
            // Column i takes from i - 1 and i, the edge sample repeated at i = 0.
            const std::size_t left = i == 0 ? 0 : i - 1;
            const double c = i == 0 ? 0.5 : 1.0;
            for (std::size_t channel = 0; channel < 3; ++channel) {
                const auto expected =
                    static_cast<float>(0.5 * static_cast<double>(pixels.at(left, j, channel)) +
                                       0.5 * static_cast<double>(pixels.at(i, j, channel)));
                mismatches += bits(moved.pixels()->at(i, j, channel)) != bits(expected) ? 1U : 0U;
            }
            const double weight = 0.5 * static_cast<double>(mask.at(left, j)) +
                                  0.5 * static_cast<double>(mask.at(i, j));
            mismatches +=
                bits(moved.mask()->at(i, j)) != bits(static_cast<float>(weight * c)) ? 1U : 0U;
        }
    }
    CHECK(mismatches == 0);
    CHECK(half.document.history().back().description == "Move the layer 'Stars' by (0.5, 0)");
}

TEST_CASE("the bottom layer turns black where it no longer covers", "[document][transform]") {
    const Image image = finite_image(16, 12, 3, 4);
    Document document(image);
    const LayerId bottom = document.active_layer();
    document.transform_layer(bottom, LayerTransform::translation(-4.0, 2.0));
    CHECK_FALSE(document.layer(bottom).mask());
    check_copied(image, *document.layer(bottom).pixels(),
                 [](long long i, long long j) { return std::pair{i + 4, j - 2}; });

    // A move by a fraction: the edge pixels are mixed with black by their coverage.
    Document half(image);
    half.transform_layer(half.active_layer(), LayerTransform::translation(0.0, 0.25),
                         Interpolation::bilinear);
    const Image& moved = *half.layer(half.active_layer()).pixels();
    CHECK_FALSE(half.layer(half.active_layer()).mask());
    for (std::size_t channel = 0; channel < 3; ++channel) {
        for (std::size_t i = 0; i < 16; ++i) {
            // Row 0 is covered from 0.25 to 1; its source point lies at the edge's centre.
            const double edge = static_cast<double>(image.at(i, 0, channel));
            CHECK(bits(moved.at(i, 0, channel)) == bits(static_cast<float>(edge * 0.75)));
            // Row 5 takes 0.25 of row 4 and 0.75 of row 5.
            const auto inner =
                static_cast<float>(0.25 * static_cast<double>(image.at(i, 4, channel)) +
                                   0.75 * static_cast<double>(image.at(i, 5, channel)));
            CHECK(bits(moved.at(i, 5, channel)) == bits(inner));
        }
    }

    // With a mask the bottom layer is treated as the others: its mask is moved and cut.
    Document masked(image);
    const LayerId layer = masked.active_layer();
    masked.set_layer_mask(layer, filled(16, 12, 1, 1.0F));
    masked.transform_layer(layer, LayerTransform::translation(3.0, 0.0));
    CHECK(masked.layer(layer).mask()->at(2, 5) == 0.0F);
    CHECK(masked.layer(layer).mask()->at(3, 5) == 1.0F);
    CHECK(masked.layer(layer).pixels()->at(2, 5, 1) == 0.0F);
}

TEST_CASE("adjustment layers move their mask, and need one", "[document][transform]") {
    const Image image = finite_image(14, 10, 3, 8);
    Document document(image);
    starbench::test::OffsetProcess offset;
    const LayerId adjustment =
        document.add_adjustment_layer(offset, offset.with_offset(0.1), "Curves", 1);
    refused(
        document,
        [&] { document.transform_layer(adjustment, LayerTransform::translation(1.0, 0.0)); },
        "adjustment layer without a mask");
    const Image mask = mask_image(14, 10, 3);
    document.set_layer_mask(adjustment, mask);
    document.transform_layer(adjustment, LayerTransform::translation(2.0, 1.0));
    check_copied(mask, *document.layer(adjustment).mask(),
                 [](long long i, long long j) { return std::pair{i - 2, j - 1}; });
    CHECK(document.layer(adjustment).pixels() == nullptr);
    CHECK(document.history().back().target == Target{adjustment, TargetPart::mask});
    CHECK(document.history().back().description == "Move the layer 'Curves' by (2, 1)");
}

TEST_CASE("bicubic and Lanczos-3 do not ring below or above their samples",
          "[document][transform]") {
    // A sharp star of one pixel on a flat background: the negative lobes would put a dark ring
    // below the background around it.
    Image star = filled(40, 40, 1, 0.1F);
    star.at(20, 20) = 1.0F;
    star.at(21, 20) = 0.8F;
    for (const Interpolation interpolation : {Interpolation::bicubic, Interpolation::lanczos3}) {
        for (const LayerTransform& transform :
             {LayerTransform::translation(0.5, 0.5), LayerTransform::translation(0.3, -0.6),
              LayerTransform::rotation_by(33.0), [] {
                  LayerTransform scaled;
                  scaled.scale_x = 1.7;
                  scaled.scale_y = 0.6;
                  return scaled;
              }()}) {
            INFO(starbench::interpolation_identifier(interpolation));
            Document document(star);
            const LayerId layer = document.active_layer();
            document.transform_layer(layer, transform, interpolation);
            const Image& result = *document.layer(layer).pixels();
            float lowest = 1.0F;
            float highest = 0.0F;
            for (std::size_t y = 8; y < 32; ++y) {
                for (std::size_t x = 8; x < 32; ++x) {
                    lowest = std::min(lowest, result.at(x, y));
                    highest = std::max(highest, result.at(x, y));
                }
            }
            CHECK(lowest >= 0.1F);
            CHECK(highest <= 1.0F);
            CHECK(highest > 0.1F);
        }
    }
}

TEST_CASE("scaling down filters the area instead of skipping samples", "[document][transform]") {
    // A checkerboard of single pixels: skipping every other sample gives all 0 or all 1, an
    // area filter the mean, 0.5.
    Image board(64, 64, 1);
    for (std::size_t y = 0; y < 64; ++y) {
        for (std::size_t x = 0; x < 64; ++x) {
            board.at(x, y) = (x + y) % 2 == 0 ? 1.0F : 0.0F;
        }
    }
    LayerTransform half;
    half.scale_x = 0.5;
    half.scale_y = 0.5;
    for (const Interpolation interpolation :
         {Interpolation::bilinear, Interpolation::bicubic, Interpolation::lanczos3}) {
        INFO(starbench::interpolation_identifier(interpolation));
        Document document(board);
        document.transform_layer(document.active_layer(), half, interpolation);
        const Image& result = *document.layer(document.active_layer()).pixels();
        // The layer now covers 16 to 48 in both directions; look inside, away from its edge.
        for (std::size_t y = 22; y < 42; ++y) {
            for (std::size_t x = 22; x < 42; ++x) {
                CHECK(std::abs(result.at(x, y) - 0.5F) < 0.02F);
            }
        }
    }
    // Nearest takes samples without filtering, which aliases (as the header says).
    Document nearest(board);
    nearest.transform_layer(nearest.active_layer(), half, Interpolation::nearest);
    const Image& sampled = *nearest.layer(nearest.active_layer()).pixels();
    CHECK((sampled.at(30, 30) == 0.0F || sampled.at(30, 30) == 1.0F));
}

TEST_CASE("a star keeps its flux when moved by fractions and rotated", "[document][transform]") {
    constexpr double background = 0.05;
    constexpr double cx = 40.3;
    constexpr double cy = 37.6;
    const Image star = star_image(80, 80, cx, cy, 1.6, 0.9, background);
    const double original = flux(star, cx, cy, 12, background);
    REQUIRE(original > 10.0);
    struct Case {
        const char* name;
        LayerTransform transform;
    };
    LayerTransform turned = LayerTransform::rotation_by(17.0);
    turned.pivot = ShapePoint{33.2, 45.9};
    LayerTransform moved_and_turned = LayerTransform::rotation_by(-61.5);
    moved_and_turned.dx = 2.37;
    moved_and_turned.dy = -1.81;
    const Case cases[] = {{"moved by (0.5, 0.5)", LayerTransform::translation(0.5, 0.5)},
                          {"moved by (0.3, -0.7)", LayerTransform::translation(0.3, -0.7)},
                          {"rotated by 17 degrees", turned},
                          {"moved and rotated", moved_and_turned}};
    for (const Interpolation interpolation :
         {Interpolation::bilinear, Interpolation::bicubic, Interpolation::lanczos3}) {
        for (const Case& c : cases) {
            INFO(starbench::interpolation_identifier(interpolation) << ", " << c.name);
            Document document(star);
            document.transform_layer(document.active_layer(), c.transform, interpolation);
            const ShapePoint centre = starbench::transform_point(c.transform, {cx, cy}, 80, 80);
            const double moved = flux(*document.layer(document.active_layer()).pixels(), centre.x,
                                      centre.y, 12, background);
            // Measured: within 0.06 %; the clamp adds a little where a ring would be.
            CHECK(std::abs(moved - original) <= 0.005 * original);
        }
    }
}

TEST_CASE("a transform followed by its inverse gives back the picture", "[document][transform]") {
    const Image picture = smooth_image(100, 80);
    LayerTransform there = LayerTransform::translation(0.37, -0.81);
    LayerTransform back = LayerTransform::translation(-0.37, 0.81);
    LayerTransform turn = LayerTransform::rotation_by(23.0);
    LayerTransform unturn = LayerTransform::rotation_by(-23.0);
    LayerTransform grow;
    grow.scale_x = 2.0;
    grow.scale_y = 2.0;
    LayerTransform shrink;
    shrink.scale_x = 0.5;
    shrink.scale_y = 0.5;
    const struct {
        const char* name;
        LayerTransform first;
        LayerTransform second;
        std::size_t margin;
    } pairs[] = {{"a move by fractions", there, back, 4},
                 {"a rotation", turn, unturn, 24},
                 {"a scale up and down", grow, shrink, 30}};
    for (const Interpolation interpolation :
         {Interpolation::bilinear, Interpolation::bicubic, Interpolation::lanczos3}) {
        // The picture varies by about 0.6 over the image. Measured largest differences: up to
        // 0.006 for bilinear and 0.0023 for the others, from the smoothing of the kernels.
        const double bound = interpolation == Interpolation::bilinear ? 0.012 : 0.004;
        for (const auto& pair : pairs) {
            INFO(starbench::interpolation_identifier(interpolation) << ", " << pair.name);
            Document document(picture);
            const LayerId layer = document.active_layer();
            document.transform_layer(layer, pair.first, interpolation);
            document.transform_layer(layer, pair.second, interpolation);
            CHECK(interior_difference(*document.layer(layer).pixels(), picture, pair.margin) <=
                  bound);
        }
    }
}

TEST_CASE("NaN and infinities spread as far as the kernel reaches", "[document][transform]") {
    Image image = filled(20, 9, 1, 0.5F);
    image.at(10, 4) = std::numeric_limits<float>::quiet_NaN();
    const auto moved = [&](const Image& source, Interpolation interpolation) {
        Document document(source);
        document.transform_layer(document.active_layer(), LayerTransform::translation(0.5, 0.0),
                                 interpolation);
        return *document.layer(document.active_layer()).pixels();
    };
    const auto non_finite_columns = [](const Image& result, std::size_t row) {
        std::vector<std::size_t> columns;
        for (std::size_t x = 0; x < result.width(); ++x) {
            if (!std::isfinite(result.at(x, row))) {
                columns.push_back(x);
            }
        }
        return columns;
    };
    // Column i takes from around i - 0.5: bilinear from i - 1 and i, Lanczos-3 from i - 3 to
    // i + 2.
    const Image bilinear = moved(image, Interpolation::bilinear);
    CHECK(non_finite_columns(bilinear, 4) == std::vector<std::size_t>{10, 11});
    CHECK(std::isnan(bilinear.at(10, 4)));
    CHECK(non_finite_columns(bilinear, 3).empty());
    const Image lanczos = moved(image, Interpolation::lanczos3);
    CHECK(non_finite_columns(lanczos, 4) == std::vector<std::size_t>{8, 9, 10, 11, 12, 13});
    CHECK(non_finite_columns(lanczos, 5).empty());
    // Nearest copies it: column i takes the pixel that contains the source point i.0, pixel i.
    const Image nearest = moved(image, Interpolation::nearest);
    CHECK(non_finite_columns(nearest, 4).size() == 1);

    // Infinities of one sign stay that infinity; both signs give NaN.
    Image infinite = filled(20, 9, 1, 0.5F);
    infinite.at(5, 4) = std::numeric_limits<float>::infinity();
    infinite.at(14, 4) = std::numeric_limits<float>::infinity();
    infinite.at(15, 4) = -std::numeric_limits<float>::infinity();
    const Image spread = moved(infinite, Interpolation::bicubic);
    CHECK(spread.at(5, 4) == std::numeric_limits<float>::infinity());
    CHECK(spread.at(6, 4) == std::numeric_limits<float>::infinity());
    CHECK(std::isnan(spread.at(15, 4)));
    CHECK(std::isfinite(spread.at(5, 3)));
}

TEST_CASE("transforms that cannot be applied are refused and change nothing",
          "[document][transform]") {
    TwoLayers layers = two_layers(finite_image(10, 8, 3, 1), finite_image(10, 8, 3, 2));
    Document& document = layers.document;
    const auto before = starbench::test::snapshot(document);
    const auto apply = [&](const LayerTransform& transform) {
        return [&document, &layers, transform] { document.transform_layer(layers.top, transform); };
    };
    LayerTransform transform;
    transform.scale_x = 0.0;
    refused(document, apply(transform), "scale of the width is 0 %");
    transform.scale_x = 200.0;
    refused(document, apply(transform), "from 1 % to 10000 %");
    transform = LayerTransform::translation(std::numeric_limits<double>::quiet_NaN(), 0.0);
    refused(document, apply(transform), "horizontal move");
    transform = LayerTransform::rotation_by(std::numeric_limits<double>::infinity());
    refused(document, apply(transform), "rotation");
    transform = LayerTransform::translation(0.0, 0.0);
    transform.pivot = ShapePoint{2e9, 0.0};
    refused(document, apply(transform), "pivot");
    refused(document, apply(LayerTransform::translation(1e9, 0.0)), "too far");
    refused(
        document,
        [&] {
            document.transform_layer(layers.top, LayerTransform::translation(1.0, 0.0),
                                     static_cast<Interpolation>(17));
        },
        "interpolation");
    refused(
        document,
        [&] { document.transform_layer(LayerId{999}, LayerTransform::translation(1.0, 0.0)); }, "");
    // A transform that moves nothing records nothing.
    CHECK_FALSE(document.transform_layer(layers.top, LayerTransform::rotation_by(360.0)));
    CHECK(document.history().size() == 1);
    CHECK(starbench::test::same_state(before, starbench::test::snapshot(document)));
    CHECK(starbench::layer_transform_problem(LayerTransform::translation(1e9, -1e9)) ==
          std::nullopt);
}

TEST_CASE("descriptions say what the transform did", "[document][transform]") {
    const auto describe = [](const LayerTransform& transform) {
        return starbench::layer_transform_description(transform, "'Stars'");
    };
    CHECK(describe(LayerTransform::translation(12.0, -40.0)) ==
          "Move the layer 'Stars' by (12, -40)");
    CHECK(describe(LayerTransform::flip(true)) == "Flip the layer 'Stars' horizontally");
    CHECK(describe(LayerTransform::flip(false)) == "Flip the layer 'Stars' vertically");
    CHECK(describe(LayerTransform::rotation_by(90.0)) ==
          "Rotate the layer 'Stars' by 90\xC2\xB0 clockwise");
    CHECK(describe(LayerTransform::rotation_by(270.0)) ==
          "Rotate the layer 'Stars' by 90\xC2\xB0 anticlockwise");
    CHECK(describe(LayerTransform::rotation_by(-180.0)) ==
          "Rotate the layer 'Stars' by 180\xC2\xB0");
    LayerTransform transform = LayerTransform::rotation_by(12.5);
    transform.scale_x = 0.5;
    transform.scale_y = 0.5;
    transform.dx = 3.5;
    CHECK(describe(transform) ==
          "Transform the layer 'Stars' (scale 50 %, rotation 12.5\xC2\xB0, moved by (3.5, 0))");
    transform = LayerTransform{};
    transform.scale_x = -0.5;
    transform.scale_y = 0.8;
    CHECK(describe(transform) ==
          "Transform the layer 'Stars' (width 50 %, height 80 %, flipped horizontally)");
}

TEST_CASE("the selection does not limit a transform", "[document][transform]") {
    const Image top = finite_image(30, 20, 3, 5);
    const auto transformed = [&](bool select) {
        TwoLayers layers = two_layers(finite_image(30, 20, 3, 4), top);
        if (select) {
            layers.document.select_shape(SelectionShape::rectangle(3.0, 3.0, 12.0, 9.0), 0.0,
                                         SelectionCombination::replace);
        }
        LayerTransform transform = LayerTransform::rotation_by(21.0);
        transform.dx = 1.5;
        layers.document.transform_layer(layers.top, transform);
        return layers.document.layer(layers.top);
    };
    const auto plain = transformed(false);
    const auto selected = transformed(true);
    CHECK(identical(*plain.pixels(), *selected.pixels()));
    CHECK(identical(*plain.mask(), *selected.mask()));
}

TEST_CASE("transforms are steps that undo and redo restore exactly", "[document][transform]") {
    TwoLayers layers = two_layers(special_image(25, 19, 3, 1), special_image(25, 19, 3, 2));
    Document& document = layers.document;
    const auto start = starbench::test::snapshot(document);
    LayerTransform transform = LayerTransform::rotation_by(-14.0);
    transform.scale_x = 0.8;
    transform.dy = 2.25;
    document.transform_layer(layers.top, transform, Interpolation::bicubic);
    const auto first = starbench::test::snapshot(document);
    REQUIRE(document.layer(layers.top).mask());
    document.transform_layer(layers.top, LayerTransform::flip(true));
    const auto second = starbench::test::snapshot(document);
    document.transform_layer(layers.bottom, LayerTransform::translation(-3.0, 0.0));
    const auto third = starbench::test::snapshot(document);
    // The layer added at the start, and the three transforms.
    CHECK(document.history().size() == 4);

    document.undo();
    CHECK(starbench::test::same_state(starbench::test::snapshot(document), second));
    document.undo();
    CHECK(starbench::test::same_state(starbench::test::snapshot(document), first));
    document.undo();
    CHECK(starbench::test::same_state(starbench::test::snapshot(document), start));
    CHECK_FALSE(document.layer(layers.top).mask());
    document.redo();
    document.redo();
    document.redo();
    CHECK(starbench::test::same_state(starbench::test::snapshot(document), third));
}

TEST_CASE("transforms do not depend on the number of threads", "[document][transform]") {
    ExecutionContext one;
    one.thread_limit = 1;
    ExecutionContext three;
    three.thread_limit = 3;
    LayerTransform transform = LayerTransform::rotation_by(31.7);
    transform.scale_x = 0.63;
    transform.scale_y = 1.4;
    transform.dx = -2.2;
    const auto apply = [&](const ExecutionContext& context, Interpolation interpolation) {
        TwoLayers layers = two_layers(special_image(61, 47, 3, 1), special_image(61, 47, 3, 2));
        layers.document.set_layer_mask(layers.top, mask_image(61, 47, 3));
        layers.document.transform_layer(layers.top, transform, interpolation, context);
        return layers.document.layer(layers.top);
    };
    for (const Interpolation interpolation : every_interpolation) {
        INFO(starbench::interpolation_identifier(interpolation));
        const auto single = apply(one, interpolation);
        for (const ExecutionContext& context : {three, ExecutionContext{}}) {
            const auto other = apply(context, interpolation);
            CHECK(identical(*single.pixels(), *other.pixels()));
            CHECK(identical(*single.mask(), *other.mask()));
        }
    }
}

TEST_CASE("a transform reports progress and can be cancelled", "[document][transform]") {
    TwoLayers layers = two_layers(finite_image(200, 150, 3, 1), finite_image(200, 150, 3, 2));
    Document& document = layers.document;
    const auto before = starbench::test::snapshot(document);
    std::atomic<bool> cancel{true};
    ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    CHECK_THROWS_AS(document.transform_layer(layers.top, LayerTransform::rotation_by(10.0),
                                             Interpolation::lanczos3, cancelled),
                    ProcessCancelled);
    CHECK(document.history().size() == 1);
    CHECK(starbench::test::same_state(before, starbench::test::snapshot(document)));

    // Cancelled while it runs, after the first report.
    std::atomic<bool> stop{false};
    ExecutionContext running;
    running.cancel = &stop;
    running.thread_limit = 1;
    running.progress = [&stop](double fraction) {
        if (fraction > 0.3) {
            stop = true;
        }
    };
    CHECK_THROWS_AS(document.transform_layer(layers.top, LayerTransform::rotation_by(10.0),
                                             Interpolation::lanczos3, running),
                    ProcessCancelled);
    CHECK(starbench::test::same_state(before, starbench::test::snapshot(document)));

    std::vector<double> reports;
    ExecutionContext reporting;
    reporting.progress = [&reports](double fraction) { reports.push_back(fraction); };
    document.transform_layer(layers.top, LayerTransform::rotation_by(10.0), Interpolation::lanczos3,
                             reporting);
    REQUIRE_FALSE(reports.empty());
    CHECK(std::is_sorted(reports.begin(), reports.end()));
    CHECK(reports.back() == 1.0);
}

TEST_CASE("transforms of an image of 6000 x 4000 pixels take seconds at most",
          "[document][transform]") {
    HistorySettings settings;
    settings.memory_budget = std::size_t{1} << 40U;
    const HistoryStorage storage(settings);
    Document document(Image(6000, 4000, 3), storage);
    const LayerId bottom = document.active_layer();
    const LayerId top = document.add_pixel_layer(Image(6000, 4000, 3), "Stars", 1);
    LayerTransform turned = LayerTransform::rotation_by(12.5);
    turned.scale_x = 0.9;
    turned.scale_y = 0.9;
    turned.dx = 3.5;
    LayerTransform halved;
    halved.scale_x = 0.5;
    halved.scale_y = 0.5;
    const struct {
        const char* name;
        LayerId layer;
        LayerTransform transform;
        Interpolation interpolation;
    } runs[] = {
        {"a move by whole pixels", top, LayerTransform::translation(120.0, -45.0),
         Interpolation::lanczos3},
        {"a flip of the bottom layer", bottom, LayerTransform::flip(true), Interpolation::lanczos3},
        {"a bilinear move by half a pixel", top, LayerTransform::translation(0.5, 0.5),
         Interpolation::bilinear},
        {"a Lanczos-3 rotation by 12.5 degrees at 90 %", top, turned, Interpolation::lanczos3},
        {"a bicubic rotation by 12.5 degrees at 90 %", top, turned, Interpolation::bicubic},
        {"a Lanczos-3 scale to 50 %", top, halved, Interpolation::lanczos3},
    };
    for (const auto& run : runs) {
        const auto start = std::chrono::steady_clock::now();
        const bool moved = document.transform_layer(run.layer, run.transform, run.interpolation);
        const double seconds = seconds_since(start);
        WARN(run.name << " on 6000 x 4000 RGB pixels: " << seconds << " s");
        CHECK(moved);
        CHECK(seconds < time_limit);
    }
}
