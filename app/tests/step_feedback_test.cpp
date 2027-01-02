// SPDX-License-Identifier: GPL-3.0-or-later

// How a running step and its end show outside the window that started it (step_feedback.h,
// step_activity.h): the time and what is left, the mark and the top line on the image, the
// progress in a process window's title, the cell of the status line and the notice of a long
// step that ends in the background.

#include "app_test_support.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "line_profile_window.h"
#include "main_window.h"
#include "process_window.h"
#include "selection_menu.h"
#include "selection_tools.h"
#include "settings.h"
#include "status_line.h"
#include "step_activity.h"
#include "step_feedback.h"
#include "style.h"
#include "text_popup.h"

#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QDoubleSpinBox>
#include <QImage>
#include <QLabel>
#include <QMdiSubWindow>
#include <QPushButton>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>
#include <QWheelEvent>
#include <QWindow>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

using starbench::app::ComputeDevices;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::remaining_seconds;
using starbench::app::step_time_text;
using starbench::app::StepActivity;
using starbench::app::StepMark;
using starbench::app::StepResult;
using starbench::app::TextPopup;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using namespace std::chrono_literals;

namespace {

StepResult result(StepResult::Kind kind, const QString& message) {
    StepResult ended;
    ended.kind = kind;
    ended.message = message;
    return ended;
}

/// Opens the image from a FITS file of that name in the test's folder; returns its window.
ImageWindow* open_image(MainWindow& window, const std::filesystem::path& directory,
                        const starbench::Image& image, const char* name) {
    const std::filesystem::path path = directory / (std::string(name) + ".fits");
    starbench::save_image(image, path);
    const auto before = window.image_windows().size();
    window.open_files({QString::fromStdString(path.string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(window.image_windows().size() == before + 1);
    return window.image_windows().back();
}

/// Short times, so that a test sees every phase quickly.
StepMark::Timings quick_timings() {
    return StepMark::Timings{
        .show_delay = 50ms, .ending_shown = 120ms, .fade = 80ms, .flash = 100ms};
}

/// Keeps the release of a mouse button from every widget.
class ReleaseDropper : public QObject {
  public:
    bool eventFilter(QObject* watched, QEvent* event) override {
        return watched->isWidgetType() && event->type() == QEvent::MouseButtonRelease;
    }
};

/// Counts how often a widget paints.
class PaintCounter : public QObject {
  public:
    int count = 0;
    bool eventFilter(QObject* /*watched*/, QEvent* event) override {
        count += event->type() == QEvent::Paint ? 1 : 0;
        return false;
    }
};

/// Waits for the time given while events are handled.
void wait(std::chrono::milliseconds time) { QTest::qWait(static_cast<int>(time.count())); }

} // namespace

TEST_CASE("step feedback: how long a step has run and about how long is left",
          "[app][step_feedback]") {
    // Nothing is told before two seconds, below 2 % done, or without a share.
    CHECK_FALSE(remaining_seconds(1.9, 0.5));
    CHECK_FALSE(remaining_seconds(10.0, 0.01));
    CHECK_FALSE(remaining_seconds(10.0, std::nullopt));
    CHECK_FALSE(remaining_seconds(10.0, 1.0));
    // Whole seconds below 20 s, 5 s below 2 min, 10 s above, always rounded up.
    CHECK(remaining_seconds(10.0, 0.5) == 10.0);
    CHECK(remaining_seconds(12.0, 0.4) == 18.0);
    CHECK(remaining_seconds(13.0, 0.4) == 20.0);
    CHECK(remaining_seconds(31.0, 0.25) == 95.0);
    CHECK(remaining_seconds(100.0, 0.25) == 300.0);
    CHECK(remaining_seconds(100.0, 0.99) == 2.0);

    CHECK(step_time_text(0.4, std::nullopt) == QStringLiteral("0 s"));
    CHECK(step_time_text(12.7, std::nullopt) == QStringLiteral("12 s"));
    CHECK(step_time_text(12.0, 0.4) == QStringLiteral("12 s · about 18 s left"));
    CHECK(step_time_text(75.0, 0.25) == QStringLiteral("1 min 15 s · about 3 min 50 s left"));
}

TEST_CASE("step feedback: the mark of a step on its image, from start to end",
          "[app][step_feedback]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(64, 48, 3));
    StepMark mark(*session);
    mark.set_timings(quick_timings());
    QObject owner;

    SECTION("a quick step confirms success without flashing progress") {
        emit session->step_started(&owner, QStringLiteral("Invert is running on CPU"));
        CHECK(mark.state() == StepMark::State::hidden);
        emit session->step_finished(
            &owner, result(StepResult::Kind::applied, QStringLiteral("Invert on CPU in 0.01 s.")));
        CHECK(mark.state() == StepMark::State::applied);
        CHECK(mark.text() == QStringLiteral("Invert on CPU in 0.01 s."));
        CHECK(mark.flash() > 0.0);
        // A quick cancellation clears the previous confirmation and leaves no check.
        emit session->step_started(&owner, QStringLiteral("Invert is running on CPU"));
        emit session->step_finished(&owner, result(StepResult::Kind::cancelled, QString()));
        CHECK(mark.state() == StepMark::State::hidden);
    }

    SECTION("a longer step shows what runs, the share done and the time, then that it applied") {
        emit session->step_started(&owner, QStringLiteral("Gradient Removal is running on CPU"));
        REQUIRE(wait_until([&] { return mark.state() == StepMark::State::running; }));
        CHECK(mark.text() == QStringLiteral("Gradient Removal is running on CPU"));
        CHECK(mark.detail() == QStringLiteral("0 s"));
        CHECK_FALSE(mark.fraction());
        emit session->step_progress(&owner, 0.428);
        CHECK(mark.text() == QStringLiteral("Gradient Removal is running on CPU · 42 %"));
        CHECK(mark.fraction() == 0.428);
        emit session->step_text_changed(&owner, QStringLiteral("Gradient Removal: fitting"));
        CHECK(mark.text() == QStringLiteral("Gradient Removal: fitting · 42 %"));
        CHECK(mark.opacity() == 1.0);

        emit session->step_finished(&owner,
                                    result(StepResult::Kind::applied,
                                           QStringLiteral("Gradient Removal on CPU in 31.20 s.")));
        CHECK(mark.state() == StepMark::State::applied);
        CHECK(mark.text() == QStringLiteral("Gradient Removal on CPU in 31.20 s."));
        CHECK(mark.detail().isEmpty());
        CHECK(mark.flash() > 0.0);
        CHECK(mark.opacity() == 1.0);
        // It fades and goes by itself.
        REQUIRE(wait_until([&] { return mark.state() == StepMark::State::hidden; }));
        CHECK(mark.flash() == 0.0);
    }

    SECTION("a failure always shows, and stays until the user does something") {
        emit session->step_started(&owner, QStringLiteral("Invert is running on CPU"));
        emit session->step_finished(
            &owner, result(StepResult::Kind::failed,
                           QStringLiteral("Invert failed: no memory. The image is unchanged.")));
        CHECK(mark.state() == StepMark::State::failed);
        CHECK(mark.text().startsWith(QStringLiteral("Invert failed")));
        CHECK(mark.flash() == 0.0);
        wait(400ms);
        CHECK(mark.state() == StepMark::State::failed);
        CHECK(mark.opacity() == 1.0);
        mark.dismiss();
        CHECK(mark.state() == StepMark::State::hidden);

        // The next step takes a failure's mark away too.
        emit session->step_started(&owner, QStringLiteral("Invert is running on CPU"));
        emit session->step_finished(&owner, result(StepResult::Kind::gpu_failed,
                                                   QStringLiteral("Invert failed on the GPU.")));
        CHECK(mark.state() == StepMark::State::failed);
        emit session->step_started(&owner, QStringLiteral("Invert is running on CPU"));
        CHECK(mark.state() == StepMark::State::hidden);
        emit session->step_finished(&owner, result(StepResult::Kind::applied, QString()));
    }

    SECTION("a cancelled step says so quietly and goes; undo and saving only end the mark") {
        emit session->step_started(&owner, QStringLiteral("Deconvolution is running on CPU"));
        REQUIRE(wait_until([&] { return mark.state() == StepMark::State::running; }));
        emit session->step_finished(
            &owner, result(StepResult::Kind::cancelled,
                           QStringLiteral("Deconvolution was cancelled. The image is unchanged.")));
        CHECK(mark.state() == StepMark::State::cancelled);
        CHECK(mark.flash() == 0.0);
        REQUIRE(wait_until([&] { return mark.state() == StepMark::State::hidden; }));

        emit session->step_started(&owner, QStringLiteral("saving as m31.xisf"));
        REQUIRE(wait_until([&] { return mark.state() == StepMark::State::running; }));
        emit session->step_finished(&owner, result(StepResult::Kind::saved, QString()));
        CHECK(mark.state() == StepMark::State::hidden);
    }

    SECTION("an owner that asks for quiet ends without the applied mark") {
        owner.setProperty(StepMark::quiet_ending_property, true);
        emit session->step_started(&owner, QStringLiteral("Curves is running on CPU"));
        REQUIRE(wait_until([&] { return mark.state() == StepMark::State::running; }));
        emit session->step_finished(&owner, result(StepResult::Kind::applied, QString()));
        CHECK(mark.state() == StepMark::State::hidden);
    }
}

TEST_CASE("step feedback: the line along the top of the view grows with the share done",
          "[app][step_feedback]") {
    SessionEnvironment environment;
    auto window = std::make_unique<ImageWindow>(
        environment.session(starbench::app::test::linear_image(400, 300, 3)).release());
    window->resize(420, 340);
    window->show();
    REQUIRE(QTest::qWaitForWindowExposed(window.get()));
    starbench::app::ImageView& view = window->view();
    view.step_mark().set_timings(quick_timings());
    ImageSession& session = window->session();
    QObject owner;

    const auto accent_at = [&](double share) {
        const QImage frame = view.grab().toImage();
        const QColor colour =
            frame.pixelColor(static_cast<int>(share * frame.width()), frame.height() > 0 ? 1 : 0);
        return colour == starbench::app::workspace_accent_colour();
    };

    emit session.step_started(&owner, QStringLiteral("Blur is running on CPU"));
    REQUIRE(wait_until([&] { return view.step_mark().state() == StepMark::State::running; }));
    emit session.step_progress(&owner, 0.5);
    CHECK(accent_at(0.25));
    CHECK_FALSE(accent_at(0.75));
    emit session.step_finished(
        &owner, result(StepResult::Kind::applied, QStringLiteral("Blur on CPU in 2.00 s.")));
    // The line goes with the end, once the light of the frame along the edge has faded.
    REQUIRE(wait_until([&] { return view.step_mark().flash() == 0.0; }));
    QApplication::processEvents();
    CHECK_FALSE(accent_at(0.25));
    // A click in the view takes a failure away.
    emit session.step_started(&owner, QStringLiteral("Blur is running on CPU"));
    emit session.step_finished(&owner,
                               result(StepResult::Kind::failed, QStringLiteral("Blur failed.")));
    CHECK(view.step_mark().state() == StepMark::State::failed);
    QTest::mouseClick(&view, Qt::RightButton, Qt::NoModifier, QPoint(50, 50));
    CHECK(view.step_mark().state() == StepMark::State::hidden);
}

TEST_CASE("step feedback: a message too long for its mark opens whole with a click",
          "[app][step_feedback]") {
    SessionEnvironment environment;
    auto window = std::make_unique<ImageWindow>(
        environment.session(starbench::app::test::linear_image(400, 300, 3)).release());
    window->resize(420, 340);
    window->show();
    REQUIRE(QTest::qWaitForWindowExposed(window.get()));
    starbench::app::ImageView& view = window->view();
    view.step_mark().set_timings(quick_timings());
    ImageSession& session = window->session();
    QObject owner;
    const auto settle = [&] {
        view.grab();
        QApplication::processEvents();
    };
    const auto fail = [&](const QString& message) {
        emit session.step_started(&owner, QStringLiteral("Denoise is running on CPU"));
        emit session.step_finished(&owner, result(StepResult::Kind::failed, message));
        settle();
    };
    // Opens the text with a click at the middle of its place, checks and closes it.
    const auto opens = [&](QWidget& place, const QString& text) {
        QTest::mouseClick(&place, Qt::LeftButton);
        auto* popup = place.findChild<TextPopup*>();
        REQUIRE(popup != nullptr);
        CHECK(popup->text() == text);
        popup->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto* message = view.findChild<QWidget*>(QStringLiteral("step_message"));
    auto* reason = view.findChild<QWidget*>(QStringLiteral("preview_reason"));
    REQUIRE(message != nullptr);
    REQUIRE(reason != nullptr);

    // A message that fits has nothing to open.
    fail(QStringLiteral("Denoise failed: no memory."));
    CHECK(message->isHidden());

    // One long word is wrapped within the view too, and markup stays part of the message.
    const QString path =
        QStringLiteral("/data/astro/<b>models</b>/") + QString(400, QLatin1Char('x'));
    const QString words = QStringLiteral("The program ended with exit code 1. ").repeated(12);
    for (const QString& text : {words, path}) {
        fail(text);
        REQUIRE(message->isVisible());
        CHECK(view.rect().contains(message->geometry()));
        CHECK(message->cursor().shape() == Qt::PointingHandCursor);
        opens(*message, text);
        // Read, not dealt with: the mark stays until something is done in the image.
        CHECK(view.step_mark().state() == StepMark::State::failed);
        QTest::mouseClick(&view, Qt::RightButton, Qt::NoModifier,
                          QPoint(view.width() - 5, view.height() - 5));
        CHECK(view.step_mark().state() == StepMark::State::hidden);
        settle();
        CHECK(message->isHidden());
    }

    // The reason of a failed preview, with the message of a step below it.
    CHECK(reason->isHidden());
    session.refuse_preview(&owner, words);
    fail(path);
    REQUIRE(reason->isVisible());
    REQUIRE(message->isVisible());
    CHECK_FALSE(reason->geometry().intersects(message->geometry()));
    opens(*reason, words);
    opens(*message, path);
    session.refuse_preview(&owner, QStringLiteral("The rectangle does not fit."));
    settle();
    CHECK(reason->isHidden());

    // Everything but the click goes on to the view: here the wheel, which takes the mark away.
    REQUIRE(message->isVisible());
    const QPointF at(message->rect().center());
    QWheelEvent wheel(at, message->mapToGlobal(at), QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    // As the window system sends it: Qt hands only such a wheel turn on to the parent.
    QSpontaneKeyEvent::setSpontaneous(&wheel);
    QApplication::instance()->notify(message, &wheel);
    CHECK(view.step_mark().state() == StepMark::State::hidden);
}

TEST_CASE("step feedback: dragging the image from a message that is cut", "[app][step_feedback]") {
    SessionEnvironment environment;
    auto window = std::make_unique<ImageWindow>(
        environment.session(starbench::app::test::linear_image(400, 300, 3)).release());
    window->resize(420, 340);
    window->show();
    REQUIRE(QTest::qWaitForWindowExposed(window.get()));
    starbench::app::ImageView& view = window->view();
    view.step_mark().set_timings(quick_timings());
    view.zoom_by(8.0, QPointF(view.rect().center()));
    QObject owner;
    const auto settle = [&] {
        for (int i = 0; i < 3; ++i) {
            view.grab();
            QApplication::processEvents();
        }
    };
    const QString text = QStringLiteral("The program ended with exit code 1. ").repeated(12);
    const auto fail = [&] {
        emit window->session().step_started(&owner, QStringLiteral("Denoise is running on CPU"));
        emit window->session().step_finished(&owner, result(StepResult::Kind::failed, text));
        settle();
    };
    auto* message = view.findChild<QWidget*>(QStringLiteral("step_message"));
    REQUIRE(message != nullptr);
    // Through the window, as the system sends them: Qt then finds the widget a button went down
    // on, and forgets it when that widget is hidden.
    QWindow* host = window->window()->windowHandle();
    REQUIRE(host != nullptr);
    const auto at = [&](QPoint in_view) { return view.mapTo(window->window(), in_view); };

    fail();
    REQUIRE(message->isVisible());
    const QPoint start = message->geometry().center();
    QPointF before = view.origin();
    QTest::mousePress(host, Qt::MiddleButton, Qt::NoModifier, at(start));
    settle();
    CHECK(view.step_mark().state() == StepMark::State::hidden);
    QTest::mouseMove(host, at(start - QPoint(30, 20)));
    settle();
    CHECK(view.origin() != before);
    QTest::mouseRelease(host, Qt::MiddleButton, Qt::NoModifier, at(start - QPoint(30, 20)));
    settle();
    // The drag has ended: nothing stays in front of the image, and moving on moves nothing.
    CHECK(message->isHidden());
    CHECK(view.cursor().shape() != Qt::ClosedHandCursor);
    before = view.origin();
    QTest::mouseMove(host, at(start + QPoint(40, 30)));
    settle();
    CHECK(view.origin() == before);

    // The second press of a double click starts a drag too, and the message of an applied step
    // fades away during it.
    const int interval = QApplication::doubleClickInterval();
    const auto restore =
        qScopeGuard([interval] { QApplication::setDoubleClickInterval(interval); });
    QApplication::setDoubleClickInterval(60000);
    emit window->session().step_started(&owner, QStringLiteral("Denoise is running on CPU"));
    emit window->session().step_finished(&owner, result(StepResult::Kind::applied, text));
    settle();
    REQUIRE(message->isVisible());
    QTest::mousePress(host, Qt::MiddleButton, Qt::NoModifier, at(start));
    QTest::mouseRelease(host, Qt::MiddleButton, Qt::NoModifier, at(start));
    QTest::mousePress(host, Qt::MiddleButton, Qt::NoModifier, at(start));
    REQUIRE(QTest::qWaitFor([&] {
        settle();
        return view.step_mark().state() == StepMark::State::hidden;
    }));
    settle();
    before = view.origin();
    // The other way, since the first drag reached the edge of the image.
    QTest::mouseMove(host, at(start + QPoint(30, 20)));
    settle();
    CHECK(view.origin() != before);
    QTest::mouseRelease(host, Qt::MiddleButton, Qt::NoModifier, at(start + QPoint(30, 20)));
    settle();
    CHECK(message->isHidden());
    before = view.origin();
    QTest::mouseMove(host, at(start + QPoint(50, 40)));
    settle();
    CHECK(view.origin() == before);
    QApplication::setDoubleClickInterval(interval);

    // A release the view does not get, as with a dialog that opened: the pointer without a button
    // ends the drag.
    const QPoint beside = view.rect().center();
    QTest::mousePress(host, Qt::MiddleButton, Qt::NoModifier, at(beside));
    CHECK(view.cursor().shape() == Qt::ClosedHandCursor);
    {
        ReleaseDropper dropper;
        qApp->installEventFilter(&dropper);
        QTest::mouseRelease(host, Qt::MiddleButton, Qt::NoModifier, at(beside));
    }
    before = view.origin();
    QTest::mouseMove(host, at(beside + QPoint(20, 10)));
    settle();
    CHECK(view.origin() == before);
    CHECK(view.cursor().shape() != Qt::ClosedHandCursor);

    // The next message takes clicks again, also below something a tool lays over the view later.
    fail();
    REQUIRE(message->isVisible());
    CHECK(message->cursor().shape() == Qt::PointingHandCursor);
    QWidget overlay(&view);
    overlay.setGeometry(view.rect());
    overlay.show();
    overlay.raise();
    settle();
    CHECK(view.childAt(message->geometry().center()) == message);
    QTest::mouseClick(host, Qt::LeftButton, Qt::NoModifier, at(message->geometry().center()));
    auto* popup = message->findChild<TextPopup*>();
    REQUIRE(popup != nullptr);
    CHECK(popup->text() == text);
    popup->close();
}

TEST_CASE("step feedback: a message over the image opens while a selection tool is active",
          "[app][step_feedback]") {
    TestSettings settings(QStringLiteral("step_message_tool"));
    QThreadPool pool;
    auto window = std::make_unique<MainWindow>(pool, settings.settings);
    window->set_confirm_discard(false);
    window->resize(1000, 700);
    window->show();
    REQUIRE(QTest::qWaitForWindowExposed(window.get()));
    ImageWindow* image = open_image(*window, settings.directory,
                                    starbench::app::test::linear_image(400, 300, 3), "field");
    window->selection_menu().tools().set_tool(starbench::app::SelectionTool::rectangle);
    starbench::app::ImageView& view = image->view();
    QObject owner;
    const QString text = QStringLiteral("The program ended with exit code 1. ").repeated(20);
    emit image->session().step_started(&owner, QStringLiteral("Denoise is running on CPU"));
    emit image->session().step_finished(&owner, result(StepResult::Kind::failed, text));
    view.grab();
    QApplication::processEvents();
    auto* message = view.findChild<QWidget*>(QStringLiteral("step_message"));
    REQUIRE(message != nullptr);
    REQUIRE(message->isVisible());
    // The click lands on the message, not on the tool's outline over the view.
    CHECK(view.childAt(message->geometry().center()) == message);
    QTest::mouseClick(message, Qt::LeftButton);
    auto* popup = message->findChild<TextPopup*>();
    REQUIRE(popup != nullptr);
    CHECK(popup->text() == text);
    popup->close();
    CHECK_FALSE(image->session().document().selection());

    // The line of Line Profile puts itself in front of everything over the view: the message does
    // not answer that, or both would go on for ever and the view would never stop painting.
    auto* profile = window->open_line_profile_window();
    REQUIRE(profile != nullptr);
    view.update();
    wait(100ms);
    REQUIRE(message->isVisible());
    PaintCounter paints;
    view.installEventFilter(&paints);
    wait(200ms);
    CHECK(paints.count < 5);
    // What another tool lays over the view meanwhile is not in front for good.
    QWidget overlay(&view);
    overlay.setGeometry(view.rect());
    overlay.show();
    view.update();
    wait(50ms);
    profile->close();
    view.update();
    wait(50ms);
    CHECK(view.childAt(message->geometry().center()) == message);
}

TEST_CASE("step feedback: a process window's time, title progress and applied state",
          "[app][step_feedback][process_window]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(300, 200, 3));
    ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("midtone_stretch"), devices);
    window.set_active_session(session.get());
    window.findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))->setValue(0.1);
    window.show();
    const int width = window.apply_button()->width();
    CHECK_FALSE(starbench::app::title_progress_of(&window));

    window.apply_button()->click();
    REQUIRE(session->busy());
    // Below the bar the time; in the title the progress, unknown until the step reports.
    CHECK(window.time_label()->isVisible());
    CHECK(window.time_label()->text() == QStringLiteral("0 s"));
    const auto initial = starbench::app::title_progress_of(&window);
    REQUIRE(initial);
    CHECK_FALSE(initial->fraction);
    emit session->step_progress(&window, 0.25);
    const auto known = starbench::app::title_progress_of(&window);
    REQUIRE(known);
    CHECK(known->fraction == 0.25);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK_FALSE(starbench::app::title_progress_of(&window));
    CHECK_FALSE(window.time_label()->isVisible());

    CHECK(window.shows_done());
    CHECK(window.apply_button()->accessibleName() == QStringLiteral("Applied"));
    CHECK(window.apply_button()->text() == QStringLiteral("Applied"));
    CHECK_FALSE(window.apply_button()->icon().isNull());
    CHECK(window.apply_button()->width() == width);
    CHECK(window.apply_button()->width() >= window.apply_button()->sizeHint().width());
    CHECK(window.message_label()->symbol() == starbench::app::Icon::check);

    // Reapply immediately, then edit the settings and wait beyond the former timeout.
    REQUIRE(window.apply_button()->isEnabled());
    const auto position = session->document().history_position();
    window.apply_button()->click();
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->document().history_position() == position + 1);
    window.findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))->setValue(0.3);
    wait(1800ms);
    CHECK(window.apply_button()->text() == QStringLiteral("Applied"));
    CHECK_FALSE(window.apply_button()->icon().isNull());

    window.close();
    ProcessWindow reopened(starbench::app::test::process("midtone_stretch"), devices);
    reopened.set_active_session(session.get());
    CHECK_FALSE(reopened.shows_done());
    CHECK(reopened.apply_button()->text() == QStringLiteral("Apply"));
    CHECK(reopened.apply_button()->icon().isNull());
}

