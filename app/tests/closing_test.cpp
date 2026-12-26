// SPDX-License-Identifier: GPL-3.0-or-later

// What closing asks: the frame of a tool window whose work ends with it, Close All Process
// Windows and minimised windows, an image on which a step runs, and quitting, each once and with
// the answer that loses nothing as the default; saving the one image it is about from the question,
// after which it closes; the steps of an image that stand in no file; a
// save that fails after its image was closed, and while the program quits; an arrangement of
// Preprocessing that another would replace; and the questions before a snapshot or a variant is
// deleted.

#include "app_test_support.h"
#include "compute_devices.h"
#include "file_browser_model.h"
#include "file_browser_window.h"
#include "floating_process_window.h"
#include "frame_review_window.h"
#include "history_panel.h"
#include "image_session.h"
#include "image_window.h"
#include "integration_window.h"
#include "line_profile_window.h"
#include "log.h"
#include "main_window.h"
#include "minimised_windows.h"
#include "pipeline_window.h"
#include "preprocessing_test_frames.h"
#include "process_window.h"
#include "star_measurement_window.h"
#include "statistics_window.h"
#include "test_support.h"
#include "variants_dialog.h"

#include <starbench/image_io.h>
#include <starbench/preprocessing_arrangement.h>
#include <starbench/project_file.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QListView>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>
#include <QTimer>
#include <QTreeWidget>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace pre = starbench::preprocessing;

using starbench::Image;
using starbench::app::FloatingProcessWindow;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::IntegrationWindow;
using starbench::app::LineProfileWindow;
using starbench::app::Log;
using starbench::app::MainWindow;
using starbench::app::PipelineWindow;
using starbench::app::test::linear_image;
using starbench::app::test::QuestionAnswerer;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString text_of(const std::filesystem::path& path) {
    return QString::fromStdString(path.generic_string());
}

/// Holds the only thread of a pool, so that what is started waits until it is let go.
class HeldPool {
  public:
    explicit HeldPool(QThreadPool& pool) {
        pool.setMaxThreadCount(1);
        pool.start([gate = gate_] { gate->acquire(); });
    }
    ~HeldPool() { release(); }
    HeldPool(const HeldPool&) = delete;
    HeldPool& operator=(const HeldPool&) = delete;
    HeldPool(HeldPool&&) = delete;
    HeldPool& operator=(HeldPool&&) = delete;

    void release() {
        if (!std::exchange(released_, true)) {
            gate_->release();
        }
    }

  private:
    std::shared_ptr<QSemaphore> gate_ = std::make_shared<QSemaphore>();
    bool released_ = false;
};

/// A main window with files of its own.
struct Fixture {
    explicit Fixture(const QString& name) : settings(name), window(pool, settings.settings) {
        window.resize(1000, 700);
        window.show();
    }
    ~Fixture() { window.set_confirm_discard(false); }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;

    ImageWindow& open(const char* name) {
        const auto path = settings.directory / name;
        starbench::save_image(linear_image(48, 32, 1), path);
        return open(path);
    }
    ImageWindow& open(const std::filesystem::path& path) {
        window.open_files({text_of(path)});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window() != nullptr);
        return *window.active_image_window();
    }

    /// The Integration window with frames, its run started.
    IntegrationWindow& integrate() {
        const auto folder = settings.directory / "frames";
        std::filesystem::create_directories(folder);
        for (unsigned k = 0; k < 4; ++k) {
            starbench::save_image(linear_image(48, 32, 1, k + 1),
                                  folder / ("light_" + std::to_string(k) + ".fits"));
        }
        IntegrationWindow* integration = window.open_integration_window();
        integration->add_files({text_of(folder)});
        REQUIRE(integration->run());
        REQUIRE(integration->running());
        return *integration;
    }

    [[nodiscard]] bool logged(const QString& part) const {
        const auto& entries = window.log().entries();
        return std::any_of(entries.begin(), entries.end(),
                           [&](const auto& entry) { return entry.text.contains(part); });
    }

    QThreadPool pool;
    TestSettings settings;
    MainWindow window;
};

/// Starts a step on the image; it has not ended when this returns.
void start_step(ImageSession& session, double midtone = 0.3) {
    const auto& process = starbench::app::test::process("midtone_stretch");
    auto parameters = process.default_parameters();
    parameters.set("midtone", midtone);
    REQUIRE(session.apply(&session, process, parameters, starbench::app::ComputeDevices::cpu()));
}

