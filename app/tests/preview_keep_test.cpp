// SPDX-License-Identifier: GPL-3.0-or-later

// The kept result of an ended preview (ImageSession::end_preview, show_preview): switched off and
// on again with nothing changed, a preview shows its result at once and computes nothing; every
// change of what it was computed from computes it anew; the kept result counts in the render
// cache's memory and obeys its limit and the budget of all images; the preview of an adjustment
// layer's settings, the Preview switch of a process window and a window that follows another image
// and comes back do the same; a preview that failed is asked again. The computations are counted by
// the process itself.

#include "app_test_support.h"
#include "compute_devices.h"
#include "image_session.h"
#include "parameter_form.h"
#include "process_window.h"
#include "render_cache_budget.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/process.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_test_macros.hpp>

#include <QCheckBox>
#include <QCoreApplication>
#include <QObject>

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>

using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::SelectionCombination;
using starbench::SelectionShape;
using starbench::app::ComputeChoice;
using starbench::app::ImageSession;
using starbench::app::PreviewChoice;
using starbench::app::ProcessWindow;
using starbench::app::StepResult;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

/// Adds "offset" to every sample, or fails when "fail" is on, and counts how often it computed.
class CountingProcess final : public starbench::Process {
  public:
    CountingProcess() : Process(make_declaration()) {}

    [[nodiscard]] ParameterSet with(double offset, bool fail = false) const {
        ParameterSet parameters = default_parameters();
        parameters.set("offset", offset);
        parameters.set("fail", fail);
        return parameters;
    }

    [[nodiscard]] int computations() const noexcept { return computations_.load(); }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const starbench::ExecutionContext& /*context*/) const override {
        ++computations_;
        if (parameters.boolean("fail")) {
            throw starbench::ProcessError("Test Counting: failing as the test asked");
        }
        Image output(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto offset = static_cast<float>(parameters.real("offset"));
        const auto in = input.samples();
        const auto out = output.samples();
        for (std::size_t i = 0; i < in.size(); ++i) {
            out[i] = in[i] + offset;
        }
        return output;
    }

  private:
    static starbench::ProcessDeclaration make_declaration() {
        starbench::ProcessDeclaration declaration;
        declaration.identifier = "test_counting";
        declaration.label = "Test Counting";
        declaration.summary = "Adds a number to every sample, or fails.";
        declaration.description = "A process for the tests of the kept preview.";
        declaration.parameters = {
            starbench::ParameterDeclaration{.identifier = "offset",
                                            .label = "Offset",
                                            .help = "Added to every sample.",
                                            .kind = starbench::RealParameter{.default_value = 0.0,
                                                                             .minimum = -1.0,
                                                                             .maximum = 1.0,
                                                                             .step = 0.001,
                                                                             .scale = {},
                                                                             .unit = "",
                                                                             .decimals = 3},
                                            .advanced = false},
            starbench::ParameterDeclaration{.identifier = "fail",
                                            .label = "Fail",
                                            .help = "Makes the process fail.",
                                            .kind =
                                                starbench::BooleanParameter{.default_value = false},
                                            .advanced = false},
        };
        return declaration;
    }

    mutable std::atomic<int> computations_{0};
};

const ComputeChoice cpu{std::nullopt, QStringLiteral("CPU")};

/// Runs a step of the session and waits for its end; requires that it did not fail.
void run(ImageSession& session, const std::function<bool(QObject*)>& start) {
    QObject owner;
    std::optional<StepResult> outcome;
    QObject::connect(&session, &ImageSession::step_finished, &owner,
                     [&](QObject* from, const StepResult& result) {
                         if (from == &owner) {
                             outcome = result;
                         }
                     });
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return outcome.has_value() && !session.busy(); }));
    REQUIRE(outcome->kind != StepResult::Kind::failed);
    REQUIRE(outcome->kind != StepResult::Kind::cancelled);
    REQUIRE(outcome->kind != StepResult::Kind::gpu_failed);
}

