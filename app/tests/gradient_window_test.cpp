// SPDX-License-Identifier: GPL-3.0-or-later

// Gradient Removal and Gradient Removal by Reference in one window (process_catalogue.h,
// WindowMethod): the choice Method at the top switches the form and keeps what both mean alike;
// each method applies its own process; icons, history entries and drops of either process reach
// the one window with their method; the tool panel lists it once; window places kept under either
// old name still count; the texts are German in the German translation.

#include "app_test_support.h"
#include "compute_devices.h"
#include "floating_process_window.h"
#include "history_panel.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_help.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "process_window.h"
#include "process_window_places.h"
#include "test_support.h"
#include "tool_panel.h"
#include "workflow_panel.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QThreadPool>
#include <QTimer>
#include <QTranslator>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::Image;
using starbench::ModelKept;
using starbench::ParameterSet;
using starbench::app::CatalogueEntry;
using starbench::app::FloatingProcessWindow;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessIcon;
using starbench::app::ProcessWindow;
using starbench::app::ProcessWindowPlaces;
using starbench::app::test::process;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// The methods of the window, as the box lists them.
constexpr int polynomial = 0;
constexpr int flexible = 1;
constexpr int by_reference = 2;

/// A model of the background as Gradient Removal by Reference writes it into a step, for an
/// image of the size with one channel: no reference needed.
std::string given_model(std::size_t width, std::size_t height) {
    return "model " + std::to_string(width) + " " + std::to_string(height) +
           " 2 2 1 additive\nchannel 0.05\n0.002 0.001 0.001 0";
}

ParameterSet reference_with_model(std::size_t width, std::size_t height) {
    ParameterSet parameters = process("reference_gradient_removal").default_parameters();
    parameters.set("model", std::string("given"));
    parameters.set("given_model", given_model(width, height));
    return parameters;
}

/// A main window with one grey image of 120 x 80 pixels open.
struct Fixture {
    explicit Fixture(const char* name, const std::function<void(QSettings&)>& before = {})
        : directory(starbench::test::fresh_directory(std::string("app_gradient_window_") + name)),
          settings(QString::fromLatin1(name)) {
        if (before) {
            before(settings.store);
        }
        original = starbench::app::test::linear_image(120, 80, 1);
        starbench::save_image(original, directory / "field.fits");
        original = starbench::load_image(directory / "field.fits");
        window = std::make_unique<MainWindow>(pool, settings.settings);
        window->set_confirm_discard(false);
        window->resize(760, 560);
        window->show();
        window->open_files({QString::fromStdString((directory / "field.fits").string())});
        REQUIRE(wait_until([&] { return window->files_opening() == 0; }));
        image = window->active_image_window();
        REQUIRE(image != nullptr);
    }

    ~Fixture() {
        window.reset();
        pool.waitForDone();
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;

    starbench::app::ImageSession& session() const { return image->session(); }
    const starbench::Document& document() const { return session().document(); }

    std::filesystem::path directory;
    starbench::app::test::ScreenRoom room{QRect(0, 0, 1920, 1080)};
    QThreadPool pool;
    TestSettings settings;
    Image original;
    std::unique_ptr<MainWindow> window;
    ImageWindow* image = nullptr;
};

/// The one process window of the main window.
ProcessWindow* only_window(const MainWindow& window) {
    const std::vector<ProcessWindow*> windows = window.process_windows();
    return windows.size() == 1 ? windows.front() : nullptr;
}

} // namespace

