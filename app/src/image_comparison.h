// SPDX-License-Identifier: GPL-3.0-or-later

// Comparing images: the user chooses open images to compare (View › Compare Images, or Compare
// in the context menu of an image's name tab), and the images chosen keep one zoom and position.
// Zooming or panning one of them, with the wheel, a drag, a command of the strip or of the View
// menu, shows the others at the same zoom and with the same point at the centre of their views,
// as View › Match View of does once (match_view): the same pixel for images of one size, the same
// place relative to the image's size otherwise. Nothing in the images changes and no step is
// added: it is looking.
//
// The submenu stays open while its switches are clicked or tapped (or taken with Enter or Space),
// so that several images can be chosen in one go; Compare All and Stop Comparing close it.
//
// The windows stay where they are, so that the images can lie side by side, or one on top of
// the other for blinking: while the active image is compared, View › Next Image and Previous
// Image (Ctrl+Tab and Ctrl+Shift+Tab) go through the compared images only (MainWindow::
// step_image), and a maximised image hands its state on as before, so that the images take
// turns in one place.
//
// An image joining shows the view of the active image if that is compared, otherwise of the
// first compared one; an image alone is not changed. A window closed leaves the comparison; with
// fewer than two images left, nothing follows any more. Stop Comparing ends it. The comparison
// lasts for the program's session and is not stored.
//
// A view follows when its zoom or its centre changed since the comparison last saw it: a change
// of the display stretch or of the layers, which also signals the view, moves nothing, and an
// image whose view cannot centre the point (at its edge) does not move the others when it is
// signalled again.

#pragma once

#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QPointer>

#include <memory>
#include <vector>

class QEvent;
class QMenu;

namespace starbench::app {

class ImageWindow;
class MainWindow;

class ImageComparison : public QObject {
    Q_OBJECT

  public:
    explicit ImageComparison(MainWindow& window);
    ~ImageComparison() override;

    ImageComparison(const ImageComparison&) = delete;
    ImageComparison& operator=(const ImageComparison&) = delete;
    ImageComparison(ImageComparison&&) = delete;
    ImageComparison& operator=(ImageComparison&&) = delete;

    /// Whether the image is compared.
    [[nodiscard]] bool compared(const ImageWindow& window) const;
    /// Adds the image to the comparison or takes it out (see the top of this file).
    void set_compared(ImageWindow& window, bool on);
    /// Takes every image out of the comparison.
    void clear();
    /// The compared images, in the order they were opened.
    [[nodiscard]] std::vector<ImageWindow*> windows() const;

    /// The submenu Compare Images, for the View menu: a switch for each open image, and Stop
    /// Comparing.
    [[nodiscard]] QMenu* menu() const noexcept { return menu_.get(); }
    /// Lists the open images in the submenu, as it does when it is about to show.
    void fill_menu();
    /// Enables the submenu while there are two images to compare, or images compared.
    void update_actions();

  signals:
    /// Images joined or left the comparison.
    void changed();

  protected:
    /// Keeps the submenu open when one of its switches is taken.
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    struct Member {
        QPointer<ImageWindow> window;
        QMetaObject::Connection connection;
        /// The zoom and the image point at the centre of the view when the comparison last saw
        /// it.
        double scale = 0.0;
        QPointF centre;
    };

    /// Shows the other compared images as source is shown, if its view changed.
    void follow(ImageWindow& source);
    /// Notes the zoom and centre of the member's view as they are now.
    static void note(Member& member);
    [[nodiscard]] Member* member_of(const ImageWindow& window);
    /// Forgets windows that are gone.
    void purge();
    /// Brings the words and the enabled state of the submenu's entries up to date while it is
    /// open.
    void refresh_menu();

    MainWindow& window_;
    std::vector<Member> members_;
    /// While following, the views changed by it are not followed in turn.
    bool following_ = false;
    std::unique_ptr<QMenu> menu_;
};

} // namespace starbench::app
