// SPDX-License-Identifier: GPL-3.0-or-later

// How a process may be previewed on a reduced copy of the image (ProcessDeclaration::
// reduced_preview, ParameterDeclaration::scaling): every process declares it, consistently with
// its other declarations; reduced_parameters scales the lengths, and largest_reduction keeps
// them long enough on the copy; and Document::reduced_copy gives
// a document whose render is the render of the original at the pixels it keeps.

#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <any>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using starbench::Document;
using starbench::Image;
using starbench::ParameterSet;
using starbench::PixelScaling;
using starbench::Process;
using starbench::ReducedPreview;

namespace {

/// The pixels of image at the columns and rows, as an image of their own.
Image picked(const Image& image, const std::vector<std::size_t>& columns,
             const std::vector<std::size_t>& rows) {
    Image result(columns.size(), rows.size(), image.channels());
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t v = 0; v < rows.size(); ++v) {
            for (std::size_t u = 0; u < columns.size(); ++u) {
                result.at(u, v, c) = image.at(columns[u], rows[v], c);
            }
        }
    }
    return result;
}

/// Weights from 0 to 1 that vary over the image.
Image weights(std::size_t width, std::size_t height, unsigned seed) {
    Image image = starbench::test::varied_image(width, height, 1, seed);
    for (float& sample : image.plane(0)) {
        sample = std::isfinite(sample) ? std::clamp(sample, 0.0F, 1.0F) : 0.5F;
    }
    image.metadata() = {};
    return image;
}

bool same_samples(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    for (std::size_t c = 0; c < a.channels(); ++c) {
        const auto x = a.plane(c);
        const auto y = b.plane(c);
        for (std::size_t i = 0; i < x.size(); ++i) {
            if (!(x[i] == y[i] || (std::isnan(x[i]) && std::isnan(y[i])))) {
                return false;
            }
        }
    }
    return true;
}

/// The parameters with every text that names an image (TextParameter::names_image) naming one.
ParameterSet with_images_named(ParameterSet parameters) {
    for (const auto& parameter : parameters.declaration().parameters) {
        const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind);
        if (text != nullptr && text->names_image && parameters.text(parameter.identifier).empty()) {
            parameters.set(parameter.identifier, std::string("image"));
        }
    }
    return parameters;
}

/// The sets that differ from the parameters in one choice (each other option) or one boolean.
std::vector<ParameterSet> one_changed(const ParameterSet& parameters) {
    std::vector<ParameterSet> sets;
    for (const auto& parameter : parameters.declaration().parameters) {
        if (const auto* choice = std::get_if<starbench::ChoiceParameter>(&parameter.kind)) {
            for (const auto& option : starbench::choice_options(*choice)) {
                ParameterSet changed = parameters;
                changed.set(parameter.identifier, option.identifier);
                sets.push_back(std::move(changed));
            }
        } else if (std::holds_alternative<starbench::BooleanParameter>(parameter.kind)) {
            ParameterSet changed = parameters;
            changed.set(parameter.identifier, !parameters.boolean(parameter.identifier));
            sets.push_back(std::move(changed));
        }
    }
    return sets;
}

/// For a process that reads other images and is scaled on a reduced copy: whether every set
/// that reads an image, among the defaults with the images named and the sets that differ from
/// them in one or two choices or booleans, is previewed at full size, and there is such a set.
bool sets_reading_images_are_full(const Process& process) {
    std::vector<ParameterSet> sets{with_images_named(process.default_parameters())};
    for (const ParameterSet& once : one_changed(sets.front())) {
        sets.push_back(once);
        for (const ParameterSet& twice : one_changed(once)) {
            sets.push_back(twice);
        }
    }
    std::size_t reading = 0;
    for (const ParameterSet& parameters : sets) {
        if (process.check(parameters) || !process.needs_images(parameters)) {
            continue;
        }
        ++reading;
        if (starbench::reduced_preview_with(parameters) != ReducedPreview::full) {
            return false;
        }
    }
    return reading > 0;
}

} // namespace

