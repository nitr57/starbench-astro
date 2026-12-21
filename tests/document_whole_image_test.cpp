// SPDX-License-Identifier: GPL-3.0-or-later

// The document model with processes that change the image size, such as crop: they act on the
// whole image (every layer, every mask and the selection), change the document's size, and are
// undone, redone, stored and replayed like other steps.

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

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::HeaderKeyword;
using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
using starbench::ProcessError;
using starbench::ProcessSequence;
using starbench::ProcessStep;
using starbench::StepKind;
using starbench::Target;
using starbench::TargetPart;
using starbench::test::identical;
using starbench::test::reference_composite;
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

ParameterSet crop_parameters(std::int64_t left, std::int64_t top, std::int64_t crop_width,
                             std::int64_t crop_height) {
    ParameterSet set = process("crop").default_parameters();
    set.set("left", left);
    set.set("top", top);
    set.set("width", crop_width);
    set.set("height", crop_height);
    return set;
}

ParameterSet stretch_parameters(double black, double midtone, double white) {
    ParameterSet set = process("midtone_stretch").default_parameters();
    set.set("black_point", black);
    set.set("midtone", midtone);
    set.set("white_point", white);
    return set;
}

/// The rectangle of an image, written out sample by sample, without metadata.
Image cropped(const Image& image, std::size_t left, std::size_t top, std::size_t crop_width,
              std::size_t crop_height) {
    Image result(crop_width, crop_height, image.channels());
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t y = 0; y < crop_height; ++y) {
            for (std::size_t x = 0; x < crop_width; ++x) {
                result.at(x, y, c) = image.at(left + x, top + y, c);
            }
        }
    }
    return result;
}

bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

/// A process for the tests that changes the size by a function of its input.
class ResizeProcess final : public Process {
  public:
    explicit ResizeProcess(std::function<Image(const Image&)> function)
        : Process(starbench::ProcessDeclaration{.identifier = "test_resize",
                                                .label = "Test Resize",
                                                .summary = "Changes the size.",
                                                .description = "Changes the size.",
                                                .parameters = {},
                                                .keeps_size = false,
                                                .gpu = std::nullopt}),
          function_(std::move(function)) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& /*parameters*/,
                                const ExecutionContext& /*context*/) const override {
        Image output = function_(input);
        if (output.metadata() == starbench::ImageMetadata{}) {
            output.metadata() = input.metadata();
        }
        return output;
    }

  private:
    std::function<Image(const Image&)> function_;
};

/// A document with everything a whole-image step must carry along: the base layer with sky
/// coordinates in its metadata, a pixel layer with a mask and its duplicate (sharing both), an
/// adjustment layer with a mask, a hidden layer at half opacity, and an inverted selection.
struct Rich {
    Document document;
    LayerId base{};
    LayerId stars{};
    LayerId copy{};
    LayerId stretch{};
    LayerId hidden{};
};

Rich rich_document() {
    Image base = varied_image(width, height, 3, 1);
    base.metadata().keywords.push_back(
        HeaderKeyword{.name = "CRPIX1", .value = 6.5, .comment = ""});
    base.metadata().keywords.push_back(
        HeaderKeyword{.name = "CRPIX2", .value = std::int64_t{4}, .comment = ""});
    Rich rich{.document = Document(std::move(base))};
    Document& document = rich.document;
    rich.base = document.layer_at(0).id();
    rich.stars = document.add_pixel_layer(varied_image(width, height, 3, 2), "Stars", 1);
    document.set_layer_mask(rich.stars, weight_image(width, height, 3));
    document.set_layer_opacity(rich.stars, 0.75);
    rich.copy = document.duplicate_layer(rich.stars);
    rich.stretch = document.add_adjustment_layer(process("midtone_stretch"),
                                                 stretch_parameters(0.01, 0.3, 0.95), "Stretch", 3);
    document.set_layer_mask(rich.stretch, weight_image(width, height, 4));
    rich.hidden = document.add_pixel_layer(varied_image(width, height, 3, 5), "Hidden", 4);
    document.set_layer_visible(rich.hidden, false);
    document.set_layer_opacity(rich.hidden, 0.5);
    document.set_selection(weight_image(width, height, 6));
    document.invert_selection();
    document.set_active_layer(rich.stars, true);
    return rich;
}

