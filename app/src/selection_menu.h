// SPDX-License-Identifier: GPL-3.0-or-later

// The Selection menu of the main window. It acts on the active image:
//
// - Pointer, Rectangle Selection, Ellipse Selection, Lasso and Polygon Lasso choose the tool of
//   the image windows (selection_tools.h), which also has tool bars at the top of the window.
// - Select Stars... and Select by Range... open the process window of the selection generators
//   (star_selection, and brightness_selection, Range Selection), whose preview shows the new
//   selection as an overlay and whose button makes it, replacing or combining with the selection
//   there is.
// - Selection from Image: the grey of another open image of the same size becomes the selection
//   (stored, as the image may change or close).
// - Selection as Image: the selection as it acts (inverted, feathered, combined) opens as a new
//   grey mask image, to be worked on and attached again (mask_images.h); the image keeps its
//   selection and gets no step.
// - Invert, Clear, Feather..., Grow..., Shrink...: steps on the selection, each undoable; the
//   three with a radius ask for it in a small dialog that does not block the program.
// - Use Selection: switches the selection on or off, a step of its own, so that undo brings back
//   what the image's processes acted through.
// - Hide Selection, Show Selection as Tint (the default), Show Selection Only and Overlay
//   Colour and Opacity control the view (selection_overlay.h). The colour and opacity are saved
//   in the settings. The Layers panel shares the opacity with this menu.
//
// What the steps report goes to the console (the session logs it) and to the main window's status
// bar.

#pragma once

#include "selection_overlay.h"

#include <QObject>
#include <QPointer>
#include <QString>

#include <string_view>
#include <vector>

class QAction;
class QMenu;

namespace starbench::app {

class ImageSession;
class ImageWindow;
class MainWindow;
class MaskImages;
class ProcessWindow;
class SelectionTools;
struct StepResult;

class SelectionMenu : public QObject {
    Q_OBJECT

  public:
    /// Fills menu; window must outlive the menu.
    SelectionMenu(MainWindow& window, QMenu* menu);

    [[nodiscard]] QMenu* menu() const noexcept { return menu_; }
    /// The selection tools; their steps report through this menu.
    [[nodiscard]] SelectionTools& tools() const noexcept { return *tools_; }

    /// Open the process window of a selection generator for the active image.
    ProcessWindow* select_stars();
    ProcessWindow* select_by_brightness();

    // The steps, on the active image, as the menu's actions do; false if there is no active
    // image or the session refused.
    bool invert();
    bool clear();
    bool set_enabled(bool enabled);
    bool feather(double radius);
    bool grow(double radius);
    bool shrink(double radius);
    /// The grey of source's image (its render, not a preview) becomes the active image's selection.
    bool from_image(const ImageWindow& source);
    /// Opens the active image's selection as a new mask image (Selection as Image); false, with
    /// the reason in the status line, without an active image or a selection. The status line
    /// and the console say how it ended.
    bool as_image();
    /// Makes mask images, for this menu and for the windows of the processes that make a
    /// selection.
    [[nodiscard]] MaskImages& mask_images() const noexcept { return *mask_images_; }

    /// How the image windows show the selection, for the open windows and those opened afterwards.
    [[nodiscard]] SelectionOverlay overlay() const noexcept { return overlay_; }
    void set_overlay(SelectionOverlay overlay);
    [[nodiscard]] QColor tint() const noexcept { return tint_; }
    void set_tint(QColor colour);
    /// The opacity of the tint over what is fully protected, in per cent; kept in the settings.
    [[nodiscard]] int tint_opacity() const noexcept { return tint_opacity_; }
    void set_tint_opacity(int percent);

    /// The menu's actions, by object name, for tests and for driving the menu from outside.
    [[nodiscard]] QAction* action(const QString& object_name) const;
    /// Brings the actions up to date with the active image; the menu does so by itself.
    void update_actions();

  signals:
    void tint_opacity_changed(int percent);

  private:
    void active_image_changed(ImageWindow* window);
    void image_opened(ImageWindow* window);
    /// Opens the window of a process that makes a selection, as its entry in the menu does.
    ProcessWindow* open_selecting(std::string_view identifier);
    void ask_radius(const QString& title, const QString& label, double initial,
                    bool (SelectionMenu::*step)(double));
    void fill_image_menu();
    void step_finished(QObject* owner, const StepResult& result);
    void step_refused(QObject* owner, const QString& reason);
    [[nodiscard]] ImageSession* session() const;

    MainWindow& window_;
    QMenu* menu_;
    SelectionTools* tools_ = nullptr;
    MaskImages* mask_images_ = nullptr;
    QMenu* image_menu_ = nullptr;
    SelectionOverlay overlay_ = SelectionOverlay::tint;
    QColor tint_;
    int tint_opacity_ = selection_tint_opacity_default;
    QPointer<ImageSession> watched_;
    std::vector<QMetaObject::Connection> connections_;
};

} // namespace starbench::app