/// Waits until the exact result of the latest request is shown.
void wait_for_result(const ImageSession& session) {
    REQUIRE(wait_until([&] {
        return session.shown().preview_result && !session.preview_busy() && !session.shown().quick;
    }));
}

/// Lets queued work and signals run, so that a computation that was started would be seen.
void settle() {
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents();
    }
}

/// Owns a preview of the counting process on a session.
struct Fixture {
    explicit Fixture(Image image = starbench::app::test::linear_image(40, 30, 3, 5))
        : session(environment.session(std::move(image), QStringLiteral("keep.fits"))) {}

    /// Shows the preview with the parameters and waits for its result; returns the number of
    /// computations it took.
    int show(const ParameterSet& parameters, const PreviewChoice& choice = cpu) {
        const int before = process.computations();
        session->show_preview(&owner, process, parameters, choice);
        wait_for_result(*session);
        return process.computations() - before;
    }

    /// Shows the preview and switches it off again; requires that its result is kept.
    void keep(const ParameterSet& parameters, const PreviewChoice& choice = cpu) {
        show(parameters, choice);
        session->end_preview(&owner);
        REQUIRE(session->preview_kept());
    }

    SessionEnvironment environment;
    CountingProcess process;
    std::unique_ptr<ImageSession> session;
    QObject owner;
};

} // namespace

TEST_CASE("preview keep: switched off and on with nothing changed, it computes nothing",
          "[app][preview][preview_keep]") {
    Fixture fixture;
    ImageSession& session = *fixture.session;
    const ParameterSet parameters = fixture.process.with(0.25);
    CHECK(fixture.show(parameters) == 1);
    const std::shared_ptr<const Image> first = session.shown().image;
    const std::size_t memory = session.render_cache_memory();
    const std::size_t entries = fixture.environment.log.entries().size();

    session.end_preview(&fixture.owner);
    CHECK(session.preview_owner() == nullptr);
    CHECK(session.preview_kept());
    // The kept result counts in the render cache's memory: one image of the preview.
    CHECK(session.render_cache_memory() == memory + first->sample_count() * sizeof(float));
    CHECK(session.shown().image == session.image());

    // Asked again: shown at once, the same result, nothing computed, nothing new in the console.
    for (int round = 0; round < 3; ++round) {
        const int before = fixture.process.computations();
        session.show_preview(&fixture.owner, fixture.process, parameters, cpu);
        const ImageSession::Shown shown = session.shown();
        CHECK(shown.preview);
        CHECK(shown.preview_result);
        CHECK_FALSE(shown.quick);
        CHECK_FALSE(session.preview_busy());
        CHECK(shown.image == first);
        CHECK(session.exact_generation() == session.preview_generation());
        settle();
        CHECK(fixture.process.computations() == before);
        CHECK(identical(*session.shown().image, *first));
        CHECK_FALSE(session.preview_kept());
        CHECK(session.render_cache_memory() == memory);
        session.end_preview(&fixture.owner);
        CHECK(session.preview_kept());
    }
    CHECK(fixture.environment.log.entries().size() == entries);

    // Apply can take the same reference even after the preview window closed.
    const int before = fixture.process.computations();
    run(session,
        [&](QObject* owner) { return session.apply(owner, fixture.process, parameters, cpu); });
    CHECK(fixture.process.computations() == before);
    CHECK_FALSE(session.preview_kept());
    CHECK(identical(*session.image(), *first));
}

