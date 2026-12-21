// SPDX-License-Identifier: GPL-3.0-or-later

// invert. The expectations follow from the definition at the top of
// engine/src/processes/invert.cpp: every sample v becomes the float nearest to 1 - v, computed
// here in double precision; inverting twice gives v back bit for bit where 1 - v is a float
// (v from 0.5 to 2, and the multiples of 2^-24 from 0 to 1) and within 2^-25 for the other
// values from 0 to 0.5. The selection and the mask are the document's business: the tests apply
// Invert through Document::apply, as every program does, and compare with the mixing rule.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <string>
#include <vector>

using starbench::Document;
using starbench::Image;
using starbench::LayerId;
using starbench::Process;
using starbench::StepKind;
using starbench::Target;
using starbench::TargetPart;
using starbench::test::identical;

namespace {

const Process& invert() {
    const Process* process = starbench::find_process("invert");
    REQUIRE(process != nullptr);
    return *process;
}

Image inverted(Image image) {
    invert().apply(image, invert().default_parameters());
    return image;
}

/// The samples as one row of a mono image.
Image row_of(const std::vector<float>& samples) {
    Image image(samples.size(), 1, 1);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        image.at(i, 0, 0) = samples[i];
    }
    return image;
}

std::uint32_t bits(float value) { return std::bit_cast<std::uint32_t>(value); }

/// The definition: the float nearest to 1 - v, NaN for NaN.
float expected_inverse(float v) { return static_cast<float>(1.0 - static_cast<double>(v)); }

/// A float from the portable bits of mt19937 whose bits lie from low to high.
float float_between(std::mt19937& generator, float low, float high) {
    const std::uint32_t from = bits(low);
    const std::uint32_t span = bits(high) - from + 1U;
    return std::bit_cast<float>(from + static_cast<std::uint32_t>(generator()) % span);
}

/// Whether the samples of the images are the same, bit for bit; the metadata of a layer's pixels
/// is the document's, kept apart.
bool same_samples(const Image& a, Image b) {
    b.metadata() = a.metadata();
    return identical(a, b);
}

constexpr float infinite = std::numeric_limits<float>::infinity();
constexpr float largest = std::numeric_limits<float>::max();

} // namespace

TEST_CASE("invert declares no parameters and a result that is not linear", "[invert]") {
    const auto& declaration = invert().declaration();
    CHECK(declaration.label == "Invert");
    CHECK(declaration.parameters.empty());
    CHECK(declaration.keeps_size);
    CHECK(declaration.pointwise);
    CHECK(declaration.repeatable);
    CHECK_FALSE(declaration.makes_selection);
    CHECK(declaration.external_tool.empty());
    // An inverted linear image falls where the light rises: it counts as stretched.
    CHECK_FALSE(declaration.keeps_linearity);
    REQUIRE(declaration.gpu.has_value());
    CHECK(declaration.gpu->tolerance == 0.0);
    CHECK_FALSE(declaration.fast_gpu.has_value());
    CHECK(declaration.description.find("mask") != std::string::npos);
    CHECK(declaration.description.find("mono image") != std::string::npos);
    CHECK_FALSE(invert().check(invert().default_parameters()).has_value());
}

TEST_CASE("invert maps v to 1 - v without clipping", "[invert]") {
    const std::vector<float> samples{0.0F,  1.0F,    0.25F,    0.75F,     0.5F,       1.25F,
                                     -0.5F, 2.0F,    3.0F,     -2.0F,     1e-10F,     0.1F,
                                     0.3F,  largest, -largest, 0x1p-149F, -0x1p-149F, 100.5F};
    const Image result = inverted(row_of(samples));
    for (std::size_t i = 0; i < samples.size(); ++i) {
        CAPTURE(samples[i]);
        CHECK(bits(result.at(i, 0, 0)) == bits(expected_inverse(samples[i])));
    }
    // Exact values, as the user sees them.
    CHECK(result.at(0, 0, 0) == 1.0F);
    CHECK(bits(result.at(1, 0, 0)) == bits(0.0F));
    CHECK(result.at(2, 0, 0) == 0.75F);
    CHECK(result.at(3, 0, 0) == 0.25F);
    CHECK(result.at(4, 0, 0) == 0.5F);
    CHECK(result.at(5, 0, 0) == -0.25F);
    CHECK(result.at(6, 0, 0) == 1.5F);
    CHECK(result.at(7, 0, 0) == -1.0F);
    CHECK(result.at(8, 0, 0) == -2.0F);
    CHECK(result.at(9, 0, 0) == 3.0F);
    // Below the last step of a float under 1, the difference rounds to 1.
    CHECK(result.at(10, 0, 0) == 1.0F);
    CHECK(result.at(12, 0, 0) == 0.7F);
    // The largest floats stay finite: their difference to 1 rounds back to them.
    CHECK(result.at(13, 0, 0) == -largest);
    CHECK(result.at(14, 0, 0) == largest);
}

