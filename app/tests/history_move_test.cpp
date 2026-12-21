// SPDX-License-Identifier: GPL-3.0-or-later

// Moving an image several steps back or forward in its history at once (ImageSession::move_to):
// exact samples, the history position, one step of the session, refusals while busy and for
// states that cannot be reached, and cancelled or failed moves that change nothing.

#include "app_test_support.h"
#include "image_session.h"
#include "log.h"
#include "test_support.h"

#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QObject>
#include <QSignalSpy>

#include <filesystem>
#include <memory>
#include <vector>

using starbench::Image;
using starbench::ParameterSet;
using starbench::StateLocation;
using starbench::app::ImageSession;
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
    CHECK(session.busy());
    REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
    return recorder.results.back();
}

} // namespace

TEST_CASE("history move: several steps at once restore exactly the state of the history",
          "[app][session][history]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(120, 80, 3, 12);
    auto session = environment.session(image, QStringLiteral("/images/m31.fits"));
    StepRecorder recorder(*session);
    std::vector<std::shared_ptr<const Image>> states{session->image()};
    const std::vector<double> midtones{0.4, 0.3, 0.2, 0.1, 0.05};
    for (const double value : midtones) {
        apply_midtone(*session, recorder, value);
        states.push_back(session->image());
    }
    QSignalSpy history(session.get(), &ImageSession::history_changed);
    QSignalSpy shown(session.get(), &ImageSession::shown_changed);

    // Back four steps at once: one step of the session, one change of the history.
    StepResult result = move_to(*session, recorder, 1);
    CHECK(result.kind == StepResult::Kind::moved);
    CHECK(session->document().history_position() == 1);
    CHECK(session->image() == states[1]);
    CHECK(
        identical(*session->image(),
                  applied(image, starbench::app::test::process("midtone_stretch"), midtone(0.4))));
    CHECK(history.count() == 1);
    CHECK(shown.count() == 1);
    CHECK(result.message ==
          QStringLiteral("m31 went back 4 steps, to the state after Histogram Stretch."));
    CHECK(environment.log.entries().back().text == result.message);
    CHECK(session->modified());

    // Forward three steps, then back to the state it was opened in.
    result = move_to(*session, recorder, 4);
    CHECK(result.kind == StepResult::Kind::moved);
    CHECK(session->image() == states[4]);
    CHECK(result.message ==
          QStringLiteral("m31 went forward 3 steps, to the state after Histogram Stretch."));
    result = move_to(*session, recorder, 0);
    CHECK(session->image() == states[0]);
    CHECK(identical(*session->image(), image));
    CHECK(result.message ==
          QStringLiteral("m31 went back 4 steps, to the state it was opened in."));
    CHECK_FALSE(session->modified());
    CHECK(session->document().history().size() == midtones.size());

    // One step is undo or redo, with their words.
    result = move_to(*session, recorder, 1);
    CHECK(result.kind == StepResult::Kind::redone);
    CHECK(result.message == QStringLiteral("Histogram Stretch was redone in m31."));
    result = move_to(*session, recorder, 0);
    CHECK(result.kind == StepResult::Kind::undone);

    // To the end, and to every state from there, each exactly.
    move_to(*session, recorder, midtones.size());
    for (std::size_t position = 0; position < midtones.size(); ++position) {
        move_to(*session, recorder, position);
        CHECK(session->document().history_position() == position);
        CHECK(session->image() == states[position]);
        move_to(*session, recorder, midtones.size());
        CHECK(session->image() == states.back());
    }

    // The current position does nothing; a position beyond the history is refused.
    QSignalSpy refused(session.get(), &ImageSession::step_refused);
    QObject owner;
    CHECK_FALSE(session->move_to(&owner, session->document().history_position()));
    CHECK(refused.count() == 0);
    CHECK_FALSE(session->busy());
    CHECK_FALSE(session->move_to(&owner, midtones.size() + 3));
    REQUIRE(refused.count() == 1);
    CHECK(refused.at(0).at(1).toString().contains(QStringLiteral("has no such state")));
}