TEST_CASE("every process declares how it may be previewed on a reduced copy",
          "[process][reduced]") {
    for (const Process* process : starbench::all_processes()) {
        const auto& declaration = process->declaration();
        INFO(declaration.identifier);
        CHECK(declaration.reduced_preview != ReducedPreview::undeclared);
        // Exact on every k-th pixel is what pointwise means.
        CHECK((declaration.reduced_preview == ReducedPreview::exact) == declaration.pointwise);
        if (declaration.reduced_preview == ReducedPreview::scaled) {
            // Local, of the image alone, and of its size.
            CHECK(declaration.keeps_size);
            CHECK_FALSE(declaration.makes_selection);
            // Another image only where the process can do without (an adjustment layer without
            // images), and every set that reads one is previewed at full size.
            if (declaration.uses_images) {
                CHECK(declaration.layer_without_images);
                CHECK(sets_reading_images_are_full(*process));
            }
            CHECK_FALSE(declaration.uses_catalogue);
            CHECK(declaration.external_tool.empty());
        }
        for (const auto& parameter : declaration.parameters) {
            INFO(parameter.identifier);
            const bool number = std::holds_alternative<starbench::RealParameter>(parameter.kind) ||
                                std::holds_alternative<starbench::IntegerParameter>(parameter.kind);
            if (parameter.scaling != PixelScaling::none) {
                CHECK(number);
                CHECK(declaration.reduced_preview == ReducedPreview::scaled);
            }
            if (declaration.reduced_preview != ReducedPreview::scaled || !number) {
                continue;
            }
            // Every length in pixels of a process that scales scales with the pixels.
            const std::string unit =
                std::holds_alternative<starbench::RealParameter>(parameter.kind)
                    ? std::get<starbench::RealParameter>(parameter.kind).unit
                    : std::get<starbench::IntegerParameter>(parameter.kind).unit;
            CHECK((unit == "px") == (parameter.scaling == PixelScaling::length));
        }
    }
}

TEST_CASE("a process is exact on a reduced copy only while it is pointwise", "[process][reduced]") {
    for (const Process* process : starbench::all_processes()) {
        const ParameterSet parameters = process->default_parameters();
        const ReducedPreview with = starbench::reduced_preview_with(parameters);
        INFO(process->declaration().identifier);
        switch (process->declaration().reduced_preview) {
        case ReducedPreview::exact:
            CHECK(with == (starbench::pointwise_with(parameters) ? ReducedPreview::exact
                                                                 : ReducedPreview::full));
            break;
        case ReducedPreview::scaled: {
            const auto& full_with = process->declaration().previewed_full_with;
            CHECK(with == (full_with && full_with(parameters) ? ReducedPreview::full
                                                              : ReducedPreview::scaled));
            break;
        }
        default:
            CHECK(with == ReducedPreview::full);
            break;
        }
    }
}

TEST_CASE("reduced parameters divide the lengths and keep them in range", "[process][reduced]") {
    const Process* blur = starbench::find_process("gaussian_blur");
    REQUIRE(blur != nullptr);
    ParameterSet parameters = blur->default_parameters();
    parameters.set("radius", 6.0);
    CHECK(starbench::reduced_parameters(parameters, 1.0).real("radius") == 6.0);
    CHECK(starbench::reduced_parameters(parameters, 4.0).real("radius") == 1.5);
    // Below the least radius: the least.
    parameters.set("radius", 1.0);
    const auto* radius =
        std::get_if<starbench::RealParameter>(&blur->declaration().find_parameter("radius")->kind);
    REQUIRE(radius != nullptr);
    CHECK(starbench::reduced_parameters(parameters, 8.0).real("radius") == radius->minimum);

    const Process* sharpen = starbench::find_process("unsharp_mask");
    REQUIRE(sharpen != nullptr);
    ParameterSet sharpening = sharpen->default_parameters();
    sharpening.set("radius", 4.0);
    sharpening.set("amount", 0.7);
    const ParameterSet reduced = starbench::reduced_parameters(sharpening, 2.0);
    CHECK(reduced.real("radius") == 2.0);
    CHECK(reduced.real("amount") == 0.7);
    CHECK(reduced.real("threshold") == sharpening.real("threshold"));

    // A process that scales may say that some values have no counterpart on a reduced copy:
    // Dark Structure Enhancement with scales of one or two pixels.
    const Process* dark = starbench::find_process("dark_structure_enhancement");
    REQUIRE(dark != nullptr);
    ParameterSet structure = dark->default_parameters();
    CHECK(starbench::reduced_preview_with(structure) == ReducedPreview::scaled);
    structure.set("smallest_scale", std::int64_t{2});
    CHECK(starbench::reduced_preview_with(structure) == ReducedPreview::full);
    CHECK(starbench::reduced_parameters(structure, 2.0).integer("largest_scale") == 32);
}

