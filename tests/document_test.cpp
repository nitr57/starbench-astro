// SPDX-License-Identifier: GPL-3.0-or-later

// The document model: construction, layer operations and their errors, the active layer and the
// target rule, the selection, and applying processes. Flattening is tested in
// document_render_test.cpp, the history and replay in document_history_test.cpp.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::HistoryStep;
using starbench::Image;
using starbench::ImageMetadata;
using starbench::Layer;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::ParameterError;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
using starbench::ProcessError;
using starbench::StepKind;
using starbench::Target;
using starbench::TargetPart;
using starbench::test::HeaderOffsetProcess;
using starbench::test::identical;
using starbench::test::OffsetProcess;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

constexpr std::size_t width = 13;
constexpr std::size_t height = 7;

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

ParameterSet stretch_parameters(double black, double midtone, double white) {
    ParameterSet set = process("midtone_stretch").default_parameters();
    set.set("black_point", black);
    set.set("midtone", midtone);
    set.set("white_point", white);
    return set;
}

Document make_document(std::size_t channels = 3, unsigned seed = 1) {
    return Document(varied_image(width, height, channels, seed));
}

/// Checks that an operation throws DocumentError with a message that contains text, and that it
/// left the document exactly as it was.
template <typename Operation>
void check_refused(Document& document, Operation&& operation, const std::string& text) {
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();
    const std::size_t position = document.history_position();
    CHECK_THROWS_MATCHES(operation(), DocumentError, MessageMatches(ContainsSubstring(text)));
    CHECK(same_state(snapshot(document), before));
    CHECK(document.history().size() == steps);
    CHECK(document.history_position() == position);
}

/// A process that adds a HISTORY keyword to the metadata and leaves the samples as they are.
class MarkingProcess final : public Process {
  public:
    MarkingProcess()
        : Process(starbench::ProcessDeclaration{.identifier = "test_marking",
                                                .label = "Test Marking",
                                                .summary = "Adds a keyword.",
                                                .description = "Adds a keyword.",
                                                .parameters = {},
                                                .keeps_size = true,
                                                .gpu = std::nullopt}) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& /*parameters*/,
                                const ExecutionContext& /*context*/) const override {
        Image output = input;
        output.metadata().keywords.push_back({"HISTORY", {}, "marked"});
        return output;
    }
};

} // namespace

// --- Construction ---

TEST_CASE("a document made from an image holds its samples in one layer without copying",
          "[document]") {
    const std::size_t channels = GENERATE(std::size_t{1}, std::size_t{3});
    const Image original = varied_image(width, height, channels, 3);
    Image image = original;
    const float* data = image.samples().data();
    Document document(std::move(image));

    CHECK(document.width() == width);
    CHECK(document.height() == height);
    CHECK(document.channels() == channels);
    CHECK(document.metadata() == original.metadata());
    REQUIRE(document.layer_count() == 1);
    const Layer& layer = document.layer_at(0);
    CHECK(layer.name() == "Image");
    CHECK(layer.kind() == LayerKind::pixel);
    CHECK(layer.visible());
    CHECK(layer.opacity() == 1.0);
    CHECK(layer.mask() == nullptr);
    CHECK(layer.process() == nullptr);
    CHECK_FALSE(layer.parameters().has_value());
    REQUIRE(layer.pixels() != nullptr);
    CHECK(layer.pixels()->samples().data() == data);
    CHECK(layer.pixels()->metadata() == starbench::ImageMetadata{});
    CHECK(static_cast<std::uint64_t>(layer.id()) != 0);
    CHECK(document.active_layer() == layer.id());
    CHECK_FALSE(document.mask_selected());
    CHECK(document.history().empty());
    CHECK(document.history_position() == 0);
    CHECK_FALSE(document.can_undo());
    CHECK_FALSE(document.can_redo());
    CHECK_FALSE(document.selection().has_value());
    CHECK(document.layer_ids() == std::vector<LayerId>{layer.id()});
    CHECK(document.contains(layer.id()));
    CHECK(document.position_of(layer.id()) == 0);
    CHECK(&document.layer(layer.id()) == &layer);

    // The way back: the samples with the metadata, one copy.
    const Image flattened = document.flattened_image();
    CHECK(identical(flattened, original));
    CHECK(flattened.samples().data() != data);
}

TEST_CASE("a document cannot be made from an empty image", "[document]") {
    CHECK_THROWS_MATCHES(Document(Image()), DocumentError,
                         MessageMatches(ContainsSubstring("empty image")));
}

TEST_CASE("copies of a document share the images and are independent", "[document]") {
    Document original = make_document();
    const LayerId id = original.layer_at(0).id();
    Document copy = original;
    CHECK(copy.layer_at(0).pixels() == original.layer_at(0).pixels());
    const auto before = snapshot(original);

    copy.apply(process("midtone_stretch"), stretch_parameters(0.1, 0.3, 0.9));
    copy.rename_layer(id, "Changed");
    CHECK(same_state(snapshot(original), before));
    CHECK(original.history().empty());
    CHECK(copy.history().size() == 2);

    original = copy;
    CHECK(original.layer_at(0).name() == "Changed");
    CHECK(original.layer_at(0).pixels() == copy.layer_at(0).pixels());

    Document moved = std::move(copy);
    CHECK(moved.layer_at(0).name() == "Changed");
    // A moved-from document can only be destroyed or assigned to.
    CHECK_THROWS_AS(copy.layer_count(), std::logic_error); // NOLINT(bugprone-use-after-move)
    copy = original;
    CHECK(copy.layer_count() == 1);
}

// --- Layers ---

