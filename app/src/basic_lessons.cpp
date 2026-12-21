// SPDX-License-Identifier: GPL-3.0-or-later

#include "learning_panel.h"

#include "display_stretch_window.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "main_window.h"
#include "numbers.h"
#include "panel_dock.h"
#include "parameter_form.h"
#include "process_window.h"
#include "selection_menu.h"
#include "tutorial_image.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QSpinBox>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace starbench::app {

RenderedDocument LearningPanel::practice_image(bool challenge) const {
    Image pixels = tutorial_image(challenge);
    if (lesson() == Lesson::stacking)
        return make_rendered_document(
            tutorial_exposure(pixels, 0, preprocessing::FrameKind::light));
    if (!basic())
        return make_rendered_document(std::move(pixels));

    // Put the sky near 0.15 and leave headroom for Screen. The histogram exercise
    // deliberately clips that peak before the learner recovers the shadows.
    for (auto& sample : pixels.samples()) {
        const float signal = std::max(0.0F, sample - 0.004F);
        sample = signal / (signal + 0.012F);
    }
    if (lesson() != Lesson::masks)
        return make_rendered_document(std::move(pixels));

    Document setup(std::move(pixels));
    // A soft ellipse around the arc, leaving the bright pair and the outer sky alone.
    Image weights(setup.width(), setup.height(), 1);
    for (std::size_t y = 0; y < weights.height(); ++y) {
        for (std::size_t x = 0; x < weights.width(); ++x) {
            const double radius = std::hypot((static_cast<double>(x) - 232.0) / 108.0,
                                             (static_cast<double>(y) - 216.0) / 152.0);
            weights.at(x, y) = static_cast<float>(std::clamp((1.0 - radius) * 3.0, 0.0, 1.0));
        }
    }
    setup.set_selection(std::move(weights));
    auto document = std::make_shared<Document>(setup.copy_of_current_state());
    return {document, render_document(*document, {})};
}

void LearningPanel::prepare_basic() {
    if (lesson() == Lesson::navigation) {
        connect(&image_->view(), &ImageView::panned, this, [this] {
            // The following view_changed refreshes the instructions.
            if (active() && stage_ == 1)
                view_task_done_ = true;
        });
        return;
    }
    if (lesson() == Lesson::image_strip) {
        // Begin with a detail so that fitting the image has a visible effect.
        image_->view().zoom_in();
        return;
    }
    if (lesson() == Lesson::stacking) {
        image_->view().set_display_stretch(true);
        return;
    }
    auto& session = image_->session();
    connect(&session, &ImageSession::active_layer_changed, this, &LearningPanel::refresh);
    if (lesson() == Lesson::preview || lesson() == Lesson::masks) {
        connect(&session, &ImageSession::shown_changed, this, &LearningPanel::refresh);
        connect(&session, &ImageSession::preview_busy_changed, this, &LearningPanel::refresh);
    }
    if (lesson() == Lesson::histogram) {
        DisplayStretchChoice choice;
        choice.on = true;
        choice.kind = DisplayStretchKind::by_hand;
        image_->view().set_display_stretch_choice(choice);
    }
    basic_command_.clear();
    show_basic_control();
}

namespace {

QMenu* visible_name_menu(ImageWindow& image) {
    for (auto* menu : image.findChildren<QMenu*>(QStringLiteral("image_name_menu"))) {
        if (menu->isVisible())
            return menu;
    }
    return nullptr;
}

} // namespace

void LearningPanel::watch_strip() {
    auto& strip = image_->strip();
    watch(strip.tab());
    connect(&strip, &ImageWindowStrip::command_triggered, this, [this](ViewCommand command) {
        if (active()) {
            view_task_done_ = image_->strip().button(command) == basic_control_;
            refresh();
        }
    });
    // The image window creates the menu and the editor on demand, before these slots run.
    connect(&strip.tab(), &ImageNameTab::menu_requested, this, [this] {
        if (auto* menu = visible_name_menu(*image_)) {
            watch(*menu);
            refresh();
        }
    });
    connect(&strip.tab(), &ImageNameTab::rename_requested, this, [this] {
        if (auto* field = image_->rename_field()) {
            watch(*field);
            refresh();
        }
    });
}

