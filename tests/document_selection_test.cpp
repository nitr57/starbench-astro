// SPDX-License-Identifier: GPL-3.0-or-later

// The selection steps of the document (starbench/document.h): selections made with a process and
// combined with the selection there is, processes applied to the selection, switching it off and
// on. Every step through undo, redo, move_to, replay and the history storage (images kept in
// memory, recomputed and read back from disk); the combinations against the mixing rule
// computed here; crops; grey_weights; processes applied through the selection; the refusals; and
// the descriptions of the steps.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::Document;
using starbench::DocumentError;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;
using starbench::ProcessSequence;
using starbench::SelectionCombination;
using starbench::StateLocation;
using starbench::StepKind;
using starbench::test::DocumentSnapshot;
using starbench::test::identical;
using starbench::test::reference_mix;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::weight_image;

namespace {

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

/// brightness_selection on the samples as they are.
ParameterSet brightness(double lower, double upper, double softness) {
    ParameterSet parameters = process("brightness_selection").default_parameters();
    parameters.set("lower", lower);
    parameters.set("upper", upper);
    parameters.set("softness", softness);
    parameters.set("brightness", std::string("samples"));
    return parameters;
}

ParameterSet stretch(double midtone) {
    ParameterSet parameters = process("midtone_stretch").default_parameters();
    parameters.set("midtone", midtone);
    return parameters;
}

ParameterSet morphology(const char* operation, double radius) {
    ParameterSet parameters = process("morphological_filter").default_parameters();
    parameters.set("operation", std::string(operation));
    parameters.set("radius", radius);
    return parameters;
}

/// A small star field: a sky of about 0.05 with uniform noise, a slope of light from left to
/// right and Gaussian stars of FWHM 3 pixels, with header keywords from varied_image.
Image field(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image = starbench::test::varied_image(width, height, channels, seed);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> noise(-0.005F, 0.005F);
    for (std::size_t c = 0; c < channels; ++c) {
        auto plane = image.plane(c);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                plane[y * width + x] = 0.05F +
                                       0.2F * static_cast<float>(x) / static_cast<float>(width) +
                                       noise(generator);
            }
        }
    }
    const double sigma = 3.0 / 2.3548;
    for (std::size_t star = 0; star < 6; ++star) {
        const double cx = static_cast<double>((star * 37 + 11) % width);
        const double cy = static_cast<double>((star * 23 + 7) % height);
        const double peak = 0.3 + 0.1 * static_cast<double>(star);
        for (std::size_t c = 0; c < channels; ++c) {
            auto plane = image.plane(c);
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    const double dx = static_cast<double>(x) - cx;
                    const double dy = static_cast<double>(y) - cy;
                    plane[y * width + x] += static_cast<float>(
                        peak * std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma)));
                }
            }
        }
    }
    return image;
}

/// The result r of a process that makes a selection, on an image as the document's composite.
Image result_of(const Process& selection, const ParameterSet& parameters, Image image) {
    selection.apply(image, parameters);
    REQUIRE(image.channels() == 1);
    return image;
}

HistorySettings settings(std::size_t memory_budget, std::filesystem::path directory = {},
                         double recompute_limit = 1e9) {
    HistorySettings result;
    result.memory_budget = memory_budget;
    result.directory = std::move(directory);
    result.recompute_limit = recompute_limit;
    return result;
}

/// Where the storage keeps the images of the history.
enum class Kept { memory, recomputed, disk };

HistoryStorage storage_for(Kept kept, const std::string& name) {
    switch (kept) {
    case Kept::memory:
        return HistoryStorage(settings(std::size_t{1} << 40U));
    case Kept::recomputed:
        // Nothing in memory: images with a recipe are recomputed, the others written to disk.
        return HistoryStorage(settings(0, starbench::test::fresh_directory(name)));
    case Kept::disk:
        // No step is cheap enough to be recomputed: every image is written to disk.
        return HistoryStorage(settings(0, starbench::test::fresh_directory(name), -1.0));
    }
    return HistoryStorage(settings(0));
}