TEST_CASE("pixel layers are added at a position without copying", "[document]") {
    Document document = make_document();
    const LayerId bottom = document.layer_at(0).id();

    Image top_image = varied_image(width, height, 3, 7);
    const float* data = top_image.samples().data();
    const LayerId top = document.add_pixel_layer(std::move(top_image), "Stars", 1);
    CHECK(document.layer_ids() == std::vector<LayerId>{bottom, top});
    CHECK(document.layer(top).pixels()->samples().data() == data);
    CHECK(document.layer(top).pixels()->metadata() == starbench::ImageMetadata{});
    CHECK(document.layer(top).name() == "Stars");
    CHECK(document.active_layer() == top);
    // The document keeps its own metadata.
    CHECK(document.metadata() == varied_image(1, 1, 1).metadata());

    const LayerId middle = document.add_pixel_layer(varied_image(width, height, 3, 8), "Mid", 1);
    CHECK(document.layer_ids() == std::vector<LayerId>{bottom, middle, top});
    const LayerId lowest = document.add_pixel_layer(varied_image(width, height, 3, 9), "Low", 0);
    CHECK(document.layer_ids() == std::vector<LayerId>{lowest, bottom, middle, top});
    // Identifiers are distinct and not 0.
    for (const LayerId id : document.layer_ids()) {
        CHECK(static_cast<std::uint64_t>(id) != 0);
    }
    CHECK(top != bottom);
    CHECK(middle != top);
    CHECK(lowest != middle);

    REQUIRE(document.history().size() == 3);
    const HistoryStep& step = document.history()[0];
    CHECK(step.kind == StepKind::add_layer);
    CHECK(step.description == "Add the pixel layer 'Stars'");
    CHECK(step.target == Target{top, TargetPart::pixels});
    CHECK_FALSE(step.replayable);
    CHECK_FALSE(step.process.has_value());

    check_refused(
        document,
        [&] { (void)document.add_pixel_layer(varied_image(width + 1, height, 3), "Wide", 0); },
        "is 14 x 7 pixels with 3 channels, but a pixel layer must have the document's size, "
        "13 x 7 pixels with 3 channels");
    check_refused(
        document,
        [&] { (void)document.add_pixel_layer(varied_image(width, height, 1), "Mono", 0); },
        "with 1 channel");
    check_refused(
        document, [&] { (void)document.add_pixel_layer(Image(), "Empty", 0); }, "is empty");
    check_refused(
        document, [&] { (void)document.add_pixel_layer(varied_image(width, height, 3), "Far", 5); },
        "Position 5 is outside the stack: a new layer can go to positions 0 to 4.");
}

TEST_CASE("adjustment layers take processes that keep the size, with checked parameters",
          "[document]") {
    Document document = make_document();
    const Process& stretch = process("midtone_stretch");
    const LayerId id =
        document.add_adjustment_layer(stretch, stretch_parameters(0.1, 0.2, 0.9), "Stretch", 1);
    const Layer& layer = document.layer(id);
    CHECK(layer.kind() == LayerKind::adjustment);
    CHECK(layer.process() == &stretch);
    REQUIRE(layer.parameters().has_value());
    CHECK(*layer.parameters() == stretch_parameters(0.1, 0.2, 0.9));
    CHECK(layer.pixels() == nullptr);
    CHECK(document.active_layer() == id);
    CHECK(document.history().back().description ==
          "Add the adjustment layer 'Stretch' (Histogram Stretch)");

    CHECK_THROWS_MATCHES(
        document.add_adjustment_layer(stretch, stretch_parameters(0.5, 0.5, 0.4), "Bad", 0),
        ParameterError, MessageMatches(ContainsSubstring("must be below the white point")));
    CHECK_THROWS_AS(document.add_adjustment_layer(
                        stretch, process("auto_stretch").default_parameters(), "Foreign", 0),
                    ParameterError);

    const OffsetProcess widen("test_widen", false);
    CHECK_THROWS_MATCHES(
        document.add_adjustment_layer(widen, widen.default_parameters(), "Widen", 0), ProcessError,
        MessageMatches(ContainsSubstring("Test Widen: this process changes the image size")));
    CHECK(document.layer_count() == 2);
    check_refused(
        document,
        [&] {
            (void)document.add_adjustment_layer(stretch, stretch.default_parameters(), "Far", 3);
        },
        "positions 0 to 2");
}

TEST_CASE("layers are removed, but never the last pixel layer", "[document]") {
    Document document = make_document();
    const LayerId image = document.layer_at(0).id();
    const Process& stretch = process("midtone_stretch");
    const LayerId adjustment =
        document.add_adjustment_layer(stretch, stretch.default_parameters(), "Adjust", 1);
    const LayerId other = document.add_pixel_layer(varied_image(width, height, 3, 4), "Other", 2);

    // The only pixel layer cannot go; adjustment layers can.
    document.remove_layer(other);
    CHECK(document.history().back().kind == StepKind::remove_layer);
    CHECK(document.history().back().description == "Remove the layer 'Other'");
    CHECK(document.history().back().target == Target{other, TargetPart::pixels});
    // The removed layer was active: the layer below it is active now.
    CHECK(document.active_layer() == adjustment);
    CHECK_FALSE(document.contains(other));

    check_refused(
        document, [&] { document.remove_layer(image); },
        "'Image' is the only pixel layer, and a document needs at least one");
    document.remove_layer(adjustment);
    CHECK(document.active_layer() == image);
    CHECK(document.layer_count() == 1);

    // A removed bottom layer passes the activity to the new bottom layer.
    const LayerId second = document.add_pixel_layer(varied_image(width, height, 3, 5), "Two", 1);
    document.set_active_layer(image);
    document.remove_layer(image);
    CHECK(document.active_layer() == second);

    // Removing a layer that is not active keeps the active layer.
    const LayerId third = document.add_pixel_layer(varied_image(width, height, 3, 6), "Three", 1);
    document.set_active_layer(third);
    document.remove_layer(second);
    CHECK(document.active_layer() == third);
}

