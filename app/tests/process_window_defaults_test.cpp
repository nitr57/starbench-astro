// SPDX-License-Identifier: GPL-3.0-or-later

// Process windows open with the defaults of their process, whatever a window of the process was
// set to before: after it was closed, after it applied, while another one is still open and after
// a new start. What earlier versions kept as the settings of the last time is removed from the
// settings, and Edit › Settings has no choice for it. Annotation alone starts with the settings it
// had last (parameter_memory.h), in a window and as a new adjustment layer, without the values that
// belong to one image.

#include "app_test_support.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_window.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "settings.h"
#include "settings_dialog.h"
#include "steady_text.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <QComboBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QThreadPool>

#include <filesystem>
#include <memory>
#include <string>

using starbench::ParameterSet;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::Settings;
using starbench::app::test::process;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// A main window on the settings of the test, with an image opened from a file.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_window_defaults_") + name)),
          settings(QString::fromLatin1(name)) {
        start(settings.settings);
    }

    ~Fixture() {
        stop();
        pool.waitForDone();
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;

    void start(Settings& chosen) {
        window = std::make_unique<MainWindow>(pool, chosen);
        window->set_confirm_discard(false);
        window->resize(1366, 768);
        window->show();
    }

    void stop() {
        if (window) {
            window->close();
            window.reset();
        }
    }

    ImageWindow& open() {
        const std::filesystem::path path = directory / "image.fits";
        starbench::save_image(starbench::app::test::linear_image(64, 48, 3), path);
        const auto before = window->image_windows().size();
        window->open_files({QString::fromStdString(path.string())});
        REQUIRE(wait_until([&] { return window->files_opening() == 0; }));
        REQUIRE(window->image_windows().size() == before + 1);
        return *window->image_windows().back();
    }

    /// Opens a window of the process as the Process menu does.
    ProcessWindow& open_window(const char* identifier) {
        ProcessWindow* opened = window->open_process_window(process(identifier));
        REQUIRE(opened != nullptr);
        return *opened;
    }

    /// Closes the frame of the process window, as its close button does, and waits until the
    /// window has gone.
    void close(ProcessWindow& process_window) const {
        const QPointer<ProcessWindow> watched(&process_window);
        QWidget* frame = window->floating_window_of(&process_window);
        REQUIRE(frame != nullptr);
        frame->close();
        REQUIRE(wait_until([&] { return watched.isNull(); }));
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    std::unique_ptr<MainWindow> window;
};

ParameterSet midtone(double value) {
    ParameterSet parameters = process("midtone_stretch").default_parameters();
    parameters.set("midtone", value);
    return parameters;
}

/// Settings of Annotation that a user keeps from picture to picture: Chart without the lines that
/// it switches on, and a name with a comma and a letter beyond ASCII.
ParameterSet own_annotation() {
    ParameterSet parameters = process("annotate").default_parameters();
    parameters.set("style", std::string("chart"));
    parameters.set("constellation_lines", false);
    parameters.set("text_size", 1.5);
    parameters.set("photographer", std::string("Zoë Observer, Example"));
    return parameters;
}

} // namespace

TEST_CASE("process window defaults: a window opens with the defaults, whatever the last one had",
          "[app][process_window]") {
    Fixture fixture("opening");
    ImageWindow& image = fixture.open();
    const ParameterSet defaults = process("midtone_stretch").default_parameters();

    // Set and closed.
    ProcessWindow& first = fixture.open_window("midtone_stretch");
    CHECK(first.form().parameters() == defaults);
    first.form().set_parameters(midtone(0.2));
    fixture.close(first);
    ProcessWindow& second = fixture.open_window("midtone_stretch");
    CHECK(second.form().parameters() == defaults);
    CHECK(second.message_label()->text().isEmpty());

    // Set and applied, and still open beside the next one.
    second.form().set_parameters(midtone(0.3));
    REQUIRE(second.apply());
    REQUIRE(wait_until([&] { return !image.session().busy(); }));
    ProcessWindow& third = fixture.open_window("midtone_stretch");
    CHECK(third.form().parameters() == defaults);
    CHECK(second.form().parameters() == midtone(0.3));

    // Reset gives the defaults in the window it is pressed in.
    second.reset_button()->click();
    CHECK(second.form().parameters() == defaults);
}

TEST_CASE("process window defaults: nothing is kept for a new start", "[app][process_window]") {
    Fixture fixture("new_start");
    fixture.open();
    ProcessWindow& first = fixture.open_window("midtone_stretch");
    first.form().set_parameters(midtone(0.15));
    // Still open when the program ends.
    fixture.stop();
    fixture.settings.store.sync();
    for (const QString& key : fixture.settings.store.allKeys()) {
        CAPTURE(key.toStdString());
        CHECK_FALSE(key.startsWith(QStringLiteral("process_windows/last_settings")));
    }

    QSettings store(fixture.settings.store.fileName(), QSettings::IniFormat);
    Settings again(store, fixture.settings.history_folder);
    fixture.start(again);
    fixture.open();
    CHECK(fixture.open_window("midtone_stretch").form().parameters() ==
          process("midtone_stretch").default_parameters());
    fixture.stop();
}

