// SPDX-License-Identifier: GPL-3.0-or-later

// What the process of an adjustment layer receives (Document::adjustment_input) and what it
// depends on (adjustment_input_key): bit for bit the image the render hands the process, for a
// layer on the composite, clipped to a pixel or an adjustment base, in a group that mixes, with
// a hidden layer below and with nothing below; taken from the render cache without computing,
// with the document, its history and its render cache left as they were; the same whatever the
// layer's own visibility, opacity and parameters and the layers above it, and another after a
// change below, a move, clipping or releasing, and back after undo.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::BlendMode;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::LayerId;
using starbench::NewPixelLayer;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessDeclaration;
using starbench::test::identical;
using starbench::test::OffsetProcess;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

constexpr std::size_t width = 11;
constexpr std::size_t height = 8;

ProcessDeclaration recording_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "test_recording";
    declaration.label = "Test Recording";
    declaration.summary = "Adds a number to every sample and keeps what it received.";
    declaration.description = "A process for the tests of the document model.";
    declaration.keeps_size = true;
    declaration.parameters = {
        starbench::ParameterDeclaration{
            .identifier = "offset",
            .label = "Offset",
            .help = "Added to every sample.",
            .kind = starbench::RealParameter{.default_value = 0.125,
                                             .minimum = -10.0,
                                             .maximum = 10.0,
                                             .step = 0.001,
                                             .scale = starbench::ControlScale::linear,
                                             .unit = "",
                                             .decimals = 3},
            .advanced = false},
    };
    return declaration;
}

/// A process that adds "offset" to every sample and keeps a copy of the last image it received.
class RecordingProcess final : public Process {
  public:
    RecordingProcess() : Process(recording_declaration()) {}

    [[nodiscard]] ParameterSet with_offset(double offset) const {
        ParameterSet set = default_parameters();
        set.set("offset", offset);
        return set;
    }

    /// The image of the last run, without metadata, and the number of runs.
    [[nodiscard]] std::optional<Image> received() const {
        const std::scoped_lock lock(mutex_);
        return received_;
    }
    [[nodiscard]] std::size_t runs() const {
        const std::scoped_lock lock(mutex_);
        return runs_;
    }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& /*context*/) const override {
        {
            const std::scoped_lock lock(mutex_);
            received_ = input;
            received_->metadata() = {};
            ++runs_;
        }
        Image output = input;
        const auto offset = static_cast<float>(parameters.real("offset"));
        for (float& sample : output.samples()) {
            sample += offset;
        }
        return output;
    }

  private:
    mutable std::mutex mutex_;
    mutable std::optional<Image> received_;
    mutable std::size_t runs_ = 0;
};

/// Whether the samples of two images are bit-identical (metadata is not compared).
bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

/// What the render hands the recording process of the document: rendered on a copy with a cache
/// of its own, so that every layer is computed. The layer must take part.
Image handed_over(const Document& document, const RecordingProcess& recording) {
    Document copy = document.copy_of_current_state();
    copy.drop_render_cache();
    const std::size_t before = recording.runs();
    static_cast<void>(copy.render());
    REQUIRE(recording.runs() == before + 1);
    return *recording.received();
}

/// What adjustment_input gives, checked to leave the document as it was and to agree with its
/// key; null for none.
std::shared_ptr<const Image> input_of(Document& document, LayerId layer) {
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();
    const std::size_t position = document.history_position();
    const std::size_t cache = document.render_cache_memory();
    std::shared_ptr<const Image> input = document.adjustment_input(layer);
    CHECK(same_state(snapshot(document), before));
    CHECK(document.history().size() == steps);
    CHECK(document.history_position() == position);
    CHECK(document.render_cache_memory() == cache);
    CHECK(document.adjustment_input_key(layer).empty() == (input == nullptr));
    return input;
}

} // namespace

