// SPDX-License-Identifier: GPL-3.0-or-later

// Process windows that the user opens start with their preview on (MainWindow::start_preview),
// from the menus, an icon or a drop, unless Edit › Settings switches it off; not Crop, a window
// opened to read its help, for a step of the history or for an adjustment layer, nor an icon that
// runs. While settings are missing or a step runs the preview waits, without the mark of a failed
// one.

#include "app_test_support.h"
#include "floating_process_window.h"
#include "geometry_panel.h"
#include "history_panel.h"
#include "image_session.h"
#include "image_window.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "selection_menu.h"
#include "settings.h"
#include "settings_dialog.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QThreadPool>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <tuple>

using starbench::ParameterSet;
using starbench::app::CatalogueEntry;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessIconWorkspace;
using starbench::app::ProcessWindow;
using starbench::app::SettingsDialog;
using starbench::app::test::process;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_") + name)),
          settings(QString::fromLatin1(name)), window(pool, settings.settings) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
    }

    ~Fixture() {
        window.close();
        pool.waitForDone();
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;

    ImageSession& open_image(const std::string& name = "image", std::size_t width = 64,
                             std::size_t height = 48) {
        const std::filesystem::path path = directory / (name + ".fits");
        const auto before = window.image_windows().size();
        starbench::save_image(starbench::app::test::linear_image(width, height, 3), path);
        window.open_files({QString::fromStdString(path.string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == before + 1);
        return window.image_windows().back()->session();
    }

    /// Opens the window of a process as the Process menu and the tool panel do.
    ProcessWindow& open(const char* identifier) {
        const auto before = window.process_windows();
        window.open_entry(CatalogueEntry(process(identifier)));
        const auto after = window.process_windows();
        REQUIRE(after.size() == before.size() + 1);
        return *after.back();
    }

    std::filesystem::path directory;
    TestSettings settings;
    QThreadPool pool;
    MainWindow window;
};

} // namespace

TEST_CASE("preview on opening: a window shows its preview at once, and the last one opened has it",
          "[app][preview][process_window]") {
    Fixture fixture("preview-opening");
    REQUIRE(fixture.settings.settings.preview_on_opening());
    ImageSession& session = fixture.open_image();

    ProcessWindow& blur = fixture.open("gaussian_blur");
    CHECK(blur.preview_on());
    CHECK(session.preview_owner() == &blur);
    CHECK(wait_until([&] { return session.shown().preview_result; }));
    // Nothing was applied.
    CHECK(session.document().history().empty());

    ProcessWindow& balance = fixture.open("colour_balance");
    CHECK(balance.preview_on());
    CHECK(session.preview_owner() == &balance);
    CHECK_FALSE(blur.preview_on());

    // Applying ends the preview, and it stays off.
    REQUIRE(balance.apply());
    REQUIRE(wait_until([&] { return !session.busy() && !session.document().history().empty(); }));
    CHECK_FALSE(balance.preview_on());
    CHECK(session.preview_owner() == nullptr);

    // The windows of the Selection menu.
    ProcessWindow* range = fixture.window.selection_menu().select_by_brightness();
    REQUIRE(range != nullptr);
    CHECK(range->preview_on());
}

TEST_CASE("preview on opening: from an icon with its settings, not from a step of the history",
          "[app][preview][process_icons]") {
    Fixture fixture("preview-opening-icon");
    ImageSession& session = fixture.open_image();
    ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.3);
    const auto id =
        fixture.window.add_process_icon(process("midtone_stretch"), midtone, QStringLiteral("M"));
    ProcessIconWorkspace& icons = fixture.window.process_icons();

    // An icon that is applied runs in its window without a preview.
    QSignalSpy finished(&icons, &ProcessIconWorkspace::run_finished);
    REQUIRE(icons.apply_to_active({id}));
    REQUIRE(fixture.window.process_windows().size() == 1);
    CHECK_FALSE(fixture.window.process_windows().front()->preview_on());
    REQUIRE(wait_until([&] { return finished.size() == 1; }));
    CHECK_FALSE(fixture.window.process_windows().front()->preview_on());

    ProcessWindow* opened = icons.open(id);
    REQUIRE(opened != nullptr);
    CHECK(opened->form().parameters() == midtone);
    CHECK(opened->preview_on());
    CHECK(session.preview_owner() == opened);

    // The image shows the effect of the step already: a preview would show it twice.
    auto* history = fixture.window.findChild<starbench::app::HistoryPanel*>();
    REQUIRE(history != nullptr);
    const std::size_t before = fixture.window.process_windows().size();
    history->open_step(1);
    REQUIRE(fixture.window.process_windows().size() == before + 1);
    ProcessWindow* step = fixture.window.process_windows().back();
    CHECK(step->form().parameters() == midtone);
    CHECK_FALSE(step->preview_on());
    CHECK(session.preview_owner() == opened);
}