TEST_CASE("invert keeps NaN and turns the sign of infinities", "[invert]") {
    const std::vector<float> samples{std::numeric_limits<float>::quiet_NaN(),
                                     std::bit_cast<float>(0xFFC00001U),
                                     std::bit_cast<float>(0x7F800001U),
                                     infinite,
                                     -infinite,
                                     -0.0F};
    const Image result = inverted(row_of(samples));
    CHECK(std::isnan(result.at(0, 0, 0)));
    CHECK(std::isnan(result.at(1, 0, 0)));
    CHECK(std::isnan(result.at(2, 0, 0)));
    CHECK(result.at(3, 0, 0) == -infinite);
    CHECK(result.at(4, 0, 0) == infinite);
    CHECK(result.at(5, 0, 0) == 1.0F);
}

TEST_CASE("inverting twice gives the samples back where 1 - v is a float", "[invert]") {
    std::mt19937 generator(17);
    std::vector<float> exact;
    // Every float from 0.5 to 2 has an exact difference to 1.
    for (int i = 0; i < 200000; ++i) {
        exact.push_back(float_between(generator, 0.5F, 2.0F));
    }
    // So has every multiple of 2^-24 from 0 to 1, such as the values of 8-bit samples scaled by
    // a power of two and the ends 0 and 1.
    for (int i = 0; i < 200000; ++i) {
        const auto k = static_cast<std::uint32_t>(generator()) % ((1U << 24U) + 1U);
        exact.push_back(static_cast<float>(k) * 0x1p-24F);
    }
    exact.insert(exact.end(), {0.0F, 1.0F, 0.5F, 2.0F, 0x1p-24F, 1.0F - 0x1p-24F});
    const Image original = row_of(exact);
    const Image once = inverted(original);
    for (std::size_t i = 0; i < exact.size(); ++i) {
        // The first difference is already exact.
        REQUIRE(static_cast<double>(once.at(i, 0, 0)) == 1.0 - static_cast<double>(exact[i]));
    }
    CHECK(identical(inverted(once), original));

    // A value below 0.5 has finer steps than its inverse: it comes back within half a step of
    // the inverse, 2^-25, and the second difference is exact.
    std::vector<float> fine;
    for (int i = 0; i < 200000; ++i) {
        fine.push_back(float_between(generator, 0x1p-149F, std::nextafter(0.5F, 0.0F)));
    }
    const Image fine_once = inverted(row_of(fine));
    const Image fine_twice = inverted(fine_once);
    std::size_t changed = 0;
    for (std::size_t i = 0; i < fine.size(); ++i) {
        const double back = static_cast<double>(fine_twice.at(i, 0, 0));
        REQUIRE(back == 1.0 - static_cast<double>(fine_once.at(i, 0, 0)));
        REQUIRE(std::abs(back - static_cast<double>(fine[i])) <= 0x1p-25);
        changed += back != static_cast<double>(fine[i]) ? 1U : 0U;
    }
    // Most such values do change: the rule is no accident of the values tried.
    CHECK(changed > fine.size() / 2);

    // -0 comes back as +0.
    CHECK(bits(inverted(inverted(row_of({-0.0F}))).at(0, 0, 0)) == bits(0.0F));
}

