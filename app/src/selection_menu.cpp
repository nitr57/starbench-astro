// SPDX-License-Identifier: GPL-3.0-or-later

#include "selection_menu.h"

#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "mask_images.h"
#include "process_window.h"
#include "selection_tools.h"
#include "settings.h"

#include <starbench/process.h>

#include <QAction>
#include <QActionGroup>
#include <QCoreApplication>
#include <QInputDialog>
#include <QMenu>
#include <QSettings>
#include <QStatusBar>

#include <algorithm>
#include <optional>

namespace starbench::app {

namespace {

const QString colour_key = QStringLiteral("selection/overlay_colour");
const QString opacity_key = QStringLiteral("selection/overlay_opacity");
const QString opacity_action_prefix = QStringLiteral("overlay_opacity_");
/// How long the status bar shows what a step on the selection reported, in milliseconds.
constexpr int message_milliseconds = 8000;

QAction* add_action(QMenu* menu, const QString& text, const QString& name, const QString& tip) {
    QAction* action = menu->addAction(text);
    action->setObjectName(name);
    action->setStatusTip(tip);
    return action;
}

} // namespace

SelectionMenu::SelectionMenu(MainWindow& window, QMenu* menu)
    : QObject(menu), window_(window), menu_(menu) {
    tint_ = QColor::fromRgb(selection_tint_choices[0].colour);
    const QColor stored(window_.settings().store().value(colour_key).toString());
    if (stored.isValid()) {
        tint_ = stored;
    }
    bool number = false;
    const int stored_opacity = window_.settings().store().value(opacity_key).toInt(&number);
    if (number && stored_opacity >= 0 && stored_opacity <= 100) {
        tint_opacity_ = stored_opacity;
    }
    tools_ = new SelectionTools(window_, menu_, this);
    mask_images_ = new MaskImages(window_, this);

    connect(add_action(menu_, tr("Select &Stars..."), QStringLiteral("select_stars"),
                       tr("Opens Star Selection: previews the selection of the stars of the "
                          "active image and makes it.")),
            &QAction::triggered, this, [this] { select_stars(); });
    connect(add_action(menu_, tr("Select by &Range..."), QStringLiteral("select_brightness"),
                       tr("Opens Range Selection: previews the selection of a range of "
                          "brightness, colour or saturation of the active image and makes it.")),
            &QAction::triggered, this, [this] { select_by_brightness(); });
    image_menu_ = menu_->addMenu(tr("Selection from &Image"));
    image_menu_->setObjectName(QStringLiteral("selection_from_image"));
    connect(image_menu_, &QMenu::aboutToShow, this, &SelectionMenu::fill_image_menu);
    connect(add_action(menu_, tr("Selection &as Image"), QStringLiteral("selection_as_image"),
                       tr("Opens the selection as a new grey image, white where it selects, to "
                          "work on as any image and attach again: dragged by its name onto a "
                          "layer it becomes the layer's mask, with Shift onto an image its "
                          "selection.")),
            &QAction::triggered, this, [this] { as_image(); });
    menu_->addSeparator();

    connect(
        add_action(menu_, tr("&Invert Selection"), QStringLiteral("invert_selection"),
                   tr("Inverts the selection: what was protected is selected. The image stays as "
                      "it is; Invert in the Process menu inverts the image.")),
        &QAction::triggered, this, [this] { invert(); });
    connect(add_action(menu_, tr("&Clear Selection"), QStringLiteral("clear_selection"),
                       tr("Clears the selection: processes act on the whole image again.")),
            &QAction::triggered, this, [this] { clear(); });
    connect(add_action(menu_, tr("&Feather Selection..."), QStringLiteral("feather_selection"),
                       tr("Softens the edges of the selection with a Gaussian blur.")),
            &QAction::triggered, this, [this] {
                ask_radius(tr("Feather Selection"), tr("Radius (standard deviation) in pixels:"),
                           3.0, &SelectionMenu::feather);
            });
    connect(add_action(menu_, tr("&Grow Selection..."), QStringLiteral("grow_selection"),
                       tr("Grows the selection outwards; soft edges keep their softness.")),
            &QAction::triggered, this, [this] {
                ask_radius(tr("Grow Selection"), tr("Grow by, in pixels:"), 3.0,
                           &SelectionMenu::grow);
            });
    connect(add_action(menu_, tr("S&hrink Selection..."), QStringLiteral("shrink_selection"),
                       tr("Shrinks the selection inwards; soft edges keep their softness.")),
            &QAction::triggered, this, [this] {
                ask_radius(tr("Shrink Selection"), tr("Shrink by, in pixels:"), 3.0,
                           &SelectionMenu::shrink);
            });
    QAction* use = add_action(menu_, tr("&Use Selection"), QStringLiteral("use_selection"),
                              tr("Whether processes act through the selection. Switching it off "
                                 "keeps it; processes then act everywhere. A step: undo brings "
                                 "it back."));
    use->setCheckable(true);
    connect(use, &QAction::triggered, this, [this](bool on) { set_enabled(on); });
    menu_->addSeparator();

    auto* group = new QActionGroup(this);
    group->setExclusive(true);
    const struct {
        QString text;
        QString name;
        QString tip;
        SelectionOverlay overlay;
    } views[] = {
        {tr("&Hide Selection"), QStringLiteral("overlay_hidden"),
         tr("Hides the selection or layer mask overlay in all images. The selection and mask "
            "keep their effect."),
         SelectionOverlay::hidden},
        {tr("Show Selection as &Tint"), QStringLiteral("overlay_tint"),
         tr("Tints the area protected by the selection. With no selection or when editing the "
            "mask, the tint shows what the active layer’s mask hides."),
         SelectionOverlay::tint},
        {tr("Show Selection &Only"), QStringLiteral("overlay_selection_only"),
         tr("Shows the selection in grey. With no selection or when editing the mask, shows the "
            "active layer’s mask. White reveals the layer and black hides it."),
         SelectionOverlay::selection_only},
    };
    for (const auto& view : views) {
        QAction* action = add_action(menu_, view.text, view.name, view.tip);
        action->setCheckable(true);
        action->setChecked(view.overlay == overlay_);
        group->addAction(action);
        connect(action, &QAction::triggered, this,
                [this, overlay = view.overlay] { set_overlay(overlay); });
    }
    QMenu* colours = menu_->addMenu(tr("Overlay &Colour"));
    colours->setObjectName(QStringLiteral("overlay_colour"));
    auto* colour_group = new QActionGroup(this);
    colour_group->setExclusive(true);
    for (const TintChoice& choice : selection_tint_choices) {
        QAction* action =
            colours->addAction(QCoreApplication::translate("SelectionOverlay", choice.name));
        action->setObjectName(QStringLiteral("overlay_colour_") +
                              QString::fromLatin1(choice.name).toLower());
        action->setCheckable(true);
        action->setChecked(QColor::fromRgb(choice.colour).rgb() == tint_.rgb());
        colour_group->addAction(action);
        connect(action, &QAction::triggered, this,
                [this, colour = choice.colour] { set_tint(QColor::fromRgb(colour)); });
    }
    QMenu* opacities = menu_->addMenu(tr("Overlay &Opacity"));
    opacities->setObjectName(QStringLiteral("overlay_opacity"));
    auto* opacity_group = new QActionGroup(this);
    opacity_group->setExclusive(true);
    for (const int percent : selection_tint_opacity_choices) {
        QAction* action = opacities->addAction(tr("%1 %").arg(percent));
        action->setObjectName(opacity_action_prefix + QString::number(percent));
        action->setStatusTip(
            tr("Covers what the selection or the mask protects with the tint at %1 %.")
                .arg(percent));
        action->setCheckable(true);
        action->setChecked(percent == tint_opacity_);
        opacity_group->addAction(action);
        connect(action, &QAction::triggered, this, [this, percent] { set_tint_opacity(percent); });
    }

    connect(&window_, &MainWindow::active_image_changed, this,
            &SelectionMenu::active_image_changed);
    connect(&window_, &MainWindow::image_opened, this, &SelectionMenu::image_opened);
    for (ImageWindow* image : window_.image_windows()) {
        image_opened(image);
    }
    active_image_changed(window_.active_image_window());
}

ImageSession* SelectionMenu::session() const {
    ImageWindow* window = window_.active_image_window();
    return window != nullptr ? &window->session() : nullptr;
}

QAction* SelectionMenu::action(const QString& object_name) const {
    return menu_->findChild<QAction*>(object_name);
}

void SelectionMenu::image_opened(ImageWindow* window) {
    window->view().set_selection_overlay(overlay_);
    window->view().set_selection_tint(tint_);
    window->view().set_selection_tint_opacity(tint_opacity_);
}

void SelectionMenu::active_image_changed(ImageWindow* window) {
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    watched_ = window != nullptr ? &window->session() : nullptr;
    if (watched_) {
        connections_.push_back(connect(watched_.data(), &ImageSession::history_changed, this,
                                       &SelectionMenu::update_actions));
        connections_.push_back(connect(watched_.data(), &ImageSession::busy_changed, this,
                                       &SelectionMenu::update_actions));
        connections_.push_back(connect(watched_.data(), &ImageSession::step_finished, this,
                                       &SelectionMenu::step_finished));
        connections_.push_back(connect(watched_.data(), &ImageSession::step_refused, this,
                                       &SelectionMenu::step_refused));
    }
    update_actions();
}

void SelectionMenu::update_actions() {
    const ImageSession* current = session();
    const bool free = current != nullptr && !current->busy();
    const std::optional<Selection>& selection =
        current != nullptr ? current->document().selection() : std::nullopt;
    const bool has = free && selection.has_value();
    for (const char* name : {"select_stars", "select_brightness"}) {
        action(QString::fromLatin1(name))->setEnabled(current != nullptr);
    }
    image_menu_->setEnabled(free && window_.image_windows().size() > 1);
    // The selection as it is: also while a step runs, which changes it only when it has ended.
    action(QStringLiteral("selection_as_image"))
        ->setEnabled(current != nullptr && selection.has_value());
    for (const char* name : {"invert_selection", "clear_selection", "feather_selection",
                             "grow_selection", "shrink_selection", "use_selection"}) {
        action(QString::fromLatin1(name))->setEnabled(has);
    }
    action(QStringLiteral("use_selection"))->setChecked(selection && selection->enabled());
}

ProcessWindow* SelectionMenu::open_selecting(std::string_view identifier) {
    const Process* process = find_process(identifier);
    if (process == nullptr) {
        return nullptr;
    }
    ProcessWindow* window = window_.open_process_window(*process);
    window_.start_preview(*window);
    return window;
}

ProcessWindow* SelectionMenu::select_stars() { return open_selecting("star_selection"); }

ProcessWindow* SelectionMenu::select_by_brightness() {
    return open_selecting("brightness_selection");
}

bool SelectionMenu::invert() {
    ImageSession* current = session();
    return current != nullptr && current->invert_selection(this);
}

bool SelectionMenu::clear() {
    ImageSession* current = session();
    return current != nullptr && current->clear_selection(this);
}

bool SelectionMenu::set_enabled(bool enabled) {
    ImageSession* current = session();
    const bool started = current != nullptr && current->set_selection_enabled(this, enabled);
    // A refused switch leaves the check mark as the selection is.
    update_actions();
    return started;
}

bool SelectionMenu::feather(double radius) {
    ImageSession* current = session();
    return current != nullptr && current->feather_selection(this, radius);
}

bool SelectionMenu::grow(double radius) {
    ImageSession* current = session();
    return current != nullptr && current->grow_selection(this, radius);
}

bool SelectionMenu::shrink(double radius) {
    ImageSession* current = session();
    return current != nullptr && current->shrink_selection(this, radius);
}

bool SelectionMenu::from_image(const ImageWindow& source) {
    ImageSession* current = session();
    return current != nullptr && current->set_selection_from_image(this, source.session().image(),
                                                                   source.session().name());
}

bool SelectionMenu::as_image() {
    ImageSession* current = session();
    const auto said = [this](const QString& text, bool problem) {
        window_.statusBar()->showMessage(text, message_milliseconds);
        if (problem) {
            window_.log().warning(text);
        }
    };
    if (current == nullptr) {
        said(tr("There is no image whose selection could be opened. Open an image first."), true);
        return false;
    }
    if (!current->document().selection()) {
        said(tr("%1 has no selection to open as an image. Make a selection first, with a "
                "selection tool or a command of the Selection menu.")
                 .arg(current->name()),
             true);
        return false;
    }
    mask_images_->selection_as_image(*current, [said](ImageWindow* made, const QString& problem) {
        said(made != nullptr
                 ? tr("Opened %1, the selection as a mask image; drag it by its name onto a "
                      "layer to make it the layer's mask.")
                       .arg(made->session().name())
                 : tr("The selection was not opened as an image: %1").arg(problem),
             made == nullptr);
    });
    return true;
}

void SelectionMenu::fill_image_menu() {
    image_menu_->clear();
    ImageWindow* active = window_.active_image_window();
    if (active == nullptr) {
        return;
    }
    const Document& document = active->session().document();
    for (ImageWindow* window : window_.image_windows()) {
        if (window == active) {
            continue;
        }
        const Image& image = *window->session().image();
        const bool fits = image.width() == document.width() && image.height() == document.height();
        QAction* action = image_menu_->addAction(fits ? window->session().name()
                                                      : tr("%1 (%2 × %3: another size)")
                                                            .arg(window->session().name())
                                                            .arg(image.width())
                                                            .arg(image.height()));
        action->setEnabled(fits);
        const QPointer<ImageWindow> source(window);
        connect(action, &QAction::triggered, this, [this, source] {
            if (source) {
                from_image(*source);
            }
        });
    }
}

void SelectionMenu::ask_radius(const QString& title, const QString& label, double initial,
                               bool (SelectionMenu::*step)(double)) {
    // Not modal for the program: the dialog belongs to the main window and is opened, not run.
    auto* dialog = new QInputDialog(&window_);
    dialog->setObjectName(QStringLiteral("selection_radius"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    dialog->setLabelText(label);
    dialog->setInputMode(QInputDialog::DoubleInput);
    // The limits of Document::feather_selection, grow_selection and shrink_selection.
    if (step == &SelectionMenu::feather) {
        dialog->setDoubleRange(0.3, 5000.0);
    } else {
        dialog->setDoubleRange(0.5, 100.0);
    }
    dialog->setDoubleDecimals(1);
    dialog->setDoubleValue(initial);
    connect(dialog, &QInputDialog::doubleValueSelected, this,
            [this, step](double radius) { (this->*step)(radius); });
    dialog->open();
}

void SelectionMenu::set_overlay(SelectionOverlay overlay) {
    overlay_ = overlay;
    for (ImageWindow* window : window_.image_windows()) {
        window->view().set_selection_overlay(overlay);
    }
    const char* name = overlay == SelectionOverlay::hidden ? "overlay_hidden"
                       : overlay == SelectionOverlay::tint ? "overlay_tint"
                                                           : "overlay_selection_only";
    action(QString::fromLatin1(name))->setChecked(true);
}

void SelectionMenu::set_tint(QColor colour) {
    tint_ = colour;
    window_.settings().store().setValue(colour_key, colour.name());
    for (ImageWindow* window : window_.image_windows()) {
        window->view().set_selection_tint(colour);
    }
    for (QAction* action : menu_->findChildren<QAction*>()) {
        if (action->objectName().startsWith(QStringLiteral("overlay_colour_"))) {
            const QString key = action->objectName().mid(15);
            for (const TintChoice& choice : selection_tint_choices) {
                if (QString::fromLatin1(choice.name).toLower() == key) {
                    action->setChecked(QColor::fromRgb(choice.colour).rgb() == colour.rgb());
                }
            }
        }
    }
}

void SelectionMenu::set_tint_opacity(int percent) {
    percent = std::clamp(percent, 0, 100);
    if (tint_opacity_ == percent) {
        return;
    }
    tint_opacity_ = percent;
    window_.settings().store().setValue(opacity_key, tint_opacity_);
    for (ImageWindow* window : window_.image_windows()) {
        window->view().set_selection_tint_opacity(tint_opacity_);
    }
    for (QAction* action : menu_->findChildren<QAction*>()) {
        if (action->objectName().startsWith(opacity_action_prefix)) {
            // An opacity that is none of the menu's leaves every entry unchecked.
            const bool chosen =
                action->objectName().mid(opacity_action_prefix.size()).toInt() == tint_opacity_;
            if (action->isChecked() != chosen) {
                action->actionGroup()->setExclusive(false);
                action->setChecked(chosen);
                action->actionGroup()->setExclusive(true);
            }
        }
    }
    emit tint_opacity_changed(tint_opacity_);
}

void SelectionMenu::step_finished(QObject* owner, const StepResult& result) {
    update_actions();
    if (owner == this) {
        window_.statusBar()->showMessage(result.message, message_milliseconds);
    }
}

void SelectionMenu::step_refused(QObject* owner, const QString& reason) {
    update_actions();
    if (owner == this) {
        window_.statusBar()->showMessage(reason, message_milliseconds);
    }
}

} // namespace starbench::app
