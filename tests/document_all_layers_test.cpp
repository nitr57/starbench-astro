// SPDX-License-Identifier: GPL-3.0-or-later

// The document model applying a process to all layers at once (Document::apply_to_all_layers):
// one step that undo takes back and redo gives again, bit for bit what the process gives on
// each layer by itself; the layers it skips and includes, the selection, a result shared by
// layers that share their pixels and metadata, all or nothing on a failure or a cancel, the
// processes it refuses, replay and the history's recomputation and keeping of every layer.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <any>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::AllLayersExclusion;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
using starbench::ProcessError;
using starbench::StateLocation;
using starbench::StepKind;
using starbench::Target;
using starbench::TargetPart;
using starbench::test::identical;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

constexpr std::size_t width = 17;
constexpr std::size_t height = 11;

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

/// A document of a pixel layer, a pixel layer with a mask in a group, an adjustment layer and a
/// hidden pixel layer at the top: everything apply_to_all_layers walks through, skips or
/// includes. From the bottom: bottom, in_group, group, adjustment, hidden.
struct Layered {
    Document document{varied_image(width, height, 3, 1)};
    LayerId bottom{};
    LayerId group{};
    LayerId in_group{};
    LayerId adjustment{};
    LayerId hidden{};

    Layered() {
        bottom = document.active_layer();
        in_group = document.add_pixel_layer(varied_image(width, height, 3, 2), "Stars", 1);
        document.set_layer_mask(in_group, weight_image(width, height, 3));
        group = document.group_layer(in_group, "Group");
        adjustment = document.add_adjustment_layer(
            process("invert"), process("invert").default_parameters(), "Invert", 3);
        hidden = document.add_pixel_layer(varied_image(width, height, 3, 4), "Hidden",
                                          document.layer_count());
        document.set_layer_visible(hidden, false);
        document.set_active_layer(bottom);
        REQUIRE(document.layer(in_group).parent() == group);
    }
};

/// A process for the tests that fails on an input whose first sample is above a threshold.
class FailAbove final : public Process {
  public:
    explicit FailAbove(float threshold)
        : Process(starbench::ProcessDeclaration{.identifier = "test_fail_above",
                                                .label = "Test Fail Above",
                                                .summary = "Fails on bright input.",
                                                .description = "Fails on bright input.",
                                                .parameters = {},
                                                .keeps_size = true,
                                                .gpu = std::nullopt}),
          threshold_(threshold) {}

    [[nodiscard]] std::size_t runs() const noexcept { return runs_.load(); }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& /*parameters*/,
                                const ExecutionContext& /*context*/) const override {
        ++runs_;
        if (input.samples()[0] > threshold_) {
            throw ProcessError("Test Fail Above: the input is too bright");
        }
        Image output = input;
        for (float& sample : output.samples()) {
            sample *= 0.5F;
        }
        return output;
    }

  private:
    float threshold_;
    mutable std::atomic<std::size_t> runs_{0};
};

/// A process for the tests that reads the header keyword TESTCOUNT, adds its value to every
/// sample and raises it by 1 in the header it leaves; it reports no progress of its own.
class KeywordCounter final : public Process {
  public:
    KeywordCounter()
        : Process(starbench::ProcessDeclaration{.identifier = "test_keyword_counter",
                                                .label = "Test Keyword Counter",
                                                .summary = "Adds a keyword and raises it.",
                                                .description = "Adds a keyword and raises it.",
                                                .parameters = {},
                                                .keeps_size = true,
                                                .gpu = std::nullopt}) {}

    [[nodiscard]] std::size_t runs() const noexcept { return runs_.load(); }