/// Applies steps and keeps a snapshot of every state, position by position.
class Recorder {
  public:
    explicit Recorder(Document& document) : document_(document) {
        states_.push_back(snapshot(document));
    }

    /// Takes the snapshot after a step made on the document, and checks its kind and words.
    void recorded(StepKind kind, const std::string& description) {
        REQUIRE(document_.history_position() == states_.size());
        const auto& step = document_.history().back();
        CHECK(step.kind == kind);
        CHECK(step.description == description);
        states_.push_back(snapshot(document_));
    }

    [[nodiscard]] std::size_t end() const { return states_.size() - 1; }

    /// Undoes everything, redoes everything, then moves to every state in a scrambled order,
    /// comparing every state with its snapshot.
    void check_every_state(const HistoryStorage& storage) {
        while (document_.history_position() > 0) {
            storage.wait_until_idle();
            REQUIRE(document_.can_undo());
            document_.undo();
            check_current();
        }
        while (document_.history_position() < end()) {
            storage.wait_until_idle();
            REQUIRE(document_.can_redo());
            document_.redo();
            check_current();
        }
        for (std::size_t i = 0; i <= end(); ++i) {
            const std::size_t position = (i * 7 + 3) % (end() + 1);
            storage.wait_until_idle();
            REQUIRE(document_.can_move_to(position));
            document_.move_to(position);
            check_current();
        }
    }

  private:
    void check_current() {
        const std::size_t position = document_.history_position();
        CAPTURE(position);
        CHECK(same_state(snapshot(document_), states_.at(position)));
    }

    Document& document_;
    std::vector<DocumentSnapshot> states_;
};

/// One step of every kind that concerns the selection, and processes through it, recorded.
void selection_steps(Document& document, Recorder& recorder) {
    const Process& stars = process("star_selection");
    const Process& bright = process("brightness_selection");

    document.select(stars, stars.default_parameters(), SelectionCombination::replace);
    recorder.recorded(StepKind::select_by_process, "Select with Star Selection");
    // The brightness as shown stretched, the default.
    ParameterSet shown = bright.default_parameters();
    shown.set("lower", 0.6);
    document.select(bright, shown, SelectionCombination::add);
    recorder.recorded(StepKind::select_by_process, "Add Range Selection to the selection");
    document.set_selection_enabled(false);
    recorder.recorded(StepKind::switch_selection, "Switch the selection off");
    document.select(bright, brightness(0.0, 0.1, 0.05), SelectionCombination::subtract);
    recorder.recorded(StepKind::select_by_process, "Subtract Range Selection from the selection");
    CHECK(document.selection()->enabled());
    document.invert_selection();
    recorder.recorded(StepKind::invert_selection, "Invert the selection");
    document.select(bright, brightness(0.1, 1.0, 0.1), SelectionCombination::intersect);
    recorder.recorded(StepKind::select_by_process, "Intersect the selection with Range Selection");
    CHECK(document.selection()->inverted());
    document.feather_selection(1.5);
    recorder.recorded(StepKind::process_on_selection, "Feather the selection (radius 1.5 px)");
    CHECK_FALSE(document.selection()->inverted());
    document.grow_selection(2.0);
    recorder.recorded(StepKind::process_on_selection, "Grow the selection by 2 px");
    document.invert_selection();
    recorder.recorded(StepKind::invert_selection, "Invert the selection");
    document.shrink_selection(1.25);
    recorder.recorded(StepKind::process_on_selection, "Shrink the selection by 1.25 px");
    document.apply_to_selection(process("morphological_filter"), morphology("open", 1.0));
    recorder.recorded(StepKind::process_on_selection, "Morphological Filter on the selection");
    document.apply(process("midtone_stretch"), stretch(0.3));
    recorder.recorded(StepKind::process, "Histogram Stretch on 'Image'");
    document.set_selection_enabled(false);
    recorder.recorded(StepKind::switch_selection, "Switch the selection off");
    document.apply(process("midtone_stretch"), stretch(0.4));
    recorder.recorded(StepKind::process, "Histogram Stretch on 'Image'");
    document.set_selection_enabled(true);
    recorder.recorded(StepKind::switch_selection, "Switch the selection on");
    document.set_selection(weight_image(document.width(), document.height(), 3));
    recorder.recorded(StepKind::set_selection, "Set the selection");
    document.clear_selection();
    recorder.recorded(StepKind::clear_selection, "Clear the selection");
}