TEST_CASE("preview on opening: windows that open without one", "[app][preview][process_window]") {
    Fixture fixture("preview-opening-without");

    // Without an image there is nothing to show.
    ProcessWindow& early = fixture.open("gaussian_blur");
    CHECK_FALSE(early.preview_on());

    ImageSession& session = fixture.open_image();
    CHECK_FALSE(early.preview_on());
    // The frame of Crop is dragged on the image itself: not on the preview of another window, and
    // least of all on one of another size.
    ProcessWindow& before_crop = fixture.open("resample");
    REQUIRE(before_crop.preview_on());
    ProcessWindow& crop = fixture.open("crop");
    CHECK_FALSE(crop.preview_on());
    CHECK_FALSE(before_crop.preview_on());
    CHECK(session.preview_owner() == nullptr);
    CHECK(crop.geometry_panel()->frame().has_value());
    ProcessWindow& resample = fixture.open("resample");
    CHECK(resample.preview_on());
    REQUIRE(wait_until([&] { return session.shown().preview_result; }));
    REQUIRE(session.shown().size_preview);
    CHECK_FALSE(crop.geometry_panel()->frame().has_value());
    resample.set_preview(false);
    CHECK(crop.geometry_panel()->frame().has_value());

    // The window of an adjustment layer, which shows itself.
    REQUIRE(
        fixture.window.layers_panel().actions().new_adjustment_layer(process("colour_balance")));
    REQUIRE(wait_until([&] {
        return !session.busy() && fixture.window.process_windows().back()->adjustment_layer();
    }));
    CHECK_FALSE(fixture.window.process_windows().back()->preview_on());
    REQUIRE(wait_until([&] { return !session.busy(); }));

    // Opened to read its help.
    const std::size_t before = fixture.window.process_windows().size();
    emit fixture.window.tool_panel().help_requested(CatalogueEntry(process("colour_balance")));
    REQUIRE(fixture.window.process_windows().size() == before + 1);
    CHECK(fixture.window.process_windows().back()->help_shown());
    CHECK_FALSE(fixture.window.process_windows().back()->preview_on());

    // Switched off in the settings: as each window's switch says from then on.
    fixture.settings.settings.set_preview_on_opening(false);
    ProcessWindow& later = fixture.open("colour_balance");
    CHECK_FALSE(later.preview_on());
    later.set_preview(true);
    CHECK(session.preview_owner() == &later);
}