TEST_CASE("gradient window: changing methods keeps the workflow target and progress",
          "[app][gradient_window][workflow]") {
    Fixture fixture("workflow_method");
    auto& window = *fixture.window;
    auto& session = fixture.session();
    const auto original = session.document().active_layer();
    const auto& gradient = process("gradient_removal");
    REQUIRE(session.apply(&window, gradient, gradient.default_parameters(),
                          starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().history_position() == 1);
    auto* action = window.findChild<QAction*>(QStringLiteral("show_workflows"));
    REQUIRE(action);
    action->trigger();
    auto* guide = window.findChild<starbench::app::WorkflowPanel*>();
    REQUIRE(guide);
    QTimer::singleShot(0, guide, [] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            dialog->accept();
    });
    guide->from_history();
    guide->run(0);
    auto* form = only_window(window);
    REQUIRE(form);
    REQUIRE(session.duplicate_layer(guide, original));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().layer_count() == 2);
    REQUIRE(session.set_active_layer(guide, session.document().layer_at(1).id()));
    REQUIRE_FALSE(form->apply_button()->isEnabled());
    auto* reference = window.switch_method(*form, by_reference);
    REQUIRE(reference);
    auto* back = window.switch_method(*reference, polynomial);
    REQUIRE(back);
    CHECK_FALSE(back->apply_button()->isEnabled());
    CHECK_FALSE(back->apply());
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().history_position() == 2);
    REQUIRE(session.set_active_layer(guide, original));
    REQUIRE(back->apply());
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().history_position() == 3);
    CHECK_FALSE(session.document().history().back().workflow_step.empty());
}