TEST_CASE("layers move and keep their identifiers", "[document]") {
    Document document = make_document();
    const LayerId a = document.layer_at(0).id();
    const LayerId b = document.add_pixel_layer(varied_image(width, height, 3, 2), "B", 1);
    const LayerId c = document.add_pixel_layer(varied_image(width, height, 3, 3), "C", 2);
    const std::size_t steps = document.history().size();

    document.move_layer(c, 0);
    CHECK(document.layer_ids() == std::vector<LayerId>{c, a, b});
    document.move_layer(c, 2);
    CHECK(document.layer_ids() == std::vector<LayerId>{a, b, c});
    document.move_layer(a, 1);
    CHECK(document.layer_ids() == std::vector<LayerId>{b, a, c});
    CHECK(document.history().size() == steps + 3);
    CHECK(document.history().back().kind == StepKind::move_layer);
    CHECK(document.history().back().description == "Move the layer 'Image'");

    // No step when the layer is there already.
    document.move_layer(a, 1);
    CHECK(document.history().size() == steps + 3);
    check_refused(document, [&] { document.move_layer(a, 3); }, "positions 0 to 2");
}

TEST_CASE("a duplicated layer shares the samples and the mask of the original", "[document]") {
    Document document = make_document();
    const LayerId original = document.layer_at(0).id();
    document.set_layer_mask(original, weight_image(width, height, 3));
    document.set_layer_opacity(original, 0.25);
    const LayerId copy = document.duplicate_layer(original);

    CHECK(copy != original);
    CHECK(document.layer_ids() == std::vector<LayerId>{original, copy});
    const Layer& a = document.layer(original);
    const Layer& b = document.layer(copy);
    CHECK(b.name() == "Image copy");
    CHECK(b.pixels() == a.pixels());
    CHECK(b.mask() == a.mask());
    CHECK(b.opacity() == 0.25);
    CHECK(document.active_layer() == copy);
    CHECK(document.history().back().kind == StepKind::duplicate_layer);
    CHECK(document.history().back().target == Target{copy, TargetPart::pixels});

    // Adjustment layers are duplicated with their process and parameters.
    const Process& stretch = process("midtone_stretch");
    const LayerId adjustment =
        document.add_adjustment_layer(stretch, stretch_parameters(0, 0.3, 1), "Adjust", 2);
    const LayerId adjustment_copy = document.duplicate_layer(adjustment);
    CHECK(document.position_of(adjustment_copy) == 3);
    CHECK(document.layer(adjustment_copy).process() == &stretch);
    CHECK(*document.layer(adjustment_copy).parameters() == stretch_parameters(0, 0.3, 1));
}

TEST_CASE("renaming and opacity are steps, visibility is none; calls that change nothing are "
          "none",
          "[document]") {
    Document document = make_document();
    const LayerId id = document.layer_at(0).id();

    document.rename_layer(id, "Luminance");
    CHECK(document.layer(id).name() == "Luminance");
    CHECK(document.history().back().kind == StepKind::rename_layer);
    CHECK(document.history().back().description == "Rename the layer 'Image' to 'Luminance'");
    document.set_layer_visible(id, false);
    CHECK_FALSE(document.layer(id).visible());
    CHECK(document.history().size() == 1);
    document.set_layer_visible(id, true);
    CHECK(document.layer(id).visible());
    CHECK(document.history().size() == 1);
    CHECK(document.history_position() == 1);
    document.set_layer_opacity(id, 0.5);
    CHECK(document.layer(id).opacity() == 0.5);
    CHECK(document.history().back().kind == StepKind::set_opacity);
    CHECK(document.history().back().description ==
          "Set the opacity of the layer 'Luminance' to 0.5");
    CHECK(document.history().size() == 2);

    document.rename_layer(id, "Luminance");
    document.set_layer_visible(id, true);
    document.set_layer_opacity(id, 0.5);
    CHECK(document.history().size() == 2);

    document.set_layer_opacity(id, 0.0);
    document.set_layer_opacity(id, 1.0);
    for (const double opacity : {-0.1, 1.5, std::numeric_limits<double>::quiet_NaN(),
                                 std::numeric_limits<double>::infinity()}) {
        CAPTURE(opacity);
        check_refused(
            document, [&] { document.set_layer_opacity(id, opacity); },
            "The opacity must be a number from 0 to 1");
    }
}

TEST_CASE("masks are single-channel images with values from 0 to 1", "[document]") {
    Document document = make_document();
    const LayerId id = document.layer_at(0).id();

    Image mask = weight_image(width, height, 4);
    const Image mask_copy = mask;
    const float* data = mask.samples().data();
    document.set_layer_mask(id, std::move(mask));
    REQUIRE(document.layer(id).mask() != nullptr);
    CHECK(document.layer(id).mask()->samples().data() == data);
    CHECK(identical(*document.layer(id).mask(), [&] {
        Image expected = mask_copy;
        expected.metadata() = {};
        return expected;
    }()));
    CHECK(document.history().back().kind == StepKind::set_mask);
    CHECK(document.history().back().description == "Add a mask to the layer 'Image'");
    CHECK(document.history().back().target == Target{id, TargetPart::mask});
    document.set_layer_mask(id, weight_image(width, height, 5));
    CHECK(document.history().back().description == "Replace the mask of the layer 'Image'");

    check_refused(
        document, [&] { document.set_layer_mask(id, weight_image(width, height + 1, 1)); },
        "The mask for the layer 'Image' is 13 x 8 pixels with 1 channel, but it must be a "
        "single-channel image of the document's size, 13 x 7 pixels.");
    check_refused(
        document, [&] { document.set_layer_mask(id, varied_image(width, height, 3)); },
        "with 3 channels");
    for (const float bad : {1.5F, -0.25F, std::numeric_limits<float>::quiet_NaN(),
                            std::numeric_limits<float>::infinity()}) {
        CAPTURE(bad);
        Image wrong = weight_image(width, height, 6);
        wrong.at(4, 2) = bad;
        check_refused(
            document, [&] { document.set_layer_mask(id, wrong); },
            "must hold values from 0 to 1, but the sample at x 4, y 2 is ");
    }

    // Removing the selected mask selects the layer's pixels.
    document.set_active_layer(id, true);
    CHECK(document.mask_selected());
    document.remove_layer_mask(id);
    CHECK(document.layer(id).mask() == nullptr);
    CHECK_FALSE(document.mask_selected());
    CHECK(document.history().back().kind == StepKind::remove_mask);
    CHECK(document.history().back().description == "Remove the mask of the layer 'Image'");
    check_refused(document, [&] { document.remove_layer_mask(id); }, "has no mask to remove");
}

