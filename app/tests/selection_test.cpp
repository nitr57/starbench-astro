// SPDX-License-Identifier: GPL-3.0-or-later

// The selection in the program: the overlay in the displayed pixels, the marks of an active
// selection (the view's mark, the status line, the title, the pointer readout), the generators
// previewed and applied from a process window, a process through the selection equal to the
// engine's result, the steps of the Selection menu with undo, and crop keeping the selection.

#include "app_test_support.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "layers_panel.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "selection_menu.h"
#include "selection_overlay.h"
#include "target_line.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QInputDialog>
#include <QPushButton>
#include <QSlider>
#include <QTest>
#include <QThreadPool>

#include <cmath>
#include <filesystem>
#include <memory>
#include <string_view>

using starbench::Document;
using starbench::Image;
using starbench::ParameterSet;
using starbench::SelectionCombination;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::SelectionOverlay;
using starbench::app::StepResult;
using starbench::app::test::applied;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

starbench::app::ComputeChoice cpu() { return starbench::app::ComputeDevices::cpu(); }

/// Runs a step started by start(owner) and waits for its result.
StepResult run_step(ImageSession& session, const std::function<bool(QObject*)>& start) {
    QObject owner;
    std::optional<StepResult> result;
    QObject::connect(&session, &ImageSession::step_finished, &owner,
                     [&](QObject* who, const StepResult& value) {
                         if (who == &owner) {
                             result = value;
                         }
                     });
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return result.has_value(); }));
    return *result;
}

/// A horizontal ramp from 0 at the left to 1 at the right, as the grey of a mono image.
Image ramp(std::size_t width, std::size_t height) {
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            image.at(x, y, 0) = static_cast<float>(x) / static_cast<float>(width - 1);
        }
    }
    return image;
}

std::unique_ptr<ImageWindow> window_for(std::unique_ptr<ImageSession> session) {
    auto window = std::make_unique<ImageWindow>(session.release());
    window->resize(QSize(320, 260));
    window->show();
    REQUIRE(QTest::qWaitForWindowExposed(window.get()));
    return window;
}

int channel(QRgb pixel, int c) {
    return c == 0 ? qRed(pixel) : (c == 1 ? qGreen(pixel) : qBlue(pixel));
}

/// The image pixel a frame pixel shows at 1:1, if it lies on the image.
std::optional<std::pair<std::size_t, std::size_t>> shown_pixel(const ImageView& view, int i, int j,
                                                               const Image& image) {
    const double x = std::floor(view.origin().x() + i + 0.5);
    const double y = std::floor(view.origin().y() + j + 0.5);
    if (x < 0.0 || y < 0.0 || x >= static_cast<double>(image.width()) ||
        y >= static_cast<double>(image.height())) {
        return std::nullopt;
    }
    return std::pair{static_cast<std::size_t>(x), static_cast<std::size_t>(y)};
}

QString file_name(const std::filesystem::path& path) {
    return QString::fromStdString(path.string());
}

void open_and_wait(MainWindow& window, const QStringList& files) {
    window.open_files(files);
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
}

} // namespace