TEST_CASE("preview keep: another parameter, device or accuracy computes anew",
          "[app][preview][preview_keep]") {
    Fixture fixture;
    ImageSession& session = *fixture.session;
    const ParameterSet parameters = fixture.process.with(0.25);

    SECTION("a changed parameter") {
        fixture.keep(parameters);
        CHECK(fixture.show(fixture.process.with(0.3)) == 1);
        // The other preview dropped the kept result: the first parameters compute again.
        session.end_preview(&fixture.owner);
        CHECK(fixture.show(parameters) == 1);
    }
    SECTION("another device: the fast variant on a device asked for") {
        fixture.keep(parameters);
        // An index that is no device: the fast variant cannot open it, and the preview is
        // computed as the step, which is a computation all the same.
        CHECK(fixture.show(parameters, PreviewChoice(cpu, 999)) == 1);
    }
    SECTION("another accuracy of the layers") {
        fixture.keep(parameters);
        session.set_device_source([] {
            return ComputeChoice{std::nullopt, QStringLiteral("CPU"), starbench::GpuAccuracy::fast};
        });
        CHECK(fixture.show(parameters) == 1);
    }
    SECTION("another owner with the same request is served as well") {
        fixture.keep(parameters);
        QObject other;
        const int before = fixture.process.computations();
        session.show_preview(&other, fixture.process, parameters, cpu);
        CHECK(session.shown().preview_result);
        CHECK(session.preview_owner() == &other);
        settle();
        CHECK(fixture.process.computations() == before);
    }
}

TEST_CASE("preview keep: a change of the document computes anew", "[app][preview][preview_keep]") {
    Fixture fixture;
    ImageSession& session = *fixture.session;
    const ParameterSet parameters = fixture.process.with(0.25);
    const auto& curves = starbench::app::test::process("curves");
    const auto step = [&] {
        run(session, [&](QObject* owner) {
            return session.apply(owner, curves, curves.default_parameters(), cpu);
        });
    };

    SECTION("a step") {
        fixture.keep(parameters);
        step();
        CHECK_FALSE(session.preview_kept());
        CHECK(fixture.show(parameters) == 1);
    }
    SECTION("undo and redo") {
        step();
        fixture.keep(parameters);
        run(session, [&](QObject* owner) { return session.undo(owner); });
        CHECK_FALSE(session.preview_kept());
        CHECK(fixture.show(parameters) == 1);
        session.end_preview(&fixture.owner);
        run(session, [&](QObject* owner) { return session.redo(owner); });
        CHECK_FALSE(session.preview_kept());
        CHECK(fixture.show(parameters) == 1);
    }
    SECTION("showing or hiding a layer, and its mask") {
        run(session, [&](QObject* owner) { return session.add_pixel_layer(owner, true); });
        const LayerId top = session.document().active_layer();
        fixture.keep(parameters);
        run(session, [&](QObject* owner) { return session.set_layer_visible(owner, top, false); });
        CHECK_FALSE(session.preview_kept());
        CHECK(fixture.show(parameters) == 1);
        session.end_preview(&fixture.owner);

        run(session, [&](QObject* owner) { return session.set_layer_visible(owner, top, true); });
        run(session, [&](QObject* owner) { return session.add_layer_mask(owner, top, false); });
        fixture.keep(parameters);
        run(session,
            [&](QObject* owner) { return session.set_layer_mask_enabled(owner, top, false); });
        CHECK_FALSE(session.preview_kept());
        CHECK(fixture.show(parameters) == 1);
    }
    SECTION("another active layer") {
        const LayerId bottom = session.document().active_layer();
        run(session, [&](QObject* owner) { return session.add_pixel_layer(owner, true); });
        fixture.keep(parameters);
        REQUIRE(session.set_active_layer(&fixture.owner, bottom));
        CHECK_FALSE(session.preview_kept());
        CHECK(fixture.show(parameters) == 1);
    }
    SECTION("a selection") {
        fixture.keep(parameters);
        run(session, [&](QObject* owner) {
            return session.select_shape(owner, SelectionShape::rectangle(2, 2, 20, 15), 0.0,
                                        SelectionCombination::replace);
        });
        CHECK_FALSE(session.preview_kept());
        CHECK(fixture.show(parameters) == 1);
    }
}