TEST_CASE("step feedback: new image warnings, failures and the window's first success",
          "[app][step_feedback][process_window]") {
    ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("pixel_math"), devices);
    QSignalSpy ended(&window, &ProcessWindow::new_image_ended);
    window.show_new_image_outcome(QStringLiteral("Failed"), true);
    CHECK_FALSE(window.shows_done());
    CHECK(window.apply_button()->icon().isNull());
    CHECK(window.message_label()->symbol() == starbench::app::Icon::warning);
    REQUIRE(ended.size() == 1);
    CHECK_FALSE(ended.takeFirst().at(0).toBool());

    window.show_new_image_outcome(QStringLiteral("Made with a warning"), false, true);
    REQUIRE(ended.size() == 1);
    CHECK(ended.takeFirst().at(0).toBool());
    CHECK(window.apply_button()->text() == QStringLiteral("Applied"));
    CHECK_FALSE(window.apply_button()->icon().isNull());
    CHECK(window.message_label()->symbol() == starbench::app::Icon::warning);

    window.show_new_image_outcome(QStringLiteral("Retry failed"), true);
    CHECK(window.message_label()->symbol() == starbench::app::Icon::warning);
    CHECK(window.apply_button()->text() == QStringLiteral("Applied"));
}

TEST_CASE("step feedback: an unknown share turns in the floating and minimised title bars",
          "[app][step_feedback][process_window]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(64, 48, 3));
    ComputeDevices devices;
    QWidget main;
    QMdiSubWindow sub;
    auto* window = new ProcessWindow(starbench::app::test::process("invert"), devices);
    window->set_active_session(session.get());
    auto* frame = new starbench::app::FloatingProcessWindow(*window, false, main);
    sub.setWidget(frame);
    // Keep the worker from reporting a share until both title bars have seen the ring move.
    environment.pool.setMaxThreadCount(1);
    auto gate = std::make_shared<QSemaphore>();
    environment.pool.start([gate] { gate->acquire(); });
    window->apply_button()->click();
    const auto start = starbench::app::title_progress_of(frame);
    const auto changed = [&] { return starbench::app::title_progress_of(&sub) != start; };
    const bool moved = start && wait_until(changed);
    const auto next = starbench::app::title_progress_of(&sub);
    const auto floating = starbench::app::title_progress_of(frame);
    gate->release();
    REQUIRE(wait_until([&] { return !session->busy(); }));
    REQUIRE(moved);
    REQUIRE(next);
    CHECK_FALSE(next->fraction);
    CHECK(next->angle != start->angle);
    CHECK(next == floating);
    CHECK_FALSE(starbench::app::title_progress_of(frame));
    CHECK_FALSE(starbench::app::title_progress_of(&sub));
}