TEST_CASE("the largest reduction keeps every length long enough on the copy",
          "[process][reduced]") {
    for (const Process* process : starbench::all_processes()) {
        INFO(process->declaration().identifier);
        for (const auto& parameter : process->declaration().parameters) {
            INFO(parameter.identifier);
            CHECK(parameter.shortest_reduced >= 0.0);
            if (parameter.shortest_reduced > 0.0) {
                CHECK(parameter.scaling == PixelScaling::length);
            }
        }
    }
    const auto largest = [](const char* identifier, double radius) {
        const Process* process = starbench::find_process(identifier);
        REQUIRE(process != nullptr);
        ParameterSet parameters = process->default_parameters();
        parameters.set("radius", radius);
        return starbench::largest_reduction(parameters);
    };
    for (const char* identifier : {"unsharp_mask", "gaussian_blur"}) {
        INFO(identifier);
        // 1.5 over 0.75 is 2, whatever the rounding.
        CHECK(std::floor(largest(identifier, 1.5)) == 2.0);
        CHECK(largest(identifier, 1.5) < 2.0 + 1e-6);
        // 1.0 allows no reduction by 2.
        CHECK(largest(identifier, 1.0) < 2.0);
        CHECK(std::floor(largest(identifier, 6.0)) == 8.0);
        // A few units in the last place below 1.5 still count as 1.5; farther below they do
        // not, however little: the reduced radius would fall below 0.75.
        CHECK(std::floor(largest(identifier, std::nextafter(1.5, 0.0))) == 2.0);
        CHECK(std::floor(largest(identifier, 1.5 * (1.0 - 5e-16))) == 2.0);
        CHECK(largest(identifier, 1.5 * (1.0 - 1e-13)) < 2.0);
        CHECK(largest(identifier, 1.499999999) < 2.0);
        // Just above, the factor is 2 and hardly more.
        CHECK(std::floor(largest(identifier, std::nextafter(1.5, 2.0))) == 2.0);
        CHECK(largest(identifier, 1.5 + 1e-12) < 2.0 + 1e-6);
    }
    // Without a shortest length: no limit.
    const Process* dark = starbench::find_process("dark_structure_enhancement");
    REQUIRE(dark != nullptr);
    CHECK(std::isinf(starbench::largest_reduction(dark->default_parameters())));
    const Process* curves = starbench::find_process("curves");
    REQUIRE(curves != nullptr);
    CHECK(std::isinf(starbench::largest_reduction(curves->default_parameters())));
}