TEST_CASE("a mask from the selection consumes its weights in one step", "[document]") {
    Document document = make_document();
    const auto id = document.active_layer();
    check_refused(
        document, [&] { document.set_layer_mask_from_selection(id); }, "There is no selection");
    document.set_selection(weight_image(width, height, 7));
    check_refused(
        document, [&] { document.set_layer_mask_from_selection(LayerId{}); },
        "The document has no layer");
    SECTION("a new mask") { CHECK_FALSE(document.layer(id).mask()); }
    SECTION("a disabled, inverted selection replaces an existing mask") {
        document.invert_selection();
        document.set_selection_enabled(false);
        document.set_layer_mask(id, weight_image(width, height, 5), "Lum");
        REQUIRE(document.selection());
        REQUIRE(document.layer(id).mask());
    }
    const auto before = snapshot(document);
    const auto position = document.history_position();
    const Image expected = document.selection()->weights();
    document.set_layer_mask_from_selection(id);
    CHECK(document.history_position() == position + 1);
    CHECK(document.history().back().kind == StepKind::set_mask);
    CHECK(document.history().back().target == Target{id, TargetPart::mask});
    CHECK_FALSE(document.selection());
    REQUIRE(document.layer(id).mask());
    CHECK(identical(*document.layer(id).mask(), expected));
    const auto after = snapshot(document);
    document.undo();
    CHECK(same_state(snapshot(document), before));
    document.redo();
    CHECK(same_state(snapshot(document), after));
}

TEST_CASE("an adjustment layer takes the selection as its mask in one step", "[document]") {
    Document document = make_document();
    const auto& invert = *starbench::find_process("invert");
    const auto add = [&](bool from_selection) {
        return document.add_adjustment_layer(invert, invert.default_parameters(), "Invert",
                                             document.layer_count(), false, from_selection);
    };
    // Without a selection there is no mask, and none asked for leaves the selection.
    CHECK_FALSE(document.layer(add(true)).mask());
    document.set_selection(weight_image(width, height, 7));
    CHECK_FALSE(document.layer(add(false)).mask());
    CHECK(document.selection());
    // One that is switched off limits nothing: it stays.
    document.set_selection_enabled(false);
    CHECK_FALSE(document.layer(add(true)).mask());
    CHECK(document.selection());
    CHECK(document.history().back().description == "Add the adjustment layer 'Invert' (Invert)");
    document.set_selection_enabled(true);
    SECTION("as it is") {}
    SECTION("inverted") { document.invert_selection(); }
    const auto before = snapshot(document);
    const auto position = document.history_position();
    const Image expected = document.selection()->weights();
    const auto id = add(true);
    CHECK(document.history_position() == position + 1);
    CHECK(document.history().back().kind == StepKind::add_layer);
    CHECK(document.history().back().description ==
          "Add the adjustment layer 'Invert' (Invert), with the selection as its mask");
    CHECK(document.active_layer() == id);
    CHECK_FALSE(document.selection());
    REQUIRE(document.layer(id).mask());
    CHECK(identical(*document.layer(id).mask(), expected));
    const auto after = snapshot(document);
    document.undo();
    CHECK(same_state(snapshot(document), before));
    document.redo();
    CHECK(same_state(snapshot(document), after));
}

TEST_CASE("a mask from another image names its source in the step", "[document]") {
    Document document = make_document();
    const LayerId id = document.layer_at(0).id();
    const LayerId group = document.group_layer(id, "Group");

    // The grey of another image, as a selection is made from it.
    const Image other = varied_image(width, height, 3);
    Image weights = grey_weights(other);
    weights.metadata() = {};
    const Image expected = weights;
    document.set_layer_mask(id, std::move(weights), "Lum");
    REQUIRE(document.layer(id).mask() != nullptr);
    CHECK(identical(*document.layer(id).mask(), expected));
    CHECK(document.history().back().kind == StepKind::set_mask);
    CHECK(document.history().back().description == "Add a mask from 'Lum' to the layer 'Image'");
    CHECK(document.history().back().target == Target{id, TargetPart::mask});
    document.set_layer_mask(id, weight_image(width, height, 5), "Stars");
    CHECK(document.history().back().description ==
          "Replace the mask of the layer 'Image' with one from 'Stars'");
    // A group takes a mask the same way; without a source the step reads as before.
    document.set_layer_mask(group, weight_image(width, height, 6), "Lum");
    CHECK(document.history().back().description == "Add a mask from 'Lum' to the group 'Group'");
    document.set_layer_mask(group, weight_image(width, height, 7), "");
    CHECK(document.history().back().description == "Replace the mask of the group 'Group'");

    // Undo takes the replaced mask back.
    const std::size_t steps = document.history_position();
    document.undo();
    document.undo();
    CHECK(document.history_position() == steps - 2);
    CHECK(document.layer(group).mask() == nullptr);
    Image replaced = weight_image(width, height, 5);
    replaced.metadata() = {};
    REQUIRE(document.layer(id).mask() != nullptr);
    CHECK(identical(*document.layer(id).mask(), replaced));
    document.undo();
    REQUIRE(document.layer(id).mask() != nullptr);
    CHECK(identical(*document.layer(id).mask(), expected));
    document.undo();
    CHECK(document.layer(id).mask() == nullptr);

    // The checks of set_layer_mask hold: weights are never clamped here.
    Image wrong = weight_image(width, height, 6);
    wrong.at(1, 1) = 2.0F;
    check_refused(
        document, [&] { document.set_layer_mask(id, wrong, "Lum"); },
        "must hold values from 0 to 1, but the sample at x 1, y 1 is ");
}