/// The replayable selection steps of selection_steps, and a process through the selection.
void replayable_steps(Document& document) {
    const Process& bright = process("brightness_selection");
    document.select(process("star_selection"), process("star_selection").default_parameters(),
                    SelectionCombination::replace);
    document.select(bright, brightness(0.3, 0.6, 0.2), SelectionCombination::add);
    document.select(bright, brightness(0.0, 0.1, 0.05), SelectionCombination::subtract);
    document.select(bright, brightness(0.1, 1.0, 0.1), SelectionCombination::intersect);
    document.feather_selection(1.5);
    document.grow_selection(2.0);
    document.shrink_selection(1.0);
    document.apply_to_selection(process("morphological_filter"), morphology("close", 1.5));
    document.apply(process("midtone_stretch"), stretch(0.3));
}

/// The new stored samples of a combination, by the rule of Document::select, from the stored
/// samples s and the flag of the selection there is and the result r.
std::vector<float> combined_samples(const Image& stored, bool inverted, const Image& result,
                                    SelectionCombination combination) {
    std::vector<float> samples(stored.samples().size());
    const bool to_one = (combination == SelectionCombination::add) != inverted;
    const bool complement = combination == SelectionCombination::intersect;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto r = static_cast<double>(result.samples()[i]);
        samples[i] =
            reference_mix(stored.samples()[i], to_one ? 1.0F : 0.0F, complement ? 1.0 - r : r);
    }
    return samples;
}

bool same_samples(std::span<const float> a, std::span<const float> b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](float x, float y) {
               return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
           });
}

} // namespace

TEST_CASE("selection steps go through undo, redo and move_to wherever their images are kept",
          "[document][selection]") {
    for (const Kept kept : {Kept::memory, Kept::recomputed, Kept::disk}) {
        CAPTURE(static_cast<int>(kept));
        const HistoryStorage storage =
            storage_for(kept, "selection-steps-" + std::to_string(static_cast<int>(kept)));
        Document document(field(48, 40, 3, 5), storage);
        Recorder recorder(document);
        selection_steps(document, recorder);
        storage.wait_until_idle();

        std::size_t recomputed = 0;
        std::size_t on_disk = 0;
        for (std::size_t position = 0; position <= recorder.end(); ++position) {
            CAPTURE(position);
            const StateLocation location = document.state_info(position).location;
            CHECK(location != StateLocation::unavailable);
            recomputed += location == StateLocation::recomputed ? 1U : 0U;
            on_disk += location == StateLocation::disk ? 1U : 0U;
            if (kept == Kept::memory) {
                CHECK(location == StateLocation::memory);
            }
        }
        if (kept == Kept::recomputed) {
            CHECK(recomputed > 0);
            CHECK(document.history_memory() == 0);
        }
        if (kept == Kept::disk) {
            CHECK(on_disk > 0);
            CHECK(recomputed == 0);
            CHECK(document.history_memory() == 0);
        }
        recorder.check_every_state(storage);
    }
}