    /// Metadata whose TESTCOUNT is value.
    [[nodiscard]] static starbench::ImageMetadata header(double value) {
        starbench::ImageMetadata metadata;
        metadata.keywords.push_back({"TESTCOUNT", value, ""});
        return metadata;
    }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& /*parameters*/,
                                const ExecutionContext& /*context*/) const override {
        ++runs_;
        Image output = input;
        for (starbench::HeaderKeyword& keyword : output.metadata().keywords) {
            if (auto* value = std::get_if<double>(&keyword.value);
                value != nullptr && keyword.name == "TESTCOUNT") {
                for (float& sample : output.samples()) {
                    sample += static_cast<float>(*value);
                }
                *value += 1.0;
            }
        }
        return output;
    }

  private:
    mutable std::atomic<std::size_t> runs_{0};
};

/// Settings that keep nothing in memory: images are recomputed or written to the directory.
HistorySettings nothing_in_memory(std::filesystem::path directory) {
    HistorySettings settings;
    settings.memory_budget = 0;
    settings.directory = std::move(directory);
    settings.recompute_limit = 1e9;
    return settings;
}

/// An image of offset + scale * u in every sample, where u lies between 0.05 and 0.9 and
/// follows the seed alone: images of one seed are linear functions of each other.
Image linear_of(float offset, float scale, unsigned seed) {
    Image image(width, height, 3);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> distribution(0.05F, 0.9F);
    for (float& sample : image.samples()) {
        sample = offset + scale * distribution(generator);
    }
    return image;
}

} // namespace

TEST_CASE("a document applies a process to all layers as one step that undo and redo take",
          "[document][all_layers]") {
    Layered layered;
    Document& document = layered.document;
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();
    const Process& stretch = process("auto_stretch");
    const ParameterSet parameters = stretch.default_parameters();

    // The reference: the process on each pixel layer by itself, from the bottom up.
    Document by_layer = document;
    for (const LayerId layer : by_layer.pixel_layers()) {
        by_layer.apply(stretch, parameters, Target{layer, TargetPart::pixels});
    }

    CHECK(document.pixel_layers() ==
          std::vector<LayerId>{layered.bottom, layered.in_group, layered.hidden});
    document.apply_to_all_layers(stretch, parameters);
    REQUIRE(document.history().size() == steps + 1);
    const auto& step = document.history().back();
    CHECK(step.kind == StepKind::process);
    CHECK_FALSE(step.target.has_value());
    CHECK(step.replayable);
    REQUIRE(step.process.has_value());
    CHECK(step.process->all_layers);
    CHECK_THAT(step.description, ContainsSubstring("Auto Stretch on all 3 layers"));

    // Bit for bit each layer as the process makes it alone; hidden layers included.
    for (const LayerId layer : document.pixel_layers()) {
        CHECK(identical(*document.layer(layer).pixels(), *by_layer.layer(layer).pixels()));
    }
    // An automatic stretch measures each layer for itself: the layers differ from one another
    // as their inputs did, not by one stretch measured on the composite.
    CHECK_FALSE(identical(*document.layer(layered.bottom).pixels(), *before.layers[0].pixels));
    // The mask, the adjustment layer and the group are as they were.
    CHECK(identical(*document.layer(layered.in_group).mask(), *before.layers[1].mask));
    CHECK(document.layer(layered.adjustment).kind() == LayerKind::adjustment);
    CHECK(document.layer(layered.adjustment).parameters() ==
          process("invert").default_parameters());
    CHECK_FALSE(document.layer(layered.hidden).visible());
    const auto after = snapshot(document);

    document.undo();
    CHECK(same_state(snapshot(document), before));
    document.redo();
    CHECK(same_state(snapshot(document), after));

    // Replayed on the state before, as one step again.
    Document replayed = document;
    replayed.undo();
    SECTION("late cancellation preserves redo") {
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.cancel = &cancel;
        replayed.set_step_clock([&] {
            cancel = true;
            return starbench::StepTime{};
        });
        CHECK_THROWS_AS(replayed.replay(starbench::process_sequence(std::span(&step, 1)), context),
                        ProcessCancelled);
        CHECK(same_state(snapshot(replayed), before));
        REQUIRE(replayed.can_redo());
        replayed.redo();
        CHECK(same_state(snapshot(replayed), after));
        return;
    }
    replayed.replay(starbench::process_sequence(std::span(&step, 1)));
    CHECK(replayed.history().back().process->all_layers);
    CHECK(same_state(snapshot(replayed), after));
    // A replay with a target acts on all layers too.
    Document targeted = document;
    targeted.undo();
    targeted.replay(starbench::process_sequence(std::span(&step, 1)),
                    Target{layered.bottom, TargetPart::pixels});
    CHECK(same_state(snapshot(targeted), after));
}

