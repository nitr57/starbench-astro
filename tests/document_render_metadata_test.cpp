// SPDX-License-Identifier: GPL-3.0-or-later

// The render cache when the document's metadata changes: an adjustment layer whose process reads
// the metadata (ProcessDeclaration::reads_metadata) is computed again, with everything above it,
// and every other composite stays. set_metadata, header-only steps, undo and redo, hidden layers
// on standby, units and groups, copies, the cache limit, flattening and merging, and a replay
// that selects after a header step. Every composite is compared bit for bit with a render
// without cache and with the plain reference flattening.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

using starbench::Document;
using starbench::Image;
using starbench::ImageMetadata;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::HeaderOffsetProcess;
using starbench::test::identical;
using starbench::test::OffsetProcess;
using starbench::test::reference_composite;
using starbench::test::varied_image;

namespace {

constexpr std::size_t width = 12;
constexpr std::size_t height = 8;
constexpr std::size_t image_bytes = width * height * 3 * sizeof(float);

bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

/// The composite, compared bit for bit with a render of a copy without cache and with the plain
/// reference flattening (which hands the processes the document's metadata), and the number of
/// layers the render computed where it is given. after_render is called right after the
/// document's own render.
std::shared_ptr<const Image> render_computing(Document& document,
                                              std::optional<std::size_t> computed,
                                              const std::function<void()>& after_render = {}) {
    const std::shared_ptr<const Image> result = document.render();
    if (after_render) {
        after_render();
    }
    const starbench::RenderStatistics statistics = document.last_render_statistics();
    Document fresh = document;
    fresh.drop_render_cache();
    CHECK(same_samples(*result, *fresh.render()));
    CHECK(same_samples(*result, reference_composite(document)));
    if (computed) {
        CHECK(statistics.computed_layers == *computed);
    }
    return result;
}

using Runs = std::vector<std::size_t>;

/// From the bottom: Image, A (reads nothing of the header), R (reads TESTOFFS), C (reads
/// nothing), each with a process of its own, in a document whose TESTOFFS is 0.25.
struct HeaderStack {
    OffsetProcess a_process{"test_render_metadata_a"};
    HeaderOffsetProcess r_process{"test_render_metadata_r"};
    OffsetProcess c_process{"test_render_metadata_c"};
    Document document = [] {
        Image image = varied_image(width, height, 3, 1);
        image.metadata() = HeaderOffsetProcess::header(0.25);
        return Document(std::move(image));
    }();
    LayerId a = document.add_adjustment_layer(a_process, a_process.with_offset(0.125), "A", 1);
    LayerId r = document.add_adjustment_layer(r_process, r_process.with_offset(0.0625), "R", 2);
    LayerId c = document.add_adjustment_layer(c_process, c_process.with_offset(-0.125), "C", 3);

    [[nodiscard]] Runs runs() const {
        return {a_process.runs(), r_process.runs(), c_process.runs()};
    }

    /// render_computing, with the runs of the three processes during the document's own render
    /// in last_runs.
    std::shared_ptr<const Image> render(std::size_t computed) {
        const Runs before = runs();
        return render_computing(document, computed, [&] {
            const Runs after = runs();
            last_runs = Runs{after[0] - before[0], after[1] - before[1], after[2] - before[2]};
        });
    }
    Runs last_runs;
};

} // namespace

TEST_CASE("a change of the metadata computes the layers that read it, and those above",
          "[document][render][metadata]") {
    HeaderStack stack;
    Document& document = stack.document;
    const auto before = stack.render(3);

    // Before the fix, the render computed nothing here and showed R's composite from the old
    // header, which differs from a fresh render.
    document.set_metadata(HeaderOffsetProcess::header(0.5), "Change TESTOFFS");
    const auto after = stack.render(2);
    CHECK(stack.last_runs == Runs{0, 1, 1});
    CHECK_FALSE(same_samples(*after, *before));

    // Rendering again computes nothing.
    CHECK(stack.render(0) == after);
}