TEST_CASE("gradient window: the method switches the form and keeps what both share",
          "[app][process_window][gradient_window]") {
    Fixture fixture("methods");
    MainWindow& window = *fixture.window;
    ProcessWindow* removal = window.open_process_window(process("gradient_removal"));
    QComboBox* method = removal->method_box();
    REQUIRE(method != nullptr);
    REQUIRE(method->count() == 3);
    CHECK(method->itemText(polynomial) == QStringLiteral("Polynomial"));
    CHECK(method->itemText(flexible) == QStringLiteral("Flexible surface"));
    CHECK(method->itemText(by_reference) == QStringLiteral("By reference"));
    CHECK(method->currentIndex() == polynomial);
    CHECK(removal->windowTitle() == QStringLiteral("Gradient Removal"));
    // The process's own choice of the model is the method: its row is not shown.
    QWidget* model_row = removal->form().findChild<QWidget*>(QStringLiteral("model"));
    REQUIRE(model_row != nullptr);
    CHECK_FALSE(model_row->isVisibleTo(removal));
    // The help speaks of Method, not of the row it hides, and explains By reference.
    const QString help = removal->help_view()->toPlainText();
    CHECK(help.contains(QStringLiteral("Method: how the background is found.")));
    CHECK(help.contains(QStringLiteral("By reference opens the settings and the help of Gradient "
                                       "Removal by Reference in this window.")));
    CHECK_FALSE(help.contains(starbench::app::ParameterForm::help_text(
        *process("gradient_removal").declaration().find_parameter("model"))));
    CHECK(help.contains(starbench::app::ParameterForm::help_text(
        *process("gradient_removal").declaration().find_parameter("degree"))));
    // Every other window has no method.
    ProcessWindow* curves = window.open_process_window(process("curves"));
    CHECK(curves->method_box() == nullptr);
    curves->parentWidget()->close();
    QApplication::processEvents();

    // Flexible surface is a setting of the same process, in the same window.
    method->setCurrentIndex(flexible);
    CHECK(removal->form().parameters().choice("model") == "flexible");
    CHECK(only_window(window) == removal);
    // A setting changed, then Reset: the defaults, the method kept.
    ParameterSet changed = removal->form().parameters();
    changed.set("stiffness", 40.0);
    changed.set("tolerance", 4.0);
    removal->form().set_parameters(changed);
    removal->reset_button()->click();
    CHECK(removal->form().parameters().real("stiffness") == 20.0);
    CHECK(removal->form().parameters().real("tolerance") == 2.5);
    CHECK(removal->form().parameters().choice("model") == "flexible");
    CHECK(method->currentIndex() == flexible);
    // Settings from elsewhere that choose the other model show it as the method.
    ParameterSet polynomial_set = process("gradient_removal").default_parameters();
    removal->form().set_parameters(polynomial_set);
    CHECK(method->currentIndex() == polynomial);
    method->setCurrentIndex(flexible);

    // What becomes of the background, pinned to the image, the help open, the preview on.
    QComboBox* kept = removal->kept_model_box();
    REQUIRE(kept != nullptr);
    kept->setCurrentIndex(kept->findData(static_cast<int>(ModelKept::layer)));
    removal->set_pinned(true);
    REQUIRE(removal->pinned());
    removal->set_help_shown(true);
    removal->set_preview(true);
    FloatingProcessWindow* frame = window.floating_window_of(removal);
    REQUIRE(frame != nullptr);
    const QPoint corner = frame->frame().topLeft();
    const QVariant opened_before = removal->property("starbench_opened");
    // Where the user left it minimised before, which the next minimising uses.
    removal->setProperty("starbench_minimised_place", QPoint(70, 90));

    // By reference: the window of the other process takes its place, in the same frame's place.
    const QPointer<ProcessWindow> old(removal);
    method->setCurrentIndex(by_reference);
    QApplication::processEvents();
    ProcessWindow* reference = only_window(window);
    REQUIRE(reference != nullptr);
    CHECK(reference != old.data());
    CHECK(wait_until([&] { return old.isNull(); }));
    CHECK(reference->process().declaration().identifier == "reference_gradient_removal");
    CHECK(reference->windowTitle() == QStringLiteral("Gradient Removal"));
    REQUIRE(reference->method_box() != nullptr);
    CHECK(reference->method_box()->currentIndex() == by_reference);
    FloatingProcessWindow* new_frame = window.floating_window_of(reference);
    REQUIRE(new_frame != nullptr);
    CHECK(new_frame->frame().topLeft() == corner);
    CHECK(reference->property("starbench_opened") == opened_before);
    CHECK(reference->property("starbench_minimised_place").toPoint() == QPoint(70, 90));
    CHECK(reference->pinned());
    CHECK(reference->target() == &fixture.session());
    CHECK(reference->help_shown());
    // It reads another image: no preview.
    CHECK_FALSE(reference->preview_on());
    REQUIRE(reference->kept_model_box() != nullptr);
    CHECK(reference->kept_model_box()->currentData().toInt() == static_cast<int>(ModelKept::layer));
    CHECK(reference->help_view()->toPlainText().contains(
        QStringLiteral("Method: how the background is found.")));
    // Its own settings and credits: those of the reference process.
    CHECK(reference->form().declaration().find_parameter("reference_source") != nullptr);
    REQUIRE(reference->credit_line() != nullptr);

    // Result: Background model, back to Polynomial: the result stays, the rest is the window's.
    ParameterSet with_background = reference->form().parameters();
    with_background.set("result", std::string("background"));
    with_background.set("tolerance", 6.0);
    reference->form().set_parameters(with_background);
    // Reset keeps the method too.
    reference->reset_button()->click();
    CHECK(reference->method_box()->currentIndex() == by_reference);
    reference->form().set_parameters(with_background);
    reference->method_box()->setCurrentIndex(polynomial);
    QApplication::processEvents();
    ProcessWindow* back = only_window(window);
    REQUIRE(back != nullptr);
    CHECK(back->process().declaration().identifier == "gradient_removal");
    CHECK(back->method_box()->currentIndex() == polynomial);
    CHECK(back->form().parameters().choice("model") == "polynomial");
    CHECK(back->form().parameters().choice("result") == "background");
    // Tolerance means another thing in each: not carried.
    CHECK(back->form().parameters().real("tolerance") == 2.5);

    // Keep as Icon keeps the process the method belongs to.
    back->method_box()->setCurrentIndex(by_reference);
    QApplication::processEvents();
    ProcessWindow* kept_from = only_window(window);
    REQUIRE(kept_from != nullptr);
    const auto id = window.process_icons().keep(*kept_from);
    const auto* entry = window.process_icons().icons().find(id);
    REQUIRE(entry != nullptr);
    CHECK(entry->icon.process == &process("reference_gradient_removal"));
    CHECK(entry->icon.name == QStringLiteral("Gradient Removal by Reference"));
}