TEST_CASE("a document applies a process to all layers through the selection alike",
          "[document][all_layers]") {
    Layered layered;
    Document& document = layered.document;
    document.set_selection(weight_image(width, height, 9));
    document.invert_selection();
    const ParameterSet parameters = process("midtone_stretch").default_parameters();
    Document by_layer = document;
    for (const LayerId layer : by_layer.pixel_layers()) {
        by_layer.apply(process("midtone_stretch"), parameters, Target{layer, TargetPart::pixels});
    }
    document.apply_to_all_layers(process("midtone_stretch"), parameters);
    for (const LayerId layer : document.pixel_layers()) {
        CHECK(identical(*document.layer(layer).pixels(), *by_layer.layer(layer).pixels()));
    }
    CHECK(document.selection()->inverted());
}

TEST_CASE("a document applies a process to all layers once per shared image",
          "[document][all_layers]") {
    Document document(varied_image(width, height, 1, 5));
    const LayerId first = document.active_layer();
    const LayerId copy = document.duplicate_layer(first);
    const starbench::test::OffsetProcess offset;
    document.apply_to_all_layers(offset, offset.with_offset(0.25));
    CHECK(offset.runs() == 1);
    CHECK(document.layer(first).pixels() == document.layer(copy).pixels());
    CHECK_THAT(document.history().back().description, ContainsSubstring("on all 2 layers"));
}

TEST_CASE("a failure or cancel in a later layer leaves the document as it was",
          "[document][all_layers]") {
    Image dark(width, height, 1);
    Image bright(width, height, 1);
    for (float& sample : bright.samples()) {
        sample = 0.9F;
    }
    Document document(dark);
    document.add_pixel_layer(bright, "Bright", 1);
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();

    SECTION("failure") {
        const FailAbove fail(0.5F);
        CHECK_THROWS_AS(document.apply_to_all_layers(fail, fail.default_parameters()),
                        ProcessError);
        // The first layer was computed, the second failed.
        CHECK(fail.runs() == 2);
    }
    SECTION("cancel") {
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.cancel = &cancel;
        context.progress = [&cancel](double fraction) {
            if (fraction >= 0.5) {
                cancel = true;
            }
        };
        const starbench::test::OffsetProcess offset;
        CHECK_THROWS_AS(document.apply_to_all_layers(offset, offset.with_offset(0.1), context),
                        ProcessCancelled);
    }
    CHECK(document.history().size() == steps);
    CHECK(same_state(snapshot(document), before));
}

