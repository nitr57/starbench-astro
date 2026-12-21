// SPDX-License-Identifier: GPL-3.0-or-later

// A copy of an image that takes its history along (ImageSession::make_copy with with_history):
// the same steps at the same position, undo and redo, independent of the original from then on;
// a step running on the original; the steps undone; states kept on disk or recomputed when the
// original is closed or drops them; the history's budget; and what the first state says.

#include "app_test_support.h"
#include "image_session.h"
#include "log.h"
#include "settings.h"
#include "test_support.h"

#include <starbench/history.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QObject>

#include <cstddef>
#include <memory>
#include <vector>

using starbench::Image;
using starbench::ParameterSet;
using starbench::StateLocation;
using starbench::app::ImageSession;
using starbench::app::Statistics;
using starbench::app::StepResult;
using starbench::app::test::applied;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

starbench::app::ComputeChoice cpu() { return starbench::app::ComputeDevices::cpu(); }

struct StepRecorder {
    explicit StepRecorder(ImageSession& session) {
        QObject::connect(
            &session, &ImageSession::step_finished, &context,
            [this](QObject* /*owner*/, const StepResult& result) { results.push_back(result); });
    }
    QObject context;
    std::vector<StepResult> results;
};

ParameterSet midtone(double value) {
    ParameterSet parameters = starbench::app::test::process("midtone_stretch").default_parameters();
    parameters.set("midtone", value);
    return parameters;
}

void apply_midtone(ImageSession& session, StepRecorder& recorder, double value) {
    QObject owner;
    const std::size_t before = recorder.results.size();
    REQUIRE(session.apply(&owner, starbench::app::test::process("midtone_stretch"), midtone(value),
                          cpu()));
    REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
    REQUIRE(recorder.results.back().kind == StepResult::Kind::applied);
}

/// Moves to the state at position and waits until the move has ended.
StepResult move_to(ImageSession& session, StepRecorder& recorder, std::size_t position) {
    QObject owner;
    const std::size_t before = recorder.results.size();
    REQUIRE(session.move_to(&owner, position));
    REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
    return recorder.results.back();
}

} // namespace

TEST_CASE("copy with history: the same steps at the same position, independent from then on",
          "[app][session][history][copy]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(90, 60, 3, 21);
    auto session = environment.session(image, QStringLiteral("/images/m31.fits"));
    StepRecorder recorder(*session);
    std::vector<std::shared_ptr<const Image>> states{session->image()};
    std::vector<std::shared_ptr<const Statistics>> statistics{session->statistics()};
    for (const double value : {0.4, 0.3, 0.2}) {
        apply_midtone(*session, recorder, value);
        states.push_back(session->image());
        statistics.push_back(session->statistics());
    }
    // A position in the middle: the last step is undone and can be redone.
    move_to(*session, recorder, 2);

    const std::unique_ptr<ImageSession> copy(session->make_copy(QStringLiteral("m31 copy"), true));
    StepRecorder copied(*copy);
    CHECK(copy->name() == QStringLiteral("m31 copy"));
    CHECK(copy->copied_from() == QStringLiteral("m31"));
    CHECK(copy->history_copied());
    CHECK(copy->file_path().isEmpty());
    CHECK(copy->modified());
    CHECK_FALSE(copy->busy());
    // The same steps, the same position, the same render: nothing was computed.
    REQUIRE(copy->document().history().size() == 3);
    CHECK(copy->document().history_position() == 2);
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(copy->document().history()[i].description ==
              session->document().history()[i].description);
    }
    CHECK(copy->image() == session->image());
    CHECK(copy->statistics() == session->statistics());
    CHECK(copy->undo_description() == session->undo_description());
    CHECK(copy->redo_description() == session->redo_description());
    // The first state says whose history it is.
    CHECK(copy->start_text() == QStringLiteral("Opened (history of m31)"));
    CHECK(copy->start_explanation() ==
          QStringLiteral("The image as it was opened. This copy took the history of m31 along: "
                         "its steps, with undo and redo, independent of m31 from then on."));

    // Redo in the copy: the undone step, exactly; the original stays where it is.
    StepResult result = move_to(*copy, copied, 3);
    CHECK(result.kind == StepResult::Kind::redone);
    CHECK(copy->image() == states[3]);
    CHECK(session->document().history_position() == 2);
    CHECK(session->image() == states[2]);
    // The statistics the original measured for that state, not measured again.
    CHECK(copy->statistics() == statistics[3]);
    // Back to the first state: the image as it was opened, bit for bit.
    result = move_to(*copy, copied, 0);
    CHECK(result.message ==
          QStringLiteral("m31 copy went back 3 steps, to the first state of its history."));
    CHECK(identical(*copy->image(), image));
    CHECK(copy->statistics() == statistics[0]);
    // The copy is in no file: it stays modified at every state.
    CHECK(copy->modified());

    // A new step in the copy drops the steps after it in the copy only.
    move_to(*copy, copied, 1);
    apply_midtone(*copy, copied, 0.1);
    CHECK(copy->document().history().size() == 2);
    CHECK_FALSE(copy->redo_description().has_value());
    REQUIRE(session->document().history().size() == 3);
    CHECK(session->redo_description().has_value());
    result = move_to(*session, recorder, 3);
    CHECK(result.kind == StepResult::Kind::redone);
    CHECK(session->image() == states[3]);
    CHECK(identical(
        *copy->image(),
        applied(*states[1], starbench::app::test::process("midtone_stretch"), midtone(0.1))));

    // A plain copy still starts with one state.
    const std::unique_ptr<ImageSession> plain(session->make_copy(QStringLiteral("plain")));
    CHECK_FALSE(plain->history_copied());
    CHECK(plain->document().history().empty());
    CHECK(plain->start_text() == QStringLiteral("Copy of m31"));
}