void make_step(ImageSession& session, double midtone = 0.3) {
    start_step(session, midtone);
    REQUIRE(wait_until([&] { return !session.busy(); }));
}

starbench::app::SaveFormat format_of(bool project) {
    for (const auto& format : starbench::app::save_formats()) {
        if (format.project == project &&
            (project || format.format == starbench::FileFormat::fits)) {
            return format;
        }
    }
    FAIL("no such format");
    return {};
}

void save(Fixture& fixture, ImageWindow& image, const char* name, bool project) {
    fixture.window.activate(&image);
    fixture.window.save_active_image(text_of(fixture.settings.directory / name),
                                     format_of(project));
    REQUIRE(wait_until([&] { return !image.session().busy(); }));
}

const QString keep = QStringLiteral("Keep Running");
const QString cancel_run = QStringLiteral("Cancel Run");
const QString cancel_and_close = QStringLiteral("Cancel and Close");

} // namespace

TEST_CASE("closing: the frame of the Preprocessing window asks while it runs", "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_preprocessing"));
    starbench::app::test::SyntheticNights nights;
    nights.nights = 1;
    nights.filters = {"L"};
    nights.lights = 4;
    nights.odd_lights = false;
    starbench::app::test::write_synthetic_nights(fixture.settings.directory / "night", nights);
    QPointer<PipelineWindow> window = fixture.window.open_preprocessing_window();
    window->add_files({text_of(fixture.settings.directory / "night")});
    REQUIRE(wait_until([&] { return !window->reading(); }));
    window->set_output_folder(text_of(fixture.settings.directory / "out"));
    REQUIRE(wait_until([&] { return window->run_button()->isEnabled(); }));
    HeldPool held(fixture.pool);
    REQUIRE(window->run());
    REQUIRE(window->running());
    QPointer<FloatingProcessWindow> frame = fixture.window.floating_window_of(window);
    REQUIRE(frame != nullptr);

    // Escape and the default button keep the run.
    QuestionAnswerer answers;
    CHECK_FALSE(frame->close());
    REQUIRE(answers.texts().size() == 1);
    CHECK(answers.texts().front() == QStringLiteral("Preprocessing is running. Cancel the run?"));
    CHECK(answers.defaults().front() == keep);
    REQUIRE(window != nullptr);
    CHECK(window->running());
    CHECK(window->isVisible());

    // Minimised, it asks the same.
    QPointer<QMdiSubWindow> bar = fixture.window.minimise_process_window(window);
    REQUIRE(bar != nullptr);
    CHECK_FALSE(bar->close());
    CHECK(answers.texts().size() == 2);
    REQUIRE(window != nullptr);
    CHECK(window->running());

    answers.set_answer(cancel_run);
    frame = fixture.window.restore_process_window(window);
    CHECK(frame->close());
    CHECK(answers.texts().size() == 3);
    held.release();
    CHECK(wait_until([&] { return window == nullptr; }));
}

TEST_CASE("closing: a run that ends while the question is open leaves nothing to cancel",
          "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_ended"));
    HeldPool held(fixture.pool);
    QPointer<IntegrationWindow> window = &fixture.integrate();
    QPointer<FloatingProcessWindow> frame = fixture.window.floating_window_of(window);

    SECTION("closed all the same") {
        QuestionAnswerer answers(cancel_run);
        answers.set_meanwhile([&] {
            held.release();
            REQUIRE(wait_until([&] { return !window->running(); }));
        });
        CHECK(frame->close());
        CHECK(answers.texts().size() == 1);
        CHECK(wait_until([&] { return window == nullptr; }));
        CHECK_FALSE(fixture.logged(QStringLiteral("The integration was cancelled")));
    }
    SECTION("the window has gone") {
        QuestionAnswerer answers(cancel_run);
        answers.set_meanwhile([&] { delete frame.data(); });
        frame->close();
        CHECK(answers.texts().size() == 1);
        CHECK(window == nullptr);
    }
}