TEST_CASE("selection: the overlay in the displayed pixels", "[app][selection]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(64, 48, 3, 5);
    auto window = window_for(environment.session(image));
    ImageSession& session = window->session();
    ImageView& view = window->view();
    view.set_display_stretch(false);
    view.zoom_actual_pixels();
    REQUIRE(view.scale() == 1.0);

    // Without a selection: no overlay, no mark, no words.
    CHECK(view.overlay_in_use() == SelectionOverlay::hidden);
    CHECK(view.selection_mark_text().isEmpty());
    CHECK_FALSE(window->info_text().contains(QStringLiteral("selection")));
    CHECK(window->windowTitle() == QStringLiteral("test[*]"));
    const QImage plain = view.converted();

    const Image weights = ramp(64, 48);
    const StepResult set = run_step(session, [&](QObject* owner) {
        return session.set_selection_from_image(owner, std::make_shared<Image>(weights),
                                                QStringLiteral("ramp.fits"));
    });
    REQUIRE(set.kind == StepResult::Kind::applied);
    REQUIRE(session.document().selection().has_value());
    CHECK(session.document().history().back().description == "Set the selection from 'ramp.fits'");
    CHECK(window->windowTitle() == QStringLiteral("test (selection)[*]"));
    CHECK(window->info_text().contains(QStringLiteral("selection: on")));
    CHECK(view.selection_mark_text() == QStringLiteral("Selection on"));

    // Mix each displayed pixel with the tint by its opacity times how much the pixel is
    // protected. Pixels outside the image stay unchanged.

    const auto check_tint = [&](bool inverted) {
        const QColor tint = view.selection_tint();
        const QImage tinted = view.converted();
        REQUIRE(tinted.size() == plain.size());
        int checked = 0;
        for (int j = 0; j < tinted.height(); ++j) {
            for (int i = 0; i < tinted.width(); ++i) {
                const auto pixel = shown_pixel(view, i, j, image);
                if (!pixel) {
                    REQUIRE(tinted.pixel(i, j) == plain.pixel(i, j));
                    continue;
                }
                double weight = static_cast<double>(weights.at(pixel->first, pixel->second, 0));
                weight = std::floor(weight * 255.0 + 0.5) / 255.0;
                if (inverted) {
                    weight = 1.0 - weight;
                }
                const double share = view.selection_tint_opacity() / 100.0 * (1.0 - weight);
                for (int c = 0; c < 3; ++c) {
                    const double base = channel(plain.pixel(i, j), c);
                    const double expected = base + (channel(tint.rgb(), c) - base) * share;
                    REQUIRE(std::abs(channel(tinted.pixel(i, j), c) - expected) <= 1.0);
                }
                ++checked;
            }
        }
        CHECK(checked == 64 * 48);
    };
    REQUIRE(view.selection_overlay() == SelectionOverlay::tint);
    check_tint(false);
    CHECK(view.last_overlay_milliseconds() >= 0.0);

    // Another colour.
    view.set_selection_tint(QColor::fromRgb(starbench::app::selection_tint_choices[1].colour));
    check_tint(false);

    // Another opacity: at 100 % what is fully protected is the tint colour itself.
    CHECK(view.selection_tint_opacity() == starbench::app::selection_tint_opacity_default);
    const QImage half = view.converted();
    for (const int percent : starbench::app::selection_tint_opacity_choices) {
        view.set_selection_tint_opacity(percent);
        CHECK(view.selection_tint_opacity() == percent);
        check_tint(false);
        CHECK((view.converted() == half) ==
              (percent == starbench::app::selection_tint_opacity_default));
    }
    view.set_selection_tint_opacity(250);
    CHECK(view.selection_tint_opacity() == 100);
    {
        QImage frame(2, 1, QImage::Format_RGB32);
        frame.fill(QColor(10, 200, 90));
        QImage protection(2, 1, QImage::Format_RGB32);
        protection.setPixel(0, 0, qRgb(0, 0, 0));
        protection.setPixel(1, 0, qRgb(255, 255, 255));
        const QColor tint = view.selection_tint();
        starbench::app::compose_selection_overlay(frame, protection, false, SelectionOverlay::tint,
                                                  tint, 100);
        CHECK(frame.pixel(0, 0) == tint.rgb());
        CHECK(frame.pixel(1, 0) == qRgb(10, 200, 90));
    }
    view.set_selection_tint_opacity(starbench::app::selection_tint_opacity_default);
    CHECK(view.converted() == half);

    // The selection only: the weights as grey.
    view.set_selection_overlay(SelectionOverlay::selection_only);
    CHECK(view.selection_mark_text() ==
          QStringLiteral("Selection on; the view shows the selection only"));
    const QImage only = view.converted();
    for (int j = 0; j < only.height(); ++j) {
        for (int i = 0; i < only.width(); ++i) {
            const auto pixel = shown_pixel(view, i, j, image);
            if (!pixel) {
                REQUIRE(only.pixel(i, j) == plain.pixel(i, j));
                continue;
            }
            const double expected = std::floor(
                static_cast<double>(weights.at(pixel->first, pixel->second, 0)) * 255.0 + 0.5);
            REQUIRE(qRed(only.pixel(i, j)) == static_cast<int>(expected));
            REQUIRE(qGreen(only.pixel(i, j)) == static_cast<int>(expected));
            REQUIRE(qBlue(only.pixel(i, j)) == static_cast<int>(expected));
        }
    }

    // Hidden: the image as without a selection; the mark stays.
    view.set_selection_overlay(SelectionOverlay::hidden);
    CHECK(view.converted() == plain);
    CHECK(view.selection_mark_text() == QStringLiteral("Selection on"));

    // Inverted: the tint covers the other side.
    view.set_selection_overlay(SelectionOverlay::tint);
    REQUIRE(run_step(session, [&](QObject* owner) {
                return session.invert_selection(owner);
            }).kind == StepResult::Kind::applied);
    CHECK(view.selection_mark_text() == QStringLiteral("Selection on, inverted"));
    CHECK(window->info_text().contains(QStringLiteral("selection: on, inverted")));
    check_tint(true);

    // The pointer readout gives the weight of the pixel under the centre of the screen pixel
    // (the view's origin need not be a whole number).
    const QPoint at(160, 120);
    const auto under = view.image_pixel_at(QPointF(at) + QPointF(0.5, 0.5));
    REQUIRE(under.has_value());
    QTest::mouseMove(&view, at);
    REQUIRE(
        wait_until([&] { return window->pointer_text().contains(QStringLiteral("selection")); }));
    const double expected_weight =
        1.0 - static_cast<double>(weights.at(static_cast<std::size_t>(under->x()),
                                             static_cast<std::size_t>(under->y()), 0));
    CHECK(window->pointer_text().endsWith(
        QStringLiteral("selection %1").arg(expected_weight, 0, 'f', 3)));

    // Switched off: the status line and the mark say so; the overlay still shows it.
    REQUIRE(run_step(session, [&](QObject* owner) {
                return session.set_selection_enabled(owner, false);
            }).kind == StepResult::Kind::applied);
    CHECK(window->info_text().contains(QStringLiteral("selection: off")));
    CHECK(view.selection_mark_text() == QStringLiteral("Selection off: processes act everywhere"));
    check_tint(true);

    // Removed: back to the plain image.
    REQUIRE(run_step(session, [&](QObject* owner) {
                return session.clear_selection(owner);
            }).kind == StepResult::Kind::applied);
    CHECK(view.converted() == plain);
    CHECK(view.selection_mark_text().isEmpty());
    CHECK(window->windowTitle() == QStringLiteral("test[*]"));

    // Undo brings the selection back, switched off.
    REQUIRE(run_step(session, [&](QObject* owner) { return session.undo(owner); }).kind ==
            StepResult::Kind::undone);
    CHECK(view.selection_mark_text() == QStringLiteral("Selection off: processes act everywhere"));
}