TEST_CASE("the input of an adjustment layer is the composite the render hands its process",
          "[document][adjustment_input]") {
    OffsetProcess offset;
    RecordingProcess recording;
    Document document(varied_image(width, height, 3, 1));
    const LayerId image = document.active_layer();
    const LayerId stars = document.add_pixel_layer(varied_image(width, height, 3, 2), "Stars", 1);
    document.set_layer_blend_mode(stars, BlendMode::screen);
    document.set_layer_opacity(stars, 0.6);
    document.set_layer_mask(stars, weight_image(width, height, 3));
    const LayerId lift = document.add_adjustment_layer(offset, offset.with_offset(0.1), "Lift", 2);
    document.set_layer_mask(lift, weight_image(width, height, 4));
    const LayerId stretch =
        document.add_adjustment_layer(recording, recording.with_offset(0.5), "Stretch", 3);
    document.set_layer_opacity(stretch, 0.4);

    const Image expected = handed_over(document, recording);
    static_cast<void>(document.render());
    // Rendered: taken from the cache, nothing is computed.
    const std::size_t runs = offset.runs();
    const std::shared_ptr<const Image> input = input_of(document, stretch);
    REQUIRE(input != nullptr);
    CHECK(same_samples(*input, expected));
    CHECK(offset.runs() == runs);
    CHECK(input_of(document, stretch) == input);
    // Without a cache it is computed, as render computes it, and the cache stays empty.
    Document fresh = document.copy_of_current_state();
    fresh.drop_render_cache();
    const std::shared_ptr<const Image> computed = input_of(fresh, stretch);
    REQUIRE(computed != nullptr);
    CHECK(same_samples(*computed, expected));
    CHECK(offset.runs() == runs + 1);
    CHECK(fresh.render_cache_memory() == 0);

    // The key stays for the layer's own parameters, visibility and opacity and a layer above
    // it, also one that covers it; so does the input.
    const std::vector<std::uint64_t> key = document.adjustment_input_key(stretch);
    REQUIRE_FALSE(key.empty());
    document.set_adjustment_parameters(stretch, recording.with_offset(0.75));
    document.set_layer_opacity(stretch, 0.0);
    document.set_layer_visible(stretch, false);
    const LayerId cover = document.add_pixel_layer(varied_image(width, height, 3, 5), "Cover", 4);
    CHECK(document.adjustment_input_key(stretch) == key);
    const std::shared_ptr<const Image> unchanged = input_of(document, stretch);
    REQUIRE(unchanged != nullptr);
    CHECK(same_samples(*unchanged, expected));
    document.remove_layer(cover);
    document.set_layer_visible(stretch, true);
    document.set_layer_opacity(stretch, 0.4);
    CHECK(document.adjustment_input_key(stretch) == key);

    // A change below gives another key and input; undo gives the first back.
    document.set_adjustment_parameters(lift, offset.with_offset(0.3));
    CHECK(document.adjustment_input_key(stretch) != key);
    const Image changed = handed_over(document, recording);
    CHECK_FALSE(same_samples(changed, expected));
    CHECK(same_samples(*input_of(document, stretch), changed));
    document.undo();
    CHECK(document.adjustment_input_key(stretch) == key);
    CHECK(same_samples(*input_of(document, stretch), expected));

    // Moved below Lift: the composite below Lift.
    document.move_layer(stretch, 2);
    REQUIRE(document.position_of(stretch) == 2);
    CHECK(document.adjustment_input_key(stretch) != key);
    CHECK(same_samples(*input_of(document, stretch), handed_over(document, recording)));
    document.undo();
    CHECK(document.adjustment_input_key(stretch) == key);

    // Only an adjustment layer has an input.
    CHECK_THROWS_MATCHES(document.adjustment_input(image), DocumentError,
                         MessageMatches(ContainsSubstring("only an adjustment layer")));
    CHECK_THROWS_AS(document.adjustment_input_key(image), DocumentError);
    CHECK_THROWS_AS(document.adjustment_input(LayerId{9999}), DocumentError);
}