void LearningPanel::image_duplicated(ImageWindow* source, ImageWindow* copy) {
    if (lesson() != Lesson::image_strip || stage_ != 4 || source != image_ ||
        !copy_name_.isEmpty() || !isVisible())
        return;
    copy_name_ = copy->session().name();
    bind_practice(copy);
    refresh();
}

void LearningPanel::show_basic_control() {
    if (view_lesson())
        return;
    if (lesson() == Lesson::stacking) {
        open_stacking();
        return;
    }
    if (basic_command_) {
        if (auto* menu = qobject_cast<QMenu*>(basic_command_->parent())) {
            auto* bar = window_.menuBar();
            menu->popup(bar->mapToGlobal(bar->actionGeometry(menu->menuAction()).bottomLeft()));
            return;
        }
    }
    if (lesson() == Lesson::preview ||
        (lesson() == Lesson::masks && stage_ >= 2 && !basic_command_ &&
         basic_control_ != window_.layers_panel().list())) {
        if (preview_ && preview_->target() == &image_->session()) {
            window_.show_tool_window(preview_);
            return;
        }
        const auto* process = find_process("midtone_stretch");
        if (!process)
            return;
        auto* tool = window_.open_process_window(*process);
        preview_ = tool;
        tool->set_pinned(true);
        tool->set_preview(false);
        auto parameters = process->default_parameters();
        parameters.set("midtone", lesson() == Lesson::masks ? 0.25 : stage_ == 0 ? 0.45 : 0.35);
        tool->form().set_parameters(parameters);
        connect(&tool->form(), &ParameterForm::changed, this, &LearningPanel::refresh);
        connect(tool->preview_box(), &QCheckBox::toggled, this, &LearningPanel::refresh);
        connect(tool->layer_chooser(), &QComboBox::activated, this, &LearningPanel::refresh);
        connect(tool, &QObject::destroyed, this, &LearningPanel::refresh, Qt::QueuedConnection);
    } else if (lesson() == Lesson::histogram) {
        window_.open_display_stretch_window();
    } else {
        auto& panels = window_.arrangement();
        panels.show_panel(*panels.dock(QStringLiteral("layers_dock")), true);
        if (basic_command_) {
            auto* menu = window_.layer_menu();
            auto* bar = window_.menuBar();
            menu->popup(bar->mapToGlobal(bar->actionGeometry(menu->menuAction()).bottomLeft()));
        }
    }
}

void LearningPanel::guide_basic() {
    if (next_->isEnabled()) {
        mark(nullptr);
    } else if (lesson() == Lesson::stacking) {
        guide_stacking();
    } else if (lesson() == Lesson::image_strip && basic_command_) {
        mark(basic_control_, basic_command_);
    } else if (basic_command_ && qobject_cast<QMenu*>(basic_command_->parent())) {
        mark_command(basic_command_);
    } else if (basic_command_) {
        auto* menu = window_.layer_menu();
        if (menu->isVisible())
            mark(menu, basic_command_);
        else if (!window_.menuBar()->isNativeMenuBar())
            mark(window_.menuBar(), menu->menuAction());
        else
            mark(hint_);
    } else {
        mark(basic_control_ && basic_control_->isVisible() ? basic_control_.data() : hint_);
    }
}

LearningPanel::Prompt LearningPanel::basic_prompt() const {
    if (lesson() == Lesson::navigation)
        return navigation_prompt();
    if (lesson() == Lesson::stacking)
        return stacking_prompt();
    if (lesson() == Lesson::image_strip)
        return strip_prompt();
    if (lesson() == Lesson::preview)
        return preview_prompt();
    if (lesson() == Lesson::histogram)
        return histogram_prompt();
    return layer_prompt();
}

LearningPanel::Prompt LearningPanel::navigation_prompt() const {
    auto& view = image_->view();
    const auto size = view.size_for(view.scale());
    const bool whole = size.width() <= view.room().width() && size.height() <= view.room().height();
    if (stage_ == 0 || (stage_ == 1 && whole && !view_task_done_))
        return {tr("Point at the bright pair of stars just right of centre. Roll the wheel up "
                   "until scroll bars appear."),
                tr("The star under the pointer stays in place as you zoom in."),
                stage_ == 0 && !whole, &view};
    if (stage_ == 1)
        return {tr("Drag the image to the right to explore the arc on the left."),
                tr("With the Pointer tool, drag with the left mouse button. The middle button "
                   "works with any tool."),
                view_task_done_, &view};
    return {
        tr("Roll the wheel down until you see the whole nebula again."),
        tr("Zooming and panning only change the view. The image and its history stay the same."),
        whole, &view};
}

