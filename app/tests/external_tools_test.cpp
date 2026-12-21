// SPDX-License-Identifier: GPL-3.0-or-later

// External tools in the program: the tab of Edit › Settings with its Test button, the stored
// choice, and the process window of a bridge whose program is missing. A small program of the
// tests plays the tools (tests/fake_external_tool.cpp); no real tool is run.

#include "app_test_support.h"
#include "compute_devices.h"
#include "external_tool_settings.h"
#include "external_tools_panel.h"
#include "file_io.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "process_icon_file.h"
#include "process_window.h"
#include "settings_dialog.h"
#include "test_support.h"

#include <starbench/external_tools.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/removed_part.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEnterEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTabWidget>
#include <QThreadPool>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <thread>

using starbench::app::ExternalToolChoice;
using starbench::app::ExternalToolsPanel;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::to_qstring;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// The fake tool program as a QString.
QString fake_tool() { return QString::fromStdString(STARBENCH_FAKE_TOOL_PATH); }

/// Puts the engine's tool settings back as the tests found them, also when a check fails.
struct EngineToolSettings {
    EngineToolSettings() { reset(); }
    ~EngineToolSettings() { reset(); }
    EngineToolSettings(const EngineToolSettings&) = delete;
    EngineToolSettings& operator=(const EngineToolSettings&) = delete;
    EngineToolSettings(EngineToolSettings&&) = delete;
    EngineToolSettings& operator=(EngineToolSettings&&) = delete;

    static void reset() {
        for (const auto& tool : starbench::external_tools()) {
            starbench::set_external_tool_path(tool.identifier, {});
        }
        starbench::set_external_time_limit(starbench::default_external_time_limit);
        starbench::app::test::withdraw_licences();
    }
};

template <typename Widget> Widget* child(const QWidget& parent, const QString& name) {
    auto* widget = parent.findChild<Widget*>(name);
    REQUIRE(widget != nullptr);
    return widget;
}

} // namespace

TEST_CASE("external tools: the stored choice", "[app][external]") {
    const EngineToolSettings engine;
    TestSettings settings(QStringLiteral("external-choice"));
    // Nothing stored: no program, the engine's time limit.
    const ExternalToolChoice nothing = starbench::app::stored_external_tools(settings.store);
    CHECK(nothing.programs.isEmpty());
    CHECK(nothing.time_limit == starbench::default_external_time_limit);

    ExternalToolChoice choice;
    choice.programs.insert(QStringLiteral("graxpert"), fake_tool());
    choice.programs.insert(QStringLiteral("siril"), QStringLiteral("  "));
    choice.time_limit = 120.0;
    starbench::app::store_external_tools(settings.store, choice);
    const ExternalToolChoice stored = starbench::app::stored_external_tools(settings.store);
    CHECK(stored.programs.size() == 1);
    CHECK(stored.programs.value(QStringLiteral("graxpert")) == fake_tool());
    CHECK(stored.time_limit == 120.0);

    starbench::app::apply_external_tools(stored);
    CHECK(starbench::external_tool_path("graxpert") == starbench::app::to_path(fake_tool()));
    CHECK(starbench::external_tool_path("siril").empty());
    CHECK(starbench::external_time_limit() == 120.0);

    // A stored value that is not a time limit gives the default.
    settings.store.setValue(QStringLiteral("external_tools/time_limit"), QStringLiteral("soon"));
    CHECK(starbench::app::stored_external_tools(settings.store).time_limit ==
          starbench::default_external_time_limit);
}