TEST_CASE("a change of the metadata leaves composites that cannot depend on it",
          "[document][render][metadata]") {
    // Pixel layers and processes that do not read the metadata.
    const OffsetProcess offset("test_render_metadata_plain");
    Document document(varied_image(width, height, 3, 1));
    const LayerId adjustment =
        document.add_adjustment_layer(offset, offset.with_offset(0.25), "Offset", 1);
    const LayerId pixels = document.add_pixel_layer(varied_image(width, height, 3, 2), "Top", 2);
    document.set_layer_opacity(pixels, 0.5);
    const auto before = render_computing(document, 2);

    document.set_metadata(HeaderOffsetProcess::header(0.5), "Change TESTOFFS");
    CHECK(render_computing(document, 0) == before);
    ImageMetadata other = HeaderOffsetProcess::header(0.5);
    other.icc_profile = {std::byte{1}, std::byte{2}};
    document.set_metadata(other, "Change the colour profile");
    CHECK(render_computing(document, 0) == before);
    CHECK(document.render_cache_memory() == 2 * image_bytes);
    static_cast<void>(adjustment);
}

TEST_CASE("a header-only step computes the layers that read the metadata",
          "[document][render][metadata]") {
    HeaderStack stack;
    Document& document = stack.document;
    stack.render(3);
    const Process* header = starbench::find_process("image_header");
    REQUIRE(header != nullptr);
    ParameterSet edits = header->default_parameters();

    // An edit of a keyword the process reads.
    edits.set("edits", std::string("set TESTOFFS = 0.75"));
    document.apply(*header, edits);
    stack.render(2);
    CHECK(stack.last_runs == Runs{0, 1, 1});

    // An edit of a keyword it ignores changes the metadata as well: R cannot tell which
    // keywords its process reads, so it is computed again, with the same result.
    const auto composite = stack.render(0);
    edits.set("edits", std::string("set OBJECT = 'Another field'"));
    document.apply(*header, edits);
    CHECK(same_samples(*stack.render(2), *composite));
}

TEST_CASE("undo and redo of a change of the metadata give the composite of each header",
          "[document][render][metadata][history]") {
    HeaderStack stack;
    Document& document = stack.document;
    const auto first = stack.render(3);
    document.set_metadata(HeaderOffsetProcess::header(-0.5), "Change TESTOFFS");
    const auto second = stack.render(2);

    document.undo();
    CHECK(same_samples(*stack.render(2), *first));
    CHECK(stack.last_runs == Runs{0, 1, 1});
    document.redo();
    CHECK(same_samples(*stack.render(2), *second));

    // A step that is not about the header, undone and redone, keeps the metadata: nothing
    // is computed but what the step changes.
    document.set_adjustment_parameters(stack.c, stack.c_process.with_offset(0.5));
    stack.render(1);
    document.undo();
    CHECK(same_samples(*stack.render(1), *second));
    CHECK(stack.last_runs == Runs{0, 0, 1});
}