LearningPanel::Prompt LearningPanel::strip_prompt() const {
    const auto button = [this](ViewCommand command, const QString& explanation) -> Prompt {
        auto* target = image_->strip().button(command);
        const auto key = view_command_shortcut(command).toString(QKeySequence::NativeText);
        return {
            tr("Click “%1” at the bottom left of the image window.").arg(target->accessibleName()),
            view_task_done_ ? tr("%1 You can also press %2.").arg(explanation, key) : explanation,
            view_task_done_, target};
    };
    switch (stage_) {
    case 0:
        return button(ViewCommand::zoom_to_fit,
                      tr("Show the whole nebula as large as the workspace allows."));
    case 1:
        return button(
            ViewCommand::actual_pixels,
            tr("Check the stars at one screen pixel per image pixel. The window keeps its size."));
    case 2:
        return button(ViewCommand::fit_window_to_image,
                      tr("Keep the zoom and resize the window around the image, as far as the "
                         "workspace allows."));
    case 3:
        return button(ViewCommand::zoom_to_whole_ratio_fit,
                      tr("Return to the whole field at 1:1, 1:2 or a smaller whole ratio. This "
                         "keeps fine stars sharp."));
    }
    const bool duplicate = stage_ == 4;
    if (duplicate && !copy_name_.isEmpty())
        return {tr("The copy is now active."),
                tr("You can edit it independently. The original stays open."), true};
    if (!duplicate && image_->session().name() != copy_name_)
        return {
            tr("You renamed the copy."),
            tr("The new name identifies this image in the workspace. The original keeps its name."),
            true};
    auto& tab = image_->strip().tab();
    if (tab.isHidden())
        return {tr("Make the image window taller to reveal the name tab."),
                tr("The tab sits above the four view buttons."), false};
    if (duplicate) {
        if (auto* menu = visible_name_menu(*image_))
            return {tr("Choose Duplicate."), tr("This opens a separate copy of the image."), false,
                    menu, menu->findChild<QAction*>(QStringLiteral("duplicate_image"))};
        return {tr("Right-click the name tab on the left and choose Duplicate."),
                tr("You can also drag the tab onto an empty part of the workspace."), false, &tab};
    }
    if (auto* field = image_->rename_field())
        return {tr("Enter a new name for the copy and press Enter."),
                tr("Choose a name that no other open image uses. Esc cancels the change."), false,
                field};
    return {tr("Double-click the copy’s name tab."),
            tr("Give the copy a new name and press Enter."), false, &tab};
}

LearningPanel::Prompt LearningPanel::preview_prompt() const {
    const auto& session = image_->session();
    const auto& doc = session.document();
    if (doc.history_position() > 0) {
        const auto& step = doc.history().front();
        if (stage_ == 3 && doc.history_position() == 1 && step.process &&
            step.process->process == "midtone_stretch") {
            const auto& process = *find_process("midtone_stretch");
            const auto midtone = step.process->parameter_set(process).real("midtone");
            if (midtone >= 0.30 && midtone <= 0.40)
                return {tr("The stretch is now in History."),
                        tr("The preview let you compare settings. Only Apply changed the image."),
                        true};
        }
        return {tr("Choose Edit › Undo."),
                tr("Return to the original before comparing the preview."), false, nullptr,
                window_.undo_action()};
    }
    if (!preview_ || preview_->target() != &session)
        return {tr("Open the practice process again."), tr("Choose Show the control to continue."),
                false};
    auto* box = preview_->preview_box();
    if (stage_ == 2) {
        return {tr("Switch Preview off and look at the sky."),
                tr("The original returns. The new midtone is still set in the process window."),
                !preview_->preview_on() && !session.shown().preview_result, box};
    }
    if (!preview_->preview_on() || stage_ == 0) {
        return {tr("Switch Preview on in the process window."),
                tr("Look at the nebula. The preview changes the view without adding an edit."),
                session.preview_owner() == preview_ && session.shown().preview_result &&
                    !session.preview_busy(),
                box};
    }
    const auto value = preview_->form().parameters().real("midtone");
    const bool adjusted = value >= 0.30 && value <= 0.40 && preview_->form().problems().isEmpty();
    const bool shown = session.preview_owner() == preview_ && session.shown().preview_result &&
                       !session.preview_busy();
    if (stage_ == 1 || !adjusted)
        return {
            tr("Set Midtone between 0.30 and 0.40."),
            tr("A lower midtone brightens the middle tones. Compare the arc with the background."),
            adjusted && shown && stage_ == 1,
            preview_->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))};
    return {tr("Compare the preview once more, then choose Apply."),
            tr("Apply records one edit with the current settings."), false,
            preview_->apply_button()};
}