TEST_CASE("gradient window: each method applies its own process",
          "[app][process_window][gradient_window]") {
    Fixture fixture("apply");
    MainWindow& window = *fixture.window;
    const starbench::Document& document = fixture.document();
    ProcessWindow* removal = window.open_process_window(process("gradient_removal"));
    REQUIRE(removal->method_box() != nullptr);

    const auto applied_as = [&](ProcessWindow& in, const char* identifier) {
        const std::size_t steps = document.history_position();
        const ParameterSet parameters = in.form().parameters();
        REQUIRE(in.apply());
        REQUIRE(wait_until(
            [&] { return !fixture.session().busy() && document.history_position() == steps + 1; }));
        CHECK(document.history().back().process->process == identifier);
        return parameters;
    };

    // Polynomial and Flexible surface: Gradient Removal with its model.
    const ParameterSet polynomial_set = applied_as(*removal, "gradient_removal");
    CHECK(polynomial_set.choice("model") == "polynomial");
    CHECK(starbench::test::identical(*fixture.session().image(),
                                     starbench::app::test::applied(fixture.original,
                                                                   process("gradient_removal"),
                                                                   polynomial_set)));
    fixture.session().undo(removal);
    REQUIRE(wait_until([&] { return !fixture.session().busy(); }));
    removal->method_box()->setCurrentIndex(flexible);
    const ParameterSet flexible_set = applied_as(*removal, "gradient_removal");
    CHECK(flexible_set.choice("model") == "flexible");
    CHECK(starbench::test::identical(*fixture.session().image(),
                                     starbench::app::test::applied(fixture.original,
                                                                   process("gradient_removal"),
                                                                   flexible_set)));
    fixture.session().undo(removal);
    REQUIRE(wait_until([&] { return !fixture.session().busy(); }));

    // By reference: Gradient Removal by Reference, here with a model given in its form.
    removal->method_box()->setCurrentIndex(by_reference);
    QApplication::processEvents();
    ProcessWindow* reference = only_window(window);
    REQUIRE(reference != nullptr);
    const ParameterSet given = reference_with_model(120, 80);
    reference->form().set_parameters(given);
    REQUIRE(wait_until([&] { return reference->apply_button()->isEnabled(); }));
    const ParameterSet reference_set = applied_as(*reference, "reference_gradient_removal");
    CHECK(reference_set == given);
    CHECK(starbench::test::identical(
        *fixture.session().image(),
        starbench::app::test::applied(fixture.original, process("reference_gradient_removal"),
                                      given)));

    // The step of the history opens the one window with its method.
    window.history_panel().open_step(static_cast<int>(document.history_position()));
    ProcessWindow* opened = nullptr;
    for (ProcessWindow* candidate : window.process_windows()) {
        if (candidate != reference) {
            opened = candidate;
        }
    }
    REQUIRE(opened != nullptr);
    CHECK(&opened->process() == &process("reference_gradient_removal"));
    REQUIRE(opened->method_box() != nullptr);
    CHECK(opened->method_box()->currentIndex() == by_reference);
    CHECK(opened->windowTitle() == QStringLiteral("Gradient Removal"));
    // With the recorded model, which corrects again without a reference.
    const ParameterSet recorded =
        document.history().back().process->parameter_set(process("reference_gradient_removal"));
    CHECK(recorded.choice("model") == "given");
    CHECK(opened->form().parameters() == recorded);
    fixture.session().undo(opened);
    REQUIRE(wait_until([&] { return !fixture.session().busy(); }));
    REQUIRE(wait_until([&] { return opened->apply_button()->isEnabled(); }));
    applied_as(*opened, "reference_gradient_removal");
    CHECK(starbench::test::identical(
        *fixture.session().image(),
        starbench::app::test::applied(fixture.original, process("reference_gradient_removal"),
                                      recorded)));
    window.close_all_process_windows();
    REQUIRE(wait_until([&] { return window.process_windows().empty(); }));

    // A step of Flexible surface opens with that method and its settings.
    fixture.session().undo(nullptr);
    REQUIRE(wait_until([&] { return !fixture.session().busy(); }));
    ProcessWindow* flexible_window = window.open_process_window(process("gradient_removal"));
    flexible_window->method_box()->setCurrentIndex(flexible);
    ParameterSet stiffer = flexible_window->form().parameters();
    stiffer.set("stiffness", 35.0);
    flexible_window->form().set_parameters(stiffer);
    applied_as(*flexible_window, "gradient_removal");
    window.close_all_process_windows();
    REQUIRE(wait_until([&] { return window.process_windows().empty(); }));
    window.history_panel().open_step(static_cast<int>(document.history_position()));
    ProcessWindow* reopened = only_window(window);
    REQUIRE(reopened != nullptr);
    CHECK(reopened->method_box()->currentIndex() == flexible);
    CHECK(reopened->form().parameters() ==
          document.history().back().process->parameter_set(process("gradient_removal")));
    CHECK(reopened->form().parameters().real("stiffness") == 35.0);
}