TEST_CASE("the parameters of an adjustment layer are checked when they are set", "[document]") {
    Document document = make_document();
    const LayerId pixel = document.layer_at(0).id();
    const Process& stretch = process("midtone_stretch");
    const LayerId id =
        document.add_adjustment_layer(stretch, stretch.default_parameters(), "Adjust", 1);

    document.set_adjustment_parameters(id, stretch_parameters(0.05, 0.25, 1.0));
    CHECK(*document.layer(id).parameters() == stretch_parameters(0.05, 0.25, 1.0));
    CHECK(document.history().back().kind == StepKind::set_adjustment_parameters);
    CHECK(document.history().back().description == "Change the parameters of the layer 'Adjust'");
    const std::size_t steps = document.history().size();
    document.set_adjustment_parameters(id, stretch_parameters(0.05, 0.25, 1.0));
    CHECK(document.history().size() == steps);

    const auto before = snapshot(document);
    CHECK_THROWS_AS(document.set_adjustment_parameters(id, stretch_parameters(0.5, 0.5, 0.4)),
                    ParameterError);
    CHECK_THROWS_AS(
        document.set_adjustment_parameters(id, process("auto_stretch").default_parameters()),
        ParameterError);
    CHECK(same_state(snapshot(document), before));
    check_refused(
        document, [&] { document.set_adjustment_parameters(pixel, stretch.default_parameters()); },
        "is a pixel layer; only adjustment layers have process parameters");
}

TEST_CASE("unknown layer identifiers are refused", "[document]") {
    Document document = make_document();
    const LayerId removed = document.add_pixel_layer(varied_image(width, height, 3), "Gone", 1);
    document.remove_layer(removed);
    const Process& stretch = process("midtone_stretch");
    const std::string message = "The document has no layer with identifier ";

    check_refused(document, [&] { (void)document.layer(removed); }, message);
    check_refused(document, [&] { (void)document.position_of(removed); }, message);
    check_refused(document, [&] { document.remove_layer(removed); }, message);
    check_refused(document, [&] { document.move_layer(removed, 0); }, message);
    check_refused(document, [&] { (void)document.duplicate_layer(removed); }, message);
    check_refused(document, [&] { document.rename_layer(removed, "x"); }, message);
    check_refused(document, [&] { document.set_layer_visible(removed, false); }, message);
    check_refused(document, [&] { document.set_layer_opacity(removed, 0.5); }, message);
    check_refused(
        document, [&] { document.set_layer_blend_mode(removed, starbench::BlendMode::screen); },
        message);
    check_refused(
        document, [&] { document.set_layer_mask(removed, weight_image(width, height, 1)); },
        message);
    check_refused(document, [&] { document.remove_layer_mask(removed); }, message);
    check_refused(
        document,
        [&] { document.set_adjustment_parameters(removed, stretch.default_parameters()); },
        message);
    check_refused(document, [&] { document.set_active_layer(removed); }, message);
    check_refused(
        document,
        [&] {
            document.apply(stretch, stretch.default_parameters(),
                           Target{removed, TargetPart::pixels});
        },
        message);
    check_refused(
        document, [&] { (void)document.layer_at(1); },
        "There is no layer at position 1; the document has 1 layer.");
    CHECK_FALSE(document.contains(removed));
}

// --- Active layer and target ---

TEST_CASE("choosing the active layer is not a step", "[document]") {
    Document document = make_document();
    const LayerId a = document.layer_at(0).id();
    const LayerId b = document.add_pixel_layer(varied_image(width, height, 3, 2), "B", 1);
    const std::size_t steps = document.history().size();

    document.set_active_layer(a);
    CHECK(document.active_layer() == a);
    CHECK(document.history().size() == steps);
    check_refused(document, [&] { document.set_active_layer(b, true); }, "has no mask to select");
    document.set_layer_mask(b, weight_image(width, height, 1));
    document.set_active_layer(b, true);
    CHECK(document.active_layer() == b);
    CHECK(document.mask_selected());
}

TEST_CASE("the target follows the active layer by the target rule", "[document]") {
    Document document = make_document();
    const Process& stretch = process("midtone_stretch");
    const LayerId bottom = document.layer_at(0).id();
    const LayerId low_adjustment =
        document.add_adjustment_layer(stretch, stretch.default_parameters(), "Low", 0);
    const LayerId pixel = document.add_pixel_layer(varied_image(width, height, 3, 2), "Pixel", 2);
    const LayerId first =
        document.add_adjustment_layer(stretch, stretch.default_parameters(), "First", 3);
    const LayerId second =
        document.add_adjustment_layer(stretch, stretch.default_parameters(), "Second", 4);
    // Stack from the bottom: Low (adjustment), Image, Pixel, First, Second.

    document.set_active_layer(pixel);
    CHECK(document.target() == Target{pixel, TargetPart::pixels});
    document.set_layer_mask(pixel, weight_image(width, height, 2));
    document.set_active_layer(pixel, true);
    CHECK(document.target() == Target{pixel, TargetPart::mask});

    // An adjustment layer passes the target to the next pixel layer below it.
    document.set_active_layer(second);
    CHECK(document.target() == Target{pixel, TargetPart::pixels});
    document.set_active_layer(first);
    CHECK(document.target() == Target{pixel, TargetPart::pixels});
    // ... but its own mask is its own.
    document.set_layer_mask(second, weight_image(width, height, 3));
    document.set_active_layer(second, true);
    CHECK(document.target() == Target{second, TargetPart::mask});

    document.set_active_layer(bottom);
    CHECK(document.target() == Target{bottom, TargetPart::pixels});
    document.set_active_layer(low_adjustment);
    CHECK_THROWS_MATCHES((void)document.target(), DocumentError,
                         MessageMatches(ContainsSubstring(
                             "The active layer 'Low' is an adjustment layer, and there is no "
                             "pixel layer below it")));
    check_refused(
        document, [&] { document.apply(stretch, stretch_parameters(0.1, 0.4, 1.0)); },
        "no pixel layer below it");
}

// --- Selection ---