TEST_CASE("the largest reduction takes the least over several limited lengths",
          "[process][reduced]") {
    // A declaration of its own: a real length, an integer length with a limit that is not
    // whole, a length used only with one choice, and a length without a limit.
    using starbench::ChoiceOption;
    using starbench::ChoiceParameter;
    using starbench::ControlScale;
    using starbench::IntegerParameter;
    using starbench::ParameterDeclaration;
    using starbench::RealParameter;
    starbench::ProcessDeclaration declaration;
    declaration.identifier = "reduction_test";
    declaration.label = "Reduction test";
    declaration.summary = "Exercises the largest reduction.";
    declaration.description = "Not a real process.";
    declaration.reduced_preview = ReducedPreview::scaled;
    const auto real = [](const char* identifier, double shortest) {
        return ParameterDeclaration{.identifier = identifier,
                                    .label = "Length",
                                    .help = "Help.",
                                    .kind = RealParameter{.default_value = 10.0,
                                                          .minimum = 0.1,
                                                          .maximum = 100.0,
                                                          .step = 0.1,
                                                          .scale = ControlScale::linear,
                                                          .unit = "px"},
                                    .scaling = PixelScaling::length,
                                    .shortest_reduced = shortest};
    };
    ParameterDeclaration width{.identifier = "width",
                               .label = "Width",
                               .help = "Help.",
                               .kind = IntegerParameter{.default_value = 5,
                                                        .minimum = 1,
                                                        .maximum = 100,
                                                        .step = 1,
                                                        .scale = ControlScale::linear,
                                                        .unit = "px"},
                               .scaling = PixelScaling::length,
                               .shortest_reduced = 1.5};
    ParameterDeclaration mode{.identifier = "mode",
                              .label = "Mode",
                              .help = "Help.",
                              .kind = ChoiceParameter{.options = {{"plain", "Plain", "Help."},
                                                                  {"spread", "Spread", "Help."}},
                                                      .default_value = "plain"}};
    ParameterDeclaration spread = real("spread", 1.0);
    spread.used_when = starbench::ParameterCondition{.parameter = "mode", .options = {"spread"}};
    declaration.parameters = {real("radius", 0.75), width, mode, spread, real("free", 0.0)};
    ParameterSet parameters(declaration);
    parameters.set("radius", 3.0);
    parameters.set("free", 0.2);
    // radius 3 over 0.75, width 5 over 1.5, spread 10 over 1: the width limits to 10 / 3.
    CHECK(std::floor(starbench::largest_reduction(parameters)) == 3.0);
    CHECK(starbench::largest_reduction(parameters) < 5.0 / 1.5 + 1e-9);
    parameters.set("width", std::int64_t{6});
    CHECK(std::floor(starbench::largest_reduction(parameters)) == 4.0);
    parameters.set("radius", 2.0);
    CHECK(std::floor(starbench::largest_reduction(parameters)) == 2.0);
    // A length the values do not use still limits the reduction: the limit errs on the side of
    // a finer copy. No process declares one whose limit decides a preview.
    parameters.set("spread", 1.5);
    CHECK_FALSE(starbench::parameter_used(declaration.parameters[3], parameters));
    CHECK(starbench::largest_reduction(parameters) < 2.0);
    parameters.set("mode", std::string("spread"));
    CHECK(starbench::largest_reduction(parameters) < 2.0);
    // Without a limited length: no limit.
    starbench::ProcessDeclaration free = declaration;
    free.parameters = {real("free", 0.0)};
    CHECK(std::isinf(starbench::largest_reduction(ParameterSet(free))));
}

TEST_CASE("a reduced copy renders as the document does at the pixels it keeps",
          "[document][reduced]") {
    const std::size_t width = 37;
    const std::size_t height = 23;
    Document document(starbench::test::varied_image(width, height, 3, 3));
    Image upper = starbench::test::varied_image(width, height, 3, 4);
    upper.metadata() = {};
    const starbench::LayerId top = document.add_pixel_layer(std::move(upper), "Upper", 1);
    document.set_layer_opacity(top, 0.6);
    document.set_layer_blend_mode(top, starbench::BlendMode::screen);
    document.set_layer_mask(top, weights(width, height, 5));
    const Process* curves = starbench::find_process("curves");
    REQUIRE(curves != nullptr);
    ParameterSet curve = curves->default_parameters();
    curve.set_from_text("points", "0,0; 0.3,0.45; 1,1");
    document.add_adjustment_layer(*curves, curve, "Curves", 2);
    document.set_selection(weights(width, height, 6));
    document.set_active_layer(top, false);

    const std::vector<std::size_t> columns{0, 3, 6, 9, 12, 20, 36};
    const std::vector<std::size_t> rows{0, 4, 8, 15, 22};
    const auto pick = [&](const Image& image) { return picked(image, columns, rows); };
    Document copy = document.reduced_copy(columns.size(), rows.size(), pick,
                                          starbench::HistoryStorage::shared());
    CHECK(copy.layer_count() == document.layer_count());
    CHECK(copy.width() == columns.size());
    CHECK(copy.height() == rows.size());
    CHECK(copy.active_layer() == top);
    CHECK(same_samples(*copy.render(), pick(*document.render())));

    // A pointwise step on both, through the selection, and a change of the adjustment layer.
    const Process* invert = starbench::find_process("invert");
    REQUIRE(invert != nullptr);
    document.apply(*invert, invert->default_parameters());
    copy.apply(*invert, invert->default_parameters());
    CHECK(same_samples(*copy.render(), pick(*document.render())));

    // The original is unchanged by the copy, and a reduce of the wrong size is refused.
    CHECK(document.width() == width);
    CHECK_THROWS_AS(document.reduced_copy(
                        2, 2, [](const Image& image) { return Image(3, 2, image.channels()); },
                        starbench::HistoryStorage::shared()),
                    starbench::DocumentError);
}