TEST_CASE("preview on opening: while settings are missing the preview waits for them",
          "[app][preview][process_window]") {
    Fixture fixture("preview-opening-waits");
    ImageSession& session = fixture.open_image();
    ProcessWindow& balance = fixture.open("colour_balance");
    REQUIRE(session.preview_owner() == &balance);

    // Halo Removal without a star: the switch is on, the image as it is, without the mark of a
    // failed preview, and no other window's preview in the way of picking the star on it.
    ProcessWindow& halo = fixture.open("halo_removal");
    REQUIRE_FALSE(halo.apply_button()->isEnabled());
    CHECK(halo.preview_on());
    CHECK_FALSE(balance.preview_on());
    CHECK(session.preview_owner() == nullptr);
    CHECK_FALSE(session.shown().preview);
    CHECK_FALSE(session.shown().preview_failed);

    // Another setting is not the star.
    const ParameterSet missing = halo.form().parameters();
    ParameterSet set = missing;
    set.set("reach", 12.0);
    halo.form().set_parameters(set);
    CHECK(halo.preview_on());
    CHECK(session.preview_owner() == nullptr);

    set.set("x", 32.0);
    set.set("y", 24.0);
    halo.form().set_parameters(set);
    REQUIRE(halo.apply_button()->isEnabled());
    CHECK(halo.preview_on());
    CHECK(session.preview_owner() == &halo);

    // Once it was asked for something, the view tells what is wrong, as before.
    halo.form().set_parameters(missing);
    CHECK(halo.preview_on());
    CHECK(session.shown().preview_failed);
}

TEST_CASE("preview on opening: a stretch that changes nothing yet leaves the image as it is",
          "[app][preview][process_window]") {
    Fixture fixture("preview-opening-stretch");
    ImageSession& session = fixture.open_image();
    for (const auto& [identifier, parameter, value] :
         {std::tuple{"midtone_stretch", "midtone", 0.3},
          std::tuple{"generalised_hyperbolic_stretch", "stretch_factor", 1.0}}) {
        INFO(identifier);
        ProcessWindow& stretch = fixture.open(identifier);
        CHECK(stretch.preview_on());
        CHECK(session.preview_owner() == nullptr);
        CHECK_FALSE(session.shown().preview);
        ParameterSet set = stretch.form().parameters();
        set.set(parameter, value);
        stretch.form().set_parameters(set);
        CHECK(stretch.preview_on());
        CHECK(session.preview_owner() == &stretch);
        // Back at the defaults it stays, as with the switch set by hand.
        stretch.reset_button()->click();
        CHECK(session.preview_owner() == &stretch);
    }
    // Applied as it opened, it has no preview afterwards either.
    ProcessWindow& untouched = fixture.open("midtone_stretch");
    REQUIRE(untouched.preview_on());
    REQUIRE(untouched.apply());
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK_FALSE(untouched.preview_on());
    CHECK(session.preview_owner() == nullptr);
    // One whose defaults do something shows it at once.
    ProcessWindow& automatic = fixture.open("auto_stretch");
    CHECK(session.preview_owner() == &automatic);
}

TEST_CASE("preview on opening: a preview that waits takes over on the image that becomes active",
          "[app][preview][process_window]") {
    Fixture fixture("preview-opening-active");
    ImageSession& first = fixture.open_image();
    ImageSession& second = fixture.open_image("second");
    ImageWindow* const first_window = fixture.window.image_windows().front();
    ImageWindow* const second_window = fixture.window.image_windows().back();
    fixture.window.activate(first_window);
    ProcessWindow& balance = fixture.open("colour_balance");
    balance.set_pinned(true);
    REQUIRE(first.preview_owner() == &balance);
    fixture.window.activate(second_window);
    ProcessWindow& halo = fixture.open("halo_removal");
    REQUIRE(halo.target() == &second);
    REQUIRE(halo.preview_on());
    CHECK(balance.preview_on());

    fixture.window.activate(first_window);
    REQUIRE(halo.target() == &first);
    CHECK(halo.preview_on());
    CHECK_FALSE(balance.preview_on());
    CHECK(first.preview_owner() == nullptr);
}

TEST_CASE("preview on opening: a process dropped on an image opens with its preview",
          "[app][preview][process_icons]") {
    Fixture fixture("preview-opening-drop");
    ImageSession& session = fixture.open_image();
    QMimeData data;
    data.setData(QString::fromLatin1(starbench::app::process_mime_type), "colour_balance");
    REQUIRE(fixture.window.process_icons().drop(fixture.window.image_windows().front(), data));
    REQUIRE(fixture.window.process_windows().size() == 1);
    ProcessWindow* dropped = fixture.window.process_windows().front();
    CHECK(dropped->pinned());
    CHECK(dropped->preview_on());
    CHECK(session.preview_owner() == dropped);
}

