// SPDX-License-Identifier: GPL-3.0-or-later

// Mask images (starbench/mask_image.h): the selection a process would make as a grey image, bit
// for bit the weights Document::select gives, with any selection there is left alone; the
// selection a document has as a grey image, also feathered, combined, inverted and switched off;
// their headers; and that attaching them again (as a layer's mask, as the selection) gives back
// what they hold.

#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/mask_image.h>
#include <starbench/process.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <cstddef>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::Document;
using starbench::DocumentError;
using starbench::HeaderKeyword;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;
using starbench::SelectionCombination;
using starbench::SelectionShape;

namespace {

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

/// A sky with a slope of light and a few Gaussian stars, with an OBJECT keyword.
Image field(std::size_t channels) {
    constexpr std::size_t width = 64;
    constexpr std::size_t height = 48;
    Image image(width, height, channels);
    const double sigma = 3.0 / 2.3548;
    for (std::size_t c = 0; c < channels; ++c) {
        auto plane = image.plane(c);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                double value = 0.05 + 0.2 * static_cast<double>(x) / width +
                               0.002 * static_cast<double>((x * 7 + y * 13) % 5);
                for (std::size_t star = 0; star < 5; ++star) {
                    const double dx = static_cast<double>(x) - static_cast<double>(9 + star * 11);
                    const double dy = static_cast<double>(y) - static_cast<double>(7 + star * 8);
                    value += (0.3 + 0.1 * static_cast<double>(star)) *
                             std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma));
                }
                plane[y * width + x] = static_cast<float>(value);
            }
        }
    }
    image.metadata().keywords.push_back({"OBJECT", std::string("M42"), ""});
    return image;
}

ParameterSet range(double lower, double upper) {
    ParameterSet parameters = process("brightness_selection").default_parameters();
    parameters.set("lower", lower);
    parameters.set("upper", upper);
    return parameters;
}

/// The samples of a one-channel image, as bits.
std::vector<float> samples(const Image& image) {
    REQUIRE(image.channels() == 1);
    const auto plane = image.plane(0);
    return {plane.begin(), plane.end()};
}

std::vector<std::string> history(const Image& image) {
    std::vector<std::string> entries;
    for (const HeaderKeyword& keyword : image.metadata().keywords) {
        if (keyword.name == "HISTORY") {
            entries.push_back(keyword.comment);
        }
    }
    return entries;
}

bool has_object(const Image& image) {
    for (const HeaderKeyword& keyword : image.metadata().keywords) {
        if (keyword.name == "OBJECT" &&
            keyword.value == starbench::HeaderValue{std::string("M42")}) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("mask image: the selection a process would make, bit for bit", "[mask_image]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        for (const char* identifier : {"brightness_selection", "star_selection"}) {
            const Process& selecting = process(identifier);
            const ParameterSet parameters = identifier == std::string("brightness_selection")
                                                ? range(0.2, 1.0)
                                                : selecting.default_parameters();
            Document document(field(channels));
            const Image mask =
                starbench::selection_mask_image(document, selecting, parameters, "M42");
            CHECK(mask.width() == document.width());
            CHECK(mask.height() == document.height());
            CHECK(mask.channels() == 1);
            // The document is as it was: no selection, no step.
            CHECK_FALSE(document.selection().has_value());
            CHECK(document.history().empty());

            Document selected(field(channels));
            selected.select(selecting, parameters, SelectionCombination::replace);
            REQUIRE(selected.selection().has_value());
            CHECK(samples(mask) == samples(*selected.selection()->image()));
            // White where it selects: the stars or the bright part are selected somewhere.
            float largest = 0.0F;
            for (const float value : samples(mask)) {
                CHECK(value >= 0.0F);
                CHECK(value <= 1.0F);
                largest = std::max(largest, value);
            }
            CHECK(largest == 1.0F);
        }
    }
}

TEST_CASE("mask image: a selection there is plays no part and stays", "[mask_image]") {
    const Process& selecting = process("brightness_selection");
    Document document(field(1));
    document.select_shape(SelectionShape::rectangle(0, 0, 20, 20), 0.0,
                          SelectionCombination::replace);
    document.invert_selection();
    const std::size_t steps = document.history().size();
    const Image before = *document.selection()->image();

    const Image mask = starbench::selection_mask_image(document, selecting, range(0.2, 1.0), "M42");
    CHECK(document.history().size() == steps);
    CHECK(samples(*document.selection()->image()) == samples(before));
    CHECK(document.selection()->inverted());

    // What "Replace the selection" gives, without the rectangle and not inverted.
    Document replaced(field(1));
    replaced.select(selecting, range(0.2, 1.0), SelectionCombination::replace);
    CHECK(samples(mask) == samples(*replaced.selection()->image()));
}