TEST_CASE("selection steps are replayed on another image", "[document][selection]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        CAPTURE(channels);
        Document original(field(40, 32, channels, 8));
        replayable_steps(original);
        // A step that is not replayable changes nothing in the sequence.
        original.set_selection_enabled(false);
        original.set_selection_enabled(true);
        const ProcessSequence sequence = original.process_sequence();
        REQUIRE(sequence.steps.size() == 9);
        CHECK(sequence.steps[0].selection_combination == SelectionCombination::replace);
        CHECK(sequence.steps[1].selection_combination == SelectionCombination::add);
        CHECK(sequence.steps[2].selection_combination == SelectionCombination::subtract);
        CHECK(sequence.steps[3].selection_combination == SelectionCombination::intersect);
        for (std::size_t i = 0; i < 4; ++i) {
            CHECK_FALSE(sequence.steps[i].on_selection);
        }
        for (std::size_t i = 4; i < 8; ++i) {
            CHECK(sequence.steps[i].on_selection);
            CHECK_FALSE(sequence.steps[i].selection_combination.has_value());
        }
        CHECK(sequence.steps[4].process == "gaussian_blur");
        CHECK(sequence.steps[5].process == "morphological_filter");
        CHECK_FALSE(sequence.steps[8].on_selection);
        CHECK_FALSE(sequence.steps[8].selection_combination.has_value());
        CHECK(starbench::process_sequence(original.history()).steps.size() == 9);

        Document copy(field(40, 32, channels, 8));
        copy.replay(sequence);
        REQUIRE(copy.history().size() == 9);
        for (std::size_t i = 0; i < 9; ++i) {
            CAPTURE(i);
            CHECK(copy.history()[i].kind == original.history()[i].kind);
            CHECK(copy.history()[i].description == original.history()[i].description);
            CHECK(copy.history()[i].replayable);
        }
        REQUIRE(copy.selection().has_value());
        CHECK(identical(*copy.selection()->image(), *original.selection()->image()));
        CHECK(copy.selection()->inverted() == original.selection()->inverted());
        CHECK(copy.selection()->enabled());
        CHECK(identical(*copy.layer_at(0).pixels(), *original.layer_at(0).pixels()));

        // Undone step by step to the image without a selection.
        while (copy.history_position() > 0) {
            copy.undo();
        }
        CHECK_FALSE(copy.selection().has_value());
        CHECK(same_samples(copy.layer_at(0).pixels()->samples(),
                           field(40, 32, channels, 8).samples()));
    }

    // A sequence that selects with a process that does not make a selection is refused before
    // anything is applied.
    Document document(field(20, 16, 1, 2));
    ProcessSequence wrong;
    wrong.steps.push_back(starbench::ProcessStep::from_parameters(stretch(0.3), "Stretch"));
    wrong.steps.back().selection_combination = SelectionCombination::add;
    CHECK_THROWS_MATCHES(
        document.replay(wrong), ProcessError,
        Catch::Matchers::MessageMatches(ContainsSubstring("which does not make a selection")));
    CHECK(document.history().empty());

    // A step on the selection without a selection is refused, and nothing is kept.
    ProcessSequence feather;
    ParameterSet blur = process("gaussian_blur").default_parameters();
    feather.steps.push_back(starbench::ProcessStep::from_parameters(blur, "Feather"));
    feather.steps.back().on_selection = true;
    CHECK_THROWS_AS(document.replay(feather), DocumentError);
    CHECK(document.history().empty());
}