TEST_CASE("closing: Close All Process Windows asks once for all that runs", "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_all"));
    QPointer<ImageWindow> image = &fixture.open("a.fits");
    HeldPool held(fixture.pool);
    QPointer<IntegrationWindow> integration = &fixture.integrate();
    // Frames measured one after the other, in the Star Measurement window.
    QPointer<starbench::app::StarMeasurementWindow> stars =
        fixture.window.open_star_measurement_window();
    auto stopped = std::make_shared<std::atomic<bool>>(false);
    stars->set_frame_measurement([stopped](const QString&, const starbench::StarDetectionOptions&,
                                           const std::atomic<bool>& stop) {
        while (!stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        stopped->store(true);
        return starbench::app::StarFrameRow{};
    });
    stars->set_frame_files({QStringLiteral("a.fits"), QStringLiteral("b.fits")});
    stars->measure_frames();
    REQUIRE(stars->measuring_frames());
    fixture.window.open_process_window(starbench::app::test::process("invert"));
    REQUIRE(fixture.window.minimise_process_window(integration) != nullptr);

    QuestionAnswerer answers;
    fixture.window.close_all_process_windows();
    REQUIRE(answers.texts().size() == 1);
    CHECK(answers.texts().front().contains(QStringLiteral("Integration")));
    CHECK(answers.texts().front().contains(QStringLiteral("Star Measurement")));
    CHECK_FALSE(answers.texts().front().contains(QStringLiteral("Invert")));
    CHECK(answers.defaults().front() == keep);
    REQUIRE(integration != nullptr);
    REQUIRE(stars != nullptr);
    CHECK(integration->running());
    CHECK(stars->measuring_frames());
    CHECK(fixture.window.process_windows().size() == 1);

    answers.set_answer(cancel_and_close);
    fixture.window.close_all_process_windows();
    CHECK(answers.texts().size() == 2);
    CHECK(wait_until([&] { return integration == nullptr && stars == nullptr; }));
    CHECK(fixture.window.process_windows().empty());
    CHECK(image != nullptr);
    CHECK(wait_until([&] { return stopped->load(); }));
}

TEST_CASE("closing: windows whose work does not end with them ask nothing", "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_plain"));
    ImageWindow& image = fixture.open("a.fits");
    HeldPool held(fixture.pool);
    auto* process =
        fixture.window.open_process_window(starbench::app::test::process("midtone_stretch"));
    process->apply_button()->click();
    REQUIRE(image.session().busy());
    fixture.window.open_integration_window();
    // Statistics measures the active image by itself while it is open.
    fixture.window.open_statistics_window();
    // And Line Profile along its line.
    LineProfileWindow* profile = fixture.window.open_line_profile_window();
    profile->set_line({{2.0, 2.0}, {30.0, 20.0}});
    QuestionAnswerer answers;
    fixture.window.close_all_process_windows();
    CHECK(answers.texts().isEmpty());
    CHECK(image.session().busy());
    CHECK(wait_until([&] { return fixture.window.integration_window() == nullptr; }));
    held.release();
    REQUIRE(wait_until([&] { return !image.session().busy(); }));
    CHECK(image.session().document().history_position() == 1);
}

TEST_CASE("closing: an image on which a step runs asks once, with its unsaved changes",
          "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_step"));
    QPointer<ImageWindow> image = &fixture.open("a.fits");
    make_step(image->session());
    HeldPool held(fixture.pool);
    start_step(image->session());
    auto* sub = qobject_cast<QMdiSubWindow*>(image->parentWidget());
    REQUIRE(sub != nullptr);

    QuestionAnswerer answers;
    CHECK_FALSE(sub->close());
    REQUIRE(answers.texts().size() == 1);
    const QString text = answers.texts().front();
    INFO(text.toStdString());
    CHECK(text.contains(image->session().busy_text()));
    CHECK(text.contains(QStringLiteral("changes that are not saved")));
    CHECK(answers.defaults().front() == keep);
    REQUIRE(image != nullptr);
    CHECK(image->session().busy());

    // Close All Images asks the same question.
    fixture.window.close_all_images();
    CHECK(answers.texts().size() == 2);
    REQUIRE(image != nullptr);

    answers.set_answer(cancel_and_close);
    CHECK(sub->close());
    CHECK(answers.texts().size() == 3);
    CHECK(wait_until([&] { return image == nullptr; }));
}

