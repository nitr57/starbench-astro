// SPDX-License-Identifier: GPL-3.0-or-later

// Picking on an image: the state in which a window takes the clicks on an image for itself, such
// as Pick on Image of Halo Removal and Colour Ranges and Draw on Image of Line Profile. The user
// switches it on with a button of the window; while it is on, an overlay over the image's view
// takes the left button, and the chosen tool gets none of it.
//
// One window picks on an image at a time: switching it on in one switches it off in every other
// (stop_others). An overlay that also takes presses while its window does not pick (the line of
// Line Profile) learns when another one takes the clicks and lets them through meanwhile.

#pragma once

#include <QWidget>

namespace starbench::app {

class ImageView;

/// An overlay over a view, as large as the view, through which a window can pick on the image.
class PickingOverlay : public QWidget {
  public:
    explicit PickingOverlay(ImageView& view);
    ~PickingOverlay() override;

    PickingOverlay(const PickingOverlay&) = delete;
    PickingOverlay& operator=(const PickingOverlay&) = delete;
    PickingOverlay(PickingOverlay&&) = delete;
    PickingOverlay& operator=(PickingOverlay&&) = delete;

    /// Whether the window picks, also while the clicks go to the view for a moment (a pan with
    /// Space held).
    [[nodiscard]] virtual bool picking() const = 0;
    /// Ends the picking of the window, as its button does.
    virtual void stop_picking() = 0;

    /// Whether the overlay takes the clicks on the whole image for picking.
    [[nodiscard]] bool takes_clicks() const noexcept { return takes_clicks_; }

    /// Ends the picking on the view of every window but the one of own.
    static void stop_others(const ImageView& view, const PickingOverlay* own);

  protected:
    [[nodiscard]] ImageView& view() const noexcept { return view_; }
    /// Says whether the overlay takes the clicks; the other overlays of the view hear of it.
    void set_takes_clicks(bool takes);
    /// Whether another overlay of the view takes the clicks.
    [[nodiscard]] bool another_takes_clicks() const;
    /// Another overlay began or ceased to take the clicks.
    virtual void others_changed() {}

    /// Keeps the overlay as large as the view.
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void tell_others() const;

    ImageView& view_;
    bool takes_clicks_ = false;
};

} // namespace starbench::app