LearningPanel::Prompt LearningPanel::layer_prompt() const {
    auto& layers = window_.layers_panel();
    const auto command = [&layers](const char* name) {
        return layers.actions().action(QString::fromLatin1(name));
    };
    const auto& doc = image_->session().document();
    const bool masks = lesson() == Lesson::masks;
    if (doc.layer_count() == 1 && doc.history_position() == 0) {
        if (masks && image_->view().overlay_in_use() != SelectionOverlay::tint)
            return {tr("Choose Selection › Show Selection as Tint."),
                    tr("The tint marks the protected sky around the selected arc."), false, nullptr,
                    window_.selection_menu().action(QStringLiteral("overlay_tint"))};
        return {tr("Choose Layer › Duplicate Layer."),
                masks ? tr("A selection belongs to the image. It limits where processes can edit "
                           "pixels. The tint marks the protected sky around the arc.")
                      : tr("The copy will cover the original. Two identical layers look like one "
                           "at first."),
                false, nullptr, command("duplicate_layer")};
    }
    if (doc.layer_count() != 2 || !doc.history_position() ||
        doc.history().front().kind != StepKind::duplicate_layer ||
        (masks && doc.layer_at(0).mask()))
        return {tr("Choose Edit › Undo or start again."),
                tr("This exercise needs the original and a single copy."), false, nullptr,
                window_.undo_action()};
    const auto& top = doc.layer_at(1);
    if (doc.active_layer() != top.id()) {
        return {tr("Select the top layer in Layers."),
                tr("Keep the original underneath it unchanged."), false, layers.list()};
    }
    if (masks && !top.visible())
        return {tr("Show the top layer again."), tr("The mask controls this bright layer."), false,
                nullptr, command("hide_layer")};
    if (stage_ == 0) {
        return {tr("The copy is above the original."),
                masks ? tr("The selection stays with the image when you change layers. We will "
                           "mask only the top copy.")
                      : tr("In Normal mode the opaque copy hides the original."),
                true};
    }
    if (masks)
        return mask_prompt();
    if (top.blend_mode() != BlendMode::screen || stage_ == 1) {
        return {tr("Set the top layer’s blend mode to Screen."),
                tr("Screen combines light from both layers. Notice how the sky brightens too."),
                stage_ == 1 && top.blend_mode() == BlendMode::screen, layers.blend_box()};
    }
    const bool half = top.opacity() >= 0.40 && top.opacity() <= 0.60;
    if (!half || stage_ == 2) {
        return {tr("Set the top layer’s opacity to 50% and press Enter."),
                tr("Between 40% and 60% gives a gentler effect than full opacity."),
                half && stage_ == 2, layers.opacity_box()};
    }
    if (stage_ == 3)
        return {tr("Choose Layer › Hide Layer or click the eye on the top row."),
                tr("Compare the original sky with the brighter blend."), !top.visible(), nullptr,
                command("hide_layer")};
    return {tr("Show the top layer again."),
            tr("Its blend mode and opacity are still there. Visibility adds no history step."),
            top.visible(), nullptr, command("hide_layer")};
}