TEST_CASE("closing: opening a snapshot is cancelled with its image, after the question",
          "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_snapshot"));
    ImageWindow& image = fixture.open("a.fits");
    image.session().save_snapshot(QStringLiteral("As opened"));
    make_step(image.session());
    save(fixture, image, "a.xisf", true);
    QPointer<ImageWindow> opened = &fixture.open(fixture.settings.directory / "a.xisf");
    REQUIRE(opened != &image);
    HeldPool held(fixture.pool);
    opened->session().restore_snapshot(0);
    REQUIRE(opened->session().busy());

    auto* sub = qobject_cast<QMdiSubWindow*>(opened->parentWidget());
    REQUIRE(sub != nullptr);
    QuestionAnswerer answers;
    CHECK_FALSE(sub->close());
    REQUIRE(answers.texts().size() == 1);
    CHECK(answers.texts().front().contains(opened->session().busy_text()));

    // Cancelled, it leaves the image as it is.
    CHECK(opened->session().cancel_step());
    held.release();
    REQUIRE(wait_until([&] { return !opened->session().busy(); }));
    CHECK_FALSE(opened->session().modified());
    CHECK(sub->close());
    CHECK(answers.texts().size() == 1);
}

TEST_CASE("closing: quitting asks once for steps, windows and unsaved images", "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_quit"));
    QPointer<ImageWindow> changed = &fixture.open("changed.fits");
    make_step(changed->session());
    QPointer<ImageWindow> stepping = &fixture.open("stepping.fits");
    HeldPool held(fixture.pool);
    start_step(stepping->session());
    QPointer<IntegrationWindow> integration = &fixture.integrate();

    QuestionAnswerer answers;
    CHECK_FALSE(fixture.window.close());
    REQUIRE(answers.texts().size() == 1);
    const QString text = answers.texts().front();
    INFO(text.toStdString());
    CHECK(text.contains(QStringLiteral("Integration")));
    CHECK(text.contains(QStringLiteral("stepping")));
    CHECK(text.contains(QStringLiteral("changed")));
    CHECK(answers.defaults().front() == keep);
    CHECK(fixture.window.isVisible());
    CHECK(integration->running());
    CHECK(stepping->session().busy());

    answers.set_answer(cancel_and_close);
    CHECK(fixture.window.close());
    CHECK(answers.texts().size() == 2);
    CHECK_FALSE(fixture.window.isVisible());
    held.release();
}

TEST_CASE("closing: steps that stand in no file ask, with or without a comment", "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_steps"));
    ImageWindow& image = fixture.open("opened.fits");
    ImageSession& session = image.session();
    QPointer<QMdiSubWindow> sub = qobject_cast<QMdiSubWindow*>(image.parentWidget());
    REQUIRE(sub != nullptr);
    QuestionAnswerer answers;

    SECTION("saved without any step") {
        save(fixture, image, "plain.fits", false);
        CHECK_FALSE(session.modified());
        CHECK(sub->close());
        CHECK(answers.texts().isEmpty());
    }
    SECTION("a step, saved as a picture") {
        make_step(session);
        save(fixture, image, "plain.fits", false);
        // The mark in the title stays: the file does not hold all of the image.
        CHECK(session.modified());
        CHECK(image.isWindowModified());
        CHECK_FALSE(sub->close());
        REQUIRE(answers.texts().size() == 1);
        INFO(answers.texts().front().toStdString());
        CHECK(answers.texts().front().contains(QStringLiteral("picture")));
        CHECK(answers.texts().front().contains(QStringLiteral("steps")));
        CHECK_FALSE(answers.texts().front().contains(QStringLiteral("changes that are not saved")));
        CHECK(answers.defaults().front() == QStringLiteral("Cancel"));

        SECTION("then as a project") {
            save(fixture, image, "whole.xisf", true);
            CHECK_FALSE(session.modified());
            CHECK(sub->close());
            CHECK(answers.texts().size() == 1);
        }
        SECTION("another step") {
            make_step(session, 0.4);
            CHECK_FALSE(sub->close());
            REQUIRE(answers.texts().size() == 2);
            CHECK(answers.texts().back().contains(QStringLiteral("changes that are not saved")));
        }
        SECTION("undone to the state as opened, which its file still holds") {
            REQUIRE(session.undo(&session));
            REQUIRE(wait_until([&] { return !session.busy(); }));
            CHECK(sub->close());
            CHECK(answers.texts().size() == 1);
        }
    }
    SECTION("undone to the state as opened, whose file was replaced") {
        make_step(session);
        save(fixture, image, "opened.fits", false);
        REQUIRE(session.undo(&session));
        REQUIRE(wait_until([&] { return !session.busy(); }));
        CHECK_FALSE(sub->close());
        CHECK(answers.texts().size() == 1);
    }
    SECTION("saved as a project, then as a picture") {
        make_step(session);
        save(fixture, image, "whole.xisf", true);
        save(fixture, image, "plain.fits", false);
        // The project holds the steps.
        CHECK(sub->close());
        CHECK(answers.texts().isEmpty());
    }
    SECTION("saved as a project, then changed and saved as a picture") {
        make_step(session);
        save(fixture, image, "whole.xisf", true);
        session.set_step_comment(0, QStringLiteral("Note"));
        save(fixture, image, "plain.fits", false);
        CHECK_FALSE(sub->close());
        CHECK(answers.texts().size() == 1);
    }
}