/// Checks that an operation throws an exception of type E whose message contains text, and that
/// it left the document, its history and its render cache exactly as they were.
template <typename E, typename Operation>
void check_untouched(Document& document, Operation&& operation, const std::string& text) {
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();
    const std::size_t position = document.history_position();
    const auto rendered = document.render();
    const std::size_t cache = document.render_cache_memory();
    CHECK_THROWS_MATCHES(operation(), E, MessageMatches(ContainsSubstring(text)));
    CHECK(same_state(snapshot(document), before));
    CHECK(document.history().size() == steps);
    CHECK(document.history_position() == position);
    CHECK(document.render_cache_memory() == cache);
    CHECK(document.render() == rendered);
    CHECK(document.last_render_statistics().computed_layers == 0);
}

} // namespace

TEST_CASE("crop acts on every layer, mask and the selection of a document", "[document]") {
    Rich rich = rich_document();
    Document& document = rich.document;
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();

    document.apply(process("crop"), crop_parameters(2, 1, 8, 4));

    // The document's size, and every image cut to the rectangle.
    CHECK(document.width() == 8);
    CHECK(document.height() == 4);
    CHECK(document.channels() == 3);
    REQUIRE(document.layer_count() == before.layers.size());
    for (std::size_t position = 0; position < document.layer_count(); ++position) {
        CAPTURE(position);
        const auto& layer = document.layer_at(position);
        const auto& old = before.layers[position];
        CHECK(layer.id() == old.id);
        CHECK(layer.name() == old.name);
        CHECK(layer.kind() == old.kind);
        CHECK(layer.visible() == old.visible);
        CHECK(layer.opacity() == old.opacity);
        CHECK(layer.process() == old.process);
        CHECK(layer.parameters() == old.parameters);
        REQUIRE(layer.pixels().operator bool() == old.pixels.has_value());
        if (old.pixels) {
            CHECK(same_samples(*layer.pixels(), cropped(*old.pixels, 2, 1, 8, 4)));
        }
        REQUIRE(layer.mask().operator bool() == old.mask.has_value());
        if (old.mask) {
            CHECK(identical(*layer.mask(), cropped(*old.mask, 2, 1, 8, 4)));
        }
    }
    // The duplicate still shares the samples and the mask of its original.
    CHECK(document.layer(rich.copy).pixels() == document.layer(rich.stars).pixels());
    CHECK(document.layer(rich.copy).mask() == document.layer(rich.stars).mask());
    // The selection is cut too and stays inverted; the active layer and its mask stay chosen.
    REQUIRE(document.selection().has_value());
    CHECK(identical(*document.selection()->image(), cropped(*before.selection, 2, 1, 8, 4)));
    CHECK(document.selection()->inverted());
    CHECK(document.active_layer() == rich.stars);
    CHECK(document.mask_selected());
    // The reference pixel of the sky coordinates moved with the crop.
    const auto value_of = [&](const std::string& name) {
        const auto& keywords = document.metadata().keywords;
        const auto found =
            std::find_if(keywords.begin(), keywords.end(),
                         [&](const HeaderKeyword& keyword) { return keyword.name == name; });
        REQUIRE(found != keywords.end());
        return found->value;
    };
    CHECK(std::get<double>(value_of("CRPIX1")) == 4.5);
    CHECK(std::get<std::int64_t>(value_of("CRPIX2")) == 3);
    CHECK(document.metadata().keywords.size() == before.metadata.keywords.size());
    // The layers' images carry no metadata; the document holds it.
    CHECK(document.layer(rich.base).pixels()->metadata() == starbench::ImageMetadata{});

    // One step for it all.
    REQUIRE(document.history().size() == steps + 1);
    const auto& step = document.history().back();
    CHECK(step.kind == StepKind::whole_image_process);
    CHECK(step.description == "Crop on the whole image");
    CHECK_FALSE(step.target.has_value());
    REQUIRE(step.process.has_value());
    CHECK(step.process->process == "crop");
    CHECK(step.process->label == "Crop on the whole image");
    CHECK(step.replayable);

    // The composite has the new size, with the adjustment layer working on it.
    const auto rendered = document.render();
    CHECK(rendered->width() == 8);
    CHECK(rendered->height() == 4);
    CHECK(same_samples(*rendered, reference_composite(document)));

    // Undo brings back the old size and every image; redo the new ones.
    const auto after = snapshot(document);
    document.undo();
    CHECK(same_state(snapshot(document), before));
    CHECK(document.width() == width);
    CHECK(document.height() == height);
    CHECK(same_samples(*document.render(), reference_composite(document)));
    document.redo();
    CHECK(same_state(snapshot(document), after));
    CHECK(same_samples(*document.render(), reference_composite(document)));
}