TEST_CASE("step feedback: Cancel stays with the step that was pressed",
          "[app][step_feedback][main_window]") {
    TestSettings settings(QStringLiteral("step_cancel"));
    SessionEnvironment environment;
    auto first = environment.session(starbench::app::test::linear_image(64, 48, 3));
    auto other = environment.session(starbench::app::test::linear_image(64, 48, 3));
    QMainWindow window;
    auto* line = new starbench::app::StatusLine(window);
    StepActivity activity(window, *line, settings.settings);
    activity.watch(*first);
    activity.watch(*other);
    activity.set_active(first.get());
    QObject owner;
    const auto& invert = starbench::app::test::process("invert");
    REQUIRE(first->apply(&owner, invert, invert.default_parameters(), ComputeDevices::cpu()));
    REQUIRE(other->apply(&owner, invert, invert.default_parameters(), ComputeDevices::cpu()));
    REQUIRE(activity.shown_session() == first.get());
    // Change the target during a click, without depending on the speed of either worker.
    auto* cancel = activity.cancel_button();
    QObject::connect(
        cancel, &QToolButton::pressed, &activity, [&] { activity.set_active(other.get()); },
        Qt::SingleShotConnection);
    cancel->click();
    REQUIRE(activity.shown_session() == other.get());
    CHECK_FALSE(first->running_step()->cancel_asked);
    CHECK_FALSE(other->running_step()->cancel_asked);
    cancel->click();
    CHECK(other->running_step()->cancel_asked);
    REQUIRE(wait_until([&] { return !first->busy() && !other->busy(); }));
}