TEST_CASE("closing: Save in the question saves the image and then closes it", "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_saves"));
    QPointer<ImageWindow> image = &fixture.open("a.fits");
    ImageSession& session = image->session();
    make_step(session);
    QPointer<QMdiSubWindow> sub = qobject_cast<QMdiSubWindow*>(image->parentWidget());
    REQUIRE(sub != nullptr);
    starbench::app::test::FileRequests files;
    const auto choose = [&](const char* name, bool project) {
        files.answer.paths = {text_of(fixture.settings.directory / name)};
        files.answer.selected_filter = format_of(project).filter;
    };
    QuestionAnswerer answers(QStringLiteral("Save"));

    SECTION("as a project, once it is written") {
        choose("whole.xisf", true);
        HeldPool held(fixture.pool);
        CHECK_FALSE(sub->close());
        CHECK(answers.texts().size() == 1);
        CHECK(answers.defaults().front() == QStringLiteral("Cancel"));
        QTest::qWait(30);
        REQUIRE(image != nullptr);
        CHECK(session.busy());
        CHECK_FALSE(std::filesystem::exists(fixture.settings.directory / "whole.xisf"));
        held.release();
        CHECK(wait_until([&] { return image == nullptr; }));
        CHECK(std::filesystem::exists(fixture.settings.directory / "whole.xisf"));
        CHECK(answers.texts().size() == 1);
    }
    SECTION("as a picture, which is asked once") {
        choose("plain.fits", false);
        CHECK_FALSE(sub->close());
        CHECK(wait_until([&] { return image == nullptr; }));
        CHECK(std::filesystem::exists(fixture.settings.directory / "plain.fits"));
        REQUIRE(answers.texts().size() == 2);
        CHECK(answers.texts().back().contains(QStringLiteral("Save just the picture?")));
    }
    SECTION("in place, where the image has its project") {
        save(fixture, *image, "whole.xisf", true);
        make_step(session, 0.4);
        CHECK_FALSE(sub->close());
        CHECK(wait_until([&] { return image == nullptr; }));
        CHECK(files.requests.empty());
        CHECK(answers.texts().size() == 1);
        const auto project = starbench::read_project(fixture.settings.directory / "whole.xisf");
        REQUIRE(project.document);
        CHECK(project.document->archive().steps.size() == 2);
    }
    SECTION("not without a file") {
        CHECK_FALSE(sub->close());
        CHECK(files.requests.size() == 1);
        QTest::qWait(30);
        REQUIRE(image != nullptr);
        CHECK_FALSE(session.busy());
        CHECK(session.modified());
    }
    SECTION("not when it cannot be written") {
        choose("missing/whole.xisf", true);
        CHECK_FALSE(sub->close());
        CHECK(wait_until([&] { return fixture.logged(QStringLiteral("a was not saved")); }));
        QTest::qWait(30);
        REQUIRE(image != nullptr);
        CHECK(session.modified());
        // A later save closes nothing.
        save(fixture, *image, "whole.xisf", true);
        QTest::qWait(30);
        CHECK(image != nullptr);
    }
    SECTION("Save As where only the picture is saved") {
        save(fixture, *image, "plain.fits", false);
        choose("whole.xisf", true);
        answers.set_answer(QStringLiteral("Save As..."));
        CHECK_FALSE(sub->close());
        CHECK(wait_until([&] { return image == nullptr; }));
        CHECK(std::filesystem::exists(fixture.settings.directory / "whole.xisf"));
        CHECK(answers.texts().size() == 1);
    }
    SECTION("Close All Images and quitting go on after it") {
        QPointer<ImageWindow> other = &fixture.open("b.fits");
        choose("whole.xisf", true);
        const bool quits = GENERATE(false, true);
        if (quits) {
            CHECK_FALSE(fixture.window.close());
        } else {
            fixture.window.close_all_images();
        }
        CHECK(other != nullptr);
        CHECK(wait_until([&] { return image == nullptr && other == nullptr; }));
        CHECK(fixture.window.isVisible() != quits);
        CHECK(answers.texts().size() == 1);
        CHECK(std::filesystem::exists(fixture.settings.directory / "whole.xisf"));
    }
    SECTION("not when quitting again is answered with Keep Open") {
        choose("whole.xisf", true);
        HeldPool held(fixture.pool);
        CHECK_FALSE(fixture.window.close());
        answers.set_answer(QStringLiteral("Keep Open"));
        CHECK_FALSE(fixture.window.close());
        CHECK(answers.texts().size() == 2);
        held.release();
        CHECK(wait_until([&] { return !session.busy(); }));
        QTest::qWait(30);
        CHECK(image != nullptr);
        CHECK(fixture.window.isVisible());
        CHECK(std::filesystem::exists(fixture.settings.directory / "whole.xisf"));
        CHECK(answers.texts().size() == 2);
    }
    SECTION("so do minimised windows") {
        QPointer<ImageWindow> other = &fixture.open("b.fits");
        choose("whole.xisf", true);
        auto* other_sub = qobject_cast<QMdiSubWindow*>(other->parentWidget());
        REQUIRE(other_sub != nullptr);
        sub->showMinimized();
        other_sub->showMinimized();
        fixture.window.minimised_windows().set_selection({sub, other_sub});
        fixture.window.minimised_windows().close_selection();
        CHECK(other != nullptr);
        CHECK(wait_until([&] { return image == nullptr && other == nullptr; }));
        CHECK(answers.texts().size() == 1);
    }
}

