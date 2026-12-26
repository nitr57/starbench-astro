// SPDX-License-Identifier: GPL-3.0-or-later

// The process window: explanations in tooltips, problems, the columns of its rows, its width, the
// target line and the pin, preview ownership, applying and the offer to run on the CPU after a
// GPU failure, the credit line and the help view.

#include "app_test_support.h"
#include "colour_profile_support.h"
#include "compute_devices.h"
#include "file_io.h"
#include "form_layout.h"
#include "help_tip.h"
#include "image_session.h"
#include "image_view.h"
#include "multiscale_editor.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_help.h"
#include "process_icon_handle.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "small_widgets.h"
#include "steady_text.h"
#include "style.h"
#include "target_line.h"
#include "test_support.h"

#include <starbench/credit.h>
#include <starbench/external_tools.h>
#include <starbench/process.h>
#include <starbench/sample_range.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCursor>
#include <QDoubleSpinBox>
#include <QEnterEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QMessageBox>
#include <QPalette>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSlider>
#include <QTest>
#include <QToolButton>
#include <QTranslator>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

using starbench::LayerId;
using starbench::app::ComputeDevices;
using starbench::app::ImageSession;
using starbench::app::ParameterForm;
using starbench::app::ProcessWindow;
using starbench::app::SteadyText;
using starbench::app::StepResult;
using starbench::app::to_qstring;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

namespace {

void hover(QWidget* widget) {
    QEnterEvent enter(QPointF(1.0, 1.0), QPointF(1.0, 1.0), QPointF(1.0, 1.0));
    QApplication::sendEvent(widget, &enter);
}

void unhover(QWidget* widget) {
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(widget, &leave);
}

/// Runs a step of the session and waits for it to end.
void run(ImageSession& session, const std::function<bool(QObject*)>& start) {
    QObject owner;
    bool finished = false;
    QObject::connect(&session, &ImageSession::step_finished, &owner,
                     [&](QObject* from, const StepResult& /*result*/) {
                         finished = finished || from == &owner;
                     });
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return finished && !session.busy(); }));
}

/// The width a process window's command row asked for before the target line took the image's
/// name out of the apply button: Reset, Keep as Icon, the busy indicator, Preview, the pin as a
/// square of the row's height and the apply button naming the target, with the room the button
/// kept beyond its text, as the window drew them in the same font and style.
int former_command_row_width(const QString& apply_text) {
    QWidget row;
    auto* layout = new QHBoxLayout(&row);
    starbench::app::form_layout::set_row(*layout);
    auto* reset = new QPushButton(QStringLiteral("Reset"), &row);
    starbench::app::set_button_look(*reset, starbench::app::ButtonLook::quiet);
    auto* keep = new starbench::app::ProcessIconHandle(
        [] {
            const auto& process = starbench::app::test::process("gaussian_blur");
            return starbench::app::ProcessIcon{&process, process.default_parameters(),
                                               QStringLiteral("Blur"), std::nullopt};
        },
        &row);
    auto* preview = new QCheckBox(QStringLiteral("Preview"), &row);
    starbench::app::set_switch_look(*preview);
    auto* apply = new QPushButton(apply_text, &row);
    starbench::app::set_button_look(*apply, starbench::app::ButtonLook::primary);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"), &row);
    const int height = std::max({apply->sizeHint().height(), cancel->sizeHint().height(),
                                 keep->sizeHint().height(), preview->sizeHint().height()});
    auto* pin = new QToolButton(&row);
    pin->setFixedSize(height, height);
    // The apply button asked for 4 pixels on either side beyond its text.
    apply->setMinimumWidth(apply->sizeHint().width() + 8);
    layout->addWidget(reset);
    layout->addWidget(keep);
    layout->addStretch(1);
    layout->addWidget(new starbench::app::BusyIndicator(&row));
    layout->addWidget(preview);
    layout->addWidget(pin);
    layout->addWidget(apply);
    return layout->sizeHint().width() + 2 * starbench::app::form_layout::margin;
}

/// The number fields and sliders of the window's rows, and its other controls in the column of
/// the numbers (check boxes, choices, and the window's own choices).
struct Rows {
    std::vector<QWidget*> fields;
    std::vector<QWidget*> sliders;
    std::vector<QWidget*> others;
};

Rows rows_of(const ProcessWindow& window) {
    Rows rows;
    const auto& declaration = window.process().declaration();
    for (const auto& parameter : declaration.parameters) {
        const QString name = to_qstring(parameter.identifier);
        if (starbench::app::test::has_no_control(declaration, parameter)) {
            continue;
        }
        auto* control = starbench::app::test::parameter_widget(window, declaration, parameter);
        REQUIRE(control != nullptr);
        // A choice in two steps starts with its first list, the makers.
        if (auto* first = window.findChild<QComboBox*>(name + QStringLiteral("_maker"))) {
            control = first;
        }
        if (auto* slider = window.findChild<QSlider*>(name + QStringLiteral("_slider"))) {
            rows.fields.push_back(control);
            rows.sliders.push_back(slider);
        } else if (qobject_cast<QCheckBox*>(control) != nullptr ||
                   qobject_cast<QComboBox*>(control) != nullptr) {
            rows.others.push_back(control);
        }
    }
    for (QWidget* own : {static_cast<QWidget*>(window.combination_box()),
                         static_cast<QWidget*>(window.removed_part_box())}) {
        if (own != nullptr) {
            rows.others.push_back(own);
        }
    }
    return rows;
}

} // namespace

TEST_CASE("process window: the control under the pointer explains itself in its tooltip",
          "[app][process_window]") {
    ComputeDevices devices;
    for (const starbench::Process* process : starbench::all_processes()) {
        const auto& declaration = process->declaration();
        INFO("process " << declaration.identifier);
        ProcessWindow window(*process, devices);
        window.resize(420, 600);
        window.show();
        window.form().fold_all_sections(false);
        // A window that serves another process too bears the name of the first one's
        // (Gradient Removal, for Gradient Removal by Reference).
        CHECK(window.windowTitle() ==
              to_qstring(
                  starbench::find_process(starbench::app::window_process(declaration.identifier))
                      ->declaration()
                      .label));
        // Nothing is explained at rest; the help button's tooltip says what the process does.
        const QString summary = to_qstring(declaration.summary);
        CHECK(window.explanation()->text().isEmpty());
        auto* help_button = window.findChild<QWidget*>(QStringLiteral("help"));
        REQUIRE(help_button != nullptr);
        hover(help_button);
        const QString help_tip = starbench::app::test::tooltip_of(*help_button);
        CHECK(help_tip.startsWith(QStringLiteral("Help (F1)")));
        CHECK(help_tip.contains(summary));
        unhover(help_button);
        for (const auto& parameter : declaration.parameters) {
            INFO("parameter " << parameter.identifier);
            // The choice that names the target of the curves has no control, nor has a settled
            // text; a target of the curves is explained by its button.
            if (starbench::app::test::has_no_control(declaration, parameter)) {
                continue;
            }
            auto* control = starbench::app::test::parameter_widget(window, declaration, parameter);
            REQUIRE(control != nullptr);
            hover(control);
            // A single channel's stretch explains itself as that of all channels in its place,
            // and says its own help to a screen reader.
            const starbench::ParameterDeclaration& shown = window.form().shown_parameter(parameter);
            const QString help = ParameterForm::help_text(shown);
            if (window.form().multiscale_editor() && parameter.identifier.ends_with("_reduction")) {
                CHECK(window.explanation()->text().contains(QStringLiteral("100 %")));
                CHECK(starbench::app::test::tooltip_of(*control).contains(QStringLiteral("100 %")));
                unhover(control);
                continue;
            }
            CHECK(window.explanation()->text().startsWith(help));
            CHECK(window.explanation()->text().contains(to_qstring(shown.help)));
            CHECK(starbench::app::test::tooltip_of(*control).contains(help));
            if (&shown != &parameter) {
                CHECK(control->accessibleDescription() == ParameterForm::help_text(parameter));
            }
            unhover(control);
            CHECK(window.explanation()->text().isEmpty());
        }
        hover(window.preview_box());
        CHECK(window.explanation()->text().startsWith(QStringLiteral("Preview:")));
        CHECK(starbench::app::test::tooltip_of(*window.preview_box())
                  .contains(QStringLiteral("Preview:")));
        unhover(window.preview_box());
    }
}

TEST_CASE("process window: a tooltip shows what the control says of itself and its help",
          "[app][process_window]") {
    ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("midtone_stretch"), devices);
    window.resize(420, 500);
    window.show();
    // Without an image, the pin says why it cannot act, and below it what it does.
    QWidget* pin = window.pin_button();
    REQUIRE(pin->toolTip().startsWith(QStringLiteral("Pin: there is no image")));
    hover(pin);
    REQUIRE(window.explanation()->text().startsWith(QStringLiteral("Pin: keeps acting")));
    const QString shown = starbench::app::test::tooltip_of(*pin);
    CHECK(shown.startsWith(pin->toolTip()));
    CHECK(shown.endsWith(window.explanation()->text()));
    unhover(pin);
    // A control that says only its help shows it once.
    CHECK(starbench::app::HelpTip::compose(QStringLiteral("Same."), QStringLiteral("Same.")) ==
          starbench::app::HelpTip::compose(QString(), QStringLiteral("Same.")));
    CHECK(starbench::app::HelpTip::compose(QStringLiteral("Own."), QString()) ==
          QStringLiteral("Own."));
    CHECK(starbench::app::HelpTip::compose(QString(), QString()).isEmpty());
    // Markup in a help is text.
    CHECK(starbench::app::HelpTip::compose(QString(), QStringLiteral("a < b"))
              .contains(QStringLiteral("a &lt; b")));
}

TEST_CASE("process window: the pointer moving over a control shows its help",
          "[app][process_window]") {
    ComputeDevices devices;
    const auto& process = starbench::app::test::process("midtone_stretch");
    ProcessWindow window(process, devices);
    window.resize(420, 500);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    auto* spin = window.findChild<QDoubleSpinBox*>(QStringLiteral("midtone"));
    REQUIRE(spin != nullptr);
    // A button another test left held would keep the pointer captured, and no field would see
    // it enter.
    for (const Qt::MouseButton button : {Qt::LeftButton, Qt::RightButton, Qt::MiddleButton}) {
        if (QGuiApplication::mouseButtons().testFlag(button)) {
            QTest::mouseRelease(&window, button, Qt::NoModifier, QPoint(1, 1));
        }
    }
    const QPoint start = QCursor::pos();
    // From elsewhere in the window, so that the pointer enters the field.
    QTest::mouseMove(&window, QPoint(1, 1));
    QTest::mouseMove(spin, spin->rect().center());
    CHECK(wait_until(
        [&] { return window.explanation()->text().startsWith(QStringLiteral("Midtone:")); },
        std::chrono::seconds(5)));
    // Where it was, so that it is not over a panel of the windows the next test opens.
    QCursor::setPos(start);
}