TEST_CASE("selections are combined by the mixing rule", "[document][selection]") {
    const Image image = field(36, 28, 3, 11);
    const Process& bright = process("brightness_selection");
    // Soft limits, so that the result has many weights between 0 and 1.
    const ParameterSet parameters = brightness(0.08, 0.2, 0.15);
    const Image result = result_of(bright, parameters, image);
    REQUIRE(std::any_of(result.samples().begin(), result.samples().end(),
                        [](float r) { return r > 0.0F && r < 1.0F; }));
    const Image stored = weight_image(36, 28, 4);

    for (const SelectionCombination combination :
         {SelectionCombination::replace, SelectionCombination::add, SelectionCombination::subtract,
          SelectionCombination::intersect}) {
        for (const bool inverted : {false, true}) {
            for (const bool enabled : {true, false}) {
                CAPTURE(static_cast<int>(combination), inverted, enabled);
                Document document(image);
                document.set_selection(stored);
                if (inverted) {
                    document.invert_selection();
                }
                document.set_selection_enabled(enabled);
                document.select(bright, parameters, combination);
                const auto& selection = document.selection();
                REQUIRE(selection.has_value());
                // A selection that was switched off takes part; the new one is switched on.
                CHECK(selection->enabled());
                if (combination == SelectionCombination::replace) {
                    CHECK_FALSE(selection->inverted());
                    CHECK(same_samples(selection->image()->samples(), result.samples()));
                    continue;
                }
                CHECK(selection->inverted() == inverted);
                CHECK(same_samples(selection->image()->samples(),
                                   combined_samples(stored, inverted, result, combination)));
                // The weights are the set operations on the weights w before and r.
                for (std::size_t y = 0; y < 28; ++y) {
                    for (std::size_t x = 0; x < 36; ++x) {
                        const double s = stored.samples()[y * 36 + x];
                        const double w = inverted ? 1.0 - s : s;
                        const double r = result.samples()[y * 36 + x];
                        const double expected =
                            combination == SelectionCombination::add        ? w + (1.0 - w) * r
                            : combination == SelectionCombination::subtract ? w * (1.0 - r)
                                                                            : w * r;
                        CAPTURE(x, y, w, r);
                        REQUIRE(std::abs(selection->weight(x, y) - expected) <= 1e-6);
                    }
                }
            }
        }
    }

    // Without a selection: replace, add and intersect take the result, subtract takes it away
    // from everything (the result, inverted).
    for (const SelectionCombination combination :
         {SelectionCombination::replace, SelectionCombination::add, SelectionCombination::subtract,
          SelectionCombination::intersect}) {
        CAPTURE(static_cast<int>(combination));
        Document document(image);
        document.select(bright, parameters, combination);
        REQUIRE(document.selection().has_value());
        CHECK(same_samples(document.selection()->image()->samples(), result.samples()));
        CHECK(document.selection()->inverted() == (combination == SelectionCombination::subtract));
        CHECK(document.selection()->enabled());
        REQUIRE(document.history().size() == 1);
        CHECK(document.history()[0].process->selection_combination == combination);
    }
}

TEST_CASE("the selection is switched off and on", "[document][selection]") {
    const Image image = field(30, 24, 3, 13);
    Document document(image);
    CHECK_THROWS_MATCHES(
        document.set_selection_enabled(false), DocumentError,
        Catch::Matchers::MessageMatches(ContainsSubstring("There is no selection to switch off")));
    CHECK_THROWS_AS(document.set_selection_enabled(true), DocumentError);
    CHECK(document.history().empty());

    const Image weights = weight_image(30, 24, 6);
    document.set_selection(weights);
    const auto samples = document.selection()->image();
    CHECK(document.selection()->enabled());
    // Switching on what is on records nothing.
    document.set_selection_enabled(true);
    CHECK(document.history().size() == 1);

    document.set_selection_enabled(false);
    REQUIRE(document.history().size() == 2);
    CHECK(document.history().back().kind == StepKind::switch_selection);
    CHECK_FALSE(document.history().back().replayable);
    CHECK_FALSE(document.selection()->enabled());
    // Only the flag changed: the weights are the same image.
    CHECK(document.selection()->image() == samples);
    document.set_selection_enabled(false);
    CHECK(document.history().size() == 2);

    // Switched off, a process acts everywhere.
    document.apply(process("midtone_stretch"), stretch(0.3));
    Image everywhere = image;
    process("midtone_stretch").apply(everywhere, stretch(0.3));
    CHECK(same_samples(document.layer_at(0).pixels()->samples(), everywhere.samples()));

    // Inverting keeps the flag; a new selection image switches it on.
    document.invert_selection();
    CHECK_FALSE(document.selection()->enabled());
    CHECK(document.selection()->inverted());
    document.feather_selection(1.0);
    CHECK(document.selection()->enabled());
    document.set_selection_enabled(false);
    document.set_selection(weights);
    CHECK(document.selection()->enabled());
    document.set_selection_enabled(false);
    document.select(process("star_selection"), process("star_selection").default_parameters(),
                    SelectionCombination::add);
    CHECK(document.selection()->enabled());

    // Undo and redo restore the flag.
    document.undo();
    CHECK_FALSE(document.selection()->enabled());
    document.undo();
    CHECK(document.selection()->enabled());
    document.redo();
    CHECK_FALSE(document.selection()->enabled());

    // A whole-image step keeps the flag.
    ParameterSet crop = process("crop").default_parameters();
    crop.set("width", std::int64_t{20});
    crop.set("height", std::int64_t{10});
    document.apply(process("crop"), crop);
    REQUIRE(document.selection().has_value());
    CHECK_FALSE(document.selection()->enabled());
}