TEST_CASE("invert acts on every channel and keeps the metadata", "[invert]") {
    for (const std::size_t channels :
         {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}, std::size_t{5}}) {
        CAPTURE(channels);
        Image image = starbench::test::varied_image(23, 17, channels, 3);
        starbench::test::add_special_values(image, 3);
        const Image result = inverted(image);
        REQUIRE(result.width() == image.width());
        REQUIRE(result.height() == image.height());
        REQUIRE(result.channels() == channels);
        CHECK(result.metadata() == image.metadata());
        for (std::size_t i = 0; i < image.sample_count(); ++i) {
            const float v = image.samples()[i];
            CAPTURE(i, v);
            if (std::isnan(v)) {
                REQUIRE(std::isnan(result.samples()[i]));
            } else {
                REQUIRE(bits(result.samples()[i]) == bits(expected_inverse(v)));
            }
        }
    }
}

TEST_CASE("invert acts through the selection of a document", "[invert][document]") {
    const std::size_t width = 29;
    const std::size_t height = 13;
    Image image = starbench::test::varied_image(width, height, 3, 5);
    starbench::test::add_special_values(image, 5);
    const Image weights = starbench::test::weight_image(width, height, 6);
    const Image all_inverted = inverted(image);

    Document document(image);
    document.set_selection(weights);
    document.apply(invert(), invert().default_parameters());
    CHECK(document.history().back().kind == StepKind::process);
    CHECK(document.history().back().target ==
          Target{document.layer_at(0).id(), TargetPart::pixels});
    const Image& result = *document.layer_at(0).pixels();
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < weights.sample_count(); ++i) {
            const auto w = static_cast<double>(weights.samples()[i]);
            const float expected =
                starbench::test::reference_mix(image.plane(c)[i], all_inverted.plane(c)[i], w);
            CAPTURE(c, i, w);
            REQUIRE(bits(result.plane(c)[i]) == bits(expected));
        }
    }
    // One step, which undo takes back.
    document.undo();
    CHECK(same_samples(*document.layer_at(0).pixels(), image));
}

TEST_CASE("invert acts on the mask of the active layer when the mask is chosen",
          "[invert][document]") {
    const std::size_t width = 31;
    const std::size_t height = 11;
    const Image image = starbench::test::varied_image(width, height, 3, 7);
    const Image mask = starbench::test::weight_image(width, height, 8);
    Document document(image);
    const LayerId layer = document.layer_at(0).id();
    document.set_layer_mask(layer, mask);
    document.set_active_layer(layer, true);
    REQUIRE(document.mask_selected());

    document.apply(invert(), invert().default_parameters());
    CHECK(document.history().back().kind == StepKind::process);
    CHECK(document.history().back().target == Target{layer, TargetPart::mask});
    // The pixels stay; the mask is inverted as pixels are, and its weights stay within 0 to 1.
    CHECK(same_samples(*document.layer_at(0).pixels(), image));
    const Image& inverted_mask = *document.layer(layer).mask();
    for (std::size_t i = 0; i < mask.sample_count(); ++i) {
        const float v = mask.samples()[i];
        CAPTURE(i, v);
        REQUIRE(bits(inverted_mask.samples()[i]) == bits(expected_inverse(v)));
        REQUIRE(inverted_mask.samples()[i] >= 0.0F);
        REQUIRE(inverted_mask.samples()[i] <= 1.0F);
    }

    // Through a selection, the mask is mixed by the selection's weights like any target.
    document.undo();
    const Image weights = starbench::test::weight_image(width, height, 9);
    document.set_selection(weights);
    document.apply(invert(), invert().default_parameters());
    const Image& mixed = *document.layer(layer).mask();
    for (std::size_t i = 0; i < mask.sample_count(); ++i) {
        const float expected =
            starbench::test::reference_mix(mask.samples()[i], expected_inverse(mask.samples()[i]),
                                           static_cast<double>(weights.samples()[i]));
        CAPTURE(i);
        REQUIRE(bits(mixed.samples()[i]) == bits(expected));
    }
}