TEST_CASE("gradient window: icons of either process open and change the one window",
          "[app][process_icons][gradient_window]") {
    Fixture fixture("icons");
    MainWindow& window = *fixture.window;
    starbench::app::ProcessIconWorkspace& icons = window.process_icons();
    ParameterSet flexible_set = process("gradient_removal").default_parameters();
    flexible_set.set("model", std::string("flexible"));
    const auto flexible_icon =
        window.add_process_icon(process("gradient_removal"), flexible_set, QStringLiteral("F"));
    const ParameterSet given = reference_with_model(120, 80);
    const auto reference_icon =
        window.add_process_icon(process("reference_gradient_removal"), given, QStringLiteral("R"));

    // Opened: a window of its process with its method.
    ProcessWindow* from_reference = icons.open(reference_icon);
    REQUIRE(from_reference != nullptr);
    CHECK(&from_reference->process() == &process("reference_gradient_removal"));
    CHECK(from_reference->method_box()->currentIndex() == by_reference);
    CHECK(from_reference->form().parameters() == given);
    ProcessWindow* from_flexible = icons.open(flexible_icon);
    REQUIRE(from_flexible != nullptr);
    CHECK(from_flexible->method_box()->currentIndex() == flexible);
    from_flexible->parentWidget()->close();
    QApplication::processEvents();

    // Dropped on the window of the other process: that window changes its method.
    const std::unique_ptr<QMimeData> flexible_data(icons.layer().mime_data({flexible_icon}));
    REQUIRE(starbench::app::ProcessIconWorkspace::accepts(from_reference, *flexible_data));
    REQUIRE(icons.drop(from_reference, *flexible_data));
    QApplication::processEvents();
    ProcessWindow* switched = only_window(window);
    REQUIRE(switched != nullptr);
    CHECK(&switched->process() == &process("gradient_removal"));
    CHECK(switched->method_box()->currentIndex() == flexible);
    CHECK(switched->form().parameters() == flexible_set);

    // Applied to the image: it runs in the one window, which takes the icon's method.
    const std::size_t steps = fixture.document().history_position();
    REQUIRE(icons.apply(fixture.session(), {icons.icons().find(reference_icon)->icon}));
    REQUIRE(wait_until([&] {
        return !fixture.session().busy() && fixture.document().history_position() == steps + 1;
    }));
    QApplication::processEvents();
    ProcessWindow* ran = only_window(window);
    REQUIRE(ran != nullptr);
    CHECK(&ran->process() == &process("reference_gradient_removal"));
    CHECK(ran->method_box()->currentIndex() == by_reference);
    CHECK(ran->pinned());
    CHECK(starbench::test::identical(
        *fixture.session().image(),
        starbench::app::test::applied(fixture.original, process("reference_gradient_removal"),
                                      given)));
}