TEST_CASE("history move: the preview stays and is computed again", "[app][session][history]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(97, 61, 3, 13);
    auto session = environment.session(image);
    StepRecorder recorder(*session);
    for (const double value : {0.4, 0.3, 0.2}) {
        apply_midtone(*session, recorder, value);
    }
    QObject owner;
    const auto& arcsinh = starbench::app::test::process("arcsinh_stretch");
    session->show_preview(&owner, arcsinh, arcsinh.default_parameters(), cpu());
    REQUIRE(wait_until([&] { return session->shown().preview_result; }));
    move_to(*session, recorder, 0);
    CHECK(session->preview_owner() == &owner);
    REQUIRE(
        wait_until([&] { return session->shown().preview_result && !session->preview_busy(); }));
    CHECK(
        identical(*session->shown().image, applied(image, arcsinh, arcsinh.default_parameters())));
}

TEST_CASE("history move: refused while a step runs; cancelled or failed, nothing changes",
          "[app][session][history]") {
    // Room for no image in memory and a folder of the test: older states are recomputed or read
    // back from disk, which takes long enough on a large image to be cancelled.
    starbench::app::test::TestSettings test(QStringLiteral("session-move"));
    starbench::app::HistoryChoice choice = test.settings.history();
    choice.memory_budget = 1;
    test.settings.set_history(choice);
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(3000, 2000, 3, 14);
    auto session = environment.session(image);
    StepRecorder recorder(*session);
    for (const double value : {0.4, 0.3, 0.2, 0.1}) {
        apply_midtone(*session, recorder, value);
    }
    test.settings.storage().wait_until_idle();
    REQUIRE(session->document().state_info(0).location == StateLocation::disk);
    const auto current = session->image();
    const auto statistics = session->statistics();
    QSignalSpy history(session.get(), &ImageSession::history_changed);
    QSignalSpy shown(session.get(), &ImageSession::shown_changed);
    QSignalSpy refused(session.get(), &ImageSession::step_refused);
    QObject owner;

    SECTION("refused while a step runs") {
        const auto& arcsinh = starbench::app::test::process("arcsinh_stretch");
        REQUIRE(session->apply(&owner, arcsinh, arcsinh.default_parameters(), cpu()));
        CHECK_FALSE(session->move_to(&owner, 0));
        REQUIRE(refused.count() == 1);
        CHECK(refused.at(0).at(1).toString().contains(QStringLiteral("is busy")));
        session->cancel_step();
        REQUIRE(wait_until([&] { return !session->busy(); }));

        // A move is a step itself: while it runs, nothing else starts.
        REQUIRE(session->move_to(&owner, 1));
        CHECK(session->busy_text() ==
              QStringLiteral("going back 3 steps to the state after Histogram Stretch"));
        CHECK_FALSE(session->apply(&owner, arcsinh, arcsinh.default_parameters(), cpu()));
        CHECK_FALSE(session->undo(&owner));
        CHECK_FALSE(session->move_to(&owner, 0));
        CHECK(refused.count() == 4);
        CHECK(session->image() == current);
        REQUIRE(wait_until([&] { return !session->busy(); }));
        CHECK(recorder.results.back().kind == StepResult::Kind::moved);
        CHECK(session->document().history_position() == 1);
        CHECK(identical(
            *session->image(),
            applied(image, starbench::app::test::process("midtone_stretch"), midtone(0.4))));
    }
    SECTION("cancelled") {
        REQUIRE(session->move_to(&owner, 0));
        session->cancel_step();
        REQUIRE(wait_until([&] { return !session->busy(); }));
        CHECK(recorder.results.back().kind == StepResult::Kind::cancelled);
        CHECK(recorder.results.back().message ==
              QStringLiteral("Going back 4 steps in test was cancelled. The image is "
                             "unchanged."));
        CHECK(session->document().history_position() == 4);
        CHECK(session->document().history().size() == 4);
        CHECK(session->image() == current);
        CHECK(session->statistics() == statistics);
        CHECK(history.count() == 0);
        CHECK(shown.count() == 0);
        CHECK(session->modified());
    }
    SECTION("failed: the files of the history are gone") {
        // The state the image was opened in is read back from its file; without the file the
        // move fails on the way and changes nothing.
        std::size_t removed = 0;
        for (const auto& entry :
             std::filesystem::recursive_directory_iterator(test.directory / "history")) {
            if (entry.is_regular_file() && entry.path().extension() != ".lock") {
                std::filesystem::remove(entry.path());
                ++removed;
            }
        }
        REQUIRE(removed > 0);
        REQUIRE(session->move_to(&owner, 0));
        REQUIRE(wait_until([&] { return !session->busy(); }));
        CHECK(recorder.results.back().kind == StepResult::Kind::failed);
        CHECK(recorder.results.back().message.startsWith(
            QStringLiteral("Going back 4 steps in test failed: ")));
        CHECK(recorder.results.back().message.endsWith(QStringLiteral("The image is unchanged.")));
        CHECK(session->document().history_position() == 4);
        CHECK(session->image() == current);
        CHECK(history.count() == 0);
        CHECK(shown.count() == 0);
        CHECK(environment.log.entries().back().level == starbench::app::LogLevel::error);
    }
}