TEST_CASE("the input of a clipped adjustment layer is the content of its unit there",
          "[document][adjustment_input]") {
    OffsetProcess offset;
    RecordingProcess recording;
    Document document(varied_image(width, height, 1, 6));
    const LayerId stars = document.add_pixel_layer(varied_image(width, height, 1, 7), "Stars", 1);
    document.set_layer_opacity(stars, 0.5);
    const LayerId stretch =
        document.add_adjustment_layer(recording, recording.with_offset(0.2), "Stretch", 2, true);
    REQUIRE(document.clip_base(stretch) == stars);

    // The lowest layer clipped to a pixel base receives the base's samples themselves.
    CHECK(input_of(document, stretch) == document.layer(stars).pixels());
    CHECK(same_samples(handed_over(document, recording), *document.layer(stars).pixels()));
    // Also where the base is hidden.
    const std::vector<std::uint64_t> on_base = document.adjustment_input_key(stretch);
    document.set_layer_visible(stars, false);
    CHECK(document.adjustment_input_key(stretch) == on_base);
    CHECK(input_of(document, stretch) == document.layer(stars).pixels());
    document.set_layer_visible(stars, true);

    // Above another clipped layer: what that one made of the base's samples.
    const LayerId tint = document.add_pixel_layer(
        varied_image(width, height, 1, 8), "Tint", 2,
        NewPixelLayer{
            .blend_mode = BlendMode::multiply, .opacity = 0.7, .source = {}, .clipped = true});
    REQUIRE(document.clip_base(tint) == stars);
    CHECK(document.adjustment_input_key(stretch) != on_base);
    static_cast<void>(document.render());
    CHECK(same_samples(*input_of(document, stretch), handed_over(document, recording)));

    // Released: the composite below it, the unit mixed in.
    document.set_layer_clipped(stretch, false);
    const Image released = handed_over(document, recording);
    CHECK(same_samples(*input_of(document, stretch), released));
    document.undo();
    REQUIRE(document.clip_base(stretch) == stars);

    // Clipped to an adjustment base: the base's process on the composite below the unit.
    Document adjusted(varied_image(width, height, 3, 9));
    const LayerId lift = adjusted.add_adjustment_layer(offset, offset.with_offset(0.3), "Lift", 1);
    adjusted.set_layer_opacity(lift, 0.5);
    const LayerId clipped =
        adjusted.add_adjustment_layer(recording, recording.with_offset(0.1), "Stretch", 2, true);
    REQUIRE(adjusted.clip_base(clipped) == lift);
    const Image content = handed_over(adjusted, recording);
    CHECK(same_samples(*input_of(adjusted, clipped), content));
    // The same with the layer hidden, the base hidden or at an opacity of 0.
    adjusted.set_layer_visible(clipped, false);
    adjusted.set_layer_opacity(lift, 0.0);
    CHECK(same_samples(*input_of(adjusted, clipped), content));
}

TEST_CASE("the input of an adjustment layer in a group passes through the group",
          "[document][adjustment_input]") {
    OffsetProcess offset;
    RecordingProcess recording;
    Document document(varied_image(width, height, 3, 10));
    const LayerId stars = document.add_pixel_layer(varied_image(width, height, 3, 11), "Stars", 1);
    document.set_layer_opacity(stars, 0.8);
    const LayerId group = document.group_layer(stars, "Glow");
    document.set_layer_opacity(group, 0.5);
    document.set_layer_mask(group, weight_image(width, height, 12));
    // Inside the group above Stars, and a group below it that mixes.
    const LayerId stretch = document.add_adjustment_layer(
        recording, recording.with_offset(0.3), "Stretch", document.position_of(stars) + 1);
    REQUIRE(document.layer(stretch).parent() == group);
    const Image inside = handed_over(document, recording);
    static_cast<void>(document.render());
    CHECK(same_samples(*input_of(document, stretch), inside));

    // The group hidden or at an opacity of 0: what the layer would receive if it were shown.
    const std::vector<std::uint64_t> key = document.adjustment_input_key(stretch);
    document.set_layer_visible(group, false);
    CHECK(document.adjustment_input_key(stretch) == key);
    CHECK(same_samples(*input_of(document, stretch), inside));
    document.set_layer_visible(group, true);

    // Above the group: the group mixed with what lies below it.
    const LayerId above = document.add_adjustment_layer(offset, offset.with_offset(0.05), "Above",
                                                        document.layer_count());
    REQUIRE(document.layer(above).parent() == LayerId{});
    document.move_layer(stretch, LayerId{}, document.children().size());
    REQUIRE(document.layer(stretch).parent() == LayerId{});
    CHECK(document.adjustment_input_key(stretch) != key);
    CHECK(same_samples(*input_of(document, stretch), handed_over(document, recording)));
}

TEST_CASE("an adjustment layer receives nothing where no layer below it takes part",
          "[document][adjustment_input]") {
    RecordingProcess recording;
    Document document(varied_image(width, height, 1, 13));
    const LayerId image = document.active_layer();
    const LayerId veil = document.add_pixel_layer(varied_image(width, height, 1, 14), "Veil", 1);
    document.set_layer_visible(veil, false);
    const LayerId stretch =
        document.add_adjustment_layer(recording, recording.with_offset(0.1), "Stretch", 2);

    // A hidden layer below is left out: the image's samples themselves.
    CHECK(input_of(document, stretch) == document.layer(image).pixels());
    CHECK(same_samples(handed_over(document, recording), *document.layer(image).pixels()));

    // Nothing below that takes part: no input, an empty key.
    document.set_layer_visible(image, false);
    CHECK(input_of(document, stretch) == nullptr);
    CHECK(document.adjustment_input_key(stretch).empty());
    document.set_layer_visible(image, true);
    document.move_layer(stretch, 0);
    REQUIRE(document.position_of(stretch) == 0);
    CHECK(input_of(document, stretch) == nullptr);
}