TEST_CASE("a hidden layer that reads the metadata loses its kept composite when the metadata "
          "changes",
          "[document][render][metadata][visibility]") {
    HeaderStack stack;
    Document& document = stack.document;
    stack.render(3);
    // The top layer reads the header: R hidden, C on top.
    document.set_layer_visible(stack.r, false);
    stack.render(1);
    CHECK(document.render_cache_memory() == 3 * image_bytes);

    document.set_metadata(HeaderOffsetProcess::header(1.0), "Change TESTOFFS");
    // Nothing that takes part reads the header; R's kept composite is gone.
    stack.render(0);
    CHECK(document.render_cache_memory() == 2 * image_bytes);
    document.set_layer_visible(stack.r, true);
    stack.render(2);
    CHECK(stack.last_runs == Runs{0, 1, 1});

    // A hidden layer above one that reads the header loses its kept composite as well.
    document.set_layer_visible(stack.c, false);
    stack.render(0);
    document.set_metadata(HeaderOffsetProcess::header(0.125), "Change TESTOFFS");
    stack.render(1);
    CHECK(stack.last_runs == Runs{0, 1, 0});
    CHECK(document.render_cache_memory() == 2 * image_bytes);
    document.set_layer_visible(stack.c, true);
    stack.render(1);
    CHECK(stack.last_runs == Runs{0, 0, 1});

    // A hidden layer below it that reads nothing keeps its composite.
    document.set_layer_visible(stack.a, false);
    stack.render(2);
    CHECK(document.render_cache_memory() == 3 * image_bytes);
    document.set_metadata(HeaderOffsetProcess::header(-0.125), "Change TESTOFFS");
    stack.render(2);
    CHECK(document.render_cache_memory() == 3 * image_bytes);
    document.set_layer_visible(stack.a, true);
    stack.render(2);
    CHECK(stack.last_runs == Runs{0, 1, 1});
}

TEST_CASE("units and groups with a layer that reads the metadata",
          "[document][render][metadata][clip][group]") {
    const OffsetProcess offset("test_render_metadata_unit");
    const HeaderOffsetProcess reading("test_render_metadata_unit_reading");
    const int kind = GENERATE(0, 1, 2, 3);
    CAPTURE(kind);
    Image image = varied_image(width, height, 3, 1);
    image.metadata() = HeaderOffsetProcess::header(0.25);
    Document document(std::move(image));
    LayerId base{};
    if (kind == 0) {
        // A pixel base with the reading layer clipped to it.
        base = document.add_pixel_layer(varied_image(width, height, 3, 2), "Base", 1);
        document.set_layer_opacity(base, 0.5);
        const LayerId clipped =
            document.add_adjustment_layer(reading, reading.with_offset(0.125), "Clipped", 2);
        document.set_layer_clipped(clipped, true);
        document.add_adjustment_layer(offset, offset.with_offset(0.25), "Above", 3);
    } else if (kind == 1) {
        // The reading layer as an adjustment base, with a clipped layer that reads nothing.
        base = document.add_adjustment_layer(reading, reading.with_offset(0.125), "Base", 1);
        document.set_layer_opacity(base, 0.75);
        const LayerId clipped =
            document.add_adjustment_layer(offset, offset.with_offset(0.25), "Clipped", 2);
        document.set_layer_clipped(clipped, true);
    } else {
        // The reading layer in a group that mixes (kind 3) or changes nothing (kind 2).
        const LayerId inside =
            document.add_adjustment_layer(reading, reading.with_offset(0.125), "Inside", 1);
        const LayerId group = document.group_layer(inside, "Group");
        if (kind == 3) {
            document.set_layer_opacity(group, 0.5);
        }
        document.add_adjustment_layer(offset, offset.with_offset(0.25), "Above", 3);
    }
    // The top of a unit with a pixel base counts 2, since it does the base's mixing as well.
    const std::size_t all = kind == 1 || kind == 2 ? 2 : 3;
    render_computing(document, all);
    document.set_metadata(HeaderOffsetProcess::header(-0.25), "Change TESTOFFS");
    render_computing(document, all);
    render_computing(document, 0);
    document.undo();
    render_computing(document, all);
    static_cast<void>(base);
}