TEST_CASE("after a crop, new layers, masks and selections have the new size", "[document]") {
    Document document(varied_image(width, height, 3, 1));
    document.apply(process("crop"), crop_parameters(3, 2, 6, 5));
    REQUIRE(document.width() == 6);
    REQUIRE(document.height() == 5);

    // The old size is refused, the new one taken.
    CHECK_THROWS_AS(document.add_pixel_layer(varied_image(width, height, 3, 2), "Old", 1),
                    DocumentError);
    CHECK_THROWS_MATCHES(document.set_selection(weight_image(width, height, 3)), DocumentError,
                         MessageMatches(ContainsSubstring("6 x 5")));
    const LayerId added = document.add_pixel_layer(varied_image(6, 5, 3, 2), "New", 1);
    document.set_layer_mask(added, weight_image(6, 5, 4));
    document.set_selection(weight_image(6, 5, 5));
    CHECK(same_samples(*document.render(), reference_composite(document)));

    // Processes that keep the size work on the cropped layers, with the selection.
    document.apply(process("midtone_stretch"), stretch_parameters(0.0, 0.25, 1.0),
                   Target{document.layer_at(0).id(), TargetPart::pixels});
    CHECK(document.layer_at(0).pixels()->width() == 6);

    // A second crop of the cropped image, undone step by step back to the start.
    document.apply(process("crop"), crop_parameters(1, 1, 0, 0));
    CHECK(document.width() == 5);
    CHECK(document.height() == 4);
    CHECK(document.layer(added).mask()->width() == 5);
    CHECK(document.selection()->image()->height() == 4);
    while (document.can_undo()) {
        document.undo();
    }
    CHECK(document.width() == width);
    CHECK(document.height() == height);
    CHECK(document.layer_count() == 1);
    while (document.can_redo()) {
        document.redo();
    }
    CHECK(document.width() == 5);
    CHECK(document.layer_count() == 2);
    CHECK(same_samples(*document.render(), reference_composite(document)));
}

TEST_CASE("a size-changing process that fails or is refused leaves everything as it was",
          "[document]") {
    Rich rich = rich_document();
    Document& document = rich.document;

    // A rectangle outside the image: the process's message, which names the image size.
    check_untouched<ProcessError>(
        document, [&] { document.apply(process("crop"), crop_parameters(10, 0, 5, 0)); },
        "Crop: the image is 13 x 7 pixels, but Left 10 plus Width 5 is 15");
    // Crop never acts on a single layer or mask.
    for (const TargetPart part : {TargetPart::pixels, TargetPart::mask}) {
        check_untouched<ProcessError>(
            document,
            [&] {
                document.apply(process("crop"), crop_parameters(1, 1, 2, 2),
                               Target{rich.stars, part});
            },
            "changes the image size, so it acts on the whole image");
    }
    // Parameters of another process.
    check_untouched<starbench::ParameterError>(
        document,
        [&] { document.apply(process("crop"), process("colour_balance").default_parameters()); },
        "the parameters belong to colour_balance");

    // Results that do not fit together: a mask of the wrong size or with more channels, and
    // mask values outside 0 to 1.
    const ResizeProcess masks_wrong([](const Image& input) {
        return Image(input.width() - (input.channels() == 1 ? 2 : 1), input.height(),
                     input.channels());
    });
    check_untouched<DocumentError>(
        document, [&] { document.apply(masks_wrong, masks_wrong.default_parameters()); },
        "Test Resize would make a layer mask 11 x 7 pixels with 1 channel, but it must be a "
        "single-channel image "
        "of the document's new size, 12 x 7 pixels.");
    const ResizeProcess masks_coloured(
        [](const Image& input) { return Image(input.width() - 1, input.height(), 3); });
    check_untouched<DocumentError>(
        document, [&] { document.apply(masks_coloured, masks_coloured.default_parameters()); },
        "Test Resize would make a layer mask 12 x 7 pixels with 3 channels");
    const ResizeProcess masks_bright([](const Image& input) {
        Image output(input.width() - 1, input.height(), input.channels());
        for (float& sample : output.samples()) {
            sample = 2.0F;
        }
        return output;
    });
    check_untouched<DocumentError>(
        document, [&] { document.apply(masks_bright, masks_bright.default_parameters()); },
        "Test Resize would give a layer mask a value outside 0 to 1");

    // Only the selection out of range: a document without masks.
    Document plain(varied_image(width, height, 3, 7));
    plain.set_selection(weight_image(width, height, 8));
    check_untouched<DocumentError>(
        plain, [&] { plain.apply(masks_bright, masks_bright.default_parameters()); },
        "Test Resize would give the selection a value outside 0 to 1");
}