TEST_CASE("process window: problems from the engine are shown and disable Apply",
          "[app][process_window]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 1));
    ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("midtone_stretch"), devices);
    window.show();
    window.set_active_session(session.get());
    CHECK(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->isHidden());

    window.form().fold_all_sections(false);
    window.findChild<QDoubleSpinBox*>(QStringLiteral("black_point"))->setValue(0.5);
    window.findChild<QDoubleSpinBox*>(QStringLiteral("white_point"))->setValue(0.4);
    CHECK_FALSE(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->isVisible());
    CHECK_THAT(window.problem_label()->text().toStdString(),
               Catch::Matchers::ContainsSubstring(
                   "The black point (0.5) must be below the white point (0.4)."));

    window.reset_button()->click();
    CHECK(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->isHidden());
}

TEST_CASE("process window: the target follows the active image unless pinned",
          "[app][process_window]") {
    SessionEnvironment environment;
    const starbench::Image first_image = starbench::app::test::linear_image(40, 30, 1);
    auto first = environment.session(first_image, QStringLiteral("/data/first.fits"));
    const starbench::Image second_image = starbench::app::test::linear_image(40, 30, 3);
    auto second = environment.session(second_image, QStringLiteral("/data/second.xisf"));
    ComputeDevices devices;
    const auto& process = starbench::app::test::process("auto_stretch");
    ProcessWindow window(process, devices);
    window.show();
    starbench::app::TargetLine& line = *window.target_line();
    QToolButton& pin = *window.pin_button();
    // The pin lies at the right end of the target line.
    REQUIRE(line.isAncestorOf(&pin));

    // No image: the line says so, Apply cannot be used, and there is nothing to pin.
    CHECK(window.target() == nullptr);
    CHECK_FALSE(window.apply_button()->isEnabled());
    CHECK(window.apply_button()->text() == QStringLiteral("Apply"));
    CHECK(line.text() == QStringLiteral("Target: no image is open"));
    CHECK(line.note().isEmpty());
    CHECK_FALSE(pin.isEnabled());
    window.set_pinned(true);
    CHECK_FALSE(window.pinned());

    window.set_active_session(first.get());
    CHECK(window.target() == first.get());
    CHECK(line.text() == QStringLiteral("Target: first"));
    CHECK(line.note() == QStringLiteral("follows the active image"));
    CHECK(line.toolTip().contains(QStringLiteral("/data/first.fits")));
    CHECK(window.apply_button()->text() == QStringLiteral("Apply"));
    CHECK(window.apply_button()->toolTip().startsWith(QStringLiteral("Apply to first\n")));
    CHECK(pin.isEnabled());
    CHECK(pin.toolTip().contains(QStringLiteral("first")));
    window.set_active_session(second.get());
    CHECK(window.target() == second.get());
    CHECK(line.text() == QStringLiteral("Target: second"));

    // Pinned: the target stays while the active image changes, and the line says so.
    pin.click();
    CHECK(window.pinned());
    CHECK(pin.isChecked());
    CHECK(line.text() == QStringLiteral("Target: second · pinned"));
    CHECK(line.note().isEmpty());
    CHECK(pin.toolTip().startsWith(QStringLiteral("Pinned to second")));
    window.set_active_session(first.get());
    CHECK(window.target() == second.get());
    CHECK(line.text() == QStringLiteral("Target: second · pinned"));

    // The preview is shown on the pinned image, not on the active one.
    window.set_preview(true);
    CHECK(second->preview_owner() == &window);
    CHECK(first->preview_owner() == nullptr);

    // Applying acts on the pinned image.
    window.apply();
    REQUIRE(
        wait_until([&] { return !second->busy() && second->document().history().size() == 1; }));
    CHECK(starbench::test::identical(
        *second->image(),
        starbench::app::test::applied(second_image, process, process.default_parameters())));
    CHECK(first->document().history().empty());
    CHECK(window.target() == second.get());

    // Unpinned: it follows the active image again, and so does the preview.
    pin.click();
    CHECK_FALSE(window.pinned());
    CHECK(window.target() == first.get());
    CHECK(line.text() == QStringLiteral("Target: first"));
    CHECK(line.note() == QStringLiteral("follows the active image"));
    if (window.preview_on()) {
        CHECK(first->preview_owner() == &window);
    }
    CHECK(second->preview_owner() == nullptr);

    // Closing the pinned image releases the pin, and the window says so.
    window.set_pinned(true);
    window.set_active_session(second.get());
    CHECK(window.target() == first.get());
    first.reset();
    CHECK_FALSE(window.pinned());
    CHECK_FALSE(pin.isChecked());
    CHECK(window.target() == second.get());
    CHECK(line.text() == QStringLiteral("Target: second"));
    CHECK(line.note() == QStringLiteral("follows the active image"));
    CHECK(window.message_label()->text().contains(QStringLiteral("pinned image was closed")));
}

TEST_CASE("process window: the target line names the layer, the mask and the selection",
          "[app][process_window]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 3),
                                       QStringLiteral("/data/M31.fits"));
    ComputeDevices devices;
    ProcessWindow blur(starbench::app::test::process("gaussian_blur"), devices);
    ProcessWindow crop(starbench::app::test::process("crop"), devices);
    ProcessWindow stars(starbench::app::test::process("star_selection"), devices);
    // The selection on the image, not a new mask image, which leaves the target as it is.
    stars.set_new_image(false);
    for (ProcessWindow* window : {&blur, &crop, &stars}) {
        window->show();
        window->set_active_session(session.get());
    }
    const auto line = [](const ProcessWindow& window) { return window.target_line()->text(); };
    // One layer: the image alone.
    CHECK(line(blur) == QStringLiteral("Target: M31"));
    CHECK(line(crop) == QStringLiteral("Target: M31"));
    CHECK(line(stars) == QStringLiteral("Target: M31"));
    CHECK(stars.apply_button()->text() == QStringLiteral("Select"));
    CHECK(stars.apply_button()->toolTip().startsWith(QStringLiteral("Select in M31\n")));

    // A second layer: the layer the process acts on, in the chooser of the line; a process that
    // changes the size acts on all layers, one that makes a selection reads the composite.
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    const LayerId layer = session->document().active_layer();
    const QString name = to_qstring(session->document().layer(layer).name());
    CHECK(line(blur) == QStringLiteral("Target: M31 › ") + name);
    CHECK(blur.apply_button()->text() == QStringLiteral("Apply"));
    CHECK(blur.apply_button()->toolTip().startsWith(QStringLiteral("Apply to M31 › ") + name));
    CHECK(line(crop) == QStringLiteral("Target: M31 › All layers (2)"));
    CHECK(line(stars) == QStringLiteral("Target: M31 › composite"));

    // The layer's mask, chosen in the layers panel.
    run(*session, [&](QObject* owner) { return session->add_layer_mask(owner, layer, false); });
    REQUIRE(session->set_active_layer(nullptr, layer, true));
    CHECK(line(blur) == QStringLiteral("Target: M31 › ") + name + QStringLiteral(" › mask"));

    // Through the selection, also pinned.
    run(*session, [&](QObject* owner) {
        return session->select_shape(owner, starbench::SelectionShape::rectangle(0, 0, 10, 10), 0.0,
                                     starbench::SelectionCombination::replace);
    });
    const QString through =
        QStringLiteral("M31 › ") + name + QStringLiteral(" › mask through the selection");
    CHECK(line(blur) == QStringLiteral("Target: ") + through);
    CHECK(blur.apply_button()->toolTip().startsWith(QStringLiteral("Apply to ") + through));
    blur.set_pinned(true);
    CHECK(line(blur) == QStringLiteral("Target: ") + through + QStringLiteral(" · pinned"));
    CHECK(blur.apply_button()->text() == QStringLiteral("Apply"));
    // A process that changes the size is not limited by the selection.
    CHECK(line(crop) == QStringLiteral("Target: M31 › All layers (2)"));
    CHECK(
        crop.apply_button()->toolTip().startsWith(QStringLiteral("Apply to M31 › all 2 layers\n")));
}

TEST_CASE("process window: the target line chooses the active layer or all layers",
          "[app][process_window][all_layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 3),
                                       QStringLiteral("/data/M31.fits"));
    ComputeDevices devices;
    ProcessWindow blur(starbench::app::test::process("gaussian_blur"), devices);
    ProcessWindow crop(starbench::app::test::process("crop"), devices);
    ProcessWindow stars(starbench::app::test::process("star_selection"), devices);
    ProcessWindow header(starbench::app::test::process("image_header"), devices);
    stars.set_new_image(false);
    for (ProcessWindow* window : {&blur, &crop, &stars, &header}) {
        window->show();
        window->set_active_session(session.get());
    }
    const auto line = [](const ProcessWindow& window) { return window.target_line()->text(); };
    // One pixel layer: no chooser.
    CHECK(blur.layer_chooser()->isHidden());
    CHECK_FALSE(blur.set_all_layers(true));
    CHECK_FALSE(blur.all_layers());
    const int height = blur.target_line()->height();

    // Two: the active layer or all layers, the active layer first.
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    const LayerId layer = session->document().active_layer();
    const QString name = to_qstring(session->document().layer(layer).name());
    QComboBox* chooser = blur.layer_chooser();
    CHECK(chooser->isVisible());
    CHECK(chooser->isEnabled());
    REQUIRE(chooser->count() == 2);
    CHECK(chooser->itemText(0) == name);
    CHECK(chooser->itemText(1) == QStringLiteral("All layers (2)"));
    CHECK(chooser->currentIndex() == 0);
    CHECK_FALSE(blur.all_layers());
    CHECK(line(blur) == QStringLiteral("Target: M31 › ") + name);
    CHECK(blur.apply_button()->toolTip().startsWith(QStringLiteral("Apply to M31 › ") + name));
    // The line keeps its height with the chooser.
    CHECK(blur.target_line()->height() == height);

    // Chosen in the line.
    chooser->setCurrentIndex(1);
    emit chooser->activated(1);
    CHECK(blur.all_layers());
    CHECK(line(blur) == QStringLiteral("Target: M31 › All layers (2)"));
    CHECK(blur.apply_button()->toolTip().startsWith(QStringLiteral("Apply to M31 › all 2 layers")));
    CHECK(blur.problem_label()->isHidden());

    // Where all layers make no sense, the chooser names what the process acts on, disabled, and
    // its tip says why.
    const auto disabled = [&](const ProcessWindow& window, const QString& text,
                              const QString& reason) {
        INFO(window.process().declaration().identifier);
        QComboBox* box = window.layer_chooser();
        CHECK(box->isVisible());
        CHECK_FALSE(box->isEnabled());
        CHECK(box->currentText() == text);
        CHECK(box->toolTip().contains(reason));
        CHECK_FALSE(window.all_layers());
    };
    disabled(crop, QStringLiteral("All layers (2)"), QStringLiteral("changes the size"));
    CHECK(line(crop) == QStringLiteral("Target: M31 › All layers (2)"));
    CHECK(crop.apply_button()->toolTip().startsWith(QStringLiteral("Apply to M31 › all 2 layers")));
    CHECK_FALSE(crop.set_all_layers(true));
    disabled(stars, QStringLiteral("composite"), QStringLiteral("makes a selection"));
    CHECK(line(stars) == QStringLiteral("Target: M31 › composite"));
    disabled(header, QStringLiteral("header"), QStringLiteral("changes only the header"));

    // Through the selection.
    run(*session, [&](QObject* owner) {
        return session->select_shape(owner, starbench::SelectionShape::rectangle(0, 0, 10, 10), 0.0,
                                     starbench::SelectionCombination::replace);
    });
    CHECK(blur.apply_button()->toolTip().startsWith(
        QStringLiteral("Apply to M31 › all 2 layers through the selection")));
    CHECK(line(blur) == QStringLiteral("Target: M31 › All layers (2) through the selection"));

    // Edit Mask: all layers fall back to the layer, and the chooser says why.
    run(*session, [&](QObject* owner) { return session->add_layer_mask(owner, layer, false); });
    REQUIRE(session->set_active_layer(nullptr, layer, true));
    disabled(blur, name + QStringLiteral(" › mask"), QStringLiteral("Edit Mask"));
    REQUIRE(session->set_active_layer(nullptr, layer, false));
    CHECK(blur.layer_chooser()->isEnabled());
    CHECK_FALSE(blur.all_layers());

    // Another image: the choice was for the image before.
    CHECK(blur.set_all_layers(true));
    auto other = environment.session(starbench::app::test::linear_image(40, 30, 3),
                                     QStringLiteral("/data/M33.fits"));
    blur.set_active_session(other.get());
    CHECK(blur.layer_chooser()->isHidden());
    CHECK(line(blur) == QStringLiteral("Target: M33"));
    blur.set_active_session(session.get());
    CHECK_FALSE(blur.all_layers());
    CHECK(blur.layer_chooser()->currentIndex() == 0);

    // Loading a process icon's settings: the window acts on the active layer.
    CHECK(blur.set_all_layers(true));
    starbench::app::ProcessIconWorkspace::load_into(blur, blur.keep_button()->icon());
    CHECK_FALSE(blur.all_layers());
}