LearningPanel::Prompt LearningPanel::mask_prompt() const {
    const auto& doc = image_->session().document();
    const auto& top = doc.layer_at(1);
    const auto& mask = top.mask();
    const auto weights = prepared_selection_->samples();
    const bool original = mask && std::ranges::equal(mask->samples(), weights);
    const bool inverted = mask && stage_ == 9 &&
                          std::ranges::equal(mask->samples(), weights,
                                             [](float m, float w) { return m == 1.0F - w; });
    const auto layer = [this](const char* name) {
        return window_.layers_panel().actions().action(QString::fromLatin1(name));
    };
    if (!original && !inverted) {
        if (!doc.selection() || doc.selection()->inverted() ||
            !std::ranges::equal(doc.selection()->image()->samples(), weights))
            return {tr("Choose Edit › Undo or start again."),
                    tr("Restore the prepared selection or its layer mask."), false, nullptr,
                    window_.undo_action()};
        return {tr("Choose Layer › Add Mask from Selection."),
                tr("A layer mask controls how much of this layer you see. White shows the top "
                   "copy, black reveals the original below and grey blends the two."),
                false, nullptr, layer("add_mask_from_selection")};
    }
    if (doc.selection())
        return {tr("Choose Edit › Undo or start again."),
                tr("The conversion cleared the selection. Undo the new selection to continue."),
                false, nullptr, window_.undo_action()};
    if (stage_ < 5 && !top.mask_enabled())
        return {tr("Choose Layer › Enable Mask."), tr("The mask controls this bright layer."),
                false, nullptr, layer("disable_mask")};
    const auto overlay = image_->view().overlay_in_use();
    if (stage_ == 1)
        return {tr("The selection is now a layer mask."),
                overlay == SelectionOverlay::tint
                    ? tr("The selection is gone. The tint now shows where the mask hides the "
                         "top copy. You are still editing the layer’s pixels.")
                    : tr("The selection is gone. The mask thumbnail sits beside the top copy. "
                         "The view keeps your overlay setting."),
                true};
    const auto history = doc.history().first(doc.history_position());
    const auto stretch = std::ranges::find(history, StepKind::process, &HistoryStep::kind);
    if (stretch == history.end())
        return masked_stretch_prompt();
    if (stretch->target != Target{top.id(), TargetPart::pixels} || !stretch->process ||
        stretch->process->process != "midtone_stretch" ||
        stretch->process->parameter_set(*find_process("midtone_stretch")).real("midtone") >= 0.5 ||
        std::ranges::none_of(history.begin(), stretch, [&top](const HistoryStep& step) {
            return step.kind == StepKind::set_mask &&
                   step.target == Target{top.id(), TargetPart::mask};
        }))
        return {tr("Choose Edit › Undo."),
                tr("Use Histogram Stretch to brighten only the pixels of the top copy."), false,
                nullptr, window_.undo_action()};
    if (stage_ <= 3)
        return {tr("The arc is brighter. The sky still looks the same."),
                tr("The stretch changed the whole copy. Its mask lets you see the original sky "
                   "underneath."),
                true};
    if (stage_ == 4)
        return {tr("Choose Layer › Hide Mask."),
                tr("You can also right-click the top layer and choose Hide Mask. Only the "
                   "tint disappears. The mask still protects the sky."),
                overlay == SelectionOverlay::hidden, nullptr, layer("hide_mask")};
    if (stage_ == 5)
        return {
            tr("Choose Layer › Disable Mask."),
            tr("Disabling the mask lets the copy brighten the whole sky. This changes the result "
               "without deleting the mask."),
            !top.mask_enabled(), nullptr, layer("disable_mask")};
    if (stage_ == 6 || !top.mask_enabled())
        return {tr("Choose Layer › Enable Mask."),
                tr("The sky darkens again. Grey in the mask gives the arc a soft edge."),
                top.mask_enabled() && stage_ == 6, nullptr, layer("disable_mask")};
    if (overlay == SelectionOverlay::selection_only)
        return {tr("Choose Selection › Show Selection as Tint."),
                tr("Return to the tinted image to compare the sky and the arc."), false, nullptr,
                window_.selection_menu().action(QStringLiteral("overlay_tint"))};
    if (overlay != SelectionOverlay::tint || stage_ == 7)
        return {tr("Choose Layer › Show Mask."),
                tr("The tint marks the part of the top layer hidden by its mask. Showing it "
                   "leaves the pixels and the editing target unchanged."),
                stage_ == 7 && overlay == SelectionOverlay::tint, nullptr, layer("hide_mask")};
    if (!doc.mask_selected())
        return {tr("Click the mask thumbnail or choose Layer › Edit Mask."),
                tr("This selects the mask for editing. Click the layer thumbnail to work on its "
                   "pixels again."),
                false, nullptr, layer("act_on_mask")};
    if (stage_ == 8)
        return {tr("The mask is now the editing target."),
                tr("The tint stays the same. A process would now change the mask itself."), true};
    return {tr("Choose Layer › Invert Mask."),
            inverted ? tr("The tint has moved to the arc. The bright copy now shows through "
                          "around it.")
                     : tr("Watch the tint and the brightening swap places."),
            inverted, nullptr, layer("invert_mask")};
}