TEST_CASE("the selection is set, inverted exactly and cleared as steps", "[document]") {
    Document document = make_document();
    Image weights = weight_image(width, height, 9);
    const Image expected = weights;
    const float* data = weights.samples().data();
    document.set_selection(std::move(weights));
    REQUIRE(document.selection().has_value());
    CHECK(document.selection()->image()->samples().data() == data);
    CHECK_FALSE(document.selection()->inverted());
    CHECK(document.history().back().kind == StepKind::set_selection);
    CHECK_FALSE(document.history().back().target.has_value());
    CHECK(document.selection()->weight(3, 4) == static_cast<double>(expected.at(3, 4)));
    CHECK_THROWS_AS((void)document.selection()->weight(width, 0), std::out_of_range);

    const auto shared = document.selection()->image();
    document.invert_selection();
    CHECK(document.selection()->inverted());
    CHECK(document.selection()->image() == shared);
    CHECK(document.history().back().kind == StepKind::invert_selection);
    CHECK(document.selection()->weight(3, 4) == 1.0 - static_cast<double>(expected.at(3, 4)));
    const Image inverted = document.selection()->weights();
    for (std::size_t i = 0; i < expected.sample_count(); ++i) {
        CHECK(inverted.samples()[i] ==
              static_cast<float>(1.0 - static_cast<double>(expected.samples()[i])));
    }
    document.invert_selection();
    CHECK_FALSE(document.selection()->inverted());
    Image plain = expected;
    plain.metadata() = {};
    CHECK(identical(document.selection()->weights(), plain));

    document.clear_selection();
    CHECK_FALSE(document.selection().has_value());
    CHECK(document.history().back().kind == StepKind::clear_selection);
    const std::size_t steps = document.history().size();
    document.clear_selection();
    CHECK(document.history().size() == steps);
    check_refused(document, [&] { document.invert_selection(); }, "There is no selection");

    check_refused(
        document, [&] { document.set_selection(varied_image(width, height, 3)); },
        "The selection is 13 x 7 pixels with 3 channels");
    Image wrong = weight_image(width, height, 1);
    wrong.at(12, 6) = std::numeric_limits<float>::quiet_NaN();
    check_refused(
        document, [&] { document.set_selection(wrong); },
        "The selection must hold values from 0 to 1, but the sample at x 12, y 6 is NaN");
    wrong.at(12, 6) = 1.0000001F;
    check_refused(document, [&] { document.set_selection(wrong); }, "is 1");
}

// --- Processes ---

TEST_CASE("apply acts on the target of the rule and shares everything else", "[document]") {
    Document document = make_document();
    const Process& stretch = process("midtone_stretch");
    const ParameterSet parameters = stretch_parameters(0.05, 0.2, 0.95);
    const LayerId bottom = document.layer_at(0).id();
    const LayerId pixel = document.add_pixel_layer(varied_image(width, height, 3, 2), "Pixel", 1);
    document.set_layer_mask(pixel, weight_image(width, height, 2));
    const LayerId adjustment =
        document.add_adjustment_layer(stretch, stretch.default_parameters(), "Adjust", 2);
    document.set_layer_mask(adjustment, weight_image(width, height, 3));

    const auto expect_applied = [&](LayerId changed, TargetPart part) {
        const auto before = snapshot(document);
        const Layer& old_layer = document.layer(changed);
        const auto old_image = part == TargetPart::mask ? old_layer.mask() : old_layer.pixels();
        Image expected = *old_image;
        stretch.apply(expected, parameters);

        std::vector<std::shared_ptr<const Image>> others;
        for (const LayerId id : document.layer_ids()) {
            others.push_back(document.layer(id).pixels());
            others.push_back(document.layer(id).mask());
        }
        document.apply(stretch, parameters);

        const Layer& layer = document.layer(changed);
        const auto& result = part == TargetPart::mask ? layer.mask() : layer.pixels();
        CHECK(identical(*result, expected));
        CHECK(result != old_image);
        // Every other image is the same object as before.
        std::size_t i = 0;
        for (const LayerId id : document.layer_ids()) {
            if (id != changed || part != TargetPart::pixels) {
                CHECK(document.layer(id).pixels() == others[i]);
            }
            if (id != changed || part != TargetPart::mask) {
                CHECK(document.layer(id).mask() == others[i + 1]);
            }
            i += 2;
        }
        CHECK(document.layer(changed).id() == changed);
        CHECK(document.layer(changed).name() == before.layers[document.position_of(changed)].name);

        const HistoryStep& step = document.history().back();
        CHECK(step.kind == StepKind::process);
        CHECK(step.replayable);
        CHECK(step.target == Target{changed, part});
        REQUIRE(step.process.has_value());
        CHECK(step.process->process == "midtone_stretch");
        CHECK(step.process->label == step.description);
        CHECK(step.process->parameter_set(stretch) == parameters);
        return step.description;
    };

    document.set_active_layer(pixel);
    CHECK(expect_applied(pixel, TargetPart::pixels) == "Histogram Stretch on 'Pixel'");
    document.set_active_layer(pixel, true);
    CHECK(expect_applied(pixel, TargetPart::mask) == "Histogram Stretch on the mask of 'Pixel'");
    document.set_active_layer(adjustment);
    CHECK(expect_applied(pixel, TargetPart::pixels) == "Histogram Stretch on 'Pixel'");
    document.set_active_layer(adjustment, true);
    CHECK(expect_applied(adjustment, TargetPart::mask) ==
          "Histogram Stretch on the mask of 'Adjust'");
    document.set_active_layer(bottom);
    CHECK(expect_applied(bottom, TargetPart::pixels) == "Histogram Stretch on 'Image'");

    // An explicit target acts there whatever is active.
    document.set_active_layer(pixel);
    const Image bottom_before = *document.layer(bottom).pixels();
    document.apply(stretch, parameters, Target{bottom, TargetPart::pixels});
    Image expected = bottom_before;
    stretch.apply(expected, parameters);
    CHECK(identical(*document.layer(bottom).pixels(), expected));
    CHECK(document.active_layer() == pixel);

    check_refused(
        document, [&] { document.apply(stretch, parameters, Target{adjustment}); },
        "The layer 'Adjust' is an adjustment layer and has no pixels of its own for Histogram "
        "Stretch to act on.");
    check_refused(
        document, [&] { document.apply(stretch, parameters, Target{bottom, TargetPart::mask}); },
        "The layer 'Image' has no mask for Histogram Stretch to act on.");
}