TEST_CASE("preview keep: the kept result obeys the render cache's limit",
          "[app][preview][preview_keep]") {
    Fixture fixture;
    ImageSession& session = *fixture.session;
    const ParameterSet parameters = fixture.process.with(0.25);
    const std::size_t memory = session.render_cache_memory();
    fixture.keep(parameters);
    const std::size_t bytes = session.render_cache_memory() - memory;
    CHECK(bytes == 40U * 30U * 3U * sizeof(float));

    // A limit that cannot hold it beside the composites drops it at once.
    session.set_render_cache_limit(memory + bytes - 1);
    CHECK_FALSE(session.preview_kept());
    CHECK(session.render_cache_memory() == memory);
    CHECK(fixture.show(parameters) == 1);
    // ... and does not keep it when the preview ends.
    session.end_preview(&fixture.owner);
    CHECK_FALSE(session.preview_kept());
    CHECK(fixture.show(parameters) == 1);
    session.end_preview(&fixture.owner);

    // A limit that holds it keeps it.
    session.set_render_cache_limit(memory + bytes);
    fixture.keep(parameters);
    session.set_render_cache_limit(memory + bytes);
    CHECK(session.preview_kept());
    CHECK(session.render_cache_memory() == memory + bytes);
}

TEST_CASE("preview keep: keeping a result shares out the budget of all images anew",
          "[app][preview][preview_keep][render_cache]") {
    Fixture fixture;
    ImageSession& session = *fixture.session;
    const ParameterSet parameters = fixture.process.with(0.25);
    // Another image, used before, that keeps a result of its own.
    std::unique_ptr<ImageSession> other = fixture.environment.session(
        starbench::app::test::linear_image(40, 30, 3, 6), QStringLiteral("other.fits"));
    QObject other_owner;
    other->show_preview(&other_owner, fixture.process, parameters, cpu);
    wait_for_result(*other);
    other->end_preview(&other_owner);
    REQUIRE(other->preview_kept());
    const std::size_t other_memory = other->render_cache_memory();

    starbench::app::RenderCacheBudget budget(std::size_t{1} << 30U);
    budget.add(*other);
    budget.add(session);
    fixture.show(parameters);
    const std::size_t showing = session.render_cache_memory();
    const std::size_t bytes = 40U * 30U * 3U * sizeof(float);
    // Room for this image's result, but not beside all of the other image's.
    budget.set_budget(showing + bytes + other_memory - 1);
    REQUIRE(other->preview_kept());

    session.end_preview(&fixture.owner);
    // The image used last keeps its result; the other gives way at once, as when composites are
    // taken.
    CHECK(session.preview_kept());
    CHECK(session.render_cache_memory() == showing + bytes);
    CHECK_FALSE(other->preview_kept());
    CHECK(budget.memory() <= budget.budget());
}

TEST_CASE("preview keep: a preview that failed is asked again", "[app][preview][preview_keep]") {
    Fixture fixture;
    ImageSession& session = *fixture.session;
    const ParameterSet failing = fixture.process.with(0.25, true);
    for (int round = 0; round < 2; ++round) {
        const int before = fixture.process.computations();
        session.show_preview(&fixture.owner, fixture.process, failing, cpu);
        REQUIRE(
            wait_until([&] { return session.shown().preview_failed && !session.preview_busy(); }));
        CHECK(fixture.process.computations() == before + 1);
        session.end_preview(&fixture.owner);
        CHECK_FALSE(session.preview_kept());
    }
    // A preview whose parameters are refused leaves a kept result as it is.
    fixture.keep(fixture.process.with(0.1));
    session.refuse_preview(&fixture.owner, QStringLiteral("refused as the test asked"));
    session.end_preview(&fixture.owner);
    CHECK(session.preview_kept());
    CHECK(fixture.show(fixture.process.with(0.1)) == 0);
}