TEST_CASE("closing: the question offers Save for one image that nothing runs on only",
          "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_save_offered"));
    ImageWindow& first = fixture.open("a.fits");
    make_step(first.session());
    ImageWindow& second = fixture.open("b.fits");
    QuestionAnswerer answers;
    QStringList buttons;
    const auto offered = [&] {
        buttons.clear();
        answers.set_meanwhile([&] {
            const auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            for (const QAbstractButton* button : box->buttons()) {
                buttons << button->text().remove(QLatin1Char('&'));
            }
        });
        fixture.window.close_all_images();
        return buttons.contains(QStringLiteral("Save")) ||
               buttons.contains(QStringLiteral("Save As..."));
    };
    CHECK(offered());
    HeldPool held(fixture.pool);
    start_step(second.session());
    CHECK_FALSE(offered());
    CHECK(buttons.contains(keep));
    held.release();
    REQUIRE(wait_until([&] { return !second.session().busy(); }));
    CHECK_FALSE(offered());
    CHECK(buttons.contains(QStringLiteral("Discard")));
}

TEST_CASE("closing: a workspace asks for a project where only the picture is saved",
          "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_workspace"));
    ImageWindow& image = fixture.open("c.fits");
    const QString workspace = text_of(fixture.settings.directory / "work.sbworkspace");
    const QuestionAnswerer answers;
    make_step(image.session());
    CHECK(fixture.window.save_workspace(workspace).contains(QStringLiteral("Save “")));
    // Saving the picture once more would not help; the text says what does.
    save(fixture, image, "plain.fits", false);
    CHECK(fixture.window.save_workspace(workspace).contains(QStringLiteral("Starbench project")));
    CHECK_FALSE(fixture.window.close_workspace());
    save(fixture, image, "whole.xisf", true);
    CHECK(fixture.window.save_workspace(workspace).isEmpty());
    CHECK(fixture.window.close_workspace());
}