TEST_CASE("selection: refusals of the session", "[app][selection]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 1, 3));
    QObject owner;
    QString reason;
    QObject::connect(session.get(), &ImageSession::step_refused, &owner,
                     [&](QObject* /*who*/, const QString& text) { reason = text; });
    CHECK_FALSE(session->invert_selection(&owner));
    CHECK(reason.contains(QStringLiteral("has no selection")));
    CHECK_FALSE(session->feather_selection(&owner, 2.0));
    CHECK_FALSE(session->set_selection_enabled(&owner, false));
    CHECK_FALSE(session->set_selection_from_image(&owner, std::make_shared<Image>(ramp(41, 30)),
                                                  QStringLiteral("other.fits")));
    CHECK(reason.contains(QStringLiteral("needs the same size")));
    CHECK(session->document().history().empty());
}

TEST_CASE("selection: Select Stars previews the selection and makes it; a process acts through "
          "it as in the engine",
          "[app][selection]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_selection");
    const Image image = starbench::app::test::linear_image(160, 120, 3, 9);
    starbench::save_image(image, directory / "stars.fits");

    QThreadPool pool;
    TestSettings settings(QStringLiteral("selection-generators"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    open_and_wait(window, {file_name(directory / "stars.fits")});
    ImageWindow* image_window = window.active_image_window();
    REQUIRE(image_window != nullptr);
    ImageSession& session = image_window->session();
    starbench::app::SelectionMenu& menu = window.selection_menu();
    CHECK_FALSE(menu.action(QStringLiteral("invert_selection"))->isEnabled());

    // The preview of a new selection is shown with the tint, also with the overlay hidden.
    menu.set_overlay(SelectionOverlay::hidden);
    ProcessWindow* stars = menu.select_stars();
    REQUIRE(stars != nullptr);
    CHECK(stars->process().declaration().identifier == "star_selection");
    // A new window makes a mask image (mask_images_test.cpp); here the selection on the image.
    CHECK(stars->makes_new_image());
    stars->set_new_image(false);
    CHECK(stars->apply_button()->text() == QStringLiteral("Select"));
    CHECK(stars->apply_button()->toolTip().startsWith(QStringLiteral("Select in stars")));
    CHECK(stars->target_line()->text() == QStringLiteral("Target: stars"));
    REQUIRE(stars->combination_box() != nullptr);
    CHECK_FALSE(stars->combination_box()->isEnabled());
    const ParameterSet parameters = stars->form().parameters();
    stars->set_preview(true);
    REQUIRE(wait_until([&] { return session.shown().preview_result; }));
    const Image expected = applied(image, stars->process(), parameters);
    CHECK(session.shown().selection_preview);
    REQUIRE(session.shown().selection.weights != nullptr);
    CHECK(identical(*session.shown().selection.weights, expected));
    CHECK(identical(*session.shown().image, image));
    CHECK(image_window->view().overlay_in_use() == SelectionOverlay::tint);
    CHECK(image_window->view().selection_mark_text() == QStringLiteral("New selection (preview)"));
    CHECK(image_window->info_text().contains(QStringLiteral("selection: preview")));
    CHECK(image_window->title_bar_contents().cells.back().selection ==
          starbench::app::TitleSelection::preview);
    CHECK_FALSE(image_window->title_bar_contents().cells.back().checked);
    CHECK_FALSE(image_window->title_bar_contents().cells.back().tip.contains(
        QStringLiteral("Click to disable")));
    menu.set_overlay(SelectionOverlay::tint);

    stars->apply();
    REQUIRE(wait_until([&] { return !session.busy() && session.document().selection(); }));
    CHECK(identical(*session.document().selection()->image(), expected));
    CHECK(identical(*session.image(), image));
    CHECK(session.undo_description() == QStringLiteral("Select with Star Selection"));
    CHECK(stars->combination_box()->isEnabled());
    CHECK(menu.action(QStringLiteral("invert_selection"))->isEnabled());
    CHECK(menu.action(QStringLiteral("use_selection"))->isChecked());
    CHECK(image_window->windowTitle() == QStringLiteral("stars (selection)[*]"));

    // Grown, so that the selection covers more than the cores.
    REQUIRE(menu.grow(4.0));
    REQUIRE(wait_until([&] { return !session.busy(); }));

    // A process through the selection: the target line says so, and the button's tooltip; the
    // preview and the step equal the engine's document doing the same.
    ProcessWindow* blur =
        window.open_process_window(starbench::app::test::process("gaussian_blur"));
    CHECK(blur->target_line()->text() == QStringLiteral("Target: stars through the selection"));
    CHECK(blur->apply_button()->text() == QStringLiteral("Apply"));
    CHECK(blur->apply_button()->toolTip().startsWith(
        QStringLiteral("Apply to stars through the selection")));
    Document engine(image);
    engine.select(stars->process(), parameters, SelectionCombination::replace);
    engine.grow_selection(4.0);
    const ParameterSet blur_parameters = blur->form().parameters();
    engine.apply(blur->process(), blur_parameters);
    const std::shared_ptr<const Image> engine_result = engine.render();
    blur->set_preview(true);
    REQUIRE(wait_until([&] { return session.shown().preview_result; }));
    // With a GPU device the preview uses the fast variant of the blur, within its tolerance; the
    // step below is exact.
    CHECK(starbench::app::test::within_tolerance(
        *engine_result, *session.shown().image, blur->process().declaration().fast_gpu->tolerance));
    CHECK_FALSE(
        identical(*session.shown().image, applied(image, blur->process(), blur_parameters)));
    blur->apply();
    REQUIRE(wait_until([&] { return !session.busy() && !session.shown().preview; }));
    CHECK(identical(*session.image(), *engine_result));

    // Switched off, the window acts on the whole image again.
    REQUIRE(menu.set_enabled(false));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK_FALSE(menu.action(QStringLiteral("use_selection"))->isChecked());
    CHECK(blur->target_line()->text() == QStringLiteral("Target: stars"));

    // A second selection, of the blurred image, added to the first; switched on again.
    stars->set_combination(SelectionCombination::add);
    stars->apply();
    REQUIRE(wait_until([&] { return !session.busy(); }));
    engine.set_selection_enabled(false);
    engine.select(stars->process(), parameters, SelectionCombination::add);
    REQUIRE(session.document().selection().has_value());
    CHECK(identical(*session.document().selection()->image(), *engine.selection()->image()));
    CHECK(session.document().selection()->enabled());
    CHECK(session.undo_description() == QStringLiteral("Add Star Selection to the selection"));
}

TEST_CASE("selection: Select by Range previews the selection and makes it", "[app][selection]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_selection_range");
    const Image image = starbench::app::test::linear_image(96, 72, 3, 4);
    starbench::save_image(image, directory / "nebula.fits");

    QThreadPool pool;
    TestSettings settings(QStringLiteral("selection-range"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    open_and_wait(window, {file_name(directory / "nebula.fits")});
    ImageWindow* image_window = window.active_image_window();
    REQUIRE(image_window != nullptr);
    ImageSession& session = image_window->session();
    starbench::app::SelectionMenu& menu = window.selection_menu();
    QAction* open = menu.action(QStringLiteral("select_brightness"));
    REQUIRE(open != nullptr);
    CHECK(open->text() == QStringLiteral("Select by &Range..."));
    CHECK(open->isEnabled());

    ProcessWindow* range = menu.select_by_brightness();
    REQUIRE(range != nullptr);
    CHECK(range->process().declaration().identifier == "brightness_selection");
    CHECK(range->process().declaration().label == "Range Selection");
    range->set_new_image(false);
    CHECK(range->apply_button()->text() == QStringLiteral("Select"));
    REQUIRE(range->form().stretch_editor() != nullptr);
    CHECK(range->form().findChild<QCheckBox*>(QStringLiteral("link_limits")) != nullptr);

    // The saturation, scaled by itself and blurred: the preview shows the new selection.
    ParameterSet parameters = range->form().parameters();
    parameters.set("source", std::string("saturation"));
    parameters.set("lower", 0.1);
    parameters.set("upper", 0.8);
    parameters.set("screening", true);
    parameters.set("blur", 1.5);
    range->form().set_parameters(parameters);
    range->set_preview(true);
    REQUIRE(wait_until([&] { return session.shown().preview_result; }));
    const Image expected = applied(image, range->process(), parameters);
    CHECK(session.shown().selection_preview);
    REQUIRE(session.shown().selection.weights != nullptr);
    CHECK(identical(*session.shown().selection.weights, expected));
    CHECK(identical(*session.shown().image, image));

    range->apply();
    REQUIRE(wait_until([&] { return !session.busy() && session.document().selection(); }));
    CHECK(identical(*session.document().selection()->image(), expected));
    CHECK(identical(*session.image(), image));
    CHECK(session.undo_description() == QStringLiteral("Select with Range Selection"));
}

TEST_CASE("selection: the steps of the Selection menu, their history and undo",
          "[app][selection]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_selection_menu");
    const Image image = starbench::app::test::linear_image(120, 90, 1, 4);
    starbench::save_image(image, directory / "target.fits");
    starbench::save_image(ramp(120, 90), directory / "mask.fits");
    starbench::save_image(ramp(60, 90), directory / "small.fits");

    QThreadPool pool;
    TestSettings settings(QStringLiteral("selection-menu"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    open_and_wait(window, {file_name(directory / "mask.fits"), file_name(directory / "small.fits"),
                           file_name(directory / "target.fits")});
    const auto windows = window.image_windows();
    REQUIRE(windows.size() == 3);
    ImageWindow* target = nullptr;
    ImageWindow* mask = nullptr;
    ImageWindow* small = nullptr;
    for (ImageWindow* each : windows) {
        if (each->session().name() == QStringLiteral("target")) {
            target = each;
        } else if (each->session().name() == QStringLiteral("mask")) {
            mask = each;
        } else {
            small = each;
        }
    }
    REQUIRE((target && mask && small));
    window.activate(target);
    ImageSession& session = target->session();
    starbench::app::SelectionMenu& menu = window.selection_menu();

    // Another size is refused, with the reason.
    CHECK_FALSE(menu.from_image(*small));
    CHECK_FALSE(session.document().selection().has_value());

    Document engine(image);
    const auto wait = [&] { REQUIRE(wait_until([&] { return !session.busy(); })); };
    REQUIRE(menu.from_image(*mask));
    wait();
    engine.set_selection(starbench::grey_weights(ramp(120, 90)), "Set the selection from 'mask'");
    REQUIRE(menu.feather(2.5));
    wait();
    engine.feather_selection(2.5);
    REQUIRE(menu.grow(3.0));
    wait();
    engine.grow_selection(3.0);
    REQUIRE(menu.shrink(1.5));
    wait();
    engine.shrink_selection(1.5);
    REQUIRE(menu.invert());
    wait();
    engine.invert_selection();
    REQUIRE(menu.set_enabled(false));
    wait();
    engine.set_selection_enabled(false);

    // The same steps, the same descriptions (the history panel shows these) and weights.
    const auto& steps = session.document().history();
    REQUIRE(steps.size() == engine.history().size());
    for (std::size_t i = 0; i < steps.size(); ++i) {
        INFO("step " << i);
        CHECK(steps[i].description == engine.history()[i].description);
        CHECK(steps[i].kind == engine.history()[i].kind);
    }
    CHECK(steps[1].description == "Feather the selection (radius 2.5 px)");
    CHECK(steps[2].description == "Grow the selection by 3 px");
    CHECK(identical(*session.document().selection()->image(), *engine.selection()->image()));
    CHECK(session.document().selection()->inverted());
    CHECK_FALSE(session.document().selection()->enabled());

    // Undo goes back through the steps; redo forth.
    for (std::size_t back = 0; back < 3; ++back) {
        REQUIRE(run_step(session, [&](QObject* owner) { return session.undo(owner); }).kind ==
                StepResult::Kind::undone);
    }
    engine.move_to(3);
    CHECK(identical(*session.document().selection()->image(), *engine.selection()->image()));
    CHECK_FALSE(session.document().selection()->inverted());
    REQUIRE(menu.clear());
    wait();
    CHECK_FALSE(session.document().selection().has_value());
    CHECK_FALSE(menu.action(QStringLiteral("invert_selection"))->isEnabled());
    CHECK(session.document().history().back().description == "Clear the selection");

    // Feathering reaches a radius of 5000 pixels, in the dialog of the menu as in the step;
    // growing and shrinking stop at 100.
    REQUIRE(menu.from_image(*mask));
    wait();
    for (const char* name : {"feather_selection", "grow_selection", "shrink_selection"}) {
        CAPTURE(name);
        menu.action(QString::fromLatin1(name))->trigger();
        auto* dialog = window.findChild<QInputDialog*>(QStringLiteral("selection_radius"));
        REQUIRE(dialog != nullptr);
        const bool feathers = std::string_view(name) == "feather_selection";
        CHECK(dialog->doubleMinimum() == (feathers ? 0.3 : 0.5));
        CHECK(dialog->doubleMaximum() == (feathers ? 5000.0 : 100.0));
        dialog->setObjectName(QString());
        dialog->reject();
    }
    Document wide(image);
    wide.set_selection(starbench::grey_weights(ramp(120, 90)), "Set the selection from 'mask'");
    for (const double radius : {101.0, 5000.0}) {
        CAPTURE(radius);
        REQUIRE(menu.feather(radius));
        wait();
        wide.feather_selection(radius);
        CHECK(identical(*session.document().selection()->image(), *wide.selection()->image()));
    }
    CHECK(session.document().history().back().description ==
          "Feather the selection (radius 5000 px)");
}

TEST_CASE("selection: the menu and Layers panel share and remember the tint opacity",
          "[app][selection]") {
    const std::filesystem::path directory =
        starbench::test::fresh_directory("app_selection_opacity");
    starbench::save_image(starbench::app::test::linear_image(40, 30, 1, 4),
                          directory / "first.fits");
    starbench::save_image(starbench::app::test::linear_image(40, 30, 1, 5),
                          directory / "second.fits");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("selection-opacity"));
    const auto checked = [](const starbench::app::SelectionMenu& menu) {
        QStringList names;
        for (const int percent : starbench::app::selection_tint_opacity_choices) {
            const QString name = QStringLiteral("overlay_opacity_%1").arg(percent);
            REQUIRE(menu.action(name) != nullptr);
            if (menu.action(name)->isChecked()) {
                names << name;
            }
        }
        return names;
    };
    {
        MainWindow window(pool, settings.settings);
        window.set_confirm_discard(false);
        window.show();
        open_and_wait(window, {file_name(directory / "first.fits")});
        starbench::app::SelectionMenu& menu = window.selection_menu();
        auto* slider = window.layers_panel().tint_slider();
        REQUIRE(slider != nullptr);
        CHECK(slider->minimum() == 0);
        CHECK(slider->maximum() == 100);
        CHECK(slider->value() == 25);
        CHECK(menu.tint_opacity() == 25);
        CHECK(checked(menu) == QStringList{QStringLiteral("overlay_opacity_25")});
        CHECK(window.image_windows().front()->view().selection_tint_opacity() == 25);
        CHECK(menu.action(QStringLiteral("overlay_opacity_75"))->text() == QStringLiteral("75 %"));
        CHECK_FALSE(menu.action(QStringLiteral("overlay_opacity_75"))->statusTip().isEmpty());

        // The choice reaches the open windows and those opened afterwards.
        menu.action(QStringLiteral("overlay_opacity_75"))->trigger();
        CHECK(menu.tint_opacity() == 75);
        CHECK(slider->value() == 75);
        CHECK(checked(menu) == QStringList{QStringLiteral("overlay_opacity_75")});
        CHECK(window.image_windows().front()->view().selection_tint_opacity() == 75);
        open_and_wait(window, {file_name(directory / "second.fits")});
        for (ImageWindow* each : window.image_windows()) {
            CHECK(each->view().selection_tint_opacity() == 75);
        }
        // An opacity that the menu does not list leaves no entry checked.
        slider->setValue(37);
        CHECK(menu.tint_opacity() == 37);
        CHECK(checked(menu).isEmpty());
        for (ImageWindow* each : window.image_windows()) {
            CHECK(each->view().selection_tint_opacity() == 37);
        }
        slider->setValue(100);
        CHECK(checked(menu) == QStringList{QStringLiteral("overlay_opacity_100")});
        slider->setValue(0);
        CHECK(menu.tint_opacity() == 0);
        CHECK(checked(menu).isEmpty());
    }
    // Zero is a saved choice too, distinct from a missing setting.
    MainWindow again(pool, settings.settings);
    again.set_confirm_discard(false);
    CHECK(again.selection_menu().tint_opacity() == 0);
    CHECK(again.layers_panel().tint_slider()->value() == 0);
    CHECK(checked(again.selection_menu()).isEmpty());
}

TEST_CASE("selection: crop keeps the selection", "[app][selection]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(100, 80, 3, 7);
    auto window = window_for(environment.session(image));
    ImageSession& session = window->session();
    const Image weights = ramp(100, 80);
    REQUIRE(run_step(session, [&](QObject* owner) {
                return session.set_selection_from_image(owner, std::make_shared<Image>(weights),
                                                        QStringLiteral("ramp.fits"));
            }).kind == StepResult::Kind::applied);
    REQUIRE(run_step(session, [&](QObject* owner) {
                return session.invert_selection(owner);
            }).kind == StepResult::Kind::applied);

    const starbench::Process& crop = starbench::app::test::process("crop");
    ParameterSet parameters = crop.default_parameters();
    parameters.set("left", std::int64_t{10});
    parameters.set("top", std::int64_t{20});
    parameters.set("width", std::int64_t{50});
    parameters.set("height", std::int64_t{40});
    REQUIRE(run_step(session, [&](QObject* owner) {
                return session.apply(owner, crop, parameters, cpu());
            }).kind == StepResult::Kind::applied);
    REQUIRE(session.document().selection().has_value());
    const auto& selection = *session.document().selection();
    CHECK(selection.inverted());
    CHECK(selection.enabled());
    CHECK(identical(*selection.image(), applied(weights, crop, parameters)));
    CHECK(window->info_text().contains(QStringLiteral("50 × 40")));
    CHECK(window->info_text().contains(QStringLiteral("selection: on, inverted")));
    CHECK(window->view().selection_mark_text() == QStringLiteral("Selection on, inverted"));
    // The overlay follows the new size.
    window->view().set_selection_overlay(SelectionOverlay::selection_only);
    window->view().zoom_actual_pixels();
    const QImage only = window->view().converted();
    const auto pixel = window->view().image_pixel_at(QPointF(160.5, 130.5));
    REQUIRE(pixel.has_value());
    const double weight =
        1.0 - static_cast<double>(weights.at(static_cast<std::size_t>(pixel->x()) + 10,
                                             static_cast<std::size_t>(pixel->y()) + 20, 0));
    CHECK(std::abs(qGray(only.pixel(160, 130)) - weight * 255.0) <= 1.0);
}