TEST_CASE("external tools: the settings tab finds, tests, stores and restores",
          "[app][external][settings]") {
    const EngineToolSettings engine;
    QThreadPool pool;
    TestSettings settings(QStringLiteral("external-panel"));
    MainWindow window(pool, settings.settings);
    window.show();

    QPointer<starbench::app::SettingsDialog> dialog = window.open_settings();
    REQUIRE(dialog != nullptr);
    auto* tabs = dialog->findChild<QTabWidget*>();
    REQUIRE(tabs != nullptr);
    CHECK(tabs->tabText(tabs->count() - 1) == QStringLiteral("External Tools"));
    // Every tab scrolls rather than squeezing its rows, and the dialog fits the screen.
    for (int i = 0; i < tabs->count(); ++i) {
        auto* scroll = qobject_cast<QScrollArea*>(tabs->widget(i));
        REQUIRE(scroll != nullptr);
        REQUIRE(scroll->widget() != nullptr);
        CHECK(scroll->widget()->height() >= scroll->widget()->minimumSizeHint().height());
        // Nothing is cut off at the right: the page fits the part of the tab that shows it.
        tabs->setCurrentIndex(i);
        QCoreApplication::processEvents();
        CHECK(scroll->widget()->minimumSizeHint().width() <= scroll->viewport()->width());
        CHECK(scroll->widget()->width() <= scroll->viewport()->width());
    }
    CHECK(dialog->height() <= dialog->screen()->availableGeometry().height());
    auto* panel = dialog->findChild<ExternalToolsPanel*>();
    REQUIRE(panel != nullptr);

    // Discovery is off in the tests: every tool is not found, and says where it comes from.
    for (const auto& tool : starbench::external_tools()) {
        const QString identifier = to_qstring(tool.identifier);
        INFO(tool.identifier);
        const auto* status =
            child<QLabel>(*panel, QStringLiteral("external_tool_status_") + identifier);
        CHECK(status->text() == QStringLiteral("Not found on this computer."));
        const auto* origin =
            child<QLabel>(*panel, QStringLiteral("external_tool_origin_") + identifier);
        CHECK(origin->text().contains(QStringLiteral("<a href=\"") + to_qstring(tool.website)));
        CHECK(origin->openExternalLinks());
        CHECK(origin->text().contains(to_qstring(tool.environment_variable)));
    }
    auto* time_limit = child<QSpinBox>(*panel, QStringLiteral("external_time_limit"));
    CHECK(time_limit->value() == 60);

    // Test runs the program's version command with the path in the field.
    auto* path = child<QLineEdit>(*panel, QStringLiteral("external_tool_path_graxpert"));
    auto* test = child<QPushButton>(*panel, QStringLiteral("external_tool_test_graxpert"));
    auto* status = child<QLabel>(*panel, QStringLiteral("external_tool_status_graxpert"));
    path->setText(fake_tool());
    QSignalSpy tested(panel, &ExternalToolsPanel::tested);
    test->click();
    CHECK_FALSE(test->isEnabled());
    REQUIRE(wait_until([&] { return tested.count() == 1; }));
    CHECK(test->isEnabled());
    CHECK(status->text().startsWith(QStringLiteral("Found: ")));
    CHECK(status->text().contains(QStringLiteral("(set here)")));
    CHECK(status->text().contains(QStringLiteral("Version 9.9.9")));

    // A program that is not there.
    path->setText(QString::fromStdString(
        (std::filesystem::path(STARBENCH_TEST_OUTPUT_DIR) / "no such program").string()));
    test->click();
    REQUIRE(wait_until([&] { return tested.count() == 2; }));
    CHECK(status->text().startsWith(QStringLiteral("Not found: ")));
    CHECK(status->text().contains(QStringLiteral("no such program")));

    // Cancel puts back what was stored: nothing.
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
    CHECK(starbench::external_tool_path("graxpert").empty());
    REQUIRE(wait_until([&] { return dialog == nullptr; }));

    // OK stores and applies.
    dialog = window.open_settings();
    panel = dialog->findChild<ExternalToolsPanel*>();
    REQUIRE(panel != nullptr);
    path = child<QLineEdit>(*panel, QStringLiteral("external_tool_path_graxpert"));
    CHECK(path->text().isEmpty());
    path->setText(fake_tool());
    child<QSpinBox>(*panel, QStringLiteral("external_time_limit"))->setValue(0);
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    CHECK(starbench::external_tool_path("graxpert") == starbench::app::to_path(fake_tool()));
    CHECK(starbench::external_time_limit() == 0.0);
    const ExternalToolChoice stored = starbench::app::stored_external_tools(settings.store);
    CHECK(stored.programs.value(QStringLiteral("graxpert")) == fake_tool());
    CHECK(stored.time_limit == 0.0);
    REQUIRE(wait_until([&] { return dialog == nullptr; }));

    // The tab shows the stored choice, and the status of the stored program.
    dialog = window.open_settings();
    panel = dialog->findChild<ExternalToolsPanel*>();
    REQUIRE(panel != nullptr);
    CHECK(child<QLineEdit>(*panel, QStringLiteral("external_tool_path_graxpert"))->text() ==
          fake_tool());
    CHECK(child<QSpinBox>(*panel, QStringLiteral("external_time_limit"))->text() ==
          QStringLiteral("No limit"));
    CHECK(child<QLabel>(*panel, QStringLiteral("external_tool_status_graxpert"))
              ->text()
              .contains(QStringLiteral("Version 9.9.9")));
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
    // A window that starts applies the stored choice.
    EngineToolSettings::reset();
    const MainWindow another(pool, settings.settings);
    CHECK(starbench::external_tool_path("graxpert") == starbench::app::to_path(fake_tool()));
    CHECK(starbench::external_time_limit() == 0.0);
}