TEST_CASE("the input of an adjustment layer depends on the layers that make it",
          "[document][adjustment_input]") {
    OffsetProcess offset;
    RecordingProcess recording;
    Document document(varied_image(width, height, 3, 15));
    const LayerId image = document.active_layer();
    const LayerId lift = document.add_adjustment_layer(offset, offset.with_offset(0.1), "Lift", 1);
    const LayerId stretch =
        document.add_adjustment_layer(recording, recording.with_offset(0.2), "Stretch", 2);
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 16), "Top", 3);
    document.set_layer_opacity(top, 0.5);

    CHECK(document.adjustment_input_depends_on(stretch, image));
    CHECK(document.adjustment_input_depends_on(stretch, lift));
    // Not on itself, nor on a layer above it.
    CHECK_FALSE(document.adjustment_input_depends_on(stretch, stretch));
    CHECK_FALSE(document.adjustment_input_depends_on(stretch, top));
    CHECK_FALSE(document.adjustment_input_depends_on(lift, stretch));
    // Not on a hidden layer, which takes no part.
    document.set_layer_visible(lift, false);
    CHECK_FALSE(document.adjustment_input_depends_on(stretch, lift));
    document.set_layer_visible(lift, true);
    // Not on a layer below a pixel layer that covers everything below it.
    const LayerId cover = document.add_pixel_layer(varied_image(width, height, 3, 17), "Cover", 2);
    CHECK(document.adjustment_input_depends_on(stretch, cover));
    CHECK_FALSE(document.adjustment_input_depends_on(stretch, lift));
    CHECK_FALSE(document.adjustment_input_depends_on(stretch, image));
    document.remove_layer(cover);

    // Clipped to a pixel base: on the base alone, not on what lies below the unit.
    const LayerId stars = document.add_pixel_layer(varied_image(width, height, 3, 18), "Stars", 3);
    const LayerId clipped = document.add_adjustment_layer(recording, recording.with_offset(0.3),
                                                          "Star Stretch", 4, true);
    REQUIRE(document.clip_base(clipped) == stars);
    CHECK(document.adjustment_input_depends_on(clipped, stars));
    CHECK_FALSE(document.adjustment_input_depends_on(clipped, image));
    CHECK_FALSE(document.adjustment_input_depends_on(clipped, lift));
    CHECK_FALSE(document.adjustment_input_depends_on(clipped, stretch));
    CHECK(document.adjustment_input_depends_on(stretch, image));
    CHECK_THROWS_AS(document.adjustment_input_depends_on(stretch, LayerId{9999}), DocumentError);
    CHECK_THROWS_AS(document.adjustment_input_depends_on(image, stretch), DocumentError);
}