TEST_CASE("step feedback: the status line's cell of running steps, and the notice in the "
          "background",
          "[app][step_feedback][main_window]") {
    TestSettings settings(QStringLiteral("step_activity"));
    QThreadPool pool;
    auto window = std::make_unique<MainWindow>(pool, settings.settings);
    window->set_confirm_discard(false);
    window->resize(1366, 768);
    window->show();
    REQUIRE(QTest::qWaitForWindowExposed(window.get()));
    auto* activity = window->findChild<StepActivity*>();
    REQUIRE(activity != nullptr);
    CHECK(activity->cell()->isHidden());

    ImageWindow* image = open_image(*window, settings.directory,
                                    starbench::app::test::linear_image(64, 48, 3), "M31");
    REQUIRE(image != nullptr);
    ImageSession& session = image->session();
    const auto& invert = starbench::app::test::process("invert");

    // While a step runs, the cell names the image and what runs, with Cancel.
    QObject owner;
    emit session.step_started(&owner, QStringLiteral("Invert is running on CPU"));
    CHECK(activity->cell()->isVisible());
    CHECK(activity->shown_session() == &session);
    CHECK(activity->cell_text()->text().startsWith(QStringLiteral("M31")));
    emit session.step_finished(&owner, result(StepResult::Kind::applied, QString()));
    CHECK(activity->cell()->isHidden());

    // A long step that ends while the program is in the background is announced; one that ends
    // in front, or that was cancelled, is not.
    QSignalSpy announced(activity, &StepActivity::announced);
    activity->set_notify_after(0ms);
    bool active = false;
    activity->set_application_active([&] { return active; });
    REQUIRE(session.apply(&owner, invert, invert.default_parameters(), ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(announced.size() == 1);
    CHECK(announced.front().at(0).toString() == session.name());
    CHECK(announced.front().at(1).toString().startsWith(QStringLiteral("Invert")));

    active = true;
    REQUIRE(session.apply(&owner, invert, invert.default_parameters(), ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(announced.size() == 1);

    active = false;
    emit session.step_started(&owner, QStringLiteral("Invert is running on CPU"));
    emit session.step_finished(&owner, result(StepResult::Kind::cancelled, QString()));
    CHECK(announced.size() == 1);

    // Switched off in the settings: never.
    settings.settings.set_notify_long_steps(false);
    REQUIRE(session.apply(&owner, invert, invert.default_parameters(), ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(announced.size() == 1);
    settings.settings.set_notify_long_steps(true);

    // Too short a step: not announced.
    activity->set_notify_after(1h);
    REQUIRE(session.apply(&owner, invert, invert.default_parameters(), ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(announced.size() == 1);

    window->close();
    window.reset();
    pool.waitForDone();
}