TEST_CASE("closing: a save that fails is still reported after its image was closed",
          "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_failed_save"));
    fixture.window.set_confirm_discard(false);
    ImageWindow& image = fixture.open("a.fits");
    QPointer<ImageSession> session = &image.session();
    HeldPool held(fixture.pool);
    // A folder that is not there: the write fails once it starts.
    const QString target = text_of(fixture.settings.directory / "missing" / "b.fits");
    const auto shown = [&] {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            if (const auto* box = qobject_cast<QMessageBox*>(widget); box && box->isVisible()) {
                return box->text() + box->informativeText();
            }
        }
        return QString();
    };

    SECTION("saving") {
        fixture.window.save_active_image(target, format_of(false));
        REQUIRE(session->busy());
        fixture.window.close_image_window(&image);
        REQUIRE(wait_until([&] { return session == nullptr; }));
        held.release();
        CHECK(wait_until([&] { return fixture.logged(QStringLiteral("a was not saved")); },
                         std::chrono::seconds(10)));
        CHECK(wait_until([&] { return shown().contains(QStringLiteral("a was not saved")); },
                         std::chrono::seconds(10)));
    }
    SECTION("exporting") {
        REQUIRE(session->export_image(
            &fixture.window, text_of(fixture.settings.directory / "missing" / "b.png"), {}));
        fixture.window.close_image_window(&image);
        REQUIRE(wait_until([&] { return session == nullptr; }));
        held.release();
        CHECK(wait_until([&] { return fixture.logged(QStringLiteral("a was not exported")); },
                         std::chrono::seconds(10)));
    }
    SECTION("saving that succeeds says nothing") {
        fixture.window.save_active_image(text_of(fixture.settings.directory / "b.fits"),
                                         format_of(false));
        fixture.window.close_image_window(&image);
        REQUIRE(wait_until([&] { return session == nullptr; }));
        held.release();
        CHECK(wait_until(
            [&] { return std::filesystem::exists(fixture.settings.directory / "b.fits"); }));
        fixture.pool.waitForDone();
        QTest::qWait(20);
        CHECK(shown().isEmpty());
    }
}

TEST_CASE("closing: quitting waits for a save and stays open if it fails", "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_quit_save"));
    ImageWindow& image = fixture.open("a.fits");
    HeldPool held(fixture.pool);

    SECTION("it fails") {
        fixture.window.save_active_image(text_of(fixture.settings.directory / "missing" / "b.fits"),
                                         format_of(false));
        QuestionAnswerer answers(QStringLiteral("Close"));
        answers.set_meanwhile([&] {
            held.release();
            wait_until([&] { return !image.session().busy(); });
        });
        CHECK_FALSE(fixture.window.close());
        CHECK(fixture.window.isVisible());
        REQUIRE_FALSE(answers.texts().isEmpty());
        CHECK(answers.texts().back().contains(QStringLiteral("a was not saved")));
        CHECK(fixture.window.image_windows().size() == 1);
    }
    SECTION("it is written") {
        const auto file = fixture.settings.directory / "b.fits";
        fixture.window.save_active_image(text_of(file), format_of(false));
        // The wait is given up: nothing closes.
        QuestionAnswerer answers;
        CHECK_FALSE(fixture.window.close());
        CHECK(answers.texts().size() == 1);
        CHECK(image.session().busy());
        answers.set_meanwhile([&] {
            held.release();
            wait_until([&] { return !image.session().busy(); });
        });
        CHECK(fixture.window.close());
        CHECK(std::filesystem::exists(file));
    }
}

TEST_CASE("closing: loading an arrangement over an unsaved one asks", "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_arrangement"));
    const auto folder = fixture.settings.directory;
    starbench::save_image(linear_image(48, 32, 1), folder / "light.fits");
    pre::Arrangement other;
    other.output_folder = (folder / "other").generic_string();
    pre::write_arrangement(other, folder / "other.json");
    PipelineWindow& window = *fixture.window.open_preprocessing_window();
    starbench::app::test::FileRequests files;
    auto* load = window.findChild<QPushButton*>(QStringLiteral("load"));
    auto* save_button = window.findChild<QPushButton*>(QStringLiteral("save"));
    REQUIRE(load != nullptr);
    REQUIRE(save_button != nullptr);
    QuestionAnswerer answers;
    const QString other_folder = text_of(folder / "other");

    // An empty one asks nothing, nor does one that was just loaded.
    files.answer.paths = {text_of(folder / "other.json")};
    load->click();
    CHECK(window.output_folder() == other_folder);
    load->click();
    CHECK(answers.texts().isEmpty());

    window.add_files({text_of(folder / "light.fits")});
    REQUIRE(wait_until([&] { return !window.reading(); }));
    REQUIRE(window.arrangement().frames.size() == 1);
    load->click();
    REQUIRE(answers.texts().size() == 1);
    CHECK(answers.defaults().front() == QStringLiteral("Cancel"));
    CHECK(window.arrangement().frames.size() == 1);

    // The File Browser asks as well.
    auto* browser = fixture.window.open_file_browser({}, text_of(folder));
    browser->set_browse_kind(starbench::app::browser::BrowseKind::records);
    REQUIRE(wait_until([&] { return !browser->reading(); }));
    const QModelIndex row = browser->model().index_of(text_of(folder / "other.json"));
    REQUIRE(row.isValid());
    browser->table()->setCurrentIndex(row);
    browser->use_selected();
    CHECK(answers.texts().size() == 2);
    CHECK(window.arrangement().frames.size() == 1);

    // Saved, it can go.
    files.answer.paths = {text_of(folder / "mine.json")};
    save_button->click();
    REQUIRE(std::filesystem::exists(folder / "mine.json"));
    files.answer.paths = {text_of(folder / "other.json")};
    load->click();
    CHECK(answers.texts().size() == 2);
    CHECK(window.arrangement().frames.empty());

    // The one kept from the last time is asked about too, unless a file holds it.
    window.add_files({text_of(folder / "light.fits")});
    REQUIRE(wait_until([&] { return !window.reading(); }));
    Log log;
    {
        PipelineWindow again(fixture.pool, log, &fixture.settings.store);
        REQUIRE(again.arrangement().frames.size() == 1);
        answers.set_answer(QStringLiteral("Discard"));
        again.findChild<QPushButton*>(QStringLiteral("load"))->click();
        CHECK(answers.texts().size() == 3);
        CHECK(again.arrangement().frames.empty());
    }
    {
        PipelineWindow again(fixture.pool, log, &fixture.settings.store);
        CHECK(again.output_folder() == other_folder);
        again.findChild<QPushButton*>(QStringLiteral("load"))->click();
        CHECK(answers.texts().size() == 3);
    }
}