TEST_CASE("a crop keeps the selection and crops it", "[document][selection]") {
    const Image weights = weight_image(30, 24, 7);
    for (const bool inverted : {false, true}) {
        for (const bool enabled : {true, false}) {
            CAPTURE(inverted, enabled);
            Document document(field(30, 24, 3, 17));
            document.set_selection(weights);
            if (inverted) {
                document.invert_selection();
            }
            document.set_selection_enabled(enabled);
            const DocumentSnapshot before = snapshot(document);

            ParameterSet crop = process("crop").default_parameters();
            crop.set("left", std::int64_t{4});
            crop.set("top", std::int64_t{3});
            crop.set("width", std::int64_t{19});
            crop.set("height", std::int64_t{13});
            document.apply(process("crop"), crop);
            CHECK(document.width() == 19);
            CHECK(document.height() == 13);
            REQUIRE(document.selection().has_value());
            const Image& cropped = *document.selection()->image();
            REQUIRE(cropped.width() == 19);
            REQUIRE(cropped.height() == 13);
            REQUIRE(cropped.channels() == 1);
            for (std::size_t y = 0; y < 13; ++y) {
                for (std::size_t x = 0; x < 19; ++x) {
                    CAPTURE(x, y);
                    REQUIRE(std::bit_cast<std::uint32_t>(cropped.samples()[y * 19 + x]) ==
                            std::bit_cast<std::uint32_t>(weights.samples()[(y + 3) * 30 + x + 4]));
                }
            }
            CHECK(document.selection()->inverted() == inverted);
            CHECK(document.selection()->enabled() == enabled);

            document.undo();
            CHECK(same_state(snapshot(document), before));
        }
    }
}

TEST_CASE("grey_weights makes weights from an image", "[document][selection]") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();
    Image mono(4, 3, 1);
    const std::vector<float> values{0.25F, -0.5F, 1.5F,  nan,   infinity, -infinity,
                                    0.0F,  1.0F,  -0.0F, 0.75F, 1e-30F,   0.999F};
    std::copy(values.begin(), values.end(), mono.samples().begin());
    mono.metadata() = starbench::test::varied_image(4, 3, 1).metadata();
    const Image from_mono = starbench::grey_weights(mono);
    REQUIRE(from_mono.width() == 4);
    REQUIRE(from_mono.height() == 3);
    REQUIRE(from_mono.channels() == 1);
    const std::vector<float> expected{0.25F, 0.0F, 1.0F, 0.0F,  1.0F,   0.0F,
                                      0.0F,  1.0F, 0.0F, 0.75F, 1e-30F, 0.999F};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CAPTURE(i);
        CHECK(from_mono.samples()[i] == expected[i]);
    }

    // Colour: the luminance in double precision, rounded once, limited to 0..1.
    Image colour = starbench::test::varied_image(23, 17, 3, 9);
    starbench::test::add_special_values(colour, 9);
    const Image from_colour = starbench::grey_weights(colour);
    REQUIRE(from_colour.channels() == 1);
    for (std::size_t i = 0; i < colour.plane(0).size(); ++i) {
        const double luminance = 0.2126 * static_cast<double>(colour.plane(0)[i]) +
                                 0.7152 * static_cast<double>(colour.plane(1)[i]) +
                                 0.0722 * static_cast<double>(colour.plane(2)[i]);
        const float wanted =
            std::isnan(luminance) ? 0.0F : static_cast<float>(std::clamp(luminance, 0.0, 1.0));
        CAPTURE(i, luminance);
        // Equal values; a zero may have either sign.
        REQUIRE(from_colour.samples()[i] == wanted);
    }

    // Two channels: the first.
    Image two(4, 3, 2);
    std::copy(values.begin(), values.end(), two.plane(0).begin());
    std::fill(two.plane(1).begin(), two.plane(1).end(), 0.5F);
    CHECK(same_samples(starbench::grey_weights(two).samples(), from_mono.samples()));

    // The weights can be set as the selection as they are.
    Document document(field(23, 17, 3, 3));
    document.set_selection(from_colour, "Set the selection from 'colour.fits'");
    CHECK(document.history().back().description == "Set the selection from 'colour.fits'");
    CHECK(document.history().back().kind == StepKind::set_selection);

    CHECK_THROWS_AS(starbench::grey_weights(Image{}), DocumentError);
}