TEST_CASE("a document refuses all layers for processes that cannot act so, and Edit Mask",
          "[document][all_layers]") {
    using starbench::all_layers_exclusion;
    CHECK(all_layers_exclusion(process("star_selection").declaration()) ==
          AllLayersExclusion::makes_selection);
    CHECK(all_layers_exclusion(process("image_header").declaration()) ==
          AllLayersExclusion::header_only);
    CHECK(all_layers_exclusion(process("crop").declaration()) == AllLayersExclusion::changes_size);
    CHECK(all_layers_exclusion(process("auto_stretch").declaration()) == AllLayersExclusion::none);

    Layered layered;
    Document& document = layered.document;
    const auto before = snapshot(document);
    CHECK_THROWS_MATCHES(
        document.apply_to_all_layers(process("crop"), process("crop").default_parameters()),
        ProcessError, MessageMatches(ContainsSubstring("every layer")));
    CHECK_THROWS_AS(document.apply_to_all_layers(process("star_selection"),
                                                 process("star_selection").default_parameters()),
                    ProcessError);
    CHECK_THROWS_AS(document.apply_to_all_layers(process("image_header"),
                                                 process("image_header").default_parameters()),
                    ProcessError);
    document.set_active_layer(layered.in_group, true);
    const auto masked = snapshot(document);
    CHECK_THROWS_MATCHES(
        document.apply_to_all_layers(process("invert"), process("invert").default_parameters()),
        DocumentError, MessageMatches(ContainsSubstring("Edit Mask")));
    CHECK(same_state(snapshot(document), masked));
    document.set_active_layer(layered.bottom);
    CHECK(same_state(snapshot(document), before));

    // A process that changes the size acts on every layer by itself: verified here.
    ParameterSet crop = process("crop").default_parameters();
    crop.set("left", std::int64_t{2});
    crop.set("top", std::int64_t{1});
    crop.set("width", std::int64_t{9});
    crop.set("height", std::int64_t{6});
    document.apply(process("crop"), crop);
    for (const LayerId layer : document.pixel_layers()) {
        CHECK(document.layer(layer).pixels()->width() == 9);
    }
    CHECK(document.layer(layered.in_group).mask()->width() == 9);
}

TEST_CASE("the history recomputes the layers of a step on all layers",
          "[document][all_layers][storage]") {
    const HistoryStorage storage(
        nothing_in_memory(starbench::test::fresh_directory("all-layers-storage")));
    Document document(varied_image(width, height, 3, 6), storage);
    document.add_pixel_layer(varied_image(width, height, 3, 7), "Stars", 1);
    const auto opened = snapshot(document);
    ParameterSet stretch = process("midtone_stretch").default_parameters();
    stretch.set("midtone", 0.3);
    document.apply_to_all_layers(process("midtone_stretch"), stretch);
    const std::size_t all = document.history_position();
    const auto after = snapshot(document);
    document.apply(process("invert"), process("invert").default_parameters());
    storage.wait_until_idle();
    CHECK(document.state_info(all).location == StateLocation::recomputed);
    document.undo();
    CHECK(same_state(snapshot(document), after));
    document.undo();
    CHECK(same_state(snapshot(document), opened));
}

TEST_CASE("a document shares a result only among layers that come to the same metadata",
          "[document][all_layers]") {
    // Two layers that share their pixels, and a process that reads a keyword and raises it: the
    // second layer comes to the keyword the first left and is computed by itself, as its own
    // step computes it.
    Image image = linear_of(0.1F, 0.5F, 21);
    image.metadata() = KeywordCounter::header(1.0);
    Document document(image);
    const LayerId first = document.active_layer();
    const LayerId copy = document.duplicate_layer(first);
    REQUIRE(document.layer(first).pixels() == document.layer(copy).pixels());
    const KeywordCounter counter;

    Document by_layer = document;
    for (const LayerId layer : by_layer.pixel_layers()) {
        by_layer.apply(counter, counter.default_parameters(), Target{layer, TargetPart::pixels});
    }
    REQUIRE(by_layer.metadata() == KeywordCounter::header(3.0));

    document.apply_to_all_layers(counter, counter.default_parameters());
    CHECK(counter.runs() == 4);
    for (const LayerId layer : document.pixel_layers()) {
        CHECK(identical(*document.layer(layer).pixels(), *by_layer.layer(layer).pixels()));
    }
    CHECK(document.metadata() == by_layer.metadata());

    // A layer in between that leaves the metadata as they were: the copy above it shares the
    // result of the layer it was copied from.
    Document sandwich(image);
    const LayerId bottom = sandwich.active_layer();
    sandwich.add_pixel_layer(linear_of(0.2F, 0.3F, 22), "Middle", 1);
    const LayerId top = sandwich.duplicate_layer(bottom);
    sandwich.move_layer(top, sandwich.layer_count() - 1);
    const starbench::test::OffsetProcess offset;
    sandwich.apply_to_all_layers(offset, offset.with_offset(0.25));
    CHECK(offset.runs() == 2);
    CHECK(sandwich.layer(bottom).pixels() == sandwich.layer(top).pixels());
}