TEST_CASE("closing: the questions before a snapshot, a variant or a flattened save",
          "[app][closing]") {
    Fixture fixture(QStringLiteral("closing_questions"));
    ImageWindow& image = fixture.open("a.fits");
    ImageSession& session = image.session();
    QuestionAnswerer answers;

    session.save_snapshot(QStringLiteral("One"));
    auto& panel = fixture.window.history_panel();
    QModelIndex marker;
    for (int row = 0; row < panel.model().rowCount(); ++row) {
        const QModelIndex index = panel.model().index(row);
        if (index.data(starbench::app::HistoryModel::snapshot_role) == QVariant(0)) {
            marker = index;
        }
    }
    REQUIRE(marker.isValid());
    QTimer::singleShot(0, &fixture.window, [] {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            QAction* chosen = nullptr;
            for (QAction* action : menu->actions()) {
                if (action->text().startsWith(QStringLiteral("Delete Snapshot"))) {
                    chosen = action;
                }
            }
            menu->close();
            if (chosen != nullptr) {
                chosen->trigger();
            }
        }
    });
    emit panel.list()->customContextMenuRequested(panel.list()->visualRect(marker).center());
    REQUIRE(answers.texts().size() == 1);
    CHECK(answers.texts().front().contains(QStringLiteral("cannot be undone")));
    CHECK(session.document().archive().snapshots.size() == 1);

    session.branch_variant({}, QStringLiteral("Second"), {});
    REQUIRE(wait_until([&] { return !session.busy(); }));
    {
        starbench::app::VariantsDialog dialog(panel);
        auto* tree = dialog.findChild<QTreeWidget*>(QStringLiteral("variants_tree"));
        REQUIRE(tree != nullptr);
        REQUIRE(tree->topLevelItemCount() > 0);
        tree->setCurrentItem(tree->topLevelItem(0));
        auto* remove = dialog.findChild<QPushButton*>(QStringLiteral("remove_variant"));
        REQUIRE(remove != nullptr);
        remove->click();
    }
    REQUIRE(answers.texts().size() == 2);
    CHECK(answers.texts().back().contains(QStringLiteral("cannot be undone")));
    CHECK(answers.texts().back().contains(QStringLiteral("undo history")));

    // "Save the flattened image?": Cancel is the default, as in "Save just the picture?".
    REQUIRE(session.add_pixel_layer(&session, true));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    starbench::app::test::FileRequests files;
    files.answer.paths = {text_of(fixture.settings.directory / "flat.fits")};
    files.answer.selected_filter = format_of(false).filter;
    QAction* save_as = nullptr;
    for (QAction* action : fixture.window.findChildren<QAction*>()) {
        if (action->text() == QStringLiteral("Save &As...")) {
            save_as = action;
        }
    }
    REQUIRE(save_as != nullptr);
    save_as->trigger();
    REQUIRE(answers.texts().size() == 3);
    CHECK(answers.texts().back().contains(QStringLiteral("Save the flattened image?")));
    CHECK(answers.defaults().back() == QStringLiteral("Cancel"));
    CHECK_FALSE(std::filesystem::exists(fixture.settings.directory / "flat.fits"));
}