TEST_CASE("with a selection, apply mixes the result exactly", "[document]") {
    const std::size_t channels = GENERATE(std::size_t{1}, std::size_t{3});
    const bool inverted = GENERATE(false, true);
    const bool on_mask = GENERATE(false, true);
    CAPTURE(channels, inverted, on_mask);

    Image image = varied_image(width, height, channels, 4);
    starbench::test::add_special_values(image, 4);
    Document document(std::move(image));
    const LayerId id = document.layer_at(0).id();
    document.set_layer_mask(id, weight_image(width, height, 7));
    const Image selection = weight_image(width, height, 8);
    document.set_selection(selection);
    if (inverted) {
        document.invert_selection();
    }
    const Process& stretch = process("midtone_stretch");
    const ParameterSet parameters = stretch_parameters(0.02, 0.15, 0.97);
    const Target target{id, on_mask ? TargetPart::mask : TargetPart::pixels};

    const Layer& layer = document.layer(id);
    const Image original = on_mask ? *layer.mask() : *layer.pixels();
    Image processed = original;
    stretch.apply(processed, parameters);
    document.apply(stretch, parameters, target);
    const Layer& changed = document.layer(id);
    const Image& result = on_mask ? *changed.mask() : *changed.pixels();

    std::size_t wrong = 0;
    std::size_t exact_original = 0;
    std::size_t exact_processed = 0;
    for (std::size_t i = 0; i < result.sample_count(); ++i) {
        const std::size_t pixel = i % result.plane_size();
        const float w = selection.samples()[pixel];
        const double weight = inverted ? 1.0 - static_cast<double>(w) : static_cast<double>(w);
        const float expected =
            starbench::test::reference_mix(original.samples()[i], processed.samples()[i], weight);
        const float actual = result.samples()[i];
        wrong += std::bit_cast<std::uint32_t>(actual) == std::bit_cast<std::uint32_t>(expected)
                     ? 0U
                     : 1U;
        if (weight == 0.0) {
            exact_original += std::bit_cast<std::uint32_t>(actual) ==
                                      std::bit_cast<std::uint32_t>(original.samples()[i])
                                  ? 0U
                                  : 1U;
        }
        if (weight == 1.0) {
            exact_processed += std::bit_cast<std::uint32_t>(actual) ==
                                       std::bit_cast<std::uint32_t>(processed.samples()[i])
                                   ? 0U
                                   : 1U;
        }
    }
    CHECK(wrong == 0);
    CHECK(exact_original == 0);
    CHECK(exact_processed == 0);
}

TEST_CASE("apply passes the metadata to the process and keeps what it changes", "[document]") {
    Document document = make_document();
    const starbench::ImageMetadata before = document.metadata();
    const MarkingProcess marking;
    document.apply(marking, marking.default_parameters());
    REQUIRE(document.metadata().keywords.size() == before.keywords.size() + 1);
    CHECK(document.metadata().keywords.back().comment == "marked");
    CHECK(document.layer_at(0).pixels()->metadata() == starbench::ImageMetadata{});
    document.undo();
    CHECK(document.metadata() == before);

    // On a mask, the process sees no metadata, and its metadata is not taken.
    const LayerId id = document.layer_at(0).id();
    document.set_layer_mask(id, weight_image(width, height, 1));
    document.apply(marking, marking.default_parameters(), Target{id, TargetPart::mask});
    CHECK(document.metadata() == before);

    document.set_metadata({});
    CHECK(document.metadata() == starbench::ImageMetadata{});
    CHECK(document.history().back().kind == StepKind::set_metadata);
    const std::size_t steps = document.history().size();
    document.set_metadata({});
    CHECK(document.history().size() == steps);
    document.undo();
    CHECK(document.metadata() == before);
}

TEST_CASE("apply refuses what it cannot do and leaves everything as it was", "[document]") {
    Document document = make_document();
    const LayerId id = document.layer_at(0).id();
    document.set_layer_mask(id, weight_image(width, height, 1));
    const Process& stretch = process("midtone_stretch");
    (void)document.render();
    const std::size_t cache = document.render_cache_memory();

    const auto check_untouched = [&](auto&& operation, const auto& matcher) {
        const auto before = snapshot(document);
        const std::size_t steps = document.history().size();
        const auto rendered = document.render();
        CHECK_THROWS_MATCHES(operation(), std::exception, matcher);
        CHECK(same_state(snapshot(document), before));
        CHECK(document.history().size() == steps);
        CHECK(document.render_cache_memory() == cache);
        CHECK(document.render() == rendered);
        CHECK(document.last_render_statistics().computed_layers == 0);
    };

    // A process that changes the size acts on the whole image, never on a single target.
    const OffsetProcess widen("test_widen", false);
    for (const TargetPart part : {TargetPart::pixels, TargetPart::mask}) {
        check_untouched(
            [&] { document.apply(widen, widen.default_parameters(), Target{id, part}); },
            MessageMatches(ContainsSubstring("changes the image size")));
        CHECK_THROWS_AS(document.apply(widen, widen.default_parameters(), Target{id, part}),
                        ProcessError);
    }
    check_untouched(
        [&] { document.apply(stretch, stretch_parameters(0.5, 0.5, 0.4)); },
        MessageMatches(ContainsSubstring("The black point (0.5) must be below the white point")));
    CHECK_THROWS_AS(document.apply(stretch, stretch_parameters(0.5, 0.5, 0.4)), ParameterError);
    check_untouched([&] { document.apply(stretch, process("auto_stretch").default_parameters()); },
                    MessageMatches(ContainsSubstring("the parameters belong to auto_stretch")));

    // A result outside 0..1 cannot become a mask.
    const OffsetProcess offset;
    check_untouched(
        [&] { document.apply(offset, offset.with_offset(2.0), Target{id, TargetPart::mask}); },
        MessageMatches(ContainsSubstring(
            "Test Offset would give the mask of the layer 'Image' a value outside 0 to 1: the "
            "sample at x 0, y 0 is")));
    CHECK_THROWS_AS(document.apply(offset, offset.with_offset(2.0), Target{id, TargetPart::mask}),
                    DocumentError);

    // A failing process.
    ParameterSet failing = offset.default_parameters();
    failing.set("fail", true);
    check_untouched([&] { document.apply(offset, failing); },
                    MessageMatches(ContainsSubstring("failing as the test asked")));
}