TEST_CASE("external tools: a bridge without its program says what to install",
          "[app][external][process_window]") {
    const EngineToolSettings engine;
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 3));
    starbench::app::ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("graxpert_denoising"), devices);
    window.show();
    window.set_active_session(session.get());
    CHECK_FALSE(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->isVisible());
    CHECK(window.problem_label()->text().contains(QStringLiteral("GraXpert was not found")));
    // A bridge has no preview: it would run the program at every change.
    CHECK_FALSE(window.preview_box()->isEnabled());

    // With the program set, the window can apply as soon as the pointer comes to it.
    starbench::set_external_tool_path("graxpert", starbench::app::to_path(fake_tool()));
    QEnterEvent enter(QPointF(1.0, 1.0), QPointF(1.0, 1.0), QPointF(1.0, 1.0));
    QApplication::sendEvent(&window, &enter);
    CHECK(window.apply_button()->isEnabled());
    CHECK_FALSE(window.preview_box()->isEnabled());
}

TEST_CASE("external tools: DeepSNR's progress beside the bar, Cancel, its error and its refusal",
          "[app][external][process_window]") {
    const EngineToolSettings engine;
    starbench::set_external_tool_path("deepsnr", starbench::app::to_path(fake_tool()));
    starbench::app::test::accept_licence("deepsnr");
    // The options of the fake tool, which the runs inherit; removed again at the end.
    struct FakeOptions {
        FakeOptions() = default;
        FakeOptions(const FakeOptions&) = delete;
        FakeOptions& operator=(const FakeOptions&) = delete;
        FakeOptions(FakeOptions&&) = delete;
        FakeOptions& operator=(FakeOptions&&) = delete;
        ~FakeOptions() { qunsetenv("STARBENCH_FAKE_TOOL"); }
        static void set(const char* options) { qputenv("STARBENCH_FAKE_TOOL", options); }
    } options;
    SessionEnvironment environment;
    const starbench::Image image = starbench::app::test::linear_image(600, 520, 3);
    auto session = environment.session(image);
    const std::size_t steps = session->document().history_position();
    starbench::app::ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("deepsnr_noise_reduction"), devices);
    window.show();
    window.set_active_session(session.get());
    REQUIRE(window.apply_button()->isEnabled());

    // The fake DeepSNR reports its four tiles at once, then sleeps before it writes the result:
    // the bar and the number show a fraction it reported, of the process's share of the step
    // (0.9), times 0.99. The reports come faster than the window takes them, so which one it
    // shows last is open.
    FakeOptions::set("progress,sleep=30000");
    window.apply_button()->click();
    const QStringList reported{QStringLiteral("22 %"), QStringLiteral("44 %"),
                               QStringLiteral("66 %"), QStringLiteral("89 %")};
    REQUIRE(wait_until([&] { return reported.contains(window.percent_label()->text()); }));
    CHECK(window.progress_bar()->maximum() > 0);
    CHECK(window.progress_bar()->value() > 0);
    CHECK(window.percent_label()->isVisible());
    // Cancel stops the program; the image stays as it was.
    window.cancel_button()->click();
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(starbench::test::identical(*session->image(), image));
    CHECK(session->document().history_position() == steps);
    CHECK(window.apply_button()->isVisible());

    // A failure shows DeepSNR's own message.
    FakeOptions::set("fail=3");
    window.apply_button()->click();
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(window.message_label()->text().contains(
        QStringLiteral("DeepSNR failed (exit code 3). DeepSNR says: Creating failed for FITS "
                       "image")));
    CHECK(starbench::test::identical(*session->image(), image));

    // An image smaller than DeepSNR's window is refused before anything runs.
    auto small = environment.session(starbench::app::test::linear_image(500, 600, 3));
    window.set_active_session(small.get());
    CHECK_FALSE(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->text().contains(
        QStringLiteral("DeepSNR needs an image of at least 512 x 512 pixels")));
}