TEST_CASE("a copy of the document and the cache limit with a change of the metadata",
          "[document][render][metadata]") {
    HeaderStack stack;
    Document& document = stack.document;
    const auto shown = stack.render(3);

    // The copy changes its header; the original keeps its composites.
    Document copy = document;
    copy.set_metadata(HeaderOffsetProcess::header(2.0), "Change TESTOFFS");
    render_computing(copy, 2);
    CHECK(render_computing(document, 0) == shown);
    Document current = document.copy_of_current_state();
    current.set_metadata(HeaderOffsetProcess::header(-2.0), "Change TESTOFFS");
    render_computing(current, 2);
    CHECK(render_computing(document, 0) == shown);

    // With room for two composites the final one and the input of the active layer (R's) stay;
    // after the change R needs A's composite, which is gone.
    document.set_active_layer(stack.c);
    document.set_render_cache_limit(2 * image_bytes);
    render_computing(document, 0);
    document.set_metadata(HeaderOffsetProcess::header(3.0), "Change TESTOFFS");
    render_computing(document, 3);
    CHECK(document.render_cache_memory() == 2 * image_bytes);
}

TEST_CASE("flattening and merging a layer that reads the metadata after a change of it",
          "[document][render][metadata][merge]") {
    // A pixel layer directly below R: flattening into it while it does not cover what lies
    // below it makes its pixels the composite up to R, from the cache where it is valid;
    // flattening or merging into it while it covers runs R's process on its pixels.
    const int how = GENERATE(0, 1, 2);
    CAPTURE(how);
    HeaderStack stack;
    Document& document = stack.document;
    const LayerId pixels = document.add_pixel_layer(varied_image(width, height, 3, 3), "Pixels", 2);
    if (how == 0) {
        document.set_layer_opacity(pixels, 0.5);
    }
    // Covering, the pixel layer is where the render starts: R and C are computed.
    render_computing(document, how == 0 ? 4 : 2);
    // Changed and flattened without a render in between: the cache still holds R's composite
    // from the old header.
    document.set_metadata(HeaderOffsetProcess::header(0.375), "Change TESTOFFS");
    Document fresh = document;
    fresh.drop_render_cache();
    const std::shared_ptr<const Image> expected = fresh.render();

    if (how == 2) {
        document.merge_down(stack.r);
    } else {
        document.flatten_adjustment_layer(stack.r);
    }
    CHECK(same_samples(*render_computing(document, std::nullopt), *expected));
}

TEST_CASE("a replay that selects after a header step selects from the new composite",
          "[document][render][metadata][selection]") {
    HeaderStack stack;
    Document& document = stack.document;
    stack.render(3);
    const Process* header = starbench::find_process("image_header");
    const Process* select = starbench::find_process("brightness_selection");
    REQUIRE(header != nullptr);
    REQUIRE(select != nullptr);
    ParameterSet edits = header->default_parameters();
    edits.set("edits", std::string("set TESTOFFS = -0.375"));

    // What selecting gives after the header step, from a composite computed afresh.
    Document stepwise = document;
    stepwise.apply(*header, edits);
    stepwise.drop_render_cache();
    stepwise.select(*select, select->default_parameters(),
                    starbench::SelectionCombination::replace);
    REQUIRE(stepwise.selection());

    starbench::ProcessSequence sequence;
    sequence.steps.push_back(starbench::ProcessStep::from_parameters(edits, "Image Header"));
    starbench::ProcessStep selecting =
        starbench::ProcessStep::from_parameters(select->default_parameters(), "Select");
    selecting.selection_combination = starbench::SelectionCombination::replace;
    sequence.steps.push_back(selecting);
    document.replay(sequence);
    REQUIRE(document.selection());
    CHECK(identical(*document.selection()->image(), *stepwise.selection()->image()));
}

TEST_CASE("processes that read other images or ask the catalogue are no adjustment layers",
          "[document][render][metadata]") {
    // Their inputs can change without the document changing, so no cache key could hold them.
    Document document(varied_image(width, height, 3, 1));
    for (const char* identifier :
         {"linear_fit", "lrgb_combination", "spectrophotometric_colour_calibration",
          "broadband_star_colour"}) {
        CAPTURE(identifier);
        const Process* process = starbench::find_process(identifier);
        REQUIRE(process != nullptr);
        // Also with factors or functions found before, which need neither the catalogue nor
        // another image.
        std::vector<ParameterSet> sets{process->default_parameters()};
        if (std::string(identifier) == "linear_fit" ||
            std::string(identifier) == "spectrophotometric_colour_calibration") {
            sets.push_back(starbench::test::defaults_without_catalogue(*process));
        }
        for (const ParameterSet& parameters : sets) {
            CHECK_THROWS_WITH(document.add_adjustment_layer(*process, parameters, "Layer", 1),
                              Catch::Matchers::ContainsSubstring("cannot be an adjustment layer"));
        }
    }
    CHECK(document.layer_count() == 1);
}