TEST_CASE("process window defaults: Annotation opens with the settings it had last",
          "[app][process_window][annotate]") {
    Fixture fixture("annotation");
    fixture.open();
    const ParameterSet defaults = process("annotate").default_parameters();
    const ParameterSet own = own_annotation();

    ProcessWindow& first = fixture.open_window("annotate");
    CHECK(first.form().parameters() == defaults);
    // With values of this one image, which the next window does not get.
    ParameterSet of_image = own;
    of_image.set("hide", std::string("M 43"));
    of_image.set("caption_title", std::string("The Bubble Nebula"));
    of_image.set("poster_zoom", 220.0);
    of_image.set("poster_x", 32.5);
    of_image.set("poster_y", 71.2);
    first.form().set_parameters(of_image);
    fixture.close(first);
    CHECK(fixture.open_window("annotate").form().parameters() == own);

    // Also after a new start.
    fixture.stop();
    fixture.settings.store.sync();
    QSettings store(fixture.settings.store.fileName(), QSettings::IniFormat);
    Settings again(store, fixture.settings.history_folder);
    fixture.start(again);
    fixture.open();
    ProcessWindow& later = fixture.open_window("annotate");
    CHECK(later.form().parameters() == own);

    // Settings the process refuses are not kept.
    ParameterSet refused = own;
    refused.set("catalogues", std::string("no such catalogue"));
    later.form().set_parameters(refused);
    CHECK(fixture.open_window("annotate").form().parameters() == own);

    // Reset is kept as well: the next window has the defaults.
    later.reset_button()->click();
    CHECK(fixture.open_window("annotate").form().parameters() == defaults);
    fixture.stop();
}

TEST_CASE("process window defaults: a new layer of Annotation has the settings it had last",
          "[app][process_window][annotate]") {
    Fixture fixture("annotation_layer");
    ImageWindow& image = fixture.open();
    const starbench::Process& annotate = process("annotate");
    ProcessWindow& opened = fixture.open_window("annotate");
    opened.form().set_parameters(own_annotation());
    fixture.close(opened);

    const auto add_layer = [&]() -> ProcessWindow& {
        const std::size_t before = fixture.window->process_windows().size();
        REQUIRE(fixture.window->layers_panel().actions().new_adjustment_layer(annotate));
        REQUIRE(wait_until([&] {
            return !image.session().busy() &&
                   fixture.window->process_windows().size() == before + 1;
        }));
        return *fixture.window->process_windows().back();
    };
    ProcessWindow& bound = add_layer();
    REQUIRE(bound.adjustment_layer());
    const starbench::Document& document = image.session().document();
    CHECK(document.layer(*bound.adjustment_layer()).parameters() == own_annotation());
    CHECK(bound.form().parameters() == own_annotation());

    // What is set in the window of a layer is kept too.
    ParameterSet changed = own_annotation();
    changed.set("text_size", 2.0);
    bound.form().set_parameters(changed);
    CHECK(fixture.open_window("annotate").form().parameters() == changed);
    bound.settle();
    REQUIRE(wait_until([&] { return !image.session().busy(); }));
}

TEST_CASE("process window defaults: what an earlier version kept is removed from the settings",
          "[app][process_window]") {
    TestSettings first(QStringLiteral("window_defaults_former"));
    const QString kept = QStringLiteral("process_windows/last_settings/midtone_stretch");
    const QString kept_switch = QStringLiteral("process_windows/open_with_last_settings");
    // A place of a process window, which lies beside them in the store, stays.
    const QString other = QStringLiteral("process_windows/some_other_key");
    first.store.setValue(kept, QStringLiteral("{\"icons\": []}"));
    first.store.setValue(kept_switch, true);
    first.store.setValue(other, 7);
    first.store.sync();

    QSettings store(first.store.fileName(), QSettings::IniFormat);
    REQUIRE(store.contains(kept));
    REQUIRE(store.contains(kept_switch));
    const Settings again(store, first.history_folder);
    CHECK_FALSE(store.contains(kept));
    CHECK_FALSE(store.contains(kept_switch));
    CHECK(store.value(other).toInt() == 7);
}

TEST_CASE("process window defaults: the settings dialog has no choice of what windows open with",
          "[app][process_window][settings]") {
    TestSettings test(QStringLiteral("window_defaults_dialog"));
    starbench::app::SettingsDialog dialog(test.settings);
    CHECK(dialog.findChild<QComboBox*>(QStringLiteral("window_settings")) == nullptr);
}