TEST_CASE("copy with history: copies of copies say where the first state came from",
          "[app][session][history][copy]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(20, 10, 1, 22),
                                       QStringLiteral("/images/m31.fits"));
    StepRecorder recorder(*session);
    apply_midtone(*session, recorder, 0.3);

    const std::unique_ptr<ImageSession> first(session->make_copy(QStringLiteral("first"), true));
    const std::unique_ptr<ImageSession> second(first->make_copy(QStringLiteral("second"), true));
    CHECK(second->start_text() == QStringLiteral("Opened (history of first)"));
    CHECK(second->document().history().size() == 1);

    const std::unique_ptr<ImageSession> plain(session->make_copy(QStringLiteral("plain")));
    const std::unique_ptr<ImageSession> of_plain(
        plain->make_copy(QStringLiteral("of plain"), true));
    CHECK(of_plain->start_text() == QStringLiteral("Copy of m31 (history of plain)"));
    CHECK(of_plain->start_explanation().startsWith(
        QStringLiteral("The image as it was copied from m31, with its layers and selection. This "
                       "copy took the history of plain along")));
    CHECK(of_plain->document().history().empty());
    // A plain copy of a copy with history starts anew.
    const std::unique_ptr<ImageSession> again(first->make_copy(QStringLiteral("again")));
    CHECK(again->start_text() == QStringLiteral("Copy of first"));
    CHECK_FALSE(again->history_copied());
}

TEST_CASE("copy with history: a step running on the original stays with the original",
          "[app][session][history][copy]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(200, 150, 3, 23);
    auto session = environment.session(image, QStringLiteral("/images/m31.fits"));
    StepRecorder recorder(*session);
    apply_midtone(*session, recorder, 0.3);
    const auto before = session->image();

    // The step has not ended on the GUI thread yet when the copy is made: the copy is of the
    // history before it.
    QObject owner;
    const auto& arcsinh = starbench::app::test::process("arcsinh_stretch");
    REQUIRE(session->apply(&owner, arcsinh, arcsinh.default_parameters(), cpu()));
    REQUIRE(session->busy());
    const std::unique_ptr<ImageSession> copy(session->make_copy(QStringLiteral("copy"), true));
    CHECK_FALSE(copy->busy());
    CHECK(copy->document().history().size() == 1);
    CHECK(copy->image() == before);

    REQUIRE(wait_until([&] { return !session->busy(); }));
    REQUIRE(recorder.results.back().kind == StepResult::Kind::applied);
    CHECK(session->document().history().size() == 2);
    CHECK(copy->document().history().size() == 1);
    CHECK(copy->image() == before);
    // The copy works on its own meanwhile and afterwards.
    StepRecorder copied(*copy);
    apply_midtone(*copy, copied, 0.2);
    CHECK(copy->document().history().size() == 2);
    CHECK(copy->document().history()[1].description.starts_with("Histogram Stretch"));
    CHECK_FALSE(session->document().history()[1].description.starts_with("Histogram Stretch"));
}

TEST_CASE("copy with history: states on disk and recomputed stay with the copy when the original "
          "is closed or drops them",
          "[app][session][history][copy]") {
    // Room for no image in memory and a folder of the test: the opened state goes to disk, the
    // states after the steps are recomputed.
    starbench::app::test::TestSettings test(QStringLiteral("session-copy-history"));
    starbench::app::HistoryChoice choice = test.settings.history();
    choice.memory_budget = 1;
    test.settings.set_history(choice);
    starbench::HistoryStorage& storage = test.settings.storage();
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(160, 120, 3, 24);
    auto session = environment.session(image, QStringLiteral("/images/m31.fits"));
    StepRecorder recorder(*session);
    std::vector<Image> states{image};
    std::vector<std::shared_ptr<const Statistics>> statistics{session->statistics()};
    for (const double value : {0.4, 0.3, 0.2}) {
        apply_midtone(*session, recorder, value);
        states.push_back(*session->image());
        statistics.push_back(session->statistics());
    }
    move_to(*session, recorder, 1);
    storage.wait_until_idle();
    REQUIRE(session->document().state_info(0).location == StateLocation::disk);
    REQUIRE(session->document().state_info(3).location == StateLocation::recomputed);
    const starbench::HistoryUsage before = storage.usage();

    // The copy shares every state where it is: nothing is written, nothing more is held, so it
    // takes nothing from the budget.
    std::unique_ptr<ImageSession> copy(session->make_copy(QStringLiteral("copy"), true));
    storage.wait_until_idle();
    CHECK(storage.usage().disk == before.disk);
    CHECK(storage.usage().memory == before.memory);
    for (std::size_t position = 0; position <= 3; ++position) {
        CAPTURE(position);
        CHECK(copy->document().state_info(position).location ==
              session->document().state_info(position).location);
    }
    CHECK(copy->document().history_disk() == session->document().history_disk());

    // The original drops the steps it undid with a new step, then is closed.
    apply_midtone(*session, recorder, 0.1);
    REQUIRE(session->document().history().size() == 2);
    session.reset();
    storage.wait_until_idle();

    // The copy still reaches every state, exactly: from disk, and recomputed.
    StepRecorder copied(*copy);
    for (const std::size_t position : {std::size_t{0}, std::size_t{3}, std::size_t{2}}) {
        CAPTURE(position);
        const StepResult result = move_to(*copy, copied, position);
        REQUIRE(result.kind != StepResult::Kind::failed);
        CHECK(identical(*copy->image(), states[position]));
        // New images read back or recomputed, with the statistics the original measured for
        // the state.
        CHECK(copy->statistics() == statistics[position]);
        storage.wait_until_idle();
    }
    CHECK(storage.usage().memory <= choice.memory_budget);
    copy.reset();
}