TEST_CASE("a layer clipped above another of a unit with a pixel base depends on the unit alone",
          "[document][adjustment_input]") {
    // From the bottom: Background, Stars (a pixel base at half opacity), Tint clipped to it,
    // Stretch clipped to it above Tint, and Above, an adjustment layer over the unit. Stretch
    // receives Tint applied to the samples of Stars, whatever lies below the unit.
    OffsetProcess offset;
    RecordingProcess recording;
    Document document(varied_image(width, height, 3, 31));
    const LayerId background = document.active_layer();
    const LayerId stars = document.add_pixel_layer(varied_image(width, height, 3, 32), "Stars", 1);
    document.set_layer_opacity(stars, 0.5);
    const LayerId tint =
        document.add_adjustment_layer(offset, offset.with_offset(0.1), "Tint", 2, true);
    const LayerId stretch =
        document.add_adjustment_layer(recording, recording.with_offset(0.2), "Stretch", 3, true);
    const LayerId above =
        document.add_adjustment_layer(offset, offset.with_offset(0.05), "Above", 4);
    REQUIRE(document.clip_base(stretch) == stars);

    CHECK(document.adjustment_input_depends_on(stretch, stars));
    CHECK(document.adjustment_input_depends_on(stretch, tint));
    CHECK_FALSE(document.adjustment_input_depends_on(stretch, background));
    CHECK_FALSE(document.adjustment_input_depends_on(tint, background));
    // The layer above the unit receives the unit mixed with what lies below it.
    CHECK(document.adjustment_input_depends_on(above, background));
    CHECK(document.adjustment_input_depends_on(above, stretch));

    // Bit for bit what the render hands the process, from the cache and computed.
    const Image expected = handed_over(document, recording);
    static_cast<void>(document.render());
    const std::shared_ptr<const Image> input = input_of(document, stretch);
    REQUIRE(input != nullptr);
    CHECK(same_samples(*input, expected));
    Document fresh = document.copy_of_current_state();
    fresh.drop_render_cache();
    const std::shared_ptr<const Image> computed = input_of(fresh, stretch);
    REQUIRE(computed != nullptr);
    CHECK(same_samples(*computed, expected));

    // Switching the base mask changes the final mix alone.
    fresh.set_layer_mask(stars, starbench::test::weight_image(width, height, 1));
    const auto clipped = fresh.adjustment_input_key(stretch);
    const auto composite = fresh.adjustment_input_key(above);
    CHECK(same_samples(*input_of(fresh, stretch), expected));
    fresh.set_layer_mask_enabled(stars, false);
    CHECK(fresh.adjustment_input_key(stretch) == clipped);
    CHECK(fresh.adjustment_input_key(above) != composite);
    CHECK(same_samples(*input_of(fresh, stretch), expected));

    // A change of Background leaves the key and the input, and the render takes Tint's
    // composite from the cache.
    const std::vector<std::uint64_t> key = document.adjustment_input_key(stretch);
    const std::vector<std::uint64_t> above_key = document.adjustment_input_key(above);
    document.apply(offset, offset.with_offset(0.3), starbench::Target{background});
    CHECK(document.adjustment_input_key(stretch) == key);
    CHECK(document.adjustment_input_key(above) != above_key);
    const std::size_t runs = offset.runs();
    static_cast<void>(document.render());
    // Above alone is computed again; Tint is not.
    CHECK(offset.runs() == runs + 1);
    CHECK(same_samples(*input_of(document, stretch), expected));
    CHECK(same_samples(handed_over(document, recording), expected));
    // A change of Stars changes both.
    document.apply(offset, offset.with_offset(0.3), starbench::Target{stars});
    CHECK(document.adjustment_input_key(stretch) != key);
    CHECK_FALSE(same_samples(*input_of(document, stretch), expected));
    CHECK(same_samples(*input_of(document, stretch), handed_over(document, recording)));
}

TEST_CASE("whether the process of an adjustment layer runs in the render is the render's plan",
          "[document][adjustment_input]") {
    OffsetProcess offset;
    RecordingProcess recording;
    Document document(varied_image(width, height, 3, 41));
    const LayerId image = document.active_layer();
    const LayerId lift = document.add_adjustment_layer(offset, offset.with_offset(0.1), "Lift", 1);
    const LayerId stars = document.add_pixel_layer(varied_image(width, height, 3, 42), "Stars", 2);
    document.set_layer_opacity(stars, 0.5);
    const LayerId stretch =
        document.add_adjustment_layer(recording, recording.with_offset(0.2), "Stretch", 3, true);
    const auto runs = [&](LayerId layer) {
        const bool planned = document.adjustment_runs_in_render(document.position_of(layer));
        // What the render computes: the process runs where the plan says it does.
        Document copy = document.copy_of_current_state();
        copy.drop_render_cache();
        const std::size_t before = layer == stretch ? recording.runs() : offset.runs();
        static_cast<void>(copy.render());
        const std::size_t after = layer == stretch ? recording.runs() : offset.runs();
        CHECK(planned == (after > before));
        return planned;
    };
    CHECK(runs(lift));
    CHECK(runs(stretch));
    CHECK_FALSE(document.adjustment_runs_in_render(document.position_of(image)));
    // Below a pixel layer that covers everything below it.
    const LayerId cover = document.add_pixel_layer(varied_image(width, height, 3, 43), "Cover", 2);
    CHECK_FALSE(runs(lift));
    CHECK(runs(stretch));
    document.remove_layer(cover);
    // Clipped to a hidden base, though the layer itself is visible.
    document.set_layer_visible(stars, false);
    CHECK(document.layer_takes_part(document.position_of(stretch)));
    CHECK_FALSE(runs(stretch));
    CHECK(runs(lift));
    document.set_layer_visible(stars, true);
    // Hidden itself.
    document.set_layer_visible(lift, false);
    CHECK_FALSE(runs(lift));
    CHECK_THROWS_AS(document.adjustment_runs_in_render(99), DocumentError);
}