TEST_CASE("random stacks give the right composite while the metadata changes",
          "[document][render][metadata]") {
    const OffsetProcess offset("test_render_metadata_random");
    const HeaderOffsetProcess reading("test_render_metadata_random_reading");
    const Process* stretch = starbench::find_process("midtone_stretch");
    REQUIRE(stretch != nullptr);
    const unsigned seed = GENERATE(range(1U, 31U));
    std::mt19937 generator(seed);
    const auto chance = [&](int percent) {
        return std::uniform_int_distribution<int>(0, 99)(generator) < percent;
    };
    const auto pick = [&](std::size_t count) {
        return std::uniform_int_distribution<std::size_t>(0, count - 1)(generator);
    };
    Image image = varied_image(width, height, 3, seed);
    image.metadata() = HeaderOffsetProcess::header(0.125);
    Document document(std::move(image));
    const std::size_t count = 3 + pick(5);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t position = 1 + pick(document.layer_count());
        LayerId id{};
        if (chance(25)) {
            id = document.add_pixel_layer(
                varied_image(width, height, 3, seed * 17U + static_cast<unsigned>(i)), "Pixel",
                position);
        } else if (chance(40)) {
            id = document.add_adjustment_layer(reading, reading.with_offset(0.0625), "Reading",
                                               position);
        } else if (chance(50)) {
            ParameterSet parameters = stretch->default_parameters();
            parameters.set("midtone", 0.3);
            id = document.add_adjustment_layer(*stretch, parameters, "Stretch", position);
        } else {
            id = document.add_adjustment_layer(offset, offset.with_offset(0.125), "Offset",
                                               position);
        }
        if (chance(40)) {
            document.set_layer_opacity(id, chance(50) ? 0.5 : 0.75);
        }
        if (chance(40) && !document.clip_problem(id)) {
            document.set_layer_clipped(id, true);
        }
        if (chance(20)) {
            const LayerId group = document.group_layer(id, "Group");
            if (chance(50)) {
                document.set_layer_opacity(group, 0.5);
            }
        }
    }

    for (int operation = 0; operation < 30; ++operation) {
        const std::vector<LayerId> ids = document.layer_ids();
        const LayerId id = ids[pick(ids.size())];
        const int what = std::uniform_int_distribution<int>(0, 9)(generator);
        if (what < 3) {
            // A new header, or the same values again (no step).
            const double value = 0.0625 * static_cast<double>(pick(4));
            document.set_metadata(HeaderOffsetProcess::header(value), "Change TESTOFFS");
        } else if (what < 6) {
            document.set_layer_visible(id, !document.layer(id).visible());
        } else if (what == 6) {
            document.set_layer_opacity(id, chance(30) ? 0.0 : 0.5);
        } else if (what == 7 && document.layer(id).kind() == LayerKind::adjustment &&
                   document.layer(id).process() == &reading) {
            document.set_adjustment_parameters(id, reading.with_offset(0.0625 * operation));
        } else if (what == 8 && document.history_position() > 0) {
            document.undo();
        } else if (document.history_position() < document.history().size()) {
            document.redo();
        }
        const std::shared_ptr<const Image> result = document.render();
        Document fresh = document;
        fresh.drop_render_cache();
        CHECK(same_samples(*result, *fresh.render()));
        CHECK(same_samples(*result, reference_composite(document)));
    }
}