TEST_CASE("a process through a selection is mixed by its weights", "[document][selection]") {
    const Image image = field(40, 30, 3, 19);
    const Process& stars = process("star_selection");
    const Image weights = result_of(stars, stars.default_parameters(), image);
    REQUIRE(std::any_of(weights.samples().begin(), weights.samples().end(),
                        [](float w) { return w > 0.0F && w < 1.0F; }));
    Image processed = image;
    process("midtone_stretch").apply(processed, stretch(0.25));

    for (const bool inverted : {false, true}) {
        CAPTURE(inverted);
        Document document(image);
        document.select(stars, stars.default_parameters(), SelectionCombination::replace);
        if (inverted) {
            document.invert_selection();
        }
        document.apply(process("midtone_stretch"), stretch(0.25));
        const Image& result = *document.layer_at(0).pixels();
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t i = 0; i < weights.samples().size(); ++i) {
                const auto w = static_cast<double>(weights.samples()[i]);
                const float expected =
                    reference_mix(image.plane(c)[i], processed.plane(c)[i], inverted ? 1.0 - w : w);
                CAPTURE(c, i, w);
                REQUIRE(std::bit_cast<std::uint32_t>(result.plane(c)[i]) ==
                        std::bit_cast<std::uint32_t>(expected));
            }
        }
    }
}

TEST_CASE("processes that make a selection are not applied to pixels or used as layers",
          "[document][selection]") {
    Document document(field(24, 20, 3, 21));
    const DocumentSnapshot before = snapshot(document);
    for (const char* identifier : {"star_selection", "brightness_selection"}) {
        CAPTURE(identifier);
        const Process& selection = process(identifier);
        CHECK_THROWS_MATCHES(document.apply(selection, selection.default_parameters()),
                             DocumentError,
                             Catch::Matchers::MessageMatches(ContainsSubstring(
                                 "It makes a selection: use it to select instead.")));
        CHECK_THROWS_MATCHES(
            document.add_adjustment_layer(selection, selection.default_parameters(), "Stars", 1),
            ProcessError,
            Catch::Matchers::MessageMatches(
                ContainsSubstring("this process makes a selection, so it cannot be an "
                                  "adjustment layer")));
        CHECK(same_state(snapshot(document), before));
        CHECK(document.history().empty());
    }

    // Selecting with a process that does not make a selection, and acting on a selection that
    // is not there, are refused too.
    CHECK_THROWS_MATCHES(
        document.select(process("midtone_stretch"), stretch(0.3), SelectionCombination::replace),
        ProcessError,
        Catch::Matchers::MessageMatches(ContainsSubstring("does not make a selection")));
    CHECK_THROWS_MATCHES(document.feather_selection(2.0), DocumentError,
                         Catch::Matchers::MessageMatches(ContainsSubstring(
                             "There is no selection for Gaussian Blur to act on")));
    CHECK_THROWS_AS(document.grow_selection(2.0), DocumentError);
    // A process that changes the size cannot act on the selection.
    document.set_selection(weight_image(24, 20, 2));
    ParameterSet crop = process("crop").default_parameters();
    crop.set("width", std::int64_t{10});
    CHECK_THROWS_AS(document.apply_to_selection(process("crop"), crop), ProcessError);
    // Parameters that fail the check of the process are refused.
    CHECK_THROWS_AS(document.select(process("brightness_selection"), brightness(0.7, 0.2, 0.1),
                                    SelectionCombination::add),
                    starbench::ParameterError);
    CHECK(document.history().size() == 1);
}