TEST_CASE("preview keep: the preview of an adjustment layer's settings",
          "[app][preview][preview_keep][layers]") {
    Fixture fixture;
    ImageSession& session = *fixture.session;
    run(session, [&](QObject* owner) {
        return session.add_adjustment_layer(owner, fixture.process, fixture.process.with(0.1));
    });
    const LayerId layer = session.document().active_layer();
    const auto show = [&](double offset) {
        const int before = fixture.process.computations();
        session.show_adjustment_preview(&fixture.owner, layer, fixture.process.with(offset), cpu);
        wait_for_result(session);
        return fixture.process.computations() - before;
    };
    CHECK(show(0.2) == 1);
    const std::shared_ptr<const Image> first = session.shown().image;
    CHECK(session.shown().layer_preview);
    session.end_preview(&fixture.owner);
    REQUIRE(session.preview_kept());

    const int before = fixture.process.computations();
    session.show_adjustment_preview(&fixture.owner, layer, fixture.process.with(0.2), cpu);
    CHECK(session.shown().preview_result);
    CHECK(session.shown().layer_preview);
    CHECK(session.shown().image == first);
    CHECK_FALSE(session.preview_busy());
    settle();
    CHECK(fixture.process.computations() == before);
    session.end_preview(&fixture.owner);

    // Other settings are another preview, which drops the kept result.
    CHECK(show(0.3) == 1);
    session.end_preview(&fixture.owner);
    CHECK(show(0.2) == 1);
    session.end_preview(&fixture.owner);
    // Storing the settings is a step: the kept result goes.
    run(session, [&](QObject* owner) {
        return session.set_adjustment_parameters(owner, layer, fixture.process.with(0.2));
    });
    CHECK_FALSE(session.preview_kept());
}

TEST_CASE("preview keep: the Preview switch and a window that follows another image",
          "[app][preview][preview_keep][window]") {
    Fixture fixture;
    ImageSession& session = *fixture.session;
    auto other = fixture.environment.session(starbench::app::test::linear_image(30, 20, 1, 9),
                                             QStringLiteral("other.fits"));
    starbench::app::ComputeDevices devices;
    devices.choose(std::nullopt);
    ProcessWindow window(fixture.process, devices);
    window.show();
    window.set_active_session(&session);
    window.form().set_parameters(fixture.process.with(0.2));
    window.set_preview(true);
    REQUIRE(window.preview_on());
    wait_for_result(session);
    const std::shared_ptr<const Image> first = session.shown().image;
    const int computed = fixture.process.computations();

    // Off and on again.
    window.preview_box()->setChecked(false);
    CHECK(session.preview_owner() == nullptr);
    window.preview_box()->setChecked(true);
    CHECK(session.preview_owner() == &window);
    CHECK(session.shown().image == first);
    CHECK_FALSE(session.preview_busy());
    settle();
    CHECK(fixture.process.computations() == computed);

    // The window follows another image and comes back: the first image's result is at hand.
    window.set_active_session(other.get());
    wait_for_result(*other);
    CHECK(session.preview_kept());
    const int after_other = fixture.process.computations();
    window.set_active_session(&session);
    REQUIRE(window.preview_on());
    CHECK(session.preview_owner() == &window);
    CHECK(session.shown().image == first);
    settle();
    CHECK(fixture.process.computations() == after_other);
}

TEST_CASE("preview keep: applying a reference checks the request and project edits",
          "[app][preview][preview_keep]") {
    Fixture fixture;
    ImageSession& session = *fixture.session;
    const auto original = session.image();
    auto parameters = fixture.process.with(0.25);
    REQUIRE(fixture.show(parameters) == 1);
    const auto preview = session.shown().image;
    bool reuse = false;
    SECTION("same request") { reuse = true; }
    SECTION("different settings") { parameters = fixture.process.with(0.1); }
    SECTION("workflow changed") { session.set_workflow("[]", true); }
    SECTION("snapshot added") { session.save_snapshot(QStringLiteral("Before")); }
    REQUIRE(session.apply(&fixture.owner, fixture.process, parameters, cpu));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(fixture.process.computations() == (reuse ? 1 : 2));
    CHECK((session.image() == preview) == reuse);
    REQUIRE(session.document().history_position() == 1);
    const auto applied = session.image();
    run(session, [&](QObject* owner) { return session.undo(owner); });
    CHECK(identical(*session.image(), *original));
    run(session, [&](QObject* owner) { return session.redo(owner); });
    CHECK(identical(*session.image(), *applied));
}