TEST_CASE("process window: all layers are previewed and applied as one step",
          "[app][process_window][all_layers]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 3),
                                       QStringLiteral("/data/M31.fits"));
    // A copy of the image above it, at half opacity: both layers show.
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    const LayerId top = session->document().active_layer();
    run(*session, [&](QObject* owner) { return session->set_layer_opacity(owner, top, 0.5); });
    const starbench::Process& process = starbench::app::test::process("auto_stretch");
    ComputeDevices devices;
    ProcessWindow window(process, devices);
    window.show();
    window.set_active_session(session.get());
    REQUIRE(window.set_all_layers(true));
    const starbench::Document before = session->document();
    starbench::Document expected = before;
    expected.apply_to_all_layers(process, window.form().parameters());

    // The preview shows the composite with every layer processed.
    window.set_preview(true);
    REQUIRE(
        wait_until([&] { return session->shown().preview_result && !session->preview_busy(); }));
    const std::shared_ptr<const starbench::Image> preview = session->shown().image;
    REQUIRE(preview != nullptr);
    CHECK_FALSE(starbench::test::identical(*preview, *session->image()));

    // Apply: one step, every layer as the engine computes it, the image as the preview showed it.
    const std::size_t steps = session->document().history().size();
    window.apply();
    REQUIRE(wait_until(
        [&] { return !session->busy() && session->document().history().size() == steps + 1; }));
    const starbench::Document& now = session->document();
    CHECK_THAT(now.history().back().description,
               Catch::Matchers::StartsWith("Auto Stretch on all 2 layers"));
    for (const LayerId id : now.pixel_layers()) {
        CHECK(starbench::test::identical(*now.layer(id).pixels(), *expected.layer(id).pixels()));
    }
    CHECK(starbench::test::identical(*session->image(), *preview));
    // One undo takes it back.
    REQUIRE(session->undo(nullptr));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    for (const LayerId id : session->document().pixel_layers()) {
        CHECK(starbench::test::identical(*session->document().layer(id).pixels(),
                                         *before.layer(id).pixels()));
    }
}

TEST_CASE("process window: a process that always acts on every layer says so and offers no choice",
          "[app][process_window][all_layers][colour_profile]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 3),
                                       QStringLiteral("/data/M31.fits"));
    ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("convert_to_srgb"), devices);
    window.show();
    window.set_active_session(session.get());
    // One layer: the image alone, also with a selection.
    CHECK(window.target_line()->text() == QStringLiteral("Target: M31"));
    CHECK(window.layer_chooser()->isHidden());
    run(*session, [&](QObject* owner) {
        return session->select_shape(owner, starbench::SelectionShape::rectangle(0, 0, 10, 10), 0.0,
                                     starbench::SelectionCombination::replace);
    });
    CHECK(window.target_line()->text() == QStringLiteral("Target: M31"));
    CHECK(window.apply_button()->toolTip().startsWith(QStringLiteral("Apply to M31\n")));
    // With an adjustment layer, which is active, the line names no single layer.
    const auto& invert = starbench::app::test::process("invert");
    const LayerId base = session->document().active_layer();
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, invert, invert.default_parameters());
    });
    CHECK(window.target_line()->text() == QStringLiteral("Target: M31 (all layers)"));
    CHECK(window.apply_button()->isEnabled());

    // Two: all of them, whichever is active, without a choice.
    REQUIRE(session->set_active_layer(nullptr, base, false));
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    const LayerId layer = session->document().active_layer();
    const QComboBox* chooser = window.layer_chooser();
    CHECK(chooser->isVisible());
    CHECK_FALSE(chooser->isEnabled());
    CHECK(chooser->count() == 1);
    CHECK(chooser->currentText() == QStringLiteral("All layers (2)"));
    CHECK(chooser->toolTip().contains(QStringLiteral("always acts on every layer")));
    CHECK(chooser->toolTip().contains(QStringLiteral("selection")));
    CHECK(window.target_line()->text() == QStringLiteral("Target: M31 › All layers (2)"));
    CHECK(window.apply_button()->toolTip().startsWith(
        QStringLiteral("Apply to M31 › all 2 layers\n")));
    CHECK_FALSE(window.set_all_layers(true));

    // Edit Mask is in the way, and the window says why.
    run(*session, [&](QObject* owner) { return session->add_layer_mask(owner, layer, false); });
    REQUIRE(session->set_active_layer(nullptr, layer, true));
    CHECK_FALSE(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->isVisible());
    CHECK(window.problem_label()->text().contains(QStringLiteral("never on a mask")));
    CHECK(chooser->toolTip().contains(QStringLiteral("Edit Mask")));
    CHECK(chooser->currentText() == QStringLiteral("All layers (2)"));
    window.set_preview(true);
    CHECK(session->shown().preview_failed);
    CHECK_FALSE(session->apply(&window, window.process(), window.form().parameters(),
                               ComputeDevices::cpu()));
    REQUIRE(session->set_active_layer(nullptr, layer, false));
    CHECK(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->isHidden());
}

TEST_CASE("process window: the preview of Convert to sRGB is what Apply gives",
          "[app][process_window][all_layers][colour_profile]") {
    SessionEnvironment environment;
    const auto picture = [](unsigned seed) {
        starbench::Image image = starbench::app::test::linear_image(40, 30, 3, seed);
        for (std::size_t c = 0; c < 3; ++c) {
            for (float& sample : image.plane(c)) {
                sample = 0.35F + 0.5F * sample + 0.2F * static_cast<float>(c);
            }
        }
        return image;
    };
    starbench::Image image = picture(1);
    image.metadata().icc_profile = starbench::test::profile_bytes(starbench::test::display_p3());
    auto session = environment.session(std::move(image), QStringLiteral("/data/M31.xisf"));
    // Three layers: one translucent above the image, and a hidden one, with a selection.
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    const LayerId middle = session->document().active_layer();
    // Other colours than below it: converting the layers and then mixing them gives another
    // picture than converting the mixture.
    const starbench::Process& invert = starbench::app::test::process("invert");
    run(*session, [&](QObject* owner) {
        return session->apply(owner, invert, invert.default_parameters(), ComputeDevices::cpu());
    });
    run(*session, [&](QObject* owner) { return session->set_layer_opacity(owner, middle, 0.25); });
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    const LayerId hidden = session->document().active_layer();
    run(*session, [&](QObject* owner) { return session->set_layer_visible(owner, hidden, false); });
    run(*session, [&](QObject* owner) {
        return session->select_shape(owner, starbench::SelectionShape::rectangle(0, 0, 10, 10), 0.0,
                                     starbench::SelectionCombination::replace);
    });
    const starbench::Process& process = starbench::app::test::process("convert_to_srgb");
    ComputeDevices devices;
    ProcessWindow window(process, devices);
    window.show();
    window.set_active_session(session.get());
    const starbench::Document before = session->document();
    const std::shared_ptr<const starbench::Image> image_before = session->image();
    starbench::Document expected = before;
    expected.apply(process, window.form().parameters());

    window.set_preview(true);
    REQUIRE(
        wait_until([&] { return session->shown().preview_result && !session->preview_busy(); }));
    // The view does not say that the preview went through the selection.
    const starbench::app::ImageView view(*session);
    CHECK(view.preview_mark_text() == QStringLiteral("Preview: not applied"));
    const std::shared_ptr<const starbench::Image> preview = session->shown().image;
    REQUIRE(preview != nullptr);
    CHECK_FALSE(starbench::test::identical(*preview, *session->image()));
    const starbench::Image composite = expected.flattened_image();
    starbench::Image mixed = *image_before;
    mixed.metadata().icc_profile = before.metadata().icc_profile;
    process.apply(mixed, window.form().parameters());
    float apart = 0.0F;
    for (std::size_t i = 0; i < mixed.samples().size(); ++i) {
        apart = std::max(apart, std::abs(mixed.samples()[i] - composite.samples()[i]));
    }
    CHECK(apart > 0.001F);
    CHECK(std::equal(preview->samples().begin(), preview->samples().end(),
                     composite.samples().begin(), composite.samples().end()));

    const std::size_t steps = session->document().history().size();
    window.apply();
    REQUIRE(wait_until(
        [&] { return !session->busy() && session->document().history().size() == steps + 1; }));
    const starbench::Document& now = session->document();
    CHECK(now.history().back().description == "Convert to sRGB on all 3 layers");
    REQUIRE(now.pixel_layers().size() == 3);
    for (const LayerId id : now.pixel_layers()) {
        CHECK(starbench::test::identical(*now.layer(id).pixels(), *expected.layer(id).pixels()));
        CHECK_FALSE(
            starbench::test::identical(*now.layer(id).pixels(), *before.layer(id).pixels()));
    }
    // The step took the finished preview over rather than compute it again.
    CHECK(session->image() == preview);
    CHECK(now.selection().has_value());
    REQUIRE(session->undo(nullptr));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(starbench::test::identical(*session->image(), *image_before));
}