TEST_CASE("external tools: a star removal keeps the stars as a layer of the same run",
          "[app][external][process_window]") {
    const EngineToolSettings engine;
    starbench::set_external_tool_path("starnet", starbench::app::to_path(fake_tool()));
    starbench::app::test::accept_licence("starnet");
    SessionEnvironment environment;
    // Dark at the left, bright at the right: the fake tool gives 0.5 x input + 0.25, so it takes
    // something away only where the image is brighter than 0.5.
    starbench::Image image(560, 512, 1);
    for (std::size_t y = 0; y < 512; ++y) {
        for (std::size_t x = 0; x < 560; ++x) {
            image.samples()[y * 560 + x] = static_cast<float>(x) / 559.0F;
        }
    }
    const starbench::Image original = image;
    auto session = environment.session(std::move(image));
    starbench::app::ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("starnet_star_removal"), devices);
    window.show();
    window.set_active_session(session.get());
    REQUIRE(window.apply_button()->isEnabled());

    // The window offers to keep the stars; a new one keeps them as a layer to screen.
    QComboBox* box = window.removed_part_box();
    REQUIRE(box != nullptr);
    CHECK(box->count() == 5);
    CHECK(box->isEnabled());
    CHECK(window.removed_choice() == starbench::app::standard_removed_part);
    CHECK(window.removed_choice() == starbench::app::RemovedPart::screened);
    CHECK(starbench::app::ProcessIcon::with_defaults(window.process()).removed ==
          starbench::app::RemovedPart::screened);
    CHECK(starbench::app::ProcessIcon::with_defaults(starbench::app::test::process("curves"))
              .removed == starbench::app::RemovedPart::discarded);
    // Asked for the stars alone, the result is not the starless image: nothing to keep beside it.
    auto* result = child<QComboBox>(window, QStringLiteral("result"));
    result->setCurrentIndex(1);
    CHECK(wait_until([&] { return !box->isEnabled(); }));
    box->setCurrentIndex(1);
    CHECK(window.removed_choice() == starbench::app::RemovedPart::discarded);
    result->setCurrentIndex(0);
    REQUIRE(wait_until([&] { return box->isEnabled(); }));
    CHECK(window.removed_choice() == starbench::app::RemovedPart::added);

    const auto same = [](const starbench::Image& a, const starbench::Image& b) {
        return a.sample_count() == b.sample_count() &&
               std::memcmp(a.samples().data(), b.samples().data(),
                           a.sample_count() * sizeof(float)) == 0;
    };
    const starbench::Document& document = session->document();
    const starbench::LayerId bottom = document.layer_at(0).id();
    const std::size_t steps = document.history_position();

    // Added: one run of the tool, then the layer and its blend mode.
    window.apply();
    REQUIRE(wait_until([&] { return !session->busy() && document.layer_count() == 2; }));
    CHECK(document.history_position() == steps + 3);
    CHECK(document.active_layer() == bottom);
    const starbench::Image starless = *document.layer_at(0).pixels();
    CHECK_FALSE(same(starless, original));
    {
        const starbench::Layer& stars = document.layer_at(1);
        CHECK(stars.name() == "Stars");
        CHECK(stars.kind() == starbench::LayerKind::pixel);
        CHECK(stars.blend_mode() == starbench::BlendMode::add);
        CHECK(same(*stars.pixels(),
                   starbench::removed_part(original, starless, starbench::RemovedPartForm::added)));
    }
    // Both layers together show the image as it was, where the tool took something away.
    const starbench::Image& shown = *session->image();
    std::size_t taken = 0;
    double worst = 0.0;
    for (std::size_t index = 0; index < shown.sample_count(); ++index) {
        if (original.samples()[index] > starless.samples()[index]) {
            ++taken;
            worst = std::max(worst, std::abs(static_cast<double>(shown.samples()[index]) -
                                             static_cast<double>(original.samples()[index])));
        }
    }
    CHECK(taken > shown.sample_count() / 3);
    CHECK(worst < 1e-6);
    CHECK(window.message_label()->text().contains(QStringLiteral("the layer 'Stars' above it")));

    // Screened, on the starless layer: the next layer has a name of its own and lies directly
    // above the layer the tool ran on.
    box->setCurrentIndex(2);
    window.apply();
    REQUIRE(wait_until([&] { return !session->busy() && document.layer_count() == 3; }));
    CHECK(document.active_layer() == bottom);
    CHECK(document.layer_at(2).name() == "Stars");
    {
        const starbench::Layer& stars = document.layer_at(1);
        CHECK(stars.name() == "Stars 2");
        CHECK(stars.blend_mode() == starbench::BlendMode::screen);
        CHECK(
            same(*stars.pixels(), starbench::removed_part(starless, *document.layer_at(0).pixels(),
                                                          starbench::RemovedPartForm::screened)));
    }

    // On a mask there is no part to keep.
    REQUIRE(session->add_layer_mask(&window, bottom, false));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    REQUIRE(session->set_active_layer(&window, bottom, true));
    CHECK(wait_until([&] { return !box->isEnabled(); }));

    // A process that takes nothing out has no such choice.
    ProcessWindow curves(starbench::app::test::process("curves"), devices);
    CHECK(curves.removed_part_box() == nullptr);
}