TEST_CASE("pixel layers that come out in different sizes are refused", "[document]") {
    Document document(varied_image(width, height, 3, 1));
    Image marked = varied_image(width, height, 3, 2);
    marked.samples()[0] = 0.5F;
    document.add_pixel_layer(std::move(marked), "Marked", 1);
    const ResizeProcess uneven([](const Image& input) {
        const std::size_t cut = input.samples()[0] == 0.5F ? 2 : 1;
        return Image(input.width() - cut, input.height(), input.channels());
    });
    check_untouched<DocumentError>(
        document, [&] { document.apply(uneven, uneven.default_parameters()); },
        "Test Resize gave the pixel layers different sizes (12 x 7 pixels with 3 channels and "
        "11 x 7 pixels with 3 channels)");
}

TEST_CASE("a cancelled size-changing process leaves everything as it was", "[document]") {
    const unsigned threads = GENERATE(1U, 4U, 0U);
    CAPTURE(threads);
    Document document(varied_image(613, 409, 3, 11));
    const LayerId base = document.layer_at(0).id();
    document.set_layer_mask(base, weight_image(613, 409, 1));
    document.set_selection(weight_image(613, 409, 2));
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();
    const ParameterSet set = crop_parameters(10, 20, 500, 300);
    {
        std::atomic<bool> cancel{true};
        ExecutionContext context;
        context.cancel = &cancel;
        context.thread_limit = threads;
        CHECK_THROWS_AS(document.apply(process("crop"), set, context), ProcessCancelled);
    }
    {
        // Cancelled during the crop of the mask, after the pixels are done.
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.cancel = &cancel;
        context.thread_limit = threads;
        context.progress = [&](double fraction) {
            if (fraction > 0.8 && fraction < 1.0) {
                cancel = true;
            }
        };
        try {
            document.apply(process("crop"), set, context);
            CHECK(threads != 1);
            document.undo();
        } catch (const ProcessCancelled&) {
            CHECK(document.history().size() == steps);
        }
    }
    CHECK(same_state(snapshot(document), before));
    CHECK(document.history_position() == steps);
}

TEST_CASE("a whole-image step reports rising progress up to 1", "[document]") {
    Rich rich = rich_document();
    std::vector<double> fractions;
    bool other_thread = false;
    const auto caller = std::this_thread::get_id();
    ExecutionContext context;
    context.progress = [&](double fraction) {
        fractions.push_back(fraction);
        other_thread = other_thread || std::this_thread::get_id() != caller;
    };
    rich.document.apply(process("crop"), crop_parameters(1, 1, 10, 5), context);
    CHECK_FALSE(other_thread);
    REQUIRE_FALSE(fractions.empty());
    CHECK(fractions.back() == 1.0);
    CHECK(fractions.front() >= 0.0);
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));
}

TEST_CASE("replay applies size-changing steps to the whole image", "[document]") {
    // The same steps by hand and by replay: stretch the active layer, crop, stretch again.
    Rich by_hand = rich_document();
    by_hand.document.set_active_layer(by_hand.base);
    Rich replayed = rich_document();
    replayed.document.set_active_layer(replayed.base);
    const std::size_t steps = replayed.document.history().size();

    by_hand.document.apply(process("midtone_stretch"), stretch_parameters(0.0, 0.2, 1.0));
    by_hand.document.apply(process("crop"), crop_parameters(2, 1, 9, 5));
    by_hand.document.apply(process("midtone_stretch"), stretch_parameters(0.05, 0.5, 1.0));
    const ProcessSequence sequence = by_hand.document.process_sequence();
    REQUIRE(sequence.steps.size() == 3);

    replayed.document.replay(sequence);
    CHECK(replayed.document.history().size() == steps + 3);
    CHECK(replayed.document.history()[steps + 1].kind == StepKind::whole_image_process);
    CHECK(same_state(snapshot(replayed.document), snapshot(by_hand.document)));

    // A crop alone needs no target: it works with an adjustment layer active.
    Rich adjustment = rich_document();
    adjustment.document.set_active_layer(adjustment.stretch);
    adjustment.document.replay(
        ProcessSequence{{ProcessStep::from_parameters(crop_parameters(0, 0, 4, 4), "Crop")}});
    CHECK(adjustment.document.width() == 4);
}