TEST_CASE("process window: a process that acts on every layer needs no layer to act on",
          "[app][process_window][all_layers][colour_profile]") {
    // An adjustment layer is active, with no pixel layer below it: a process that acts on one
    // layer has nothing to act on there, and this one has.
    SessionEnvironment environment;
    starbench::Image image = starbench::app::test::linear_image(40, 30, 3);
    image.metadata().icc_profile = starbench::test::profile_bytes(starbench::test::display_p3());
    auto session = environment.session(std::move(image), QStringLiteral("/data/M31.xisf"));
    const auto& invert = starbench::app::test::process("invert");
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, invert, invert.default_parameters());
    });
    const LayerId adjustment = session->document().active_layer();
    run(*session,
        [&](QObject* owner) { return session->move_layer(owner, adjustment, LayerId{}, 0); });
    REQUIRE(session->document().active_layer() == adjustment);
    REQUIRE_FALSE(starbench::app::no_target_reason(session->document()).isEmpty());

    ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("convert_to_srgb"), devices);
    window.show();
    window.set_active_session(session.get());
    CHECK(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->isHidden());
    window.set_preview(true);
    REQUIRE(
        wait_until([&] { return session->shown().preview_result && !session->preview_busy(); }));
    const std::shared_ptr<const starbench::Image> preview = session->shown().image;
    REQUIRE(preview != nullptr);
    CHECK_FALSE(starbench::test::identical(*preview, *session->image()));

    const std::size_t steps = session->document().history().size();
    const std::size_t entries = environment.log.entries().size();
    window.apply();
    REQUIRE(wait_until(
        [&] { return !session->busy() && session->document().history().size() == steps + 1; }));
    CHECK(starbench::test::identical(*session->image(), *preview));
    // The console names the image, not a layer.
    REQUIRE(environment.log.entries().size() > entries);
    for (std::size_t i = entries; i < environment.log.entries().size(); ++i) {
        CHECK_FALSE(environment.log.entries()[i].text.contains(QStringLiteral("›")));
    }
}

TEST_CASE("process window: a preview refused for Edit Mask comes back with the pixels",
          "[app][process_window][colour_profile]") {
    SessionEnvironment environment;
    starbench::Image image = starbench::app::test::linear_image(40, 30, 3);
    image.metadata().icc_profile = starbench::test::profile_bytes(starbench::test::display_p3());
    auto session = environment.session(std::move(image), QStringLiteral("/data/M31.xisf"));
    const LayerId layer = session->document().active_layer();
    run(*session, [&](QObject* owner) { return session->add_layer_mask(owner, layer, false); });
    ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("convert_to_srgb"), devices);
    window.show();
    window.set_active_session(session.get());
    const auto choose = [&](bool mask) {
        REQUIRE(session->set_active_layer(nullptr, layer, mask));
    };
    const auto previewed = [&] {
        return session->shown().preview_result && !session->shown().preview_failed &&
               !session->preview_busy();
    };
    const auto refused = [&] {
        return session->shown().preview_failed && !session->preview_busy() &&
               session->shown().preview_problem.contains(QStringLiteral("never on a mask"));
    };
    SECTION("switched on with the pixels chosen") {
        choose(false);
        window.set_preview(true);
        REQUIRE(wait_until(previewed));
        choose(true);
        CHECK(wait_until(refused));
        choose(false);
        CHECK(wait_until(previewed));
    }
    SECTION("switched on with the mask chosen") {
        choose(true);
        window.set_preview(true);
        CHECK(wait_until(refused));
        choose(false);
        CHECK(wait_until(previewed));
    }
}

TEST_CASE("process window: a step on every layer that fails says nothing of the layers undone",
          "[app][process_window][all_layers][colour_profile]") {
    // Keep takes the layer below and refuses the one above it, whose red lies above 1 in sRGB.
    SessionEnvironment environment;
    starbench::Image image(40, 30, 3);
    for (const std::size_t c : {std::size_t{1}, std::size_t{2}}) {
        std::fill(image.plane(c).begin(), image.plane(c).end(), 0.5F);
    }
    image.metadata().icc_profile = starbench::test::profile_bytes(starbench::test::display_p3());
    auto session = environment.session(std::move(image), QStringLiteral("/data/M31.xisf"));
    run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    const auto& invert = starbench::app::test::process("invert");
    run(*session, [&](QObject* owner) {
        return session->apply(owner, invert, invert.default_parameters(), ComputeDevices::cpu());
    });
    const auto& convert = starbench::app::test::process("convert_to_srgb");
    // A flux calibration, which the step removes.
    const auto& header = starbench::app::test::process("image_header");
    auto edits = header.default_parameters();
    edits.set("edits", "set PHOTZP = -20.5");
    run(*session, [&](QObject* owner) {
        return session->apply(owner, header, edits, ComputeDevices::cpu());
    });
    const auto said = [&](const char* choice) {
        auto parameters = convert.default_parameters();
        parameters.set("outside_colours", choice);
        const std::size_t before = environment.log.entries().size();
        run(*session, [&](QObject* owner) {
            return session->apply(owner, convert, parameters, ComputeDevices::cpu());
        });
        QStringList lines;
        for (std::size_t i = before; i < environment.log.entries().size(); ++i) {
            lines << environment.log.entries()[i].text;
        }
        return lines.join(QLatin1Char('\n'));
    };
    const std::size_t steps = session->document().history().size();
    const QString failed = said("keep");
    CHECK(session->document().history().size() == steps);
    CHECK(failed.contains(QStringLiteral("Desaturate")));
    CHECK_FALSE(failed.contains(QStringLiteral("converted from")));
    CHECK_FALSE(failed.contains(QStringLiteral("flux calibration")));
    // The step that does what it says tells all of it.
    const QString done = said("desaturate");
    CHECK(session->document().history().size() == steps + 1);
    CHECK(done.count(QStringLiteral("converted from")) == 2);
    CHECK(done.contains(QStringLiteral("flux calibration")));
}

TEST_CASE("process window: bound to an adjustment layer, the target line says so",
          "[app][process_window]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 3),
                                       QStringLiteral("/data/M31.fits"));
    const auto& process = starbench::app::test::process("midtone_stretch");
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, process, process.default_parameters(),
                                             QStringLiteral("Stretch"));
    });
    const LayerId layer = session->document().active_layer();
    ComputeDevices devices;
    ProcessWindow window(process, devices);
    window.show();
    window.set_active_session(session.get());
    window.bind_to_adjustment_layer(*session, layer);
    CHECK(window.pin_button()->isHidden());
    CHECK(window.apply_button()->isHidden());
    CHECK(window.target_line()->isVisible());
    CHECK(window.target_line()->text() == QStringLiteral("Bound to M31 › Stretch"));
    CHECK(window.target_line()->note() == QStringLiteral("adjustment layer, acts at once"));
    // Pinning means nothing to it.
    window.set_pinned(true);
    CHECK_FALSE(window.pinned());
    CHECK(window.target_line()->text() == QStringLiteral("Bound to M31 › Stretch"));
}

TEST_CASE("process window: numbers and sliders stand in columns, digits at the right",
          "[app][process_window]") {
    ComputeDevices devices;
    for (const starbench::Process* process : starbench::all_processes()) {
        INFO("process " << process->declaration().identifier);
        ProcessWindow window(*process, devices);
        window.form().fold_all_sections(false);
        window.resize(window.sizeHint());
        window.show();
        QApplication::processEvents();
        const Rows rows = rows_of(window);
        const auto left = [&](const QWidget* widget) {
            return widget->mapTo(&window, QPoint(0, 0)).x();
        };
        for (std::size_t i = 0; i < rows.fields.size(); ++i) {
            const QWidget* field = rows.fields[i];
            const QWidget* slider = rows.sliders[i];
            INFO("parameter " << field->objectName().toStdString());
            // Every number field where the first one is, as wide; every slider where the first
            // one is, after the numbers.
            // The scale table has a pair of columns for each group of eight.
            const std::size_t first = window.form().multiscale_editor() ? i - i % 8 : 0;
            CHECK(left(field) == left(rows.fields[first]));
            CHECK(field->width() == rows.fields[first]->width());
            CHECK(left(slider) == left(rows.sliders[first]));
            CHECK(left(slider) > left(field) + field->width());
            const auto* spin = qobject_cast<const QAbstractSpinBox*>(field);
            REQUIRE(spin != nullptr);
            CHECK((spin->alignment() & Qt::AlignRight) != 0);
            // The field is as wide as the widest that any field of the window asks for.
            CHECK(field->width() >= field->sizeHint().width());
        }
        // Check boxes and choices start at the column of the numbers.
        for (const QWidget* other : rows.others) {
            INFO("control " << other->objectName().toStdString());
            if (!rows.fields.empty()) {
                const QWidget* first =
                    window.form().multiscale_editor() ? rows.others.front() : rows.fields.front();
                CHECK(left(other) == left(first));
            }
        }
    }
}

TEST_CASE("process window: the preview indicator shares the visibility of the preview switch",
          "[app][process_window]") {
    ComputeDevices devices;
    const auto check = [&devices](const char* name, bool hidden) {
        CAPTURE(name);
        ProcessWindow window(starbench::app::test::process(name), devices);
        CHECK(window.preview_box()->isHidden() == hidden);
        CHECK(window.busy_indicator()->isHidden() == hidden);
    };
    check("field_match", true);
    check("sky_grid_reprojection", true);
    check("image_header", true);
    check("midtone_stretch", false);
}

TEST_CASE("process window: no window is wider than its former command row asked",
          "[app][process_window]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 3),
                                       QStringLiteral("/data/M31.fits"));
    ComputeDevices devices;
    for (const starbench::Process* process : starbench::all_processes()) {
        INFO("process " << process->declaration().identifier);
        ProcessWindow window(*process, devices);
        window.show();
        QApplication::processEvents();
        // What the window holds besides its bottom lines: the settings, and the lines of
        // problems and messages (a bridge whose program is missing says so).
        int settings = window.form().sizeHint().width();
        for (const QWidget* line : {static_cast<QWidget*>(window.problem_label()),
                                    static_cast<QWidget*>(window.message_label())}) {
            if (!line->isHidden()) {
                settings = std::max(settings, line->sizeHint().width());
            }
        }
        settings += 2 * starbench::app::form_layout::margin;
        // As it opens without an image, and with one.
        CHECK(window.sizeHint().width() <=
              std::max(settings, former_command_row_width(QStringLiteral("Apply: no image is "
                                                                         "open"))));
        window.set_active_session(session.get());
        QApplication::processEvents();
        const QString former_apply = process->declaration().makes_selection
                                         ? QStringLiteral("Select in M31")
                                         : QStringLiteral("Apply to M31");
        CHECK(window.sizeHint().width() <=
              std::max(settings, former_command_row_width(former_apply)));
    }
}

