// SPDX-License-Identifier: GPL-3.0-or-later

// Process icons keep every setting of a process window: for every process of the engine, its
// window is given a value other than the default for every parameter (and, where the window has
// them, another choice of what becomes of the part a star removal takes out and of how a new
// selection combines), and the process is kept as an icon in each way the program offers: Keep
// as Icon clicked, its handle dragged onto the workspace, a value still being typed in a field
// when Keep as Icon is clicked, the icon written to its file format and read back, and History ›
// Keep as Icon on the step the icon made. Each icon is opened again and applied to an image, and
// what the window and the step hold is compared. The bridges to external tools run the fake tool
// of the tests (tests/fake_external_tool.cpp); one of them is also opened while its program is
// missing, which is then found and probed while the icon's settings are in the window.

#include "app_test_support.h"
#include "direct_processes.h"
#include "history_panel.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_icon_handle.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "test_support.h"

#include <starbench/external_tools.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QMimeData>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <variant>

using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessIcon;
using starbench::app::ProcessIcons;
using starbench::app::ProcessIconWorkspace;
using starbench::app::ProcessWindow;
using starbench::app::test::changed_parameters;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// The fake tool program as a QString.
std::filesystem::path fake_tool() { return std::filesystem::path(STARBENCH_FAKE_TOOL_PATH); }

/// Every bridge runs the fake tool while it lives; the engine's tool settings are put back
/// afterwards, also when a check fails.
struct FakeTools {
    FakeTools() { set(fake_tool()); }
    ~FakeTools() { set({}); }
    FakeTools(const FakeTools&) = delete;
    FakeTools& operator=(const FakeTools&) = delete;
    FakeTools(FakeTools&&) = delete;
    FakeTools& operator=(FakeTools&&) = delete;

    static void set(const std::filesystem::path& path) {
        for (const auto& tool : starbench::external_tools()) {
            starbench::set_external_tool_path(tool.identifier, path);
        }
        // The programs whose licence must be accepted first run without the question.
        starbench::app::test::withdraw_licences();
        if (!path.empty()) {
            for (const auto& tool : starbench::external_tools()) {
                if (tool.needs_licence_acceptance) {
                    starbench::app::test::accept_licence(tool.identifier);
                }
            }
        }
    }
};

/// The window's choices that are no parameters: what becomes of the part taken out and of a
/// fitted model, and how a new selection combines (the current index of each box, -1 without the
/// box).
struct WindowChoices {
    int removed = -1;
    int combination = -1;
    int model = -1;

    friend bool operator==(const WindowChoices&, const WindowChoices&) = default;
};

WindowChoices choices_of(const ProcessWindow& window) {
    return {window.removed_part_box() != nullptr ? window.removed_part_box()->currentIndex() : -1,
            window.combination_box() != nullptr ? window.combination_box()->currentIndex() : -1,
            window.kept_model_box() != nullptr ? window.kept_model_box()->currentIndex() : -1};
}

std::string text_of(const starbench::ParameterSet& parameters) {
    std::string text;
    for (const auto& parameter : parameters.declaration().parameters) {
        text += parameter.identifier + "=" + parameters.to_text(parameter.identifier) + " ";
    }
    return text;
}

/// A main window with an image.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_icon_settings_") + name)),
          settings(QStringLiteral("icon-settings-") + QString::fromLatin1(name)) {
        window = std::make_unique<MainWindow>(pool, settings.settings);
        window->set_confirm_discard(false);
        window->resize(1366, 768);
        window->show();
    }

    ~Fixture() {
        window->close();
        window.reset();
        pool.waitForDone();
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;

    ImageWindow& open() {
        const std::filesystem::path path = directory / "image.fits";
        starbench::save_image(starbench::app::test::linear_image(96, 64, 3), path);
        window->open_files({QString::fromStdString(path.string())});
        REQUIRE(wait_until([&] { return window->files_opening() == 0; }));
        REQUIRE(window->active_image_window() != nullptr);
        return *window->active_image_window();
    }

    ProcessIconWorkspace& icons() const { return window->process_icons(); }

    /// The icon added last.
    [[nodiscard]] const ProcessIcons::Entry& last() const {
        REQUIRE(icons().icons().size() > 0);
        return icons().icons().entries().back();
    }

    /// Closes every process window.
    void close_windows() const {
        for (ProcessWindow* open : window->process_windows()) {
            open->parentWidget()->close();
        }
        QApplication::processEvents();
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    std::unique_ptr<MainWindow> window;
};

/// Opens the icon and checks that its window holds the settings.
void check_opened(Fixture& fixture, ProcessIcons::Id id, const starbench::ParameterSet& expected,
                  const WindowChoices& choices, const char* how) {
    INFO("kept by " << how);
    ProcessWindow* opened = fixture.icons().open(id);
    REQUIRE(opened != nullptr);
    QApplication::processEvents();
    INFO("opened: " << text_of(opened->form().parameters()));
    CHECK(opened->form().parameters() == expected);
    CHECK(choices_of(*opened) == choices);
    opened->parentWidget()->close();
    QApplication::processEvents();
}

} // namespace

