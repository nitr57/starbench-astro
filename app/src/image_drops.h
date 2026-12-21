// SPDX-License-Identifier: GPL-3.0-or-later

// What the name tab of an image window (ImageWindow::mime_type) does when it is dragged onto
// another image window. Dropped on the empty workspace it makes a copy (MainWindow), and on a
// layer row of the layers panel it makes a mask (layers_panel.h); on an image window it lands in
// one of two zones:
//
// - the other window's name tab: that image is shown at the zoom and position of the dragged one
//   (match_view), without changing its window's size, as View > Match View of does. Nothing in
//   either image changes and no step is added: it is looking.
// - the rest of the other window's strip, the view buttons included, and its picture: the
//   dragged image becomes a new layer of the other one, as Layer > New Layer from Another Image
//   does (ImageSession::add_layer_from_image: the same rules, name, place above the active layer,
//   blend mode Normal, one step), and that window becomes the active one. With Shift held
//   when it is let go, the grey of the dragged image becomes the other one's selection instead,
//   as Selection > Selection from Image does (ImageSession::set_selection_from_image: the same
//   size, one step), the way a mask image is attached as a selection. The words of the drag
//   say that Shift does so, and say it again where the image cannot be a layer but can be the
//   selection.
//
// The zones are the widgets themselves: the name tab is exactly the tab's rectangle (zone_at), so
// that the two cannot be confused however narrow the strip is. While a dragged tab is over a
// zone where a drop would work, the zone is marked (the tab or the rest of the strip with the
// checked fill and an accent frame, the picture with an accent frame) and the status line says
// what letting go does; where it would not work (another size or pixel scale, channels without a
// rule, a running step, the image itself, an image without pixels) the pointer shows that
// nothing can be dropped and the status line says why. A drop let go there
// says why once more, in the status line and the console, since the words of the drag are gone
// with it; systems that deliver no drop there end the drag instead, which says the same.
// A dragged image does nothing on its own window; over its own name tab, where every drag
// starts, nothing is said. A minimised window shows no strip and takes no drop.
//
// A drag does not change which image is active. Pressing a name tab makes its window the active
// one, as a press anywhere in a window does; when that press goes on into a drag, the image that
// was active before it becomes the active one again (watch), so that the layers panel goes on
// showing the layers a dragged image can become the mask of.
//
// The drags reach the floating windows of the workspace (QMdiSubWindow), which take drops for the
// process icons (process_icon_workspace.h); these drops watch them too (watch) and take only the
// data of name tabs, so that the view's own mouse handling is never involved.

#pragma once

#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QString>

#include <cstdint>
#include <memory>

class QMenu;
class QWidget;

namespace starbench::app {

class ImageWindow;
class MainWindow;
struct StepResult;

/// Shows target's image at the zoom of source and with the same point of the image at the centre
/// of its view, as far as its view allows, without changing the window's size; returns that
/// point. For images of another size the point is the same pixel position if it lies inside
/// target's image, otherwise the same position relative to the image's size. Not a step.
QPointF match_view(ImageWindow& target, const ImageWindow& source);

class ImageDrops : public QObject {
    Q_OBJECT

  public:
    explicit ImageDrops(MainWindow& window);
    ~ImageDrops() override;

    ImageDrops(const ImageDrops&) = delete;
    ImageDrops& operator=(const ImageDrops&) = delete;
    ImageDrops(ImageDrops&&) = delete;
    ImageDrops& operator=(ImageDrops&&) = delete;

    /// Where a drop on an image window lands.
    enum class Zone {
        none,
        /// The name tab: match the view.
        name_tab,
        /// The rest of the strip and the picture: a new layer.
        layer,
        /// The same place with Shift held: the selection.
        selection,
    };
    /// The zone at a point of the window (in its own coordinates): none outside the window, over
    /// a window that shows no strip, and outside the strip and the view. With shift, the zone of
    /// a layer is the zone of the selection.
    [[nodiscard]] static Zone zone_at(const ImageWindow& window, QPoint point, bool shift = false);

    /// What a drop of source on target in the zone would do: whether it can, and the words for
    /// the status line (empty where nothing is said).
    struct Answer {
        bool possible = false;
        QString text;
    };
    [[nodiscard]] static Answer answer(const ImageWindow& target, const ImageWindow& source,
                                       Zone zone);

    /// Takes drops on the window, which lies in a floating window of the workspace.
    void watch(ImageWindow& window);

    /// The submenu Match View of, for the View menu: the other open images; the active image is
    /// then shown as the one chosen is (match_view).
    [[nodiscard]] QMenu* match_view_menu() const noexcept { return match_menu_.get(); }
    /// Lists the other open images in the submenu, as it does when it is about to show.
    void fill_match_view_menu();
    /// Enables the submenu while there is another image to match.
    void update_actions();

    /// The window whose zone is marked now, and the zone; for tests.
    [[nodiscard]] ImageWindow* marked_window() const { return marked_.data(); }
    [[nodiscard]] Zone marked_zone() const noexcept { return marked_zone_; }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    /// Marks the zone of the window (none takes the mark away) and shows the words.
    void mark(ImageWindow* window, Zone zone, const QString& text);
    /// Follows the active image, noting an image a mouse button made active and the one before.
    void active_changed(ImageWindow* window);
    void step_ended(QObject* owner, const QString& message);
    /// Notes what a drag over a window would do: a refusal is said again if the drag ends there.
    void note_refusal(const Answer& answer);
    /// Says in the status line and the console why a drop did not happen.
    void report_refusal(const QString& reason);

    MainWindow& window_;
    QPointer<ImageWindow> marked_;
    Zone marked_zone_ = Zone::none;
    /// The frame over the picture of the marked window.
    QPointer<QWidget> frame_;
    /// Whether the status line shows words of these drops.
    bool message_shown_ = false;
    /// The active image; the image a press made active, with the one active before it, until the
    /// events of that press are handled; and the image to make active again when the drag of the
    /// name tab pressed last starts.
    QPointer<ImageWindow> active_;
    QPointer<ImageWindow> pressed_into_;
    QPointer<ImageWindow> pressed_from_;
    QPointer<ImageWindow> drag_from_;
    QPointer<ImageWindow> restore_;
    std::unique_ptr<QMenu> match_menu_;
    /// Why a drop where the drag is now would not work; empty where it would, or nothing is
    /// said. Counted, so that the leave that forgets it does not forget a newer one.
    QString refusal_;
    std::uint64_t refusal_count_ = 0;
};

} // namespace starbench::app