TEST_CASE("a cancel while layers share a result, or before the step is kept, leaves the document",
          "[document][all_layers]") {
    Document document(linear_of(0.1F, 0.5F, 23));
    const LayerId first = document.active_layer();
    document.duplicate_layer(first);
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();
    // A process that reports no progress of its own: the first layer's last report (0.5 of the
    // whole) comes after its process looked for a cancel for the last time.
    const FailAbove halve(2.0F);

    SECTION("progress reaches 1 with a shared layer") {
        std::vector<double> reported;
        ExecutionContext context;
        context.progress = [&reported](double fraction) { reported.push_back(fraction); };
        document.apply_to_all_layers(halve, halve.default_parameters(), context);
        CHECK(halve.runs() == 1);
        REQUIRE_FALSE(reported.empty());
        CHECK(reported.back() == 1.0);
        CHECK(document.history().size() == steps + 1);
    }
    SECTION("cancel from the step clock") {
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.cancel = &cancel;
        document.set_step_clock([&] {
            cancel = true;
            return starbench::StepTime{};
        });
        CHECK_THROWS_AS(document.apply_to_all_layers(halve, halve.default_parameters(), context),
                        ProcessCancelled);
        CHECK(document.history().size() == steps);
        CHECK(same_state(snapshot(document), before));
    }
    SECTION("cancel at the first layer's last report") {
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.cancel = &cancel;
        context.progress = [&cancel](double fraction) {
            if (fraction >= 0.5) {
                cancel = true;
            }
        };
        CHECK_THROWS_AS(document.apply_to_all_layers(halve, halve.default_parameters(), context),
                        ProcessCancelled);
        CHECK(halve.runs() == 1);
        CHECK(document.history().size() == steps);
        CHECK(same_state(snapshot(document), before));
    }
    SECTION("cancel at the last layer's last report") {
        // Two layers of their own: the last report of the last layer.
        document.apply(halve, halve.default_parameters());
        const auto changed = snapshot(document);
        const std::size_t now = document.history().size();
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.cancel = &cancel;
        context.progress = [&cancel](double fraction) {
            if (fraction >= 1.0) {
                cancel = true;
            }
        };
        CHECK_THROWS_AS(document.apply_to_all_layers(halve, halve.default_parameters(), context),
                        ProcessCancelled);
        CHECK(document.history().size() == now);
        CHECK(same_state(snapshot(document), changed));
    }
}

TEST_CASE("the history restores a step computed with what an earlier run measured",
          "[document][all_layers][storage]") {
    // Statistical Stretch given the sky measured on another image: the step keeps its result
    // (it does not keep the measurement, and computed again it would measure each layer), so
    // undo and redo restore it exactly.
    const Process& stretch = process("statistical_stretch");
    const ParameterSet parameters = stretch.default_parameters();
    std::any measured;
    {
        Image elsewhere = linear_of(0.02F, 0.1F, 31);
        ExecutionContext measuring;
        measuring.measurements = [&measured](const std::any& measurement) {
            measured = measurement;
        };
        stretch.apply(elsewhere, parameters, measuring);
    }
    REQUIRE(measured.has_value());
    REQUIRE(stretch.runs_measured(parameters, measured));
    ExecutionContext given;
    given.measured = measured;

    const HistoryStorage storage(
        nothing_in_memory(starbench::test::fresh_directory("all-layers-measured")));
    Document document(linear_of(0.2F, 0.2F, 32), storage);
    const LayerId bottom = document.active_layer();
    const LayerId top = document.add_pixel_layer(linear_of(0.4F, 0.2F, 33), "Top", 1);
    const auto opened = snapshot(document);
    const Process& invert = process("invert");

    SECTION("on all layers") {
        document.apply_to_all_layers(stretch, parameters, given);
        // The measurement was used, not one of each layer.
        Image own = *opened.layers[0].pixels;
        stretch.apply(own, parameters);
        own.metadata() = {};
        CHECK_FALSE(identical(*document.layer(bottom).pixels(), own));
    }
    SECTION("on one layer") {
        document.apply(stretch, parameters, Target{top, TargetPart::pixels}, given);
    }
    const std::size_t stretched = document.history_position();
    const auto after = snapshot(document);
    // Every result leaves the current state.
    document.apply_to_all_layers(invert, invert.default_parameters());
    storage.wait_until_idle();
    CHECK(document.state_info(stretched).location == StateLocation::disk);
    document.undo();
    CHECK(same_state(snapshot(document), after));
    document.undo();
    CHECK(same_state(snapshot(document), opened));
    document.redo();
    CHECK(same_state(snapshot(document), after));
}