TEST_CASE("gradient window: listed once, and found and kept as Gradient Removal",
          "[app][tool_panel][gradient_window]") {
    using starbench::app::find_entry;
    const CatalogueEntry removal = find_entry("gradient_removal");
    const CatalogueEntry reference = find_entry("reference_gradient_removal");
    REQUIRE(removal);
    REQUIRE(reference);
    CHECK(starbench::app::listed_entry(reference) == removal);
    CHECK(starbench::app::listed_entry(removal) == removal);
    CHECK(starbench::app::window_process("reference_gradient_removal") == "gradient_removal");
    CHECK(starbench::app::window_process("curves") == "curves");
    CHECK(starbench::app::window_methods("curves").empty());
    CHECK(starbench::app::window_methods("reference_gradient_removal").size() == 3);
    // The Background group lists the window once; the search finds it by the other's name.
    bool listed_reference = false;
    for (const auto& group : starbench::app::catalogue_groups(
             starbench::all_processes(), starbench::app::catalogue_commands())) {
        for (const CatalogueEntry& entry : group.entries) {
            listed_reference = listed_reference || entry == reference;
        }
        if (group.key == QStringLiteral("Background")) {
            REQUIRE_FALSE(group.entries.empty());
            CHECK(group.entries.front() == removal);
        }
    }
    CHECK_FALSE(listed_reference);
    CHECK(starbench::app::entry_matches(removal, QStringLiteral("by reference")));
    CHECK(starbench::app::entry_matches(removal, QStringLiteral("Gradient Removal by Reference")));
    // By the other's identifier too, the same in every language.
    CHECK(starbench::app::entry_matches(removal, QStringLiteral("reference_gradient_removal")));
    CHECK(starbench::app::entry_matches(removal, QStringLiteral("reference gradient removal")));

    // Favourites and the entries used last kept under the old name come back as the window's.
    TestSettings settings(QStringLiteral("gradient-window-lists"));
    settings.store.setValue(QStringLiteral("tool_panel/favourites"),
                            QStringList{QStringLiteral("reference_gradient_removal"),
                                        QStringLiteral("gradient_removal")});
    starbench::app::FavouriteProcesses favourites(settings.store);
    CHECK(favourites.entries() == std::vector<CatalogueEntry>{removal});
    CHECK(favourites.contains(reference));
    starbench::app::RecentProcesses recent(settings.store);
    recent.note(find_entry("curves"));
    recent.note(reference);
    CHECK(recent.entries() == std::vector<CatalogueEntry>{removal, find_entry("curves")});

    // The tool panel of the main window: the window is used as Gradient Removal.
    Fixture fixture("lists");
    fixture.window->open_process_window(process("reference_gradient_removal"));
    const std::vector<CatalogueEntry> used = fixture.window->tool_panel().recent();
    REQUIRE_FALSE(used.empty());
    CHECK(used.front() == removal);
    const std::vector<CatalogueEntry> listed = fixture.window->tool_panel().listed();
    CHECK(std::find(listed.begin(), listed.end(), reference) == listed.end());
}