TEST_CASE("process icons keep every setting of every process, kept in every way",
          "[app][process_icons][external]") {
    // The main window applies the stored programs, none: the fake tool is set after it.
    Fixture fixture("every");
    const FakeTools tools;
    ImageWindow& image = fixture.open();
    ImageSession& session = image.session();
    ProcessIconWorkspace& workspace = fixture.icons();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);
    int applied = 0;
    int compared = 0;
    std::string not_applied;

    for (const starbench::Process* process : starbench::all_processes()) {
        const starbench::ProcessDeclaration& declaration = process->declaration();
        if (declaration.parameters.empty() || starbench::app::applies_at_once(declaration)) {
            continue;
        }
        INFO("process " << declaration.identifier);
        ProcessWindow* window = fixture.window->open_process_window(*process);
        REQUIRE(window != nullptr);
        const starbench::ParameterSet changed = changed_parameters(*process);
        window->form().set_parameters(changed);
        if (QComboBox* removed = window->removed_part_box()) {
            removed->setCurrentIndex(1);
        }
        if (QComboBox* combination = window->combination_box()) {
            combination->setCurrentIndex(1);
        }
        if (QComboBox* model = window->kept_model_box()) {
            model->setCurrentIndex(2);
        }
        // The selection rather than a mask image: a step, whose settings the history keeps.
        if (declaration.makes_selection) {
            window->set_new_image(false);
        }
        QApplication::processEvents();
        const starbench::ParameterSet expected = window->form().parameters();
        const WindowChoices choices = choices_of(*window);
        INFO("set: " << text_of(changed));
        INFO("window: " << text_of(expected));
        // The window holds every value it was given.
        CHECK(expected == changed);

        // Keep as Icon clicked.
        window->keep_button()->click();
        const ProcessIcons::Id clicked = fixture.last().id;
        CHECK(fixture.last().icon.parameters == expected);
        // The handle dragged onto the workspace.
        const std::unique_ptr<QMimeData> dragged(window->keep_button()->mime_data());
        REQUIRE(workspace.layer().drop(*dragged, QPoint(300, 300), false));
        const ProcessIcons::Id handle = fixture.last().id;
        CHECK(fixture.last().icon.parameters == expected);
        // Written to a file and read back.
        const ProcessIcon icon = fixture.last().icon;
        const auto reading = starbench::app::read_process_icons(
            starbench::app::write_process_icons(std::span<const ProcessIcon>(&icon, 1)));
        REQUIRE(reading.icons.size() == 1);
        const ProcessIcons::Id read = workspace.icons().add(reading.icons.front());
        CHECK(reading.icons.front().parameters == expected);
        fixture.close_windows();

        check_opened(fixture, clicked, expected, choices, "Keep as Icon");
        check_opened(fixture, handle, expected, choices, "the handle");
        check_opened(fixture, read, expected, choices, "the file");

        // Applied to the image: the step holds the settings, and History › Keep as Icon keeps
        // them. A process whose changed settings do not fit the image, or that needs what the
        // tests do not give (the star catalogue, another open image), is not applied.
        if (declaration.uses_catalogue || process->needs_images(expected)) {
            continue;
        }
        const qsizetype before = finished.size();
        const std::size_t steps = session.document().history_position();
        workspace.apply(session, {fixture.icons().icons().find(clicked)->icon});
        REQUIRE(wait_until([&] { return finished.size() > before; }, std::chrono::seconds(120)));
        REQUIRE(wait_until([&] { return !session.busy(); }));
        if (finished.back().at(0).toBool()) {
            ++applied;
            const auto& history = session.document().history();
            for (std::size_t row = steps; row < history.size(); ++row) {
                if (history[row].process &&
                    history[row].process->process == declaration.identifier) {
                    CHECK(history[row].process->parameter_set(*process) == expected);
                    fixture.window->history_panel().keep_step(static_cast<int>(row) + 1);
                    CHECK(fixture.last().icon.parameters == expected);
                    ++compared;
                }
            }
        } else {
            not_applied += declaration.identifier + ": " +
                           finished.back().at(1).toString().toStdString() + "\n";
        }
        fixture.close_windows();
        // The image as it was, for the next process.
        while (session.document().history_position() > 0 && session.undo_description()) {
            REQUIRE(session.undo(nullptr));
            REQUIRE(wait_until([&] { return !session.busy(); }));
        }
    }
    // Most processes run on the image.
    INFO("not applied:\n" << not_applied);
    CHECK(applied >= 25);
    CHECK(compared >= applied);
}

