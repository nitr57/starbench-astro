// SPDX-License-Identifier: GPL-3.0-or-later

// What a minimised image window shows below its bar (minimised_windows.h): a picture of the whole
// image as its view shows it, filling the window within its frame. The bar above it gives the
// name and the buttons.
//
// The picture is ImageView::thumbnail: what the view shows (the image with its layers composed,
// or a preview's result), converted with the display stretch the view uses, reduced so that it
// fits into a square as wide as the widget (in pixels of the screen; the picture has the screen's
// pixel ratio), by the view's own conversion (starbench/display.h: the mean of the image pixels
// under each pixel of the picture). It leaves out the selection overlay, the marks and a
// stand-in. The widget is as wide as the window makes it (the width of a minimised window within
// its frame, 194 pixels with the program's style) and as high as the picture: a picture of an
// image wider than high fills it from the bar to the frame, without air around it. A picture of
// an image higher than wide is as high as the widget is wide, so that a minimised window is
// never much higher than wide, and lies in the middle between two bands of the colour around
// images in the view, as the view shows an image narrower than itself. The image's aspect ratio
// is kept in every case.
//
// Cost. The conversion reads every pixel of the image once, as the view does when it shows the
// whole image; it runs on a thread of the pool, never on the GUI thread, and only while the
// widget is shown (the window is minimised with its picture on) and the picture is out of date:
// after a step, undo or redo, a change of the layers or of the display stretch, or when it is
// drawn at another width or on a screen of another pixel ratio. A window that is not minimised,
// or whose picture is switched off, never converts it; when it is shown, the picture follows
// after a moment, and until then its place has the colour around images in the view. A newer
// picture replaces the one being converted, whose result is dropped.
//
// The widget lets the pointer through to the window, which handles dragging, double clicks and
// tooltips (MinimisedWindows).

#pragma once

#include "image_view.h"

#include <QImage>
#include <QPointer>
#include <QWidget>

#include <cstdint>
#include <optional>

class QThreadPool;

namespace starbench::app {

class ImageSession;

class ImageThumbnail : public QWidget {
    Q_OBJECT

  public:
    /// A picture of what the view of the session shows; pool converts it.
    ImageThumbnail(ImageSession& session, ImageView& view, QThreadPool& pool,
                   QWidget* parent = nullptr);

    [[nodiscard]] bool hasHeightForWidth() const override { return true; }
    /// The height of the picture at that width of the widget.
    [[nodiscard]] int heightForWidth(int width) const override;

    /// The size of the picture in pixels of the widget, at the widget's width, for what the view
    /// shows now; and at another width.
    [[nodiscard]] QSize picture_size() const;
    [[nodiscard]] QSize picture_size(int width) const;
    /// Where the picture lies in the widget: at its top, in the middle across.
    [[nodiscard]] QRect picture_rect() const;
    /// The picture shown, with the screen's pixel ratio; null before the first one is there.
    [[nodiscard]] const QImage& picture() const noexcept { return picture_; }
    /// Whether the picture shows what the view would show now.
    [[nodiscard]] bool up_to_date() const;
    /// How many pictures have been converted, for tests.
    [[nodiscard]] int conversions() const noexcept { return conversions_; }

  signals:
    /// A new picture is shown.
    void picture_changed();

  protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

  private:
    /// What the view shows or how it shows it changed.
    void changed();
    /// Converts the picture if it is out of date, on a thread of the pool.
    void refresh();
    /// The longer side of the picture in pixels of the screen at a width of the widget.
    [[nodiscard]] int device_longest(int width) const;

    QPointer<ImageSession> session_;
    QPointer<ImageView> view_;
    QThreadPool& pool_;
    QImage picture_;
    /// What picture_ shows, and what is being converted.
    std::optional<ImageView::Thumbnail> shown_;
    std::optional<ImageView::Thumbnail> converting_;
    std::uint64_t generation_ = 0;
    bool refresh_queued_ = false;
    /// The shape of the picture last laid out: another one asks the window for another height.
    QSize size_;
    int conversions_ = 0;
};

} // namespace starbench::app