TEST_CASE("process window: the keyboard focus explains nothing", "[app][process_window]") {
    ComputeDevices devices;
    const auto& process = starbench::app::test::process("midtone_stretch");
    ProcessWindow window(process, devices);
    window.form().fold_all_sections(false);
    window.show();
    window.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&window));
    auto* midtone = window.findChild<QDoubleSpinBox*>(QStringLiteral("midtone"));
    REQUIRE(midtone != nullptr);
    // Nothing under the pointer, wherever it was left: a tooltip belongs to the pointer.
    unhover(window.preview_box());
    midtone->setFocus(Qt::TabFocusReason);
    REQUIRE(midtone->hasFocus());
    CHECK(window.explanation()->text().isEmpty());
    hover(window.preview_box());
    CHECK(window.explanation()->text().startsWith(QStringLiteral("Preview:")));
    unhover(window.preview_box());
    CHECK(window.explanation()->text().isEmpty());
}

TEST_CASE("process window: one preview per image", "[app][process_window]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(64, 48, 3));
    ComputeDevices devices;
    ProcessWindow first(starbench::app::test::process("midtone_stretch"), devices);
    ProcessWindow second(starbench::app::test::process("auto_stretch"), devices);
    first.set_active_session(session.get());
    second.set_active_session(session.get());

    first.set_preview(true);
    CHECK(session->preview_owner() == &first);
    second.set_preview(true);
    CHECK(session->preview_owner() == &second);
    CHECK_FALSE(first.preview_on());
    CHECK(second.preview_on());
    REQUIRE(wait_until([&] { return session->shown().preview_result; }));
    CHECK_FALSE(second.busy_indicator()->busy());

    // Following another image moves the preview there.
    auto other = environment.session(starbench::app::test::linear_image(64, 48, 1));
    second.set_active_session(other.get());
    CHECK(session->preview_owner() == nullptr);
    CHECK(other->preview_owner() == &second);
    CHECK(second.preview_on());

    // Closing the window ends its preview.
    {
        ProcessWindow third(starbench::app::test::process("midtone_stretch"), devices);
        third.set_active_session(session.get());
        third.set_preview(true);
        CHECK(session->preview_owner() == &third);
    }
    CHECK(session->preview_owner() == nullptr);
    CHECK_FALSE(session->shown().preview);
}

TEST_CASE("process window: apply, and refusal while the image is busy", "[app][process_window]") {
    SessionEnvironment environment;
    const starbench::Image image = starbench::app::test::linear_image(300, 200, 3);
    auto session = environment.session(image);
    ComputeDevices devices;
    const auto& process = starbench::app::test::process("midtone_stretch");
    ProcessWindow window(process, devices);
    ProcessWindow other(starbench::app::test::process("auto_stretch"), devices);
    window.set_active_session(session.get());
    other.set_active_session(session.get());
    window.findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))->setValue(0.1);

    window.show();
    const int row_height = window.apply_button()->height();

    window.apply_button()->click();
    CHECK(session->busy());
    // While the step runs, the progress and Cancel take the place of the apply button, in a row
    // of the same height.
    CHECK(window.progress_bar()->isVisible());
    // The number beside the bar: empty until the step says how far it is.
    CHECK(window.percent_label()->isVisible());
    emit session->step_progress(&window, 0.428);
    CHECK(window.percent_label()->text() == QStringLiteral("42 %"));
    CHECK(window.cancel_button()->isVisible());
    CHECK(window.apply_button()->isHidden());
    CHECK(window.cancel_button()->height() == row_height);
    // Another window's step on the same image is refused with a message.
    other.apply();
    CHECK(other.message_label()->text().contains(QStringLiteral("is busy")));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Histogram Stretch applied")));
    CHECK(window.progress_bar()->isHidden());
    CHECK(window.cancel_button()->isHidden());
    CHECK(window.apply_button()->isVisible());

    starbench::ParameterSet parameters = process.default_parameters();
    parameters.set("midtone", 0.1);
    CHECK(starbench::test::identical(*session->image(),
                                     starbench::app::test::applied(image, process, parameters)));
}

TEST_CASE("process window: Gradient Removal says when its model may hold an object",
          "[app][process_window][gradient_removal]") {
    SessionEnvironment environment;
    ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("gradient_removal"), devices);
    window.show();

    // A nebula that fills the frame: below the line of the step, the warning with the figures
    // and what to try, as a problem; the image is corrected all the same.
    const starbench::Image filled = starbench::app::test::filled_nebula_image();
    auto session = environment.session(filled);
    window.set_active_session(session.get());
    window.apply_button()->click();
    REQUIRE(wait_until([&] { return !session->busy(); }));
    const QString text = window.message_label()->text();
    CHECK(text.startsWith(QStringLiteral("Gradient Removal applied")));
    CHECK(text.contains(QStringLiteral("\nThe background model may hold light of an object")));
    CHECK(text.contains(QRegularExpression(
        QStringLiteral("the darkest cells lie [0-9]+\\.[0-9] noise widths below it"))));
    // It points to the method of the same window that compares with a reference.
    CHECK(text.contains(QStringLiteral("try a lower degree or Method: By reference")));
    REQUIRE(window.method_box() != nullptr);
    CHECK(window.method_box()->itemText(2) == QStringLiteral("By reference"));
    CHECK(window.message_label()->palette().color(QPalette::WindowText) ==
          starbench::app::problem_colour());
    CHECK_FALSE(starbench::test::identical(*session->image(), filled));

    // A plain sky: the line of the step alone.
    const starbench::Image plain = starbench::app::test::linear_image(300, 200, 3);
    auto other = environment.session(plain);
    window.set_active_session(other.get());
    window.apply_button()->click();
    REQUIRE(wait_until([&] { return !other->busy(); }));
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Gradient Removal applied")));
    CHECK_FALSE(window.message_label()->text().contains(QStringLiteral("background model")));
    CHECK(window.message_label()->palette().color(QPalette::WindowText) !=
          starbench::app::problem_colour());
}

TEST_CASE("process window: Pixel Math says what its result holds outside 0 to 1",
          "[app][process_window][range]") {
    SessionEnvironment environment;
    ComputeDevices devices;
    devices.choose(std::nullopt);
    const auto& pixel_math = starbench::app::test::process("pixel_math");
    ProcessWindow window(pixel_math, devices);
    window.show();
    starbench::Image image(20, 10, 1);
    for (float& sample : image.samples()) {
        sample = 0.25F;
    }
    image.at(3, 4) = 0.75F;
    auto session = environment.session(image);
    window.set_active_session(session.get());
    const auto apply = [&](const char* text) {
        starbench::ParameterSet parameters = pixel_math.default_parameters();
        parameters.set("expression", std::string(text));
        window.form().set_parameters(parameters);
        window.apply_button()->click();
        REQUIRE(wait_until([&] { return !session->busy(); }));
        return window.message_label()->text();
    };
    // Above 1, and a sample without a value that the expression made: two sentences below the
    // line of the step, as a problem.
    const QString text = apply("v * 7 + 0 / (v - 0.75)");
    INFO(text.toStdString());
    CHECK(text.startsWith(QStringLiteral("Pixel Math applied")));
    CHECK(window.apply_button()->text() == QStringLiteral("Applied"));
    CHECK_FALSE(window.apply_button()->icon().isNull());
    CHECK(window.message_label()->symbol() == starbench::app::Icon::warning);
    CHECK(text.contains(QStringLiteral(
        "\nThe expression gave samples outside 0 to 1, counted over the whole image before any "
        "selection or mask: 199 sample(s) above 1 (the highest 1.75). Where the image takes them "
        "it keeps them; to keep the result within 0 to 1, write the expression inside "
        "clamp(..., 0, 1), or scale it down, as (...) / 2 does. The expression made 1 sample(s) "
        "without a value where the samples it names had values, which is often a mistake, such "
        "as a division by 0.")));
    CHECK(window.message_label()->palette().color(QPalette::WindowText) ==
          starbench::app::problem_colour());
    // Within 0 to 1: the line alone.
    const QString quiet = apply("v * 0.5");
    CHECK(quiet.startsWith(QStringLiteral("Pixel Math applied")));
    CHECK_FALSE(quiet.contains(QStringLiteral("outside 0 to 1")));
    CHECK(window.message_label()->palette().color(QPalette::WindowText) !=
          starbench::app::problem_colour());
}

TEST_CASE("process window: bound to a layer of Pixel Math, it says what the layer holds outside "
          "0 to 1",
          "[app][process_window][range]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 1));
    const auto& pixel_math = starbench::app::test::process("pixel_math");
    const auto with = [&](const char* text) {
        starbench::ParameterSet parameters = pixel_math.default_parameters();
        parameters.set("expression", std::string(text));
        return parameters;
    };
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, pixel_math, with("v"));
    });
    const LayerId layer = session->document().active_layer();
    ComputeDevices devices;
    devices.choose(std::nullopt);
    ProcessWindow window(pixel_math, devices);
    window.show();
    window.bind_to_adjustment_layer(*session, layer);
    window.set_settle_delay(60'000);
    window.form().set_parameters(with("v + 2"));
    window.settle();
    REQUIRE(wait_until([&] {
        return !session->busy() && !window.change_pending() &&
               window.message_label()->text().contains(QStringLiteral("outside 0 to 1"));
    }));
    INFO(window.message_label()->text().toStdString());
    CHECK(window.message_label()->text().startsWith(
        QStringLiteral("The expression gave samples outside 0 to 1, counted over the whole image "
                       "before any selection or mask: 1200 sample(s) above 1 (the highest "
                       "2.8)")));
    CHECK(window.message_label()->palette().color(QPalette::WindowText) ==
          starbench::app::problem_colour());
    // Settings that keep it within 0 to 1 take the message away.
    window.form().set_parameters(with("clamp(v + 2, 0, 1)"));
    window.settle();
    REQUIRE(wait_until([&] { return !session->busy() && !window.change_pending(); }));
    CHECK_FALSE(window.message_label()->text().contains(QStringLiteral("outside 0 to 1")));
}