TEST_CASE("process icons keep a value still being typed when Keep as Icon is clicked",
          "[app][process_icons]") {
    Fixture fixture("typing");
    int tried = 0;
    for (const starbench::Process* process : starbench::all_processes()) {
        const starbench::ProcessDeclaration& declaration = process->declaration();
        if (declaration.parameters.empty() || starbench::app::applies_at_once(declaration)) {
            continue;
        }
        ProcessWindow* window = fixture.window->open_process_window(*process);
        window->form().fold_all_sections(false);
        QApplication::processEvents();
        QDoubleSpinBox* field = nullptr;
        for (auto* box : window->form().findChildren<QDoubleSpinBox*>()) {
            if (box->isVisible() && box->isEnabled() && !box->isReadOnly() &&
                box->minimum() < box->maximum()) {
                field = box;
                break;
            }
        }
        if (field == nullptr) {
            window->parentWidget()->close();
            continue;
        }
        INFO("process " << declaration.identifier << ", field "
                        << field->objectName().toStdString());
        const double wanted =
            field->value() < field->maximum()
                ? std::min(field->maximum(), field->value() + 10 * field->singleStep())
                : std::max(field->minimum(), field->value() - 10 * field->singleStep());
        // Typed, without leaving the field: Keep as Icon takes no focus.
        field->setFocus();
        field->selectAll();
        QTest::keyClicks(field, field->textFromValue(wanted));
        window->keep_button()->click();
        const starbench::ParameterSet kept = fixture.last().icon.parameters;
        CHECK(std::get<double>(kept.value(field->objectName().toStdString())) ==
              field->valueFromText(field->textFromValue(wanted)));
        ++tried;
        window->parentWidget()->close();
        QApplication::processEvents();
    }
    CHECK(tried > 20);
}

TEST_CASE("process icons: a bridge's settings stay while its program is found and probed",
          "[app][process_icons][external]") {
    FakeTools::set({});
    starbench::set_external_tool_discovery(false);
    Fixture fixture("probe");
    fixture.open();
    for (const char* identifier : {"starnet_star_removal", "rc_astro_star_removal"}) {
        INFO(identifier);
        const starbench::Process* process = starbench::find_process(identifier);
        if (process == nullptr) {
            continue;
        }
        const starbench::ParameterSet changed = changed_parameters(*process);
        const ProcessIcons::Id id =
            fixture.icons().icons().add(ProcessIcon{process, changed, QStringLiteral("Icon"), {}});
        // Opened while the program is missing.
        ProcessWindow* opened = fixture.icons().open(id);
        QApplication::processEvents();
        CHECK(opened->form().parameters() == changed);
        // The program is found and answers its version probe while the settings are shown.
        FakeTools::set(fake_tool());
        const std::string tool = process->declaration().external_tool;
        static_cast<void>(starbench::probe_external_tool(tool));
        QEvent activate(QEvent::WindowActivate);
        QApplication::sendEvent(opened, &activate);
        QApplication::processEvents();
        CHECK(opened->form().parameters() == changed);
        opened->keep_button()->click();
        CHECK(fixture.last().icon.parameters == changed);
        FakeTools::set({});
        opened->parentWidget()->close();
    }
    FakeTools::set({});
    starbench::set_external_tool_discovery(false);
}