TEST_CASE("a reduced copy renders an adjustment layer that measures with its measurement",
          "[document][reduced][measured]") {
    // A linear image under Statistical Stretch, which measures the sky of what it receives: the
    // render reports what it measured, with the layer; a reduced copy rendered with it gives the
    // render of the document at its pixels, and measuring on the copy would not.
    const std::size_t width = 61;
    const std::size_t height = 47;
    Image linear(width, height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const auto pattern = static_cast<double>((x * 7 + y * 13 + c * 5) % 29);
                const bool star = x % 9 == 4 && y % 7 == 3;
                linear.at(x, y, c) =
                    static_cast<float>(0.02 + 0.0004 * pattern + (star ? 0.4 : 0.0));
            }
        }
    }
    Document document(std::move(linear));
    const Process* stretch = starbench::find_process("statistical_stretch");
    const Process* curves = starbench::find_process("curves");
    REQUIRE(stretch != nullptr);
    REQUIRE(curves != nullptr);
    ParameterSet linked = stretch->default_parameters();
    linked.set("channels", std::string("linked"));
    const starbench::LayerId layer = document.add_adjustment_layer(*stretch, linked, "Stretch", 1);
    ParameterSet curve = curves->default_parameters();
    curve.set_from_text("points", "0,0; 0.3,0.45; 1,1");
    const starbench::LayerId above = document.add_adjustment_layer(*curves, curve, "Curves", 2);

    std::vector<starbench::LayerFindings> reported;
    starbench::ExecutionContext measuring;
    measuring.measurements = [&](const std::any& measurement) {
        const auto* of_layer = std::any_cast<starbench::LayerFindings>(&measurement);
        REQUIRE(of_layer != nullptr);
        reported.push_back(*of_layer);
    };
    const Image whole = *document.render(measuring);
    REQUIRE(reported.size() == 1);
    CHECK(reported.front().layer == layer);
    CHECK(stretch->runs_measured(linked, reported.front().found));
    // From the render cache: nothing is computed, nothing measured.
    static_cast<void>(document.render(measuring));
    CHECK(reported.size() == 1);

    std::vector<std::size_t> columns;
    std::vector<std::size_t> rows;
    for (std::size_t x = 0; x < width; x += 4) {
        columns.push_back(x);
    }
    for (std::size_t y = 0; y < height; y += 4) {
        rows.push_back(y);
    }
    const auto pick = [&](const Image& image) { return picked(image, columns, rows); };
    starbench::LayerMeasurements given;
    given.layers.emplace(layer, reported.front().found);
    starbench::ExecutionContext with;
    with.measured = given;
    Document copy = document.reduced_copy(columns.size(), rows.size(), pick,
                                          starbench::HistoryStorage::shared());
    CHECK(same_samples(*copy.render(with), pick(whole)));
    // New settings that the measurement serves: the same as the document with them.
    ParameterSet darker = linked;
    darker.set("background_target", 0.15);
    darker.set("shadow_clipping", 2.0);
    document.set_adjustment_parameters(layer, darker);
    copy.set_adjustment_parameters(layer, darker);
    CHECK(same_samples(*copy.render(with), pick(*document.render())));
    // Measured on the copy, the sky of the picked pixels gives another stretch.
    Document own = document.reduced_copy(columns.size(), rows.size(), pick,
                                         starbench::HistoryStorage::shared());
    CHECK_FALSE(same_samples(*own.render(), pick(*document.render())));
    // A measurement given to another layer is not handed to the process of this one.
    starbench::LayerMeasurements elsewhere;
    elsewhere.layers.emplace(above, reported.front().found);
    starbench::ExecutionContext other;
    other.measured = elsewhere;
    Document unmeasured = document.reduced_copy(columns.size(), rows.size(), pick,
                                                starbench::HistoryStorage::shared());
    CHECK(same_samples(*unmeasured.render(other), *own.render()));
}