LearningPanel::Prompt LearningPanel::masked_stretch_prompt() const {
    auto& session = image_->session();
    if (session.document().mask_selected())
        return {tr("Click the top layer’s image thumbnail."),
                tr("Stretch the pixels of the copy. Leave the mask unchanged."), false,
                window_.layers_panel().list()};
    if (!preview_ || preview_->target() != &session)
        return {tr("Open Histogram Stretch for the top copy."),
                tr("Choose Show the control to open the practice settings."), false};
    if (preview_->all_layers())
        return {tr("Choose the active layer in Histogram Stretch."),
                tr("Keep the original sky on the bottom layer unchanged."), false,
                preview_->layer_chooser()};
    const double midtone = preview_->form().parameters().real("midtone");
    if (midtone < 0.20 || midtone > 0.30)
        return {tr("Set Midtone to 0.25."),
                tr("A lower midtone brightens the copy enough to see the effect of the mask."),
                false, preview_->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))};
    const bool shown = preview_->preview_on() && session.preview_owner() == preview_ &&
                       session.shown().preview_result && !session.preview_busy();
    if (stage_ == 2 || !shown)
        return {tr("Switch on Preview in Histogram Stretch."),
                tr("Compare the arc with the sky. The white centre of the mask reveals the "
                   "brighter arc. The black outer area hides the stretched sky."),
                stage_ == 2 && shown, preview_->preview_box()};
    return {tr("Apply Histogram Stretch to the top copy."),
            tr("Next you will switch off the mask to see the entire stretched layer."), false,
            preview_->apply_button()};
}

LearningPanel::Prompt LearningPanel::histogram_prompt() const {
    const auto& doc = image_->session().document();
    if (doc.history_position() != 0)
        return {tr("Choose Edit › Undo."), tr("Keep this experiment in the display only."), false,
                nullptr, window_.undo_action()};
    const auto& choice = image_->view().display_stretch_choice();
    auto* stretch = window_.display_stretch_window();
    if (!stretch || stretch->target() != image_)
        return {tr("Open Display Stretch again."), tr("Choose Show the control to continue."),
                false};
    const auto field = [stretch](const char* name) {
        return stretch->findChild<QDoubleSpinBox*>(QString::fromLatin1(name));
    };
    const bool manual = choice.kind == DisplayStretchKind::by_hand;
    const auto transfer = choice.by_hand.front();
    // Count actual pixels in the small monochrome simulation, independently of plot zoom.
    QString clipped;
    if (stage_ < 2 && manual && choice.on) {
        const auto samples = image_->session().image()->samples();
        const auto black = std::ranges::count_if(
            samples, [transfer](float value) { return value <= transfer.black; });
        const double percent =
            100.0 * static_cast<double>(black) / static_cast<double>(samples.size());
        clipped = tr(" %1% of the pixels are shown as black.")
                      .arg(number_locale().toString(percent, 'f', 1));
    }
    if (stage_ == 0)
        return {tr("Find the sky peak on the left. Set Black point to 0.30."),
                tr("The tall peak represents many dark pixels. Moving black beyond it clips them "
                   "to black.") +
                    clipped,
                manual && choice.on && transfer.black >= 0.28 && transfer.black <= 0.32,
                field("display_stretch_black")};
    if (stage_ == 1 || !manual || transfer.black > 0.06)
        return {
            tr("Lower Black point to 0.05."),
            tr("The sky and the faint edge of the nebula return. The original pixels are intact.") +
                clipped,
            stage_ == 1 && manual && choice.on && transfer.black >= 0.04 && transfer.black <= 0.06,
            field("display_stretch_black")};
    const bool lighter = transfer.midtone >= 0.30 && transfer.midtone <= 0.40;
    if (stage_ == 2 || !lighter)
        return {tr("Set Midtone to 0.35."),
                tr("The middle tones move to the right. The black and white points stay fixed."),
                stage_ == 2 && choice.on && lighter, field("display_stretch_midtone")};
    return {tr("Switch Display Stretch off to compare with the original."),
            tr("The histogram follows the view. Nothing was clipped in the image itself."),
            !choice.on, stretch->on_box()};
}

} // namespace starbench::app