TEST_CASE("selection steps describe what they did", "[document][selection]") {
    Document document(field(24, 20, 1, 23));
    const Process& bright = process("brightness_selection");
    document.select(bright, brightness(0.2, 0.8, 0.1), SelectionCombination::replace);
    document.select(bright, brightness(0.2, 0.8, 0.1), SelectionCombination::add);
    document.select(bright, brightness(0.2, 0.8, 0.1), SelectionCombination::subtract);
    document.select(bright, brightness(0.2, 0.8, 0.1), SelectionCombination::intersect);
    document.feather_selection(3.0);
    document.feather_selection(0.75);
    document.grow_selection(3.0);
    document.shrink_selection(2.5);
    document.apply_to_selection(process("morphological_filter"), morphology("close", 2.0));
    document.apply_to_selection(process("midtone_stretch"), stretch(0.4));
    document.set_selection_enabled(false);
    document.set_selection_enabled(true);
    document.invert_selection();
    document.set_selection(weight_image(24, 20, 1));
    document.clear_selection();
    const std::vector<std::string> expected{
        "Select with Range Selection",
        "Add Range Selection to the selection",
        "Subtract Range Selection from the selection",
        "Intersect the selection with Range Selection",
        "Feather the selection (radius 3 px)",
        "Feather the selection (radius 0.75 px)",
        "Grow the selection by 3 px",
        "Shrink the selection by 2.5 px",
        "Morphological Filter on the selection",
        "Histogram Stretch on the selection",
        "Switch the selection off",
        "Switch the selection on",
        "Invert the selection",
        "Set the selection",
        "Clear the selection",
    };
    REQUIRE(document.history().size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CAPTURE(i);
        CHECK(document.history()[i].description == expected[i]);
        // The steps with a process carry the description as the label of their process step.
        if (document.history()[i].process) {
            CHECK(document.history()[i].process->label == expected[i]);
            CHECK(document.history()[i].replayable);
            CHECK_FALSE(document.history()[i].target.has_value());
        }
    }
    CHECK(document.history()[0].kind == StepKind::select_by_process);
    CHECK(document.history()[4].kind == StepKind::process_on_selection);
    CHECK(document.history()[10].kind == StepKind::switch_selection);
    // The sequence of the replayable steps keeps their words as labels.
    const ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 10);
    for (std::size_t i = 0; i < 10; ++i) {
        CHECK(sequence.steps[i].label == expected[i]);
    }
}

TEST_CASE("feathering reaches a radius of 5000 while growing and shrinking stop at 100",
          "[document][selection]") {
    // A single selected pixel on a line of 4096 feathered beyond radius 100: the weights are the
    // Gaussian Blur of the selection, within 0..1 (the step is not refused), and 0 exactly beyond
    // the reach of 4 radii.
    const Process& blur = process("gaussian_blur");
    for (const double radius : {101.0, 5000.0}) {
        CAPTURE(radius);
        Image weights(4096, 1, 1);
        weights.plane(0)[100] = 1.0F;
        Document document(field(4096, 1, 1, 7));
        document.set_selection(weights);
        document.feather_selection(radius);
        const Image& feathered = *document.selection()->image();
        Image expected = weights;
        ParameterSet parameters = blur.default_parameters();
        parameters.set("radius", radius);
        blur.apply(expected, parameters);
        expected.metadata() = {};
        CHECK(identical(feathered, expected));
        const std::size_t reach = static_cast<std::size_t>(std::ceil(4.0 * radius));
        for (std::size_t x = 0; x < 4096; ++x) {
            CAPTURE(x);
            const float w = feathered.plane(0)[x];
            CHECK(w >= 0.0F);
            CHECK(w <= 1.0F);
            if (x > 100 + reach) {
                CHECK(std::bit_cast<std::uint32_t>(w) == 0U);
            }
        }
        CHECK(feathered.plane(0)[100] > 0.0F);
    }

    Document document(field(64, 48, 1, 9));
    document.set_selection(weight_image(64, 48, 3));
    const std::size_t steps = document.history().size();
    CHECK_THROWS(document.feather_selection(5000.5));
    CHECK_THROWS(document.grow_selection(100.5));
    CHECK_THROWS(document.shrink_selection(100.5));
    CHECK(document.history().size() == steps);
    document.grow_selection(100.0);
    document.shrink_selection(100.0);
    CHECK(document.history().size() == steps + 2);
}