TEST_CASE("external tools: a star removal gives the stars as an image of their own",
          "[app][external][process_window][main_window]") {
    using starbench::app::ImageWindow;
    const EngineToolSettings engine;
    const std::filesystem::path directory = starbench::test::fresh_directory("app_stars_image");
    // Dark at the left, bright at the right: the fake tool gives 0.5 x input + 0.25, so it takes
    // something away only where the image is brighter than 0.5.
    starbench::Image image(560, 512, 1);
    for (std::size_t y = 0; y < 512; ++y) {
        for (std::size_t x = 0; x < 560; ++x) {
            image.samples()[y * 560 + x] = static_cast<float>(x) / 559.0F;
        }
    }
    // Solved: the stars lie where the image does, and their image gets its header.
    image.metadata().keywords.push_back({"OBJECT", std::string("M 45"), ""});
    starbench::write_world_coordinates(
        image.metadata(),
        starbench::WorldCoordinates::from_pointing({56.75, 24.12}, 560, 512, 3.5, 10.0, false));
    starbench::save_image(image, directory / "field.fits");
    const starbench::Image original = starbench::load_image(directory / "field.fits");

    QThreadPool pool;
    TestSettings settings(QStringLiteral("stars-image"));
    MainWindow window(pool, settings.settings);
    // After the window, which sets the tools as its settings have them.
    starbench::set_external_tool_path("starnet", starbench::app::to_path(fake_tool()));
    starbench::app::test::accept_licence("starnet");
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    window.open_files({QString::fromStdString((directory / "field.fits").string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    ImageWindow* field = window.active_image_window();
    REQUIRE(field != nullptr);
    const starbench::Document& document = field->session().document();
    const std::size_t steps = document.history_position();

    ProcessWindow* process_window =
        window.open_process_window(starbench::app::test::process("starnet_star_removal"));
    REQUIRE(process_window->target() == &field->session());
    QComboBox* box = process_window->removed_part_box();
    REQUIRE(box != nullptr);
    const auto same = [](const starbench::Image& a, const starbench::Image& b) {
        return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
               std::memcmp(a.samples().data(), b.samples().data(),
                           a.sample_count() * sizeof(float)) == 0;
    };

    // Added: one run of the tool; the image gets the step of the process and no layer, and the
    // stars open as an image beside it.
    REQUIRE(wait_until([&] { return box->isEnabled(); }));
    box->setCurrentIndex(3);
    REQUIRE(process_window->removed_choice() == starbench::app::RemovedPart::image_added);
    process_window->apply();
    REQUIRE(
        wait_until([&] { return !field->session().busy() && window.image_windows().size() == 2; }));
    CHECK(document.history_position() == steps + 1);
    CHECK(document.layer_count() == 1);
    const starbench::Image starless = *document.layer_at(0).pixels();
    CHECK_FALSE(same(starless, original));
    ImageWindow* stars = nullptr;
    for (ImageWindow* candidate : window.image_windows()) {
        if (candidate != field) {
            stars = candidate;
        }
    }
    REQUIRE(stars != nullptr);
    CHECK(stars->session().name() == QStringLiteral("field_stars"));
    CHECK(stars->session().file_path().isEmpty());
    CHECK(stars->session().modified());
    CHECK(stars->session().document().layer_count() == 1);
    const auto solution = starbench::read_world_coordinates(document.metadata()).solution;
    REQUIRE(solution);
    CHECK(starbench::read_world_coordinates(stars->session().document().metadata()).solution ==
          solution);
    CHECK(stars->session().document().metadata().keywords.front().name == "OBJECT");
    CHECK(same(*stars->session().image(),
               starbench::removed_part(original, starless, starbench::RemovedPartForm::added)));
    // Starless plus stars is the image as it was, where the tool took something away.
    const starbench::Image& part = *stars->session().image();
    std::size_t taken = 0;
    double worst = 0.0;
    for (std::size_t index = 0; index < part.sample_count(); ++index) {
        if (original.samples()[index] > starless.samples()[index]) {
            ++taken;
            const double sum = static_cast<double>(starless.samples()[index]) +
                               static_cast<double>(part.samples()[index]);
            worst = std::max(worst, std::abs(sum - static_cast<double>(original.samples()[index])));
        }
    }
    CHECK(taken > part.sample_count() / 3);
    CHECK(worst < 1e-6);
    // The work goes on in the image the process acted on.
    CHECK(window.active_image_window() == field);
    CHECK(process_window->target() == &field->session());
    CHECK(process_window->message_label()->text().contains(
        QStringLiteral("What it took out is an image of its own.")));

    // Screened, on the starless image: another image, with a name of its own.
    box->setCurrentIndex(4);
    REQUIRE(process_window->removed_choice() == starbench::app::RemovedPart::image_screened);
    process_window->apply();
    REQUIRE(
        wait_until([&] { return !field->session().busy() && window.image_windows().size() == 3; }));
    CHECK(document.history_position() == steps + 2);
    CHECK(document.layer_count() == 1);
    ImageWindow* screened = nullptr;
    for (ImageWindow* candidate : window.image_windows()) {
        if (candidate != field && candidate != stars) {
            screened = candidate;
        }
    }
    REQUIRE(screened != nullptr);
    CHECK(screened->session().name() != stars->session().name());
    CHECK(screened->session().name().startsWith(QStringLiteral("field_stars")));
    CHECK(same(*screened->session().image(),
               starbench::removed_part(starless, *document.layer_at(0).pixels(),
                                       starbench::RemovedPartForm::screened)));
    CHECK(window.active_image_window() == field);

    // Undo takes the step back and leaves the images of the stars open.
    field->session().undo(process_window);
    REQUIRE(wait_until([&] { return !field->session().busy(); }));
    CHECK(document.history_position() == steps + 1);
    CHECK(window.image_windows().size() == 3);
}

TEST_CASE("external tools: a second run on the graphics card waits for the first, and says so",
          "[app][external][process_window][turns]") {
    const EngineToolSettings engine;
    starbench::set_external_tool_path("starnet", starbench::app::to_path(fake_tool()));
    starbench::app::test::accept_licence("starnet");
    struct FakeOptions {
        FakeOptions() = default;
        FakeOptions(const FakeOptions&) = delete;
        FakeOptions& operator=(const FakeOptions&) = delete;
        FakeOptions(FakeOptions&&) = delete;
        FakeOptions& operator=(FakeOptions&&) = delete;
        ~FakeOptions() { qunsetenv("STARBENCH_FAKE_TOOL"); }
    } options;
    const std::filesystem::path directory = starbench::test::fresh_directory("app_turns");
    const std::filesystem::path count = directory / "count";
    // Every run sleeps until it is cancelled and counts itself when its program starts.
    qputenv("STARBENCH_FAKE_TOOL",
            QByteArray("sleep=60000,count=") + QByteArray::fromStdString(count.string()));
    // The runs whose program started: the lines the fake tool wrote.
    const auto started = [&count] {
        std::ifstream file(count);
        std::size_t lines = 0;
        for (std::string line; std::getline(file, line);) {
            ++lines;
        }
        return lines;
    };
    SessionEnvironment environment;
    const starbench::Image image = starbench::app::test::linear_image(560, 512, 1);
    auto first = environment.session(image, QStringLiteral("first.fits"));
    auto second = environment.session(image, QStringLiteral("second.fits"));
    auto third = environment.session(image, QStringLiteral("third.fits"));
    const starbench::Process& starnet = starbench::app::test::process("starnet_star_removal");

    // The first run, started elsewhere (an assistant, another window), has its program running.
    QObject elsewhere;
    REQUIRE(first->apply(&elsewhere, starnet, starnet.default_parameters(),
                         starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return started() == 1; }));

    // The second one, from a window, waits: the image is busy, the window and the step say for
    // which run, and the console too.
    starbench::app::ComputeDevices devices;
    ProcessWindow window(starnet, devices);
    window.show();
    window.set_active_session(second.get());
    REQUIRE(window.apply_button()->isEnabled());
    std::optional<starbench::app::StepResult> second_result;
    QObject::connect(
        second.get(), &starbench::app::ImageSession::step_finished, second.get(),
        [&second_result](QObject* /*owner*/, const starbench::app::StepResult& result) {
            second_result = result;
        });
    const auto second_applied = std::chrono::steady_clock::now();
    window.apply_button()->click();
    REQUIRE(second->busy());
    const QString waits =
        QStringLiteral("Star Removal (StarNet) waits for Star Removal (StarNet) on first to "
                       "finish: one external tool that uses the graphics card runs at a time");
    REQUIRE(wait_until([&] { return second->busy_text().contains(QStringLiteral("waits for")); }));
    CHECK(second->busy_text() == waits);
    CHECK(window.message_label()->text() == waits);
    const std::optional<starbench::app::RunningStep> running = second->running_step();
    REQUIRE(running.has_value());
    REQUIRE(running->waiting.has_value());
    CHECK(running->waiting->process == QStringLiteral("Star Removal (StarNet)"));
    CHECK(running->waiting->image == QStringLiteral("first"));
    CHECK(running->can_cancel);
    CHECK(running->owner == &window);
    const auto& entries = environment.log.entries();
    CHECK(std::any_of(entries.begin(), entries.end(), [&](const auto& entry) {
        return entry.text == QStringLiteral("second: ") + waits + QLatin1Char('.');
    }));
    CHECK(started() == 1);
    // A step that runs an external tool names no device of Starbench's: the tool chooses.
    CHECK(running->device.isEmpty());
    CHECK(running->tool_device == starbench::ExternalToolDevice::tool_chooses);
    CHECK(first->busy_text() == QStringLiteral("Star Removal (StarNet) is running"));

    // A third run waits behind both.
    QObject third_owner;
    std::optional<starbench::app::StepResult> third_result;
    QObject::connect(third.get(), &starbench::app::ImageSession::step_finished, third.get(),
                     [&third_result](QObject* /*owner*/, const starbench::app::StepResult& result) {
                         third_result = result;
                     });
    REQUIRE(third->apply(&third_owner, starnet, starnet.default_parameters(),
                         starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return third->busy_text().contains(QStringLiteral("waits for")); }));
    CHECK(third->running_step()->waiting->runs == 1);

    // The first one is stopped as Cancel in its window would: the second takes the turn, and
    // the third waits for it, with the time for the second counted anew.
    CHECK(first->cancel_step());
    // The second's program starts once its turn came, which the GUI thread hears of only when
    // it runs its events: its wait is timed by the work, not by the GUI thread.
    const auto patience = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (started() < 2 && std::chrono::steady_clock::now() < patience) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE(started() == 2);
    const auto turn_seen = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::seconds(1));
    REQUIRE(wait_until([&] { return !first->busy(); }));
    CHECK_FALSE(first->cancel_step());
    REQUIRE(wait_until([&] { return third->busy_text().contains(QStringLiteral("on second")); }));
    const std::optional<starbench::app::RunningStep> behind = third->running_step();
    REQUIRE(behind.has_value());
    REQUIRE(behind->waiting.has_value());
    CHECK(behind->waiting->image == QStringLiteral("second"));
    CHECK(behind->waiting->runs == 2);
    CHECK(behind->waiting->seconds < behind->waiting->total_seconds);
    CHECK(third->cancel_step());
    REQUIRE(wait_until([&] { return third_result.has_value(); }));
    CHECK(third_result->message.contains(
        QStringLiteral("for its turn behind 2 runs, the last Star Removal (StarNet) on second: "
                       "one external tool that uses the graphics card runs at a time.")));
    REQUIRE(third_result->waited.has_value());
    CHECK(third_result->waited->runs == 2);

    // Cancel ends the second run; its message says for which run it waited.
    window.cancel_button()->click();
    REQUIRE(wait_until([&] { return !second->busy(); }));
    CHECK(window.message_label()->text().contains(QStringLiteral("was cancelled")));
    CHECK(window.message_label()->text().contains(
        QStringLiteral("s for Star Removal (StarNet) on first: one external tool that uses the "
                       "graphics card runs at a time.")));
    REQUIRE(second_result.has_value());
    REQUIRE(second_result->waited.has_value());
    CHECK(second_result->waited->total_seconds <=
          std::chrono::duration<double>(turn_seen - second_applied).count());
}