TEST_CASE("process window: a bridge says what it limited before its tool saw the image",
          "[app][process_window][range][external]") {
    struct Fake {
        Fake() {
            starbench::set_external_tool_path("rc_astro",
                                              std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
        }
        ~Fake() { starbench::set_external_tool_path("rc_astro", {}); }
        Fake(const Fake&) = delete;
        Fake& operator=(const Fake&) = delete;
        Fake(Fake&&) = delete;
        Fake& operator=(Fake&&) = delete;
    } fake;
    SessionEnvironment environment;
    ComputeDevices devices;
    devices.choose(std::nullopt);
    ProcessWindow window(starbench::app::test::process("rc_astro_noise_reduction"), devices);
    window.show();
    starbench::Image image(64, 48, 3);
    for (float& sample : image.samples()) {
        sample = 0.25F;
    }
    image.at(1, 2, 0) = 45.6F;
    image.at(2, 2, 1) = 3.0F;
    image.at(3, 2, 2) = std::numeric_limits<float>::quiet_NaN();
    auto session = environment.session(image);
    window.set_active_session(session.get());
    window.apply_button()->click();
    REQUIRE(wait_until([&] { return !session->busy(); }));
    const QString text = window.message_label()->text();
    INFO(text.toStdString());
    CHECK(text.contains(QStringLiteral(
        "\nBefore RC-Astro saw the image, Starbench limited it to 0 to 1: 2 sample(s) above 1 (the "
        "highest 45.6) became 1; 1 sample(s) without a value became 0. What lay above 1 is lost "
        "to the result of RC-Astro. If those values matter, scale the image down before this "
        "step and back up after it, for instance with Pixel Math: v / 46 before, v * 46 "
        "after.")));
    CHECK(window.message_label()->palette().color(QPalette::WindowText) ==
          starbench::app::problem_colour());
}

TEST_CASE("process window: Halo Removal says below the step what it cautions",
          "[app][process_window][halo_removal]") {
    SessionEnvironment environment;
    ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("halo_removal"), devices);
    window.show();

    // The position is not set by default: the window asks for it, and cannot apply.
    const starbench::Image plain = starbench::app::test::linear_image(300, 200, 3);
    auto session = environment.session(plain);
    window.set_active_session(session.get());
    CHECK(window.problem_label()->isVisible());
    CHECK_THAT(window.problem_label()->text().toStdString(),
               Catch::Matchers::ContainsSubstring("Halo Removal needs the star's position"));
    CHECK_FALSE(window.apply_button()->isEnabled());

    // Near the top left corner of a plain sky: no star, and the reach crosses the edge; each on
    // a line of its own below the step, as a problem.
    starbench::ParameterSet parameters = window.form().parameters();
    parameters.set("x", 1.5);
    parameters.set("y", 1.5);
    window.form().set_parameters(parameters);
    REQUIRE(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->isHidden());
    window.apply_button()->click();
    REQUIRE(wait_until([&] { return !session->busy(); }));
    const QString text = window.message_label()->text();
    CHECK(text.startsWith(QStringLiteral("Halo Removal applied")));
    CHECK(text.contains(QStringLiteral("\nNo star stands out near the position")));
    CHECK(text.contains(QRegularExpression(
        QStringLiteral("\nThe reach of [0-9]+ pixels crosses the edge of the frame, 2 pixels"))));
    CHECK(window.message_label()->palette().color(QPalette::WindowText) ==
          starbench::app::problem_colour());
}