TEST_CASE("the history recomputes every layer of a step on all layers with its own settlement",
          "[document][all_layers][storage]") {
    // Linear Fit to a reference image settles functions of its own on each layer; every layer's
    // result leaves the current state, and undo computes each again with its own.
    const std::map<std::string, Image> images{{"Reference", linear_of(0.0F, 1.0F, 41)}};
    ExecutionContext context;
    context.images = [&images](std::string_view name) -> std::shared_ptr<const Image> {
        const auto found = images.find(std::string(name));
        if (found == images.end()) {
            throw ProcessError("no image " + std::string(name));
        }
        return std::make_shared<const Image>(found->second);
    };
    const Process& fit = process("linear_fit");
    ParameterSet parameters = fit.default_parameters();
    parameters.set("reference", std::string("Reference"));

    const HistoryStorage storage(
        nothing_in_memory(starbench::test::fresh_directory("all-layers-settled")));
    Document document(linear_of(0.1F, 0.5F, 41), storage);
    document.add_pixel_layer(linear_of(0.05F, 0.8F, 41), "Stars", 1);
    const auto opened = snapshot(document);
    document.apply_to_all_layers(fit, parameters, context);
    const std::size_t fitted = document.history_position();
    const auto after = snapshot(document);
    // The layers settled functions of their own: the step keeps the parameters given.
    REQUIRE(document.history().back().process.has_value());
    CHECK(document.history().back().process->parameter_set(fit).choice("functions") == "fit");

    const Process& invert = process("invert");
    document.apply_to_all_layers(invert, invert.default_parameters());
    storage.wait_until_idle();
    CHECK(document.state_info(fitted).location == StateLocation::recomputed);
    document.undo();
    CHECK(same_state(snapshot(document), after));
    document.undo();
    CHECK(same_state(snapshot(document), opened));
    document.redo();
    CHECK(same_state(snapshot(document), after));
}

TEST_CASE("approximate steps are kept", "[document][all_layers][storage]") {
    const HistoryStorage storage(
        nothing_in_memory(starbench::test::fresh_directory("approximate-storage")));
    Document document(varied_image(width, height, 3, 6), storage);
    document.add_pixel_layer(varied_image(width, height, 3, 7), "Stars", 1);

    ParameterSet stretch = process("midtone_stretch").default_parameters();
    stretch.set("midtone", 0.3);
    ExecutionContext context;
    context.approximate = true;
    document.apply_to_all_layers(process("midtone_stretch"), stretch, context);
    const std::size_t all = document.history_position();

    document.apply(process("invert"), process("invert").default_parameters());
    storage.wait_until_idle();
    CHECK(document.state_info(all).location != StateLocation::recomputed);
}

TEST_CASE("approximate composites stay out of exact renders", "[document]") {
    Document document(varied_image(width, height, 3, 6));
    const auto& invert = process("invert");
    document.add_adjustment_layer(invert, invert.default_parameters(), "Invert", 1);
    ExecutionContext context;
    context.approximate = true;
    static_cast<void>(document.render(context));
    static_cast<void>(document.render());
    CHECK(document.last_render_statistics().computed_layers > 0);
}