TEST_CASE("gradient window: icons of both processes applied in one run share the one window",
          "[app][process_icons][gradient_window]") {
    Fixture fixture("run");
    MainWindow& window = *fixture.window;
    starbench::app::ProcessIconWorkspace& icons = window.process_icons();
    const ParameterSet given = reference_with_model(120, 80);
    const ProcessIcon polynomial_icon{&process("gradient_removal"),
                                      process("gradient_removal").default_parameters(),
                                      QStringLiteral("P"), std::nullopt};
    const ProcessIcon reference_icon{&process("reference_gradient_removal"), given,
                                     QStringLiteral("R"), std::nullopt};
    // Both icons one after the other: the second runs in the window of the first, which then
    // shows its method.
    const std::size_t steps = fixture.document().history_position();
    REQUIRE(icons.apply(fixture.session(), {polynomial_icon, reference_icon}));
    REQUIRE(wait_until([&] {
        return !fixture.session().busy() && fixture.document().history_position() == steps + 2;
    }));
    QApplication::processEvents();
    REQUIRE(window.process_windows().size() == 1);
    ProcessWindow* ran = only_window(window);
    CHECK(&ran->process() == &process("reference_gradient_removal"));
    CHECK(ran->method_box()->currentIndex() == by_reference);
    // Two icons of one process in one run share its window too.
    REQUIRE(icons.apply(fixture.session(), {reference_icon, reference_icon}));
    REQUIRE(wait_until([&] {
        return !fixture.session().busy() && fixture.document().history_position() == steps + 4;
    }));
    QApplication::processEvents();
    CHECK(window.process_windows().size() == 1);

    // Settings the window was given give way to an icon of the other method: the status line
    // says so.
    ProcessWindow* reference = only_window(window);
    REQUIRE(reference != nullptr);
    ParameterSet wider = process("reference_gradient_removal").default_parameters();
    wider.set("gradient_scale", 40.0);
    reference->form().set_parameters(wider);
    // What the status line said, before the end of the run says it was applied.
    QStringList said;
    const QObject listening;
    QObject::connect(window.statusBar(), &QStatusBar::messageChanged, &listening,
                     [&said](const QString& text) { said << text; });
    REQUIRE(icons.apply(fixture.session(), {polynomial_icon}));
    REQUIRE(wait_until([&] {
        return !fixture.session().busy() && fixture.document().history_position() == steps + 5;
    }));
    CHECK(said.join(QLatin1Char('\n'))
              .contains(QStringLiteral(
                  "runs in the open window of Gradient Removal, whose settings it replaced")));
    // A window at its defaults gives way without a word.
    ProcessWindow* polynomial_window = only_window(window);
    REQUIRE(polynomial_window != nullptr);
    polynomial_window->form().set_parameters(process("gradient_removal").default_parameters());
    said.clear();
    REQUIRE(icons.apply(fixture.session(), {reference_icon}));
    REQUIRE(wait_until([&] {
        return !fixture.session().busy() && fixture.document().history_position() == steps + 6;
    }));
    CHECK_FALSE(said.join(QLatin1Char('\n')).contains(QStringLiteral("replaced")));
}

TEST_CASE("gradient window: places kept for either window before",
          "[app][floating][gradient_window]") {
    const QPoint old_reference(300, 140);
    Fixture fixture("places", [&](QSettings& store) {
        store.setValue(
            ProcessWindowPlaces::position_key(QStringLiteral("reference_gradient_removal")),
            old_reference);
    });
    MainWindow& window = *fixture.window;
    // The shared window has no place of its own yet: where the window by reference was.
    ProcessWindow* removal = window.open_process_window(process("gradient_removal"));
    FloatingProcessWindow* frame = window.floating_window_of(removal);
    REQUIRE(frame != nullptr);
    CHECK(frame->frame().topLeft() == old_reference);
    // From now on its own, kept under the name it bears, for either process.
    const QPoint moved = old_reference + QPoint(40, 30);
    frame->move_frame(moved);
    emit frame->place_changed();
    CHECK(window.process_window_places().place(QStringLiteral("gradient_removal")).position ==
          moved);
    frame->close();
    QApplication::processEvents();
    ProcessWindow* reference = window.open_process_window(process("reference_gradient_removal"));
    FloatingProcessWindow* reference_frame = window.floating_window_of(reference);
    REQUIRE(reference_frame != nullptr);
    CHECK(reference_frame->frame().topLeft() == moved);
}

