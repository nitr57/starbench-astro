// SPDX-License-Identifier: GPL-3.0-or-later

// Gradient Removal in the program keeps the background it fits: the row of its window, a layer
// that corrects in one step of the history, the background as an image of its own, and the
// choice carried by process icons and by the history's "Open with These Settings" and "Keep as
// Icon".

#include "app_test_support.h"
#include "compute_devices.h"
#include "history_panel.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_icon_file.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "process_window.h"
#include "test_support.h"

#include <starbench/background_model_check.h>
#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QThreadPool>

#include <algorithm>
#include <any>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <memory>
#include <random>
#include <span>
#include <string>

using starbench::Image;
using starbench::ModelKept;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// A sky with a gradient, noise and a few stars.
Image gradient_sky(std::size_t width, std::size_t height) {
    Image image(width, height, 1);
    std::mt19937 generator(5);
    std::normal_distribution<float> noise(0.0F, 0.002F);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double u = static_cast<double>(x) / static_cast<double>(width);
            const double v = static_cast<double>(y) / static_cast<double>(height);
            image.at(x, y) = static_cast<float>(0.1 + 0.05 * u + 0.02 * v * v) + noise(generator);
        }
    }
    for (std::size_t star = 0; star < 20; ++star) {
        image.at((star * 37) % width, (star * 53) % height) += 0.5F;
    }
    return image;
}

bool same(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::memcmp(a.samples().data(), b.samples().data(), a.sample_count() * sizeof(float)) ==
               0;
}

/// The image after Gradient Removal with these settings.
Image processed(const Image& image, const starbench::ParameterSet& parameters) {
    Image result = image;
    starbench::app::test::process("gradient_removal").apply(result, parameters);
    return result;
}

} // namespace