TEST_CASE("process window: the messages about samples outside 0 to 1 are in the program's "
          "language",
          "[app][process_window][range]") {
    using starbench::SampleRangeFindings;
    const auto findings = [](SampleRangeFindings::Kind kind, starbench::SampleRangeCount count) {
        SampleRangeFindings found;
        found.kind = kind;
        found.tool = kind == SampleRangeFindings::Kind::limited ? "StarNet2" : "";
        found.count = count;
        return ProcessWindow::sample_range_message(found);
    };
    const auto limited = [&](starbench::SampleRangeCount count) {
        return findings(SampleRangeFindings::Kind::limited, count);
    };
    const auto computed = [&](starbench::SampleRangeCount count) {
        return findings(SampleRangeFindings::Kind::computed, count);
    };
    // Nothing to say: nothing.
    CHECK(limited({}).isEmpty());
    CHECK(computed({}).isEmpty());

    // English, a whole message of each kind.
    CHECK(limited({.above = 1719, .highest = 45.6, .below = 1, .lowest = -0.02}) ==
          QStringLiteral("Before StarNet2 saw the image, Starbench limited it to 0 to 1: 1719 "
                         "sample(s) above 1 (the highest 45.6) became 1; 1 sample(s) below 0 (the "
                         "lowest -0.02) became 0. What lay above 1 or below 0 is lost to the "
                         "result of StarNet2. If those values matter, scale the image down before "
                         "this step and back up after it, for instance with Pixel Math: v / 46 "
                         "before, v * 46 after."));
    CHECK(computed({.above = 2, .highest = 3.5, .below = 1, .lowest = -0.5, .infinite = 1}) ==
          QStringLiteral(
              "The expression gave samples outside 0 to 1, counted over the whole image before "
              "any selection or mask: 2 sample(s) above 1 (the highest 3.5); 1 sample(s) below 0 "
              "(the lowest -0.5). Where the image takes them it keeps them; to keep the result "
              "within 0 to 1, write the expression inside clamp(..., 0, 1). Scaling it down, as "
              "(...) / 4 does, brings the samples above 1 within 0 to 1 but leaves those below 0 "
              "below it. The expression made 1 infinite sample(s) where the samples it names had "
              "values, which is often a mistake, such as a division by 0. if(finite(...), ..., "
              "0) puts 0 in place of an infinite value or none that the expression gives; a "
              "value too large for the image (beyond about 3.4e38) becomes infinite only when it "
              "is stored, which clamp(..., -1e38, 1e38) prevents."));
    // A count beyond what an int holds is shown in full.
    CHECK(computed({.above = 2'700'000'000, .highest = 2.0})
              .contains(QStringLiteral(": 2700000000 sample(s) above 1 (the highest 2).")));

    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    QCoreApplication::installTranslator(&german);
    struct Form {
        starbench::SampleRangeCount count;
        bool limiting;
        QString expected;
    };
    // Each part with 1 and 2, and with a count beyond an int.
    const std::vector<Form> forms{
        {{.above = 1, .highest = 3.0},
         true,
         QStringLiteral("1 Wert über 1 (der höchste: 3) wurde zu 1")},
        {{.above = 2, .highest = 3.0},
         true,
         QStringLiteral("2 Werte über 1 (der höchste: 3) wurden zu 1")},
        {{.below = 1, .lowest = -0.5},
         true,
         QStringLiteral("1 Wert unter 0 (der niedrigste: -0.5) wurde zu 0")},
        {{.below = 2, .lowest = -0.5},
         true,
         QStringLiteral("2 Werte unter 0 (der niedrigste: -0.5) wurden zu 0")},
        {{.infinite = 1}, true, QStringLiteral("1 unendlicher Wert wurde zu 1 oder 0")},
        {{.infinite = 2}, true, QStringLiteral("2 unendliche Werte wurden zu 1 oder 0")},
        {{.without_value = 1}, true, QStringLiteral("1 Wert ohne Inhalt wurde zu 0")},
        {{.without_value = 2}, true, QStringLiteral("2 Werte ohne Inhalt wurden zu 0")},
        {{.above = 1, .highest = 3.0}, false, QStringLiteral(": 1 Wert über 1 (der höchste: 3).")},
        {{.above = 2, .highest = 3.0}, false, QStringLiteral(": 2 Werte über 1 (der höchste: 3).")},
        {{.above = 2'700'000'001, .highest = 3.0},
         false,
         QStringLiteral(": 2700000001 Werte über 1 (der höchste: 3).")},
        {{.below = 1, .lowest = -0.5},
         false,
         QStringLiteral(": 1 Wert unter 0 (der niedrigste: -0.5).")},
        {{.below = 2, .lowest = -0.5},
         false,
         QStringLiteral(": 2 Werte unter 0 (der niedrigste: -0.5).")},
        {{.infinite = 1}, false, QStringLiteral("Der Ausdruck ergab 1 unendlichen Wert, wo")},
        {{.infinite = 2}, false, QStringLiteral("Der Ausdruck ergab 2 unendliche Werte, wo")},
        {{.without_value = 1}, false, QStringLiteral("Der Ausdruck ergab 1 Wert ohne Inhalt, wo")},
        {{.without_value = 2}, false, QStringLiteral("Der Ausdruck ergab 2 Werte ohne Inhalt, wo")},
    };
    std::vector<QString> translated;
    for (const Form& form : forms) {
        translated.push_back(form.limiting ? limited(form.count) : computed(form.count));
    }
    const QString whole_limited = limited({.above = 1, .highest = 3.0, .below = 2, .lowest = -0.5});
    const QString whole_computed = computed({.above = 1, .highest = 3.0, .without_value = 1});
    QCoreApplication::removeTranslator(&german);
    for (std::size_t i = 0; i < forms.size(); ++i) {
        CAPTURE(i, translated[i].toStdString());
        CHECK(translated[i].contains(forms[i].expected));
    }
    CHECK(whole_limited ==
          QStringLiteral("Bevor StarNet2 das Bild erhielt, hat Starbench es auf 0 bis 1 begrenzt: "
                         "1 Wert über 1 (der höchste: 3) wurde zu 1; 2 Werte unter 0 (der "
                         "niedrigste: -0.5) wurden zu 0. Was über 1 oder unter 0 lag, fehlt im "
                         "Ergebnis von StarNet2. Kommt es auf diese Werte an, skalieren Sie das "
                         "Bild vor diesem Schritt herunter und danach wieder hinauf, etwa mit "
                         "Pixel Math: v / 3 davor, v * 3 danach."));
    CHECK(whole_computed ==
          QStringLiteral(
              "Der Ausdruck ergab Werte außerhalb von 0 bis 1, gezählt über das ganze Bild vor "
              "einer Auswahl oder Maske: 1 Wert über 1 (der höchste: 3). Wo das Bild sie "
              "übernimmt, behält es sie; um das Ergebnis innerhalb von 0 bis 1 zu halten, "
              "schreiben Sie den Ausdruck in clamp(..., 0, 1), oder skalieren Sie ihn herunter, "
              "wie (...) / 3 es tut. Der Ausdruck ergab 1 Wert ohne Inhalt, wo die Werte, die er "
              "nennt, einen Inhalt hatten; das ist oft ein Fehler, etwa eine Division durch 0. "
              "if(finite(...), ..., 0) setzt 0 an die Stelle eines unendlichen Werts oder eines "
              "Werts ohne Inhalt, den der Ausdruck ergibt; ein Wert, der für das Bild zu groß "
              "ist (über etwa 3.4e38), wird erst beim Speichern unendlich, was clamp(..., -1e38, "
              "1e38) verhindert."));
}

TEST_CASE("process window: a GPU failure offers to run the step on the CPU",
          "[app][process_window]") {
    SessionEnvironment environment;
    const starbench::Image image = starbench::app::test::linear_image(60, 40, 1);
    auto session = environment.session(image);
    const auto before = session->image();
    ComputeDevices devices;
    // A device that does not exist fails like a broken one: with a GpuError.
    devices.choose(std::size_t{99});
    const auto& process = starbench::app::test::process("midtone_stretch");
    ProcessWindow window(process, devices);
    window.show();
    window.set_active_session(session.get());
    window.apply();
    QMessageBox* offer = nullptr;
    REQUIRE(wait_until([&] {
        offer = window.findChild<QMessageBox*>(QStringLiteral("offer_cpu"));
        return offer != nullptr;
    }));
    CHECK(session->image() == before);
    CHECK(window.message_label()->text().contains(QStringLiteral("failed on the GPU device")));
    CHECK(offer->text().contains(QStringLiteral("Run it on the CPU instead?")));
    QPushButton* cpu = nullptr;
    for (QAbstractButton* button : offer->buttons()) {
        if (button->text() == QStringLiteral("Run on the CPU")) {
            cpu = qobject_cast<QPushButton*>(button);
        }
    }
    REQUIRE(cpu != nullptr);
    cpu->click();
    REQUIRE(wait_until([&] { return session->image() != before && !session->busy(); }));
    CHECK(starbench::test::identical(
        *session->image(),
        starbench::app::test::applied(image, process, process.default_parameters())));
    CHECK(environment.log.entries().back().text.contains(QStringLiteral("on CPU")));
}

TEST_CASE("process window: a long name of the target never makes the window wider",
          "[app][process_window]") {
    SessionEnvironment environment;
    const QString long_name =
        QStringLiteral("Andromeda galaxy, the whole night, every frame stacked");
    const QString longer_name =
        QStringLiteral("Andromeda galaxy, the whole night of the twelfth of October, every frame "
                       "stacked, calibrated and aligned once more");
    auto long_session =
        environment.session(starbench::app::test::linear_image(40, 30, 1),
                            QStringLiteral("/data/") + long_name + QStringLiteral(".fits"));
    auto longer_session =
        environment.session(starbench::app::test::linear_image(40, 30, 1),
                            QStringLiteral("/data/") + longer_name + QStringLiteral(".fits"));
    ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("gaussian_blur"), devices);
    window.show();
    const int without = window.sizeHint().width();

    window.set_active_session(long_session.get());
    const int width = window.sizeHint().width();
    // The line holds the whole text, which its tooltip shows whole, with the file; the window
    // keeps the width it had without an image.
    starbench::app::TargetLine& line = *window.target_line();
    CHECK(line.text() == QStringLiteral("Target: ") + long_name);
    CHECK(line.toolTip().startsWith(line.text()));
    CHECK(line.toolTip().contains(long_session->file_path()));
    CHECK(width == without);

    window.set_active_session(longer_session.get());
    CHECK(line.text() == QStringLiteral("Target: ") + longer_name);
    CHECK(window.sizeHint().width() == width);
    // Where the window is narrower, the line is too, down to little more than "Target:", and the
    // pin stays at its right end inside the window.
    CHECK(line.minimumSizeHint().width() < line.fontMetrics().horizontalAdvance(long_name));
    window.resize(window.minimumSizeHint().width(), window.sizeHint().height());
    QApplication::processEvents();
    CHECK(line.width() < line.fontMetrics().horizontalAdvance(line.text()));
    CHECK(line.geometry().right() < window.width());
    const QWidget& pin = *window.pin_button();
    CHECK(pin.size() == pin.sizeHint());
    CHECK(pin.geometry().right() == line.width() - 1);
}

TEST_CASE("process window: Reset keeps the preview switched on", "[app][process_window]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(64, 48, 3));
    ComputeDevices devices;
    for (const char* identifier :
         {"generalised_hyperbolic_stretch", "midtone_stretch", "curves", "arcsinh_stretch",
          "saturation", "gaussian_blur", "dynamic_range_compression"}) {
        INFO(identifier);
        ProcessWindow window(starbench::app::test::process(identifier), devices);
        window.show();
        window.set_active_session(session.get());
        window.set_preview(true);
        REQUIRE(window.preview_on());
        REQUIRE(wait_until([&] { return session->shown().preview_result; }));
        window.reset_button()->click();
        QApplication::processEvents();
        CHECK(window.preview_on());
        CHECK(session->preview_owner() == &window);
        REQUIRE(wait_until([&] { return !session->preview_busy(); }));
        QApplication::processEvents();
        CHECK(window.preview_on());
        CHECK(session->preview_owner() == &window);
    }
}

TEST_CASE("process window: a credit line at the top says whose method it takes up",
          "[app][process_window][credits]") {
    ComputeDevices devices;
    const auto& process = starbench::app::test::process("star_stretch");
    ProcessWindow window(process, devices);
    window.show();
    QApplication::processEvents();
    SteadyText* line = window.credit_line();
    REQUIRE(line != nullptr);
    CHECK(line->objectName() == QStringLiteral("credits"));
    CHECK(line->isVisible());
    CHECK(line->text() ==
          QStringLiteral("Method: Star Stretch of Seti Astro Suite Pro, Franklin Marek\n"
                         "Method of the colour settings: VeraLux StarComposer, Riccardo "
                         "Paterniti"));
    // Quiet, selectable also from the keyboard, at the top above the settings.
    CHECK(line->palette().color(QPalette::WindowText) == starbench::app::secondary_text_colour());
    CHECK(line->textInteractionFlags().testFlag(Qt::TextSelectableByKeyboard));
    CHECK(line->textInteractionFlags().testFlag(Qt::TextSelectableByMouse));
    CHECK(line->focusPolicy() != Qt::NoFocus);
    // At the top of the settings, in their scroll area, above the first of them.
    CHECK(window.form().isAncestorOf(line));
    const auto* first =
        window.findChild<QWidget*>(to_qstring(process.declaration().parameters.front().identifier));
    REQUIRE(first != nullptr);
    CHECK(line->mapTo(&window, QPoint(0, line->height())).y() <=
          first->mapTo(&window, QPoint(0, 0)).y());
    // Its explanation adds the licence and the address.
    hover(line);
    CHECK(window.explanation()->text() ==
          QStringLiteral("Method: Star Stretch of Seti Astro Suite Pro, Franklin Marek (GPL-3.0, "
                         "https://github.com/setiastro/setiastrosuitepro). Method of the colour "
                         "settings: VeraLux StarComposer, Riccardo Paterniti (GPL-3.0-or-later, "
                         "https://gitlab.com/free-astro/siril-scripts)."));
    unhover(line);
    // The text of the line is the engine's, through the translation, for every credit.
    for (const starbench::Process* each : starbench::all_processes()) {
        for (const starbench::Credit& credit : each->declaration().credits) {
            CHECK(starbench::app::credit_line_text(credit) ==
                  to_qstring(starbench::credit_text(credit)));
        }
    }
}

TEST_CASE("process window: without credits there is no credit line and no room for one",
          "[app][process_window][credits]") {
    ComputeDevices devices;
    const auto& process = starbench::app::test::process("midtone_stretch");
    REQUIRE(process.declaration().credits.empty());
    ProcessWindow window(process, devices);
    window.show();
    QApplication::processEvents();
    CHECK(window.credit_line() == nullptr);
    CHECK(window.findChild<QWidget*>(QStringLiteral("credits")) == nullptr);
    // The settings begin at the top margin, as before.
    QLayoutItem* first = window.layout()->itemAt(0);
    REQUIRE(first != nullptr);
    CHECK(first->spacerItem() == nullptr);
    CHECK(window.form().geometry().top() == starbench::app::form_layout::margin);
}

TEST_CASE("process window: the help view shows the description and the help of each setting",
          "[app][process_window][help]") {
    ComputeDevices devices;
    for (const starbench::Process* process : starbench::all_processes()) {
        const auto& declaration = process->declaration();
        INFO("process " << declaration.identifier);
        ProcessWindow window(*process, devices);
        window.show();
        QApplication::processEvents();
        REQUIRE(window.help_button() != nullptr);
        REQUIRE(window.help_view() != nullptr);
        // Closed at first.
        CHECK_FALSE(window.help_shown());
        CHECK_FALSE(window.help_button()->isChecked());
        CHECK(window.help_view()->isHidden());
        const QSize closed = window.sizeHint();
        window.help_button()->click();
        QApplication::processEvents();
        CHECK(window.help_shown());
        CHECK(window.help_view()->isVisible());
        const QString text = window.help_view()->toPlainText();
        CHECK(text.startsWith(to_qstring(declaration.summary)));
        CHECK(text.contains(to_qstring(declaration.description)));
        for (const starbench::Credit& credit : declaration.credits) {
            CHECK(text.contains(to_qstring(starbench::credit_full_text(credit))));
        }
        // A setting a window's Method stands for is told of by Method (gradient_window_test).
        const auto by_method = [&](const std::string& identifier) {
            const auto methods = starbench::app::window_methods(declaration.identifier);
            return std::any_of(methods.begin(), methods.end(), [&](const auto& method) {
                return method.process == declaration.identifier && method.parameter == identifier;
            });
        };
        for (const auto& parameter : declaration.parameters) {
            INFO("parameter " << parameter.identifier);
            CHECK(text.contains(ParameterForm::help_text(parameter)) !=
                  by_method(parameter.identifier));
        }
        // Plain text to select and copy, not to change; below the settings.
        CHECK(window.help_view()->isReadOnly());
        CHECK(window.help_view()->textInteractionFlags().testFlag(Qt::TextSelectableByKeyboard));
        CHECK(window.help_view()->geometry().top() >= window.form().geometry().bottom());
        // Taller while open, never wider.
        CHECK(window.sizeHint().width() <= closed.width());
        CHECK(window.sizeHint().height() > closed.height());
        window.help_button()->click();
        CHECK_FALSE(window.help_shown());
        CHECK(window.sizeHint() == closed);
    }
}

TEST_CASE("process window: F1 opens the help, Escape closes it, and nothing of it is kept",
          "[app][process_window][help]") {
    ComputeDevices devices;
    const auto& process = starbench::app::test::process("curves");
    ProcessWindow window(process, devices);
    window.show();
    window.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&window));
    window.apply_button()->setFocus(Qt::TabFocusReason);
    // F1 opens it at its top, with the keyboard focus in it.
    QTest::keyClick(window.apply_button(), Qt::Key_F1);
    REQUIRE(window.help_shown());
    CHECK(window.help_button()->isChecked());
    CHECK(window.help_view()->hasFocus());
    CHECK(window.help_view()->textCursor().position() == 0);
    // The keyboard selects in it; typing changes nothing.
    const QString text = window.help_view()->toPlainText();
    QTest::keyClick(window.help_view(), Qt::Key_A, Qt::ControlModifier);
    CHECK(window.help_view()->textCursor().selectedText().size() == text.size());
    QTest::keyClick(window.help_view(), Qt::Key_X);
    CHECK(window.help_view()->toPlainText() == text);
    // Read to its end, Escape closes it and gives the focus to its button.
    QTest::keyClick(window.help_view(), Qt::Key_End, Qt::ControlModifier);
    REQUIRE(window.help_view()->textCursor().position() > 0);
    QTest::keyClick(window.help_view(), Qt::Key_Escape);
    CHECK_FALSE(window.help_shown());
    CHECK_FALSE(window.help_button()->isChecked());
    CHECK(window.help_button()->hasFocus());
    // Opened again, at its top; Escape on the button closes it too.
    window.help_button()->click();
    REQUIRE(window.help_shown());
    CHECK(window.help_view()->textCursor().position() == 0);
    CHECK(window.help_view()->verticalScrollBar()->value() == 0);
    window.help_button()->setFocus(Qt::TabFocusReason);
    QTest::keyClick(window.help_button(), Qt::Key_Escape);
    CHECK_FALSE(window.help_shown());
    // Explained in its tooltip, after what the process does.
    hover(window.help_button());
    CHECK(window.explanation()->text().startsWith(
        starbench::app::to_qstring(process.declaration().summary)));
    CHECK(window.explanation()->text().contains(QStringLiteral("Help:")));
    unhover(window.help_button());
    // A new window opens with it closed.
    ProcessWindow other(process, devices);
    CHECK_FALSE(other.help_shown());
}