TEST_CASE("preview on opening: a preview that waits gives way to one that is switched on",
          "[app][preview][process_window]") {
    Fixture fixture("preview-opening-gives-way");
    ImageSession& session = fixture.open_image();
    ProcessWindow& balance = fixture.open("colour_balance");
    ProcessWindow& halo = fixture.open("halo_removal");
    REQUIRE(halo.preview_on());
    balance.set_preview(true);
    CHECK(session.preview_owner() == &balance);
    CHECK_FALSE(halo.preview_on());

    // Switched on by hand it does not wait: the view says why there is no preview.
    halo.set_preview(true);
    CHECK(session.preview_owner() == &halo);
    CHECK(session.shown().preview_failed);
    CHECK_FALSE(balance.preview_on());
}

TEST_CASE("preview on opening: while a step runs the preview waits for its end",
          "[app][preview][process_window]") {
    Fixture fixture("preview-opening-step");
    ImageSession& session = fixture.open_image();
    ProcessWindow& first = fixture.open("colour_balance");
    REQUIRE(first.apply());
    REQUIRE(session.busy());
    // The step ends in the event loop, which has not run yet. Of two windows opened meanwhile the
    // second has the preview.
    ProcessWindow& between = fixture.open("unsharp_mask");
    CHECK(between.preview_on());
    ProcessWindow& next = fixture.open("gaussian_blur");
    CHECK_FALSE(between.preview_on());
    REQUIRE(session.busy());
    CHECK(next.preview_on());
    CHECK(session.preview_owner() == nullptr);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().history().size() == 1);
    CHECK(next.preview_on());
    CHECK(session.preview_owner() == &next);
    CHECK_FALSE(first.preview_on());
}

TEST_CASE("preview on opening: a step that makes the settings fit the image starts the preview",
          "[app][preview][process_window]") {
    Fixture fixture("preview-opening-fits");
    ImageSession& session = fixture.open_image();
    fixture.open_image("small", 32, 24);
    fixture.window.activate(fixture.window.image_windows().front());

    // Pixel Math with another image of another size, from an icon.
    ParameterSet formula = process("pixel_math").default_parameters();
    formula.set("expression", std::string("v * 0.5 + image(\"small\") * 0.5"));
    ProcessIconWorkspace& icons = fixture.window.process_icons();
    ProcessWindow* math = icons.open(
        fixture.window.add_process_icon(process("pixel_math"), formula, QStringLiteral("P")));
    REQUIRE(math != nullptr);
    REQUIRE(math->target() == &session);
    REQUIRE_FALSE(math->apply_button()->isEnabled());
    CHECK(math->preview_on());
    CHECK(session.preview_owner() == nullptr);

    ParameterSet crop = process("crop").default_parameters();
    crop.set("width", std::int64_t{32});
    crop.set("height", std::int64_t{24});
    QObject owner;
    REQUIRE(session.apply(&owner, process("crop"), crop, fixture.window.devices().current()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().width() == 32);
    CHECK(math->apply_button()->isEnabled());
    CHECK(math->preview_on());
    CHECK(session.preview_owner() == math);
}

TEST_CASE("preview on opening: Edit › Settings shows and stores the choice", "[app][settings]") {
    Fixture fixture("preview-opening-settings");
    const auto choose = [&](bool expected, bool chosen) {
        QPointer<SettingsDialog> dialog = fixture.window.open_settings();
        REQUIRE(dialog != nullptr);
        auto* box = dialog->findChild<QCheckBox*>(QStringLiteral("preview_on_opening"));
        REQUIRE(box != nullptr);
        CHECK(box->isChecked() == expected);
        box->setChecked(chosen);
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        REQUIRE(wait_until([&] { return dialog.isNull() || !dialog->isVisible(); }));
        CHECK(fixture.settings.settings.preview_on_opening() == chosen);
    };
    choose(true, false);
    choose(false, true);
}