TEST_CASE("history move: states that can no longer be restored cannot be reached",
          "[app][session][history]") {
    // Without a folder and without room in memory, the image the document was opened with
    // cannot be kept: its state is gone for good.
    starbench::app::test::TestSettings test(QStringLiteral("session-unreachable"),
                                            std::optional<QString>());
    starbench::app::HistoryChoice choice = test.settings.history();
    choice.memory_budget = 1;
    test.settings.set_history(choice);
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(64, 48, 3, 15));
    StepRecorder recorder(*session);
    for (const double value : {0.4, 0.3, 0.2}) {
        apply_midtone(*session, recorder, value);
    }
    test.settings.storage().wait_until_idle();
    const starbench::Document& document = session->document();
    INFO("locations " << static_cast<int>(document.state_info(0).location) << " "
                      << static_cast<int>(document.state_info(1).location) << " "
                      << static_cast<int>(document.state_info(2).location));
    REQUIRE(document.state_info(0).location == StateLocation::unavailable);
    const std::vector<bool> reachable = starbench::app::reachable_states(document);
    REQUIRE(reachable.size() == 4);
    CHECK_FALSE(reachable[0]);
    CHECK(reachable[3]);
    // A move restores only the target state: every state that can be restored is reachable,
    // also behind one that cannot.
    for (std::size_t position = 0; position < 3; ++position) {
        const bool available = document.state_info(position).location != StateLocation::unavailable;
        CHECK(reachable[position] == available);
        CHECK(reachable[position] == document.can_move_to(position));
    }

    QSignalSpy refused(session.get(), &ImageSession::step_refused);
    QObject owner;
    const auto before = session->image();
    CHECK_FALSE(session->move_to(&owner, 0));
    REQUIRE(refused.count() == 1);
    CHECK(refused.at(0).at(1).toString().contains(QStringLiteral("cannot be restored any more")));
    CHECK_FALSE(session->busy());
    CHECK(session->image() == before);
}

TEST_CASE("history move: the text of a move says what restoring costs", "[app][session][history]") {
    using starbench::StateInfo;
    using starbench::app::history_jump_text;
    const QString target = QStringLiteral("the state after Histogram Stretch");
    CHECK(history_jump_text(true, 3, target, {}) ==
          QStringLiteral("going back 3 steps to the state after Histogram Stretch"));
    // Only the target state is restored: its cost is the cost of the move.
    CHECK(history_jump_text(false, 4, target,
                            StateInfo{StateLocation::recomputed, 0.26, 3'000'000}) ==
          QStringLiteral("going forward 4 steps to the state after Histogram Stretch, reading 3 MB "
                         "back from disk and recomputing steps that took 0.3 s when they ran"));
    CHECK(history_jump_text(false, 2, target, StateInfo{StateLocation::disk, 0.0, 2'000'000}) ==
          QStringLiteral("going forward 2 steps to the state after Histogram Stretch, reading 2 MB "
                         "back from disk"));
    CHECK(history_jump_text(true, 5, target, StateInfo{StateLocation::recomputed, 0.46, 0}) ==
          QStringLiteral("going back 5 steps to the state after Histogram Stretch, recomputing "
                         "steps that took 0.5 s when they ran"));
}