TEST_CASE("process window: Reset restores the result choice", "[app][process_window]") {
    ComputeDevices devices;
    for (const std::string id :
         {"pixel_math", "lrgb_combination", "dual_band_separation", "field_join"}) {
        CAPTURE(id);
        ProcessWindow window(starbench::app::test::process(id.c_str()), devices);
        const bool initial = window.makes_new_image();
        CHECK(initial == (id == "field_join"));
        window.set_new_image(!initial);
        REQUIRE(window.makes_new_image() != initial);
        window.reset_button()->click();
        CHECK(window.makes_new_image() == initial);
    }
}

TEST_CASE("Balanced Stretch previews and applies the same edit", "[app][balanced_stretch]") {
    SessionEnvironment environment;
    const auto input = starbench::app::test::linear_image(160, 120, 3);
    auto session = environment.session(input);
    ComputeDevices devices;
    const auto& process = starbench::app::test::process("balanced_stretch");
    ProcessWindow window(process, devices);
    window.show();
    window.set_active_session(session.get());
    auto parameters = process.default_parameters();
    parameters.set("target_median", 0.18);
    parameters.set("shadow_reserve", 0.25);
    window.form().set_parameters(parameters);
    window.set_preview(true);
    REQUIRE(
        wait_until([&] { return session->shown().preview_result && !session->preview_busy(); }));
    const auto expected = starbench::app::test::applied(input, process, parameters);
    CHECK(starbench::test::identical(*session->shown().image, expected));
    CHECK(starbench::test::identical(*session->image(), input));
    window.apply();
    REQUIRE(
        wait_until([&] { return !session->busy() && session->document().history().size() == 1; }));
    CHECK(starbench::test::identical(*session->image(), expected));
}

TEST_CASE("Multiscale Detail edits, skips and resets a single row", "[app][process_window]") {
    ComputeDevices devices;
    const auto& process = starbench::app::test::process("multiscale_detail");
    ProcessWindow window(process, devices);
    auto& form = window.form();
    REQUIRE(form.multiscale_editor() != nullptr);
    window.resize(window.sizeHint());
    window.show();
    QApplication::processEvents();
    CHECK_FALSE(form.rows_scroll());
    auto* amount = form.findChild<QDoubleSpinBox*>(QStringLiteral("scale_4_amount"));
    auto* threshold = form.findChild<QDoubleSpinBox*>(QStringLiteral("scale_4_threshold"));
    auto* reduction = form.findChild<QDoubleSpinBox*>(QStringLiteral("scale_4_reduction"));
    auto* slider = form.findChild<QSlider*>(QStringLiteral("scale_4_reduction_slider"));
    auto* enabled = form.findChild<QCheckBox*>(QStringLiteral("scale_4_enabled"));
    auto* reset = form.findChild<QToolButton*>(QStringLiteral("scale_4_reset"));
    REQUIRE(amount);
    REQUIRE(threshold);
    REQUIRE(reduction);
    REQUIRE(slider);
    REQUIRE(enabled);
    REQUIRE(reset);
    auto* protect = form.findChild<QCheckBox*>(QStringLiteral("protect_stars"));
    REQUIRE(protect);
    CHECK_FALSE(protect->isEnabled());
    CHECK(amount->y() == threshold->y());
    CHECK(threshold->y() == reduction->y());
    CHECK(amount->x() < threshold->x());
    CHECK(threshold->x() < reduction->x());
    CHECK_FALSE(reduction->isEnabled());
    CHECK_FALSE(slider->isEnabled());
    CHECK_FALSE(reset->isEnabled());
    threshold->setValue(2.5);
    REQUIRE(slider->isEnabled());
    slider->setValue(slider->maximum() / 2);
    CHECK(reduction->value() == 50);
    CHECK(form.parameters().real("scale_4_reduction") == 0.5);
    reduction->setValue(80);
    CHECK(form.parameters().real("scale_4_reduction") == 0.8);
    amount->setValue(-1);
    CHECK_FALSE(threshold->isEnabled());
    CHECK_FALSE(reduction->isEnabled());
    amount->setValue(0);
    CHECK(reduction->isEnabled());
    CHECK(reduction->value() == 80);
    auto parameters = form.parameters();
    parameters.set("scale_4_amount", 0.327);
    parameters.set("scale_4_reduction", 0.817);
    parameters.set("scale_8_amount", -0.5);
    form.set_parameters(parameters);
    CHECK(protect->isEnabled());
    enabled->click();
    CHECK_FALSE(protect->isEnabled());
    CHECK_FALSE(amount->isEnabled());
    CHECK(form.parameters().real("scale_4_amount") == 0.0);
    CHECK(form.parameters().real("scale_4_threshold") == 0.0);
    CHECK(form.parameters().real("scale_4_reduction") == 0.0);
    enabled->click();
    CHECK(form.parameters() == parameters);
    enabled->click();
    reset->click();
    auto expected = process.default_parameters();
    expected.set("scale_8_amount", -0.5);
    CHECK(form.parameters() == expected);
    CHECK(enabled->isChecked());
    CHECK_FALSE(reset->isEnabled());
    CHECK(amount->value() == 0);
    window.reset_button()->click();
    CHECK(form.parameters() == process.default_parameters());
}

TEST_CASE("Multiscale Detail sets its scales from a preset", "[app][process_window]") {
    using starbench::app::MultiscaleEditor;
    ComputeDevices devices;
    const auto& process = starbench::app::test::process("multiscale_detail");
    ProcessWindow window(process, devices);
    auto& form = window.form();
    window.show();
    // What a preset replaces and what it leaves.
    auto start = process.default_parameters();
    start.set("blend", std::string("hard_light"));
    start.set("layers", std::string("wavelet"));
    start.set("scale_128_amount", -0.5);
    start.set("scale_1_threshold", 2.0);
    start.set("scale_1_reduction", 0.5);
    form.set_parameters(start);
    auto* skip = form.findChild<QCheckBox*>(QStringLiteral("scale_16_enabled"));
    REQUIRE(skip);
    skip->click();
    int changes = 0;
    QObject::connect(&form, &starbench::app::ParameterForm::changed, &form, [&] { ++changes; });
    const std::array<std::vector<int>, 3> scales{{{1, 2, 4}, {8, 16}, {32, 64}}};
    for (std::size_t i = 0; i < scales.size(); ++i) {
        CAPTURE(i);
        auto* button = form.findChild<QPushButton*>(
            QString::fromLatin1(MultiscaleEditor::presets[i].identifier));
        REQUIRE(button);
        CHECK(button->isVisible());
        changes = 0;
        button->click();
        CHECK(changes == 1);
        auto expected = process.default_parameters();
        expected.set("blend", std::string("hard_light"));
        expected.set("layers", std::string("wavelet"));
        expected.set("protect_stars", true);
        for (const int scale : scales[i]) {
            const std::string name = "scale_" + std::to_string(scale);
            expected.set(name + "_amount", 3.0);
            expected.set(name + "_threshold", 3.0);
        }
        CHECK(form.parameters() == expected);
        CHECK(skip->isChecked());
    }
    // With Add a smaller amount does as much.
    auto added = form.parameters();
    added.set("blend", std::string("add"));
    form.set_parameters(added);
    form.findChild<QPushButton*>(QStringLiteral("preset_medium"))->click();
    CHECK(form.parameters().real("scale_16_amount") == 1.0);
    CHECK(form.parameters().real("scale_32_amount") == 0.0);
    // Hard light is offered while the brightness is treated.
    auto* blend = form.findChild<QComboBox*>(QStringLiteral("blend"));
    REQUIRE(blend);
    CHECK(blend->isEnabled());
    auto colour = form.parameters();
    colour.set("colour", std::string("colour"));
    form.set_parameters(colour);
    CHECK_FALSE(blend->isEnabled());
    // There it does nothing, so the smaller amount is right.
    colour.set("blend", std::string("hard_light"));
    form.set_parameters(colour);
    form.findChild<QPushButton*>(QStringLiteral("preset_fine"))->click();
    CHECK(form.parameters().real("scale_1_amount") == 1.0);
}

TEST_CASE("Multiscale Detail isolates the preview only", "[app][process_window]") {
    SessionEnvironment environment;
    const auto input = starbench::app::test::linear_image(80, 60, 1);
    auto session = environment.session(input);
    ComputeDevices devices;
    const auto& process = starbench::app::test::process("multiscale_detail");
    ProcessWindow window(process, devices);
    window.show();
    auto* eye = window.findChild<QToolButton*>(QStringLiteral("scale_2_solo"));
    auto* other = window.findChild<QToolButton*>(QStringLiteral("scale_4_solo"));
    REQUIRE(eye);
    REQUIRE(other);
    CHECK_FALSE(eye->isEnabled());
    window.set_active_session(session.get());
    auto parameters = process.default_parameters();
    parameters.set("scale_1_amount", -0.4);
    parameters.set("scale_2_amount", 0.75);
    parameters.set("scale_2_threshold", 1.0);
    parameters.set("protect_stars", true);
    window.form().set_parameters(parameters);
    const auto result = starbench::app::test::applied(input, process, parameters);
    const auto check_preview = [&](const starbench::Image& expected) {
        REQUIRE(wait_until(
            [&] { return session->shown().preview_result && !session->preview_busy(); }));
        CHECK(starbench::test::identical(*session->shown().image, expected));
        CHECK(window.form().parameters() == parameters);
        CHECK(starbench::test::identical(*session->image(), input));
    };
    eye->click();
    REQUIRE(window.preview_on());
    auto isolated = process.default_parameters();
    isolated.set("scale_2_amount", 1.0);
    isolated.set("result", std::string("details"));
    const auto layer = starbench::app::test::applied(input, process, isolated);
    REQUIRE(
        wait_until([&] { return session->shown().preview_result && !session->preview_busy(); }));
    const auto view = session->shown().image;
    REQUIRE(view->sample_count() == layer.sample_count());
    CHECK(session->shown().stretch_preview);
    bool lighter = false;
    bool darker = false;
    for (std::size_t i = 0; i < layer.sample_count(); ++i) {
        const float value = view->samples()[i];
        REQUIRE(value >= 0);
        REQUIRE(value <= 1);
        CHECK((value - 0.5F) * layer.samples()[i] >= 0);
        lighter = lighter || value > 0.5F;
        darker = darker || value < 0.5F;
    }
    CHECK(lighter);
    CHECK(darker);
    other->click();
    CHECK_FALSE(eye->isChecked());
    CHECK(other->isChecked());
    other->click();
    check_preview(result);
    eye->click();
    auto* amount = window.findChild<QDoubleSpinBox*>(QStringLiteral("scale_1_amount"));
    REQUIRE(amount);
    amount->setValue(-0.2);
    CHECK_FALSE(eye->isChecked());
    amount->setValue(-0.4);
    check_preview(result);
    eye->click();
    window.set_preview(false);
    CHECK_FALSE(eye->isChecked());
    eye->click();
    check_preview(*view);
    window.apply();
    REQUIRE(
        wait_until([&] { return !session->busy() && session->document().history().size() == 1; }));
    CHECK(starbench::test::identical(*session->image(), result));
    CHECK_FALSE(eye->isChecked());
}