TEST_CASE("gradient window: a window bound to a layer keeps its process",
          "[app][layers][gradient_window]") {
    Fixture fixture("layer");
    MainWindow& window = *fixture.window;
    QObject owner;
    ParameterSet flexible_set = process("gradient_removal").default_parameters();
    flexible_set.set("model", std::string("flexible"));
    REQUIRE(
        fixture.session().add_adjustment_layer(&owner, process("gradient_removal"), flexible_set));
    REQUIRE(wait_until([&] { return !fixture.session().busy(); }));
    ProcessWindow* removal =
        window.open_adjustment_window(fixture.session(), fixture.document().active_layer());
    REQUIRE(removal != nullptr);
    REQUIRE(removal->adjustment_layer());
    QComboBox* method = removal->method_box();
    REQUIRE(method != nullptr);
    // The method the layer's settings stand for, also after undo and redo change them.
    CHECK(method->currentIndex() == flexible);
    const starbench::LayerId layer = fixture.document().active_layer();
    REQUIRE(fixture.session().set_adjustment_parameters(
        &owner, layer, process("gradient_removal").default_parameters()));
    REQUIRE(wait_until([&] { return !fixture.session().busy(); }));
    CHECK(wait_until([&] { return method->currentIndex() == polynomial; }));
    fixture.session().undo(&owner);
    REQUIRE(wait_until([&] { return !fixture.session().busy(); }));
    CHECK(wait_until([&] { return method->currentIndex() == flexible; }));
    fixture.session().redo(&owner);
    REQUIRE(wait_until([&] { return !fixture.session().busy(); }));
    CHECK(wait_until([&] { return method->currentIndex() == polynomial; }));
    // The method of the other process cannot be chosen.
    const auto* items = qobject_cast<const QStandardItemModel*>(method->model());
    REQUIRE(items != nullptr);
    CHECK(items->item(flexible)->isEnabled());
    CHECK_FALSE(items->item(by_reference)->isEnabled());
    CHECK(window.switch_method(*removal, by_reference) == nullptr);
    CHECK(only_window(window) == removal);
    CHECK(window.switch_method(*removal, flexible) == removal);
    CHECK(removal->form().parameters().choice("model") == "flexible");
    CHECK(method->currentIndex() == flexible);
}

#ifdef STARBENCH_WITH_TRANSLATIONS

TEST_CASE("gradient window: the methods and the pointer to them in German",
          "[app][language][gradient_window]") {
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    REQUIRE(QCoreApplication::installTranslator(&german));
    {
        starbench::app::ComputeDevices devices;
        ProcessWindow window(process("gradient_removal"), devices);
        REQUIRE(window.method_box() != nullptr);
        CHECK(window.method_box()->itemText(polynomial) == QStringLiteral("Polynom"));
        CHECK(window.method_box()->itemText(flexible) == QStringLiteral("Flexible Fläche"));
        CHECK(window.method_box()->itemText(by_reference) == QStringLiteral("Mit Referenzbild"));
        // The help speaks of Methode, and the description's Modell is told apart from it.
        const QString help = window.help_view()->toPlainText();
        CHECK(help.contains(QStringLiteral("Methode: wie der Hintergrund gefunden wird.")));
        CHECK(help.contains(QStringLiteral("die die Beschreibung Modell nennt; Mit Referenzbild "
                                           "öffnet die Einstellungen")));
    }
    {
        // Found by the other process's English name and identifier in German too.
        const starbench::app::CatalogueEntry removal(process("gradient_removal"));
        CHECK(starbench::app::entry_matches(removal,
                                            QStringLiteral("Gradient Removal by Reference")));
        CHECK(starbench::app::entry_matches(
            removal, QStringLiteral("Gradientenentfernung mit Referenzbild")));
        CHECK(starbench::app::entry_matches(removal, QStringLiteral("reference_gradient_removal")));
    }
    CHECK(german.translate("starbench::app::ProcessWindow", "Method") == QStringLiteral("Methode"));
    CHECK(german
              .translate("starbench::app::ProcessWindow",
                         "Compare Result: Background model with the image: if it shows the "
                         "object, try a lower degree or Method: By reference; if it shows a "
                         "gradient that it does not follow, a higher degree or Method: Flexible "
                         "surface.")
              .contains(QStringLiteral("Methode: Mit Referenzbild")));
    QCoreApplication::removeTranslator(&german);
}

#endif