TEST_CASE("gradient removal keeps its background as a layer that corrects or as an image",
          "[app][process_window][main_window]") {
    const std::filesystem::path directory =
        starbench::test::fresh_directory("app_gradient_background");
    starbench::save_image(gradient_sky(240, 160), directory / "field.fits");
    const Image original = starbench::load_image(directory / "field.fits");
    const starbench::Process& removal = starbench::app::test::process("gradient_removal");

    QThreadPool pool;
    TestSettings settings(QStringLiteral("gradient-background"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    window.open_files({QString::fromStdString((directory / "field.fits").string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    ImageWindow* field = window.active_image_window();
    REQUIRE(field != nullptr);
    starbench::app::ImageSession& session = field->session();
    const starbench::Document& document = session.document();
    const std::size_t steps = document.history_position();

    ProcessWindow* process_window = window.open_process_window(removal);
    REQUIRE(process_window->target() == &session);
    QComboBox* box = process_window->kept_model_box();
    REQUIRE(box != nullptr);
    CHECK(box->count() == 3);
    CHECK(box->itemText(2) == QStringLiteral("As a layer that corrects"));
    REQUIRE(wait_until([&] { return box->isEnabled(); }));
    CHECK(process_window->kept_model_choice() == ModelKept::none);
    // Asked for the model itself, the result is no corrected image: nothing to keep beside it.
    starbench::ParameterSet parameters = process_window->form().parameters();
    parameters.set("result", std::string("background"));
    process_window->form().set_parameters(parameters);
    CHECK(wait_until([&] { return !box->isEnabled(); }));
    box->setCurrentIndex(2);
    CHECK(process_window->kept_model_choice() == ModelKept::none);
    parameters.set("result", std::string("corrected"));
    process_window->form().set_parameters(parameters);
    REQUIRE(wait_until([&] { return box->isEnabled(); }));
    REQUIRE(process_window->kept_model_choice() == ModelKept::layer);
    const Image corrected = processed(original, parameters);

    // As a layer that corrects: one step, the layer as it was, the composite corrected.
    process_window->apply();
    REQUIRE(wait_until([&] { return !session.busy() && document.layer_count() == 2; }));
    CHECK(document.history_position() == steps + 1);
    CHECK(document.history().back().process->kept_model == ModelKept::layer);
    const starbench::LayerId bottom = document.layer_at(0).id();
    CHECK(document.active_layer() == bottom);
    CHECK(same(*document.layer_at(0).pixels(), original));
    const starbench::Layer& background = document.layer_at(1);
    CHECK(background.name() == "Background");
    CHECK(background.blend_mode() == starbench::BlendMode::subtract);
    CHECK(same(*session.image(), corrected));
    CHECK(process_window->message_label()->text().contains(
        QStringLiteral("the layer 'Background' above it does the correction")));

    // The history carries the choice into an icon and back into the window.
    const auto history_row = static_cast<int>(document.history_position());
    window.history_panel().keep_step(history_row);
    const auto& icons = window.process_icons().icons().entries();
    REQUIRE_FALSE(icons.empty());
    CHECK(icons.back().icon.model == ModelKept::layer);
    window.history_panel().open_step(history_row);
    ProcessWindow* opened = nullptr;
    for (ProcessWindow* candidate : window.process_windows()) {
        if (candidate != process_window) {
            opened = candidate;
        }
    }
    REQUIRE(opened != nullptr);
    CHECK(wait_until([&] { return opened->kept_model_choice() == ModelKept::layer; }));
    opened->parentWidget()->close();
    // An icon carries it into the window too.
    starbench::app::ProcessIcon icon = icons.back().icon;
    icon.model = ModelKept::separate_image;
    window.process_icons().load_into(*process_window, icon);
    CHECK(wait_until(
        [&] { return process_window->kept_model_choice() == ModelKept::separate_image; }));

    // Undo takes the layer back at once.
    session.undo(process_window);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(document.layer_count() == 1);
    CHECK(document.history_position() == steps);

    // As a separate image: the image corrected, the background beside it.
    REQUIRE(process_window->kept_model_choice() == ModelKept::separate_image);
    process_window->apply();
    REQUIRE(wait_until([&] { return !session.busy() && window.image_windows().size() == 2; }));
    CHECK(document.history_position() == steps + 1);
    CHECK(document.history().back().process->kept_model == ModelKept::separate_image);
    CHECK(document.layer_count() == 1);
    CHECK(same(*session.image(), corrected));
    ImageWindow* model = nullptr;
    for (ImageWindow* candidate : window.image_windows()) {
        if (candidate != field) {
            model = candidate;
        }
    }
    REQUIRE(model != nullptr);
    CHECK(model->session().name() == QStringLiteral("field_background"));
    CHECK(model->session().file_path().isEmpty());
    starbench::ParameterSet model_parameters = parameters;
    model_parameters.set("result", std::string("background"));
    CHECK(same(*model->session().image(), processed(original, model_parameters)));
    CHECK(window.active_image_window() == field);
    CHECK(process_window->message_label()->text().contains(
        QStringLiteral("The fitted background is an image of its own.")));

    // A process that fits no model has no such row.
    ProcessWindow* curves = window.open_process_window(starbench::app::test::process("curves"));
    CHECK(curves->kept_model_box() == nullptr);
}

TEST_CASE("process icons keep what becomes of the fitted background", "[app][process_icons]") {
    using starbench::app::ProcessIcon;
    ProcessIcon icon =
        ProcessIcon::with_defaults(starbench::app::test::process("gradient_removal"));
    CHECK(icon.model == ModelKept::none);
    CHECK_FALSE(starbench::app::write_process_icons(std::span(&icon, 1)).contains("kept_model"));
    icon.model = ModelKept::layer;
    icon.parameters.set("sampling", std::string("outside"));
    icon.parameters.set("excluded_cells", std::string("2x2:1000"));
    const QByteArray text = starbench::app::write_process_icons(std::span(&icon, 1));
    CHECK(text.contains("\"kept_model\": \"layer\""));
    const auto reading = starbench::app::read_process_icons(text);
    REQUIRE(reading.icons.size() == 1);
    CHECK(reading.problems.isEmpty());
    CHECK(reading.icons.front().model == ModelKept::layer);
    CHECK(reading.icons.front().parameters == icon.parameters);
    CHECK(starbench::app::process_icon_description(icon).contains(
        QStringLiteral("Background: as a layer that corrects")));
    QByteArray odd = text;
    odd.replace("\"layer\"", "\"beside\"");
    const auto unknown = starbench::app::read_process_icons(odd);
    REQUIRE(unknown.icons.size() == 1);
    CHECK(unknown.icons.front().model == ModelKept::none);
    REQUIRE(unknown.problems.size() == 1);
    CHECK(unknown.problems.front().contains(QStringLiteral("\"beside\"")));
}

TEST_CASE("gradient removal edits the sampling grid of the exact preview",
          "[app][process_window][gradient_removal]") {
    const auto directory = starbench::test::fresh_directory("app_gradient_grid");
    starbench::save_image(gradient_sky(240, 160), directory / "field.fits");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("gradient-grid"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    window.open_files({QString::fromStdString((directory / "field.fits").string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    auto* field = window.active_image_window();
    REQUIRE(field);
    auto& session = field->session();
    auto& view = field->view();
    const auto& removal = starbench::app::test::process("gradient_removal");
    auto* panel = window.open_process_window(removal);
    auto* show = panel->findChild<QCheckBox*>(QStringLiteral("samplingGrid"));
    auto* edit = panel->findChild<QCheckBox*>(QStringLiteral("editSamplingCells"));
    auto* clear = panel->findChild<QPushButton*>(QStringLiteral("clearSamplingCells"));
    auto* report = panel->findChild<QLabel*>(QStringLiteral("samplingReport"));
    REQUIRE(show);
    REQUIRE(edit);
    REQUIRE(clear);
    REQUIRE(report);
    REQUIRE(wait_until([&] { return show->isEnabled() && show->isVisible(); }));
    auto parameters = panel->form().parameters();
    parameters.set("sampling", std::string("outside"));
    panel->form().set_parameters(parameters);
    CHECK_FALSE(panel->apply_button()->isEnabled());
    auto area = std::make_shared<Image>(240, 160, 1);
    std::fill_n(area->samples().begin(), 240 * 30, 1.0F);
    REQUIRE(session.set_selection_from_image(panel, area, QStringLiteral("Object")));
    REQUIRE(wait_until([&] { return !session.busy() && panel->apply_button()->isEnabled(); }));
    show->click();
    const auto overlay = [&] {
        return view.findChild<QWidget*>(QStringLiteral("gradientOverlay"));
    };
    const auto ready = [&] {
        return overlay() && overlay()->isVisible() && session.preview_findings().has_value();
    };
    REQUIRE(wait_until(ready));
    CHECK(panel->preview_on());
    CHECK(report->text().contains(QStringLiteral("of 384 sampling cells used")));
    CHECK(overlay()->testAttribute(Qt::WA_TransparentForMouseEvents));
    edit->click();
    CHECK_FALSE(overlay()->testAttribute(Qt::WA_TransparentForMouseEvents));
    const auto mouse = [&](QEvent::Type type, double x) {
        const auto p = view.widget_point_of({x, 85.0});
        QMouseEvent event(type, p, overlay()->mapToGlobal(p), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        QApplication::sendEvent(overlay(), &event);
    };
    const auto stroke = [&](double x) {
        mouse(QEvent::MouseButtonPress, 105);
        mouse(QEvent::MouseButtonRelease, x);
        REQUIRE(wait_until(ready));
    };
    const auto excluded = [&] { return panel->form().parameters().text("excluded_cells"); };
    stroke(135);
    CHECK(excluded().starts_with("24x16:"));
    CHECK(excluded().substr(6 + 8 * 24 + 10, 4) == "1111");
    stroke(105);
    CHECK(excluded().substr(6 + 8 * 24 + 10, 4) == "0111");
    REQUIRE(clear->isEnabled());
    clear->click();
    REQUIRE(wait_until(ready));
    CHECK(excluded().empty());
    stroke(105);
    const auto kept = panel->form().parameters();
    const auto preview = session.shown().image;
    REQUIRE(preview);
    panel->set_preview(false);
    CHECK_FALSE(show->isChecked());
    CHECK_FALSE((overlay() && overlay()->isVisible()));
    REQUIRE(panel->apply());
    REQUIRE(
        wait_until([&] { return !session.busy() && session.document().history().size() == 2; }));
    CHECK(same(*preview, *session.image()));
    CHECK(session.document().selection().has_value());
    const auto& step = session.document().history().back();
    REQUIRE(step.process);
    CHECK(step.process->parameter_set(removal) == kept);
}

TEST_CASE("gradient removal shows and edits the sampling grid of an adjustment layer",
          "[app][process_window][gradient_removal][layers]") {
    using Findings = std::shared_ptr<const starbench::GradientRemovalFindings>;
    const auto directory = starbench::test::fresh_directory("app_gradient_grid_layer");
    starbench::save_image(gradient_sky(240, 160), directory / "field.fits");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("gradient-grid-layer"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    window.open_files({QString::fromStdString((directory / "field.fits").string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    auto* field = window.active_image_window();
    REQUIRE(field);
    auto& session = field->session();
    auto& view = field->view();
    const auto& removal = starbench::app::test::process("gradient_removal");
    const auto idle = [&] { return wait_until([&] { return !session.busy(); }); };
    REQUIRE(session.add_adjustment_layer(&session, removal, removal.default_parameters()));
    REQUIRE(idle());
    const auto layer = session.document().active_layer();
    // A layer above it changes the picture, but not what the layer fits.
    const auto& invert = starbench::app::test::process("invert");
    REQUIRE(session.add_adjustment_layer(&session, invert, invert.default_parameters()));
    REQUIRE(idle());

    auto* panel = window.open_adjustment_window(session, layer);
    REQUIRE(panel);
    panel->set_settle_delay(30);
    auto* show = panel->findChild<QCheckBox*>(QStringLiteral("samplingGrid"));
    auto* edit = panel->findChild<QCheckBox*>(QStringLiteral("editSamplingCells"));
    auto* clear = panel->findChild<QPushButton*>(QStringLiteral("clearSamplingCells"));
    auto* report = panel->findChild<QLabel*>(QStringLiteral("samplingReport"));
    REQUIRE(show);
    REQUIRE(edit);
    REQUIRE(clear);
    REQUIRE(report);
    REQUIRE(wait_until([&] { return show->isVisible(); }));
    REQUIRE(show->isEnabled());

    // What the layer finds in the image below it with its settings, in the words of the report.
    const auto parameters = [&] { return *session.document().layer(layer).parameters(); };
    const auto expected = [&] {
        starbench::Document copy = session.document().copy_of_current_state();
        const auto input = copy.adjustment_input(layer);
        REQUIRE(input);
        Findings found;
        starbench::ExecutionContext context;
        context.findings = [&](const std::any& given) { found = std::any_cast<Findings>(given); };
        Image image = *input;
        removal.apply(image, parameters(), context);
        REQUIRE(found);
        return QStringLiteral("%1 of %2 sampling cells used · median absolute residual %3")
            .arg(found->samples.front().used)
            .arg(found->samples.front().cells.size())
            .arg(QString::number(found->samples.front().median_absolute_residual, 'g', 3));
    };
    const auto overlay = [&] {
        return view.findChild<QWidget*>(QStringLiteral("gradientOverlay"));
    };
    const auto shows = [&](const QString& text) {
        return wait_until(
            [&] { return overlay() && overlay()->isVisible() && report->text().startsWith(text); });
    };
    const auto steps = session.document().history().size();
    show->click();
    const QString whole = expected();
    CHECK(shows(whole));
    INFO(report->text().toStdString());
    // Looking at it changes nothing.
    CHECK_FALSE(panel->preview_on());
    CHECK(session.preview_owner() == nullptr);
    CHECK(session.document().history().size() == steps);

    // A stroke becomes one step of the layer.
    edit->click();
    const auto mouse = [&](QEvent::Type type, double x) {
        const auto p = view.widget_point_of({x, 85.0});
        QMouseEvent event(type, p, overlay()->mapToGlobal(p), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        QApplication::sendEvent(overlay(), &event);
    };
    mouse(QEvent::MouseButtonPress, 105);
    mouse(QEvent::MouseButtonRelease, 135);
    const auto excluded = [&] { return parameters().text("excluded_cells"); };
    REQUIRE(wait_until([&] { return !session.busy() && !excluded().empty(); }));
    CHECK(excluded().substr(6 + 8 * 24 + 10, 4) == "1111");
    CHECK(session.document().history().size() == steps + 1);
    const QString without = expected();
    CHECK(without != whole);
    CHECK(shows(without));
    CHECK(edit->isChecked());

    // It follows undo, a change of what lies below the layer, and Clear exclusions.
    REQUIRE(session.undo(&session));
    REQUIRE(idle());
    CHECK(shows(whole));
    REQUIRE(session.redo(&session));
    REQUIRE(idle());
    CHECK(shows(without));
    clear->click();
    REQUIRE(wait_until([&] { return !session.busy() && excluded().empty(); }));
    CHECK(shows(whole));
    REQUIRE(session.set_active_layer(&session, session.document().layer_at(0).id()));
    REQUIRE(idle());
    const auto& stretch = starbench::app::test::process("midtone_stretch");
    auto brighter = stretch.default_parameters();
    brighter.set("midtone", 0.3);
    REQUIRE(session.apply(&session, stretch, brighter, starbench::app::ComputeDevices::cpu()));
    REQUIRE(idle());
    const QString stretched = expected();
    CHECK(stretched != whole);
    CHECK(shows(stretched));

    // Another window's preview may have another size: the grid waits until it has gone.
    auto* other = window.open_process_window(stretch);
    other->set_preview(true);
    CHECK(wait_until([&] { return !overlay() || !overlay()->isVisible(); }));
    other->set_preview(false);
    CHECK(shows(stretched));

    show->click();
    CHECK_FALSE((overlay() && overlay()->isVisible()));
    CHECK(report->text().isEmpty());
}