TEST_CASE("a failing or cancelled apply leaves everything as it was", "[document]") {
    const unsigned threads = GENERATE(1U, 4U, 0U);
    const bool with_selection = GENERATE(false, true);
    CAPTURE(threads, with_selection);
    Document document(varied_image(613, 409, 3, 11));
    if (with_selection) {
        document.set_selection(weight_image(613, 409, 2));
    }
    const Process& stretch = process("midtone_stretch");
    const ParameterSet parameters = stretch_parameters(0.1, 0.3, 0.9);
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();

    {
        // Cancelled before it starts.
        std::atomic<bool> cancel{true};
        ExecutionContext context;
        context.cancel = &cancel;
        context.thread_limit = threads;
        CHECK_THROWS_AS(document.apply(stretch, parameters, context), ProcessCancelled);
    }
    {
        // Cancelled at the first sign of progress, while work is left. With several threads the
        // other threads may finish the work first; then the step is complete and is undone.
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.cancel = &cancel;
        context.thread_limit = threads;
        context.progress = [&](double fraction) {
            if (fraction > 0.0 && fraction < 1.0) {
                cancel = true;
            }
        };
        try {
            document.apply(stretch, parameters, context);
            CHECK(threads != 1);
            CHECK(document.history().size() == steps + 1);
            document.undo();
        } catch (const ProcessCancelled&) {
            CHECK(document.history().size() == steps);
        }
    }
    {
        // A failure in the middle, reported through the progress callback.
        ExecutionContext context;
        context.thread_limit = threads;
        context.progress = [](double fraction) {
            if (fraction > 0.3) {
                throw std::runtime_error("failed for the test");
            }
        };
        CHECK_THROWS_MATCHES(document.apply(stretch, parameters, context), std::runtime_error,
                             MessageMatches(ContainsSubstring("failed for the test")));
    }
    CHECK(same_state(snapshot(document), before));
    CHECK(document.history_position() == steps);
}

TEST_CASE("apply reports rising progress up to 1 on the calling thread", "[document]") {
    const bool with_selection = GENERATE(false, true);
    Document document(varied_image(613, 409, 3, 11));
    if (with_selection) {
        document.set_selection(weight_image(613, 409, 2));
    }
    std::vector<double> fractions;
    bool other_thread = false;
    const auto caller = std::this_thread::get_id();
    ExecutionContext context;
    context.progress = [&](double fraction) {
        fractions.push_back(fraction);
        other_thread = other_thread || std::this_thread::get_id() != caller;
    };
    document.apply(process("auto_stretch"), process("auto_stretch").default_parameters(), context);
    CHECK_FALSE(other_thread);
    REQUIRE_FALSE(fractions.empty());
    CHECK(fractions.back() == 1.0);
    CHECK(fractions.front() >= 0.0);
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));
}

TEST_CASE("apply reads the target in place and keeps the process's result as it is", "[document]") {
    const bool with_selection = GENERATE(false, true);
    CAPTURE(with_selection);
    Document document(varied_image(61, 37, 3, 1));
    if (with_selection) {
        document.set_selection(weight_image(61, 37, 2));
    }
    const OffsetProcess offset;
    const auto original = document.layer_at(0).pixels();
    const Image before = *original;
    document.apply(offset, offset.with_offset(0.25));
    // The process read the layer's own samples, and its result became the layer's samples without
    // a copy; mixing with the selection happened in that buffer.
    CHECK(offset.last_input() == original->samples().data());
    CHECK(identical(*original, before));
    CHECK(document.layer_at(0).pixels()->samples().data() == offset.last_result());
    document.undo();
    CHECK(document.layer_at(0).pixels() == original);
}

TEST_CASE("a failed or cancelled step leaves the target's samples and metadata as they were",
          "[document]") {
    const bool with_selection = GENERATE(false, true);
    CAPTURE(with_selection);
    const ImageMetadata header = HeaderOffsetProcess::header(0.125);
    Image image = varied_image(61, 37, 3, 1);
    image.metadata() = header;
    Document document(std::move(image));
    const auto original = document.layer_at(0).pixels();
    const Image before = *original;
    if (with_selection) {
        document.set_selection(Image(61, 37, 1));
    }
    const OffsetProcess offset;
    ParameterSet failing = offset.with_offset(0.25);
    failing.set("fail", true);
    CHECK_THROWS_AS(document.apply(offset, failing), ProcessError);
    std::atomic<bool> cancel{false};
    ExecutionContext context;
    context.cancel = &cancel;
    context.progress = [&](double) { cancel = true; };
    CHECK_THROWS_AS(document.apply(offset, offset.with_offset(0.25), context), ProcessCancelled);
    CHECK(document.layer_at(0).pixels() == original);
    CHECK(identical(*original, before));
    CHECK(document.metadata() == header);

    // A process that reads the metadata sees those of the document, which the result keeps.
    const HeaderOffsetProcess reading;
    document.clear_selection();
    document.apply(reading, reading.with_offset(0.25));
    CHECK(document.layer_at(0).pixels()->at(3, 4, 1) == before.at(3, 4, 1) + 0.375F);
    CHECK(document.metadata() == header);
    CHECK(identical(*original, before));
}