TEST_CASE("mask image: the header says where it came from", "[mask_image]") {
    const Process& selecting = process("brightness_selection");
    Document document(field(3));
    const Image mask =
        starbench::selection_mask_image(document, selecting, range(0.25, 1.0), "M42");
    CHECK(has_object(mask));
    const std::vector<std::string> entries = history(mask);
    REQUIRE(entries.size() == 2);
    CHECK(entries[0] == "Starbench brightness_selection: the selection of M42 as a mask image");
    CHECK_THAT(entries[1], ContainsSubstring("Starbench brightness_selection parameters: "));
    CHECK_THAT(entries[1], ContainsSubstring("lower=0.25"));
}

TEST_CASE("mask image: refusals", "[mask_image]") {
    Document document(field(1));
    CHECK_THROWS_MATCHES(
        starbench::selection_mask_image(document, process("gaussian_blur"),
                                        process("gaussian_blur").default_parameters(), "M42"),
        ProcessError, Catch::Matchers::MessageMatches(ContainsSubstring("no mask image")));
    CHECK_THROWS_MATCHES(starbench::selection_image(document, "M42"), DocumentError,
                         Catch::Matchers::MessageMatches(ContainsSubstring("has no selection")));
}

TEST_CASE("mask image: the selection a document has, as it acts", "[mask_image]") {
    Document document(field(1));
    // A rectangle, an ellipse added, feathered and grown: whatever made it.
    document.select_shape(SelectionShape::rectangle(4, 4, 30, 24), 0.0,
                          SelectionCombination::replace);
    document.select_shape(SelectionShape::ellipse(28, 10, 60, 40), 0.0, SelectionCombination::add);
    document.feather_selection(2.0);
    document.grow_selection(1.0);
    REQUIRE(document.selection().has_value());
    const std::size_t steps = document.history().size();

    Image image = starbench::selection_image(document, "M42");
    CHECK(document.history().size() == steps);
    CHECK(samples(image) == samples(*document.selection()->image()));
    CHECK(has_object(image));
    REQUIRE(history(image).size() == 1);
    CHECK(history(image)[0] == "Starbench: the selection of M42 as a mask image");

    // Taken as the selection of an image again, it selects what the selection selected.
    Document other(field(1));
    other.set_selection(starbench::grey_weights(image));
    CHECK(samples(*other.selection()->image()) == samples(*document.selection()->image()));

    // As a layer's mask, it is the mask bit for bit.
    other.set_layer_mask(other.active_layer(), starbench::grey_weights(image));
    CHECK(samples(*other.layer(other.active_layer()).mask()) == samples(image));

    // Inverted, the weights: 1 minus the samples.
    document.invert_selection();
    const Image inverted = starbench::selection_image(document, "M42");
    const std::vector<float> stored = samples(*document.selection()->image());
    const std::vector<float> weights = samples(inverted);
    for (std::size_t i = 0; i < stored.size(); ++i) {
        CHECK(weights[i] == static_cast<float>(1.0 - static_cast<double>(stored[i])));
    }
    CHECK(history(inverted)[0] == "Starbench: the selection of M42 as a mask image, inverted");

    // Switched off, the weights it would have.
    document.set_selection_enabled(false);
    const Image off = starbench::selection_image(document, "M42");
    CHECK(samples(off) == weights);
    CHECK(history(off)[0] ==
          "Starbench: the selection of M42 as a mask image, inverted (switched off there)");
}

TEST_CASE("mask image: combined selections of processes", "[mask_image]") {
    const Process& selecting = process("brightness_selection");
    Document document(field(1));
    document.select(selecting, range(0.2, 1.0), SelectionCombination::replace);
    document.select(process("star_selection"), process("star_selection").default_parameters(),
                    SelectionCombination::intersect);
    const Image image = starbench::selection_image(document, "M42");
    CHECK(samples(image) == samples(*document.selection()->image()));
}
