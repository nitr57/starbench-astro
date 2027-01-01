// SPDX-License-Identifier: GPL-3.0-or-later

// The view of an image window: shows what the session shows (the image, or its preview),
// converted for the screen by the engine (starbench/display.h) with the display stretch of
// display_stretch.h; zooms with the wheel around the pointer, pans by dragging (with the left
// button, or the middle button whatever tool is active; selection_tools.h draws shapes with the
// left button), and marks a preview with a dashed border in the accent colour and the words
// "Preview: not applied" (or that it is computing, or that it failed, with the reason).
//
// Size changes. A step or a preview can change the size of what is shown (crop). The view cannot
// know in general where the new image lies in the old one, so it does not try to keep the image
// content in place: when the size of what is shown changes, it remembers its zoom and position
// for the old size, and shows the new size as it last showed an image of that size (when a
// preview ends, or undo returns to the size before a crop, the user finds the view as it was), or
// fitted into the window if it never showed that size. The zoom is kept within its limits for the
// new size, a drag in progress goes on from where the pointer is, and the pixel under the pointer
// is read again.
//
// Fitting. Zoom to Fit fits the whole image into the view at the largest zoom; Zoom to
// Whole-Ratio Fit at the largest of 1:1, 1:2, 1:3 ... (never above 1:1), at which every screen
// pixel is made of whole image pixels. Both go on fitting by their rule when the view is resized
// (as the window is resized, or the size of what is shown changes), until the user zooms or pans.
// The image window (image_window.h) also fits the window to the image. Fitting is for the room
// of the view, its size without the image window's scroll bars (room).
//
// Selection. When the image has a selection, the view says so at its bottom left, with a dashed
// frame as mark and words ("Selection on", "inverted", "off"), and shows the selection overlay
// chosen (selection_overlay.h, tint by default). Without a selection the overlay follows the
// active layer’s mask, even while editing pixels. Choosing the mask for editing gives it priority
// over an existing selection. The mask symbol and layer name identify the overlay. A preview of
// a new selection always shows the selection, using the tint if the overlay is hidden.
//
// Steps. A step of the session that runs longer than a moment gets a mark at the top left, below
// the preview's mark, and a line along the top edge that grows with its share done; its end shows
// there too: applied with a check and a short light of the frame, failed with the reason until
// the next click or wheel turn in the view, cancelled quietly (step_feedback.h, StepMark).
// A message or the reason of a failed preview that needs more than three lines is cut as a
// SteadyText cuts it (steady_text.h): a click on it opens it whole and leaves the mark.

#pragma once

#include "display_stretch.h"
#include "image_session.h"
#include "selection_overlay.h"

#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QRect>
#include <QSize>
#include <QString>
#include <QWidget>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <vector>

class QPainter;

namespace starbench::app {

class CutText;
class MarkText;
class StepMark;

/// The whole ratio next to a zoom: of the zooms n:1 and 1:n (n = 1, 2, 3 ...) the smallest above
/// scale for a positive direction, the largest below it for a negative one. A scale that is a
/// whole ratio but for rounding counts as that ratio.
[[nodiscard]] double next_whole_ratio(double scale, int direction);

class ImageView : public QWidget {
    Q_OBJECT

  public:
    explicit ImageView(ImageSession& session, QWidget* parent = nullptr);
    [[nodiscard]] ImageSession& session() const noexcept { return session_; }

    /// How the zoom follows the size of the view (see the top of this file).
    enum class Fit {
        /// The zoom stays as the user set it.
        none,
        /// The largest zoom at which the whole image fits.
        whole,
        /// The largest of 1:1, 1:2, 1:3 ... at which the whole image fits.
        whole_ratio,
    };

    /// Device pixels per image pixel: 1 shows each image pixel as one pixel of the screen.
    [[nodiscard]] double scale() const noexcept { return scale_; }
    /// How the zoom follows the size of the view.
    [[nodiscard]] Fit fit() const noexcept { return fit_; }
    /// Whether the view fits the whole image into the window (Fit::whole), also when the window
    /// is resized.
    [[nodiscard]] bool fits() const noexcept { return fit_ == Fit::whole; }

    /// The zoom at which the image shown fits a view of size (in device pixels) by the rule:
    /// the largest that shows all of it (Fit::whole), the largest of 1, 1/2, 1/3 ... that does
    /// (Fit::whole_ratio), or the zoom of the view (Fit::none).
    [[nodiscard]] double fitting_scale(QSizeF device_size, Fit rule) const;
    /// The size of the view (in pixels of the widget) that shows the whole image shown at the
    /// scale, without room around it: rounded up, so that a fraction of a pixel of the background
    /// may show at the right or bottom.
    [[nodiscard]] QSize size_for(double scale) const;

    /// Fits the image into the view as it is (Fit::whole), from now on.
    void zoom_to_fit();
    /// Fits the image into the view as it is at a whole ratio (Fit::whole_ratio), from now on.
    void zoom_to_whole_ratio_fit();
    /// Shows the image at the scale around the centre of the view; the zoom stays from then on.
    void set_scale_at_centre(double scale);
    /// One image pixel per screen pixel, around the centre of the view.
    void zoom_actual_pixels();
    /// To the next whole ratio above the zoom (1:3, 1:2, 1:1, 2:1, 3:1 ...) and to the next one
    /// below it, around the centre of the view. See zoom_steps.
    void zoom_in();
    void zoom_out();
    /// Zooms by steps of whole ratios, in for positive steps and out for negative ones, keeping
    /// the image point under anchor (in widget coordinates) in place: from a zoom between two
    /// ratios the first step goes to the next ratio in that direction. The steps end at the last
    /// whole ratio within the limits of the view. Arriving at the ratio that fits the view
    /// (Fit::whole_ratio) fits the image as zoom_to_whole_ratio_fit does, from then on. The
    /// wheel of the mouse zooms by these steps, one per notch.
    void zoom_steps(int steps, QPointF anchor);
    /// Zooms by factor, keeping the image point under anchor (in widget coordinates) in place.
    void zoom_by(double factor, QPointF anchor);
    /// Moves the view so that the image point (in image pixels) is at the centre.
    void center_on(QPointF image_point);
    /// Moves the view so that the image point (in image pixels) is at its top left corner, as
    /// far as the view may be moved (the scroll bars of the image window).
    void set_origin(QPointF image_point);

    /// The room of the view (in widget pixels): its size when no scroll bar takes from it. The
    /// image window's layout (image_view_layout.h) sets it; a view without one has its own size.
    /// Zoom to Fit, Zoom to Whole-Ratio Fit and the least zoom are for the room, so that a
    /// fitted image needs no scroll bar and a bar that appears never changes the zoom. With the
    /// room the layout gives the thickness of its bars, so that the view is kept within the image
    /// at the size it has once the bars it needs are laid out, also before they are.
    [[nodiscard]] QSize room() const;
    void set_room(QSize room, int bar_thickness = 0);
    /// The size of what is shown, in image pixels.
    [[nodiscard]] QSize image_size() const noexcept { return shown_size_; }

    /// Whether the display stretch is switched on (View menu, or a click on its cell in the
    /// window's bar). The user sets it; besides, a stretch applied to the image switches it off,
    /// and undoing that stretch on again, until the user sets it (display_stretch.h,
    /// "Stretches"; ImageSession::set_display_stretch_switch). Nothing else that happens to the
    /// image changes it.
    [[nodiscard]] bool display_stretch() const noexcept { return choice_.on; }
    void set_display_stretch(bool on);
    /// Whether the display stretch brightens the channels of a colour image together (the
    /// default) or each by its own statistics (View > Stretch Channels Together; display_stretch.h,
    /// "Channels"); set by hand, whether one transfer serves all channels. Only the user sets
    /// it; it is kept while the image is grey, where it does nothing. Unlinking a stretch set by
    /// hand gives each channel the one transfer; linking it gives all the first channel's.
    [[nodiscard]] bool link_channels() const noexcept { return choice_.linked(); }
    void set_link_channels(bool linked);
    /// The whole display stretch as the user set it: the switch, automatic with its settings or
    /// set by hand with its transfers (display_stretch.h). Only the user sets it (the window
    /// Display Stretch, an icon of it, a copy of another window's); of what happens to the image
    /// only a stretch applied to it changes it, and of it only the switch.
    [[nodiscard]] const DisplayStretchChoice& display_stretch_choice() const noexcept {
        return choice_;
    }
    void set_display_stretch_choice(const DisplayStretchChoice& choice);
    /// What the display stretch does with what is shown now (see display_stretch.h): the
    /// switch, the transfers applied (none when it is off or the image needs no brightening),
    /// whether they are the display function of the image's file, and whether the channels are
    /// stretched each by itself.
    [[nodiscard]] DisplayStretch shown_display_stretch() const;
    /// The same for the document's state, also while a preview is shown: the display
    /// transformation of the image itself, with every switch of the window, as Save As records
    /// it (display_function_to_save) and as File › Export applies it "As shown".
    [[nodiscard]] DisplayStretch document_display_stretch() const;
    /// The display stretch the document's state would have with another choice, for the window
    /// Display Stretch: the automatic transfers while the stretch is off, for instance.
    [[nodiscard]] DisplayStretch document_display_stretch(const DisplayStretchChoice& choice) const;
    /// The display function a file of the image saved now records (display_stretch.h,
    /// "Saving"): for the document's state, not a preview, which saving does not write, the
    /// display function of the file while the state is the one the file holds, otherwise the
    /// display stretch the view applies; none when it is off or the identity.
    [[nodiscard]] std::optional<DisplayFunction> display_function_to_save() const;
    [[nodiscard]] ProjectViewSettings project_view_settings() const;

    /// The image pixel under a point of the widget, if the point lies on the image.
    [[nodiscard]] std::optional<QPoint> image_pixel_at(QPointF widget_point) const;
    /// The point of the image (in image pixels; pixel (i, j) is the square from (i, j) to
    /// (i + 1, j + 1)) under a point of the widget, also outside the image, and back.
    [[nodiscard]] QPointF image_point_at(QPointF widget_point) const;
    [[nodiscard]] QPointF widget_point_of(QPointF image_point) const;

    /// Image coordinates of the top left corner of the view, for tests.
    [[nodiscard]] QPointF origin() const noexcept { return QPointF(left_, top_); }

    /// What a copy of the image shows as the view shows it (ImageWindow's copies): the zoom,
    /// the position, how the zoom follows the size, the display stretch with its settings or
    /// its transfers set by hand, and the selection overlay.
    struct Look {
        double scale = 1.0;
        QPointF origin;
        Fit fit = Fit::whole;
        DisplayStretchChoice display_stretch{};
        SelectionOverlay overlay = SelectionOverlay::tint;
        QColor tint;
        int tint_opacity = selection_tint_opacity_default;
    };
    [[nodiscard]] Look look() const;
    void set_look(const Look& look);

    /// What the view shows of the image now, converted for the screen, with the stand-in if
    /// there is one, without the preview marker drawn over it; converted first if it is out of
    /// date. For tests and reviews.
    [[nodiscard]] QImage converted();

    /// The whole of what is shown, converted as the view converts it now (with the display
    /// stretch in use; without the stand-in, the selection overlay and the marks), as a view of
    /// size device pixels shows it when it fits the whole image (Fit::whole): the zoom at which
    /// the image fits, the image centred. For the picture of a minimised window
    /// (image_thumbnail.h). It holds what it reads (shared and never changed) and the colour
    /// around the image, so that render can run on any thread.
    struct Thumbnail {
        std::shared_ptr<const Image> image;
        std::vector<DisplayTransfer> transfers;
        QSize size;
        double scale = 1.0;
        QPointF origin;
        std::uint32_t outside = 0xFF000000U;

        /// The picture: size pixels of Format_RGB32, without a device pixel ratio.
        [[nodiscard]] QImage render() const;
        /// Whether render gives the same picture as other's.
        [[nodiscard]] bool same_as(const Thumbnail& other) const;
    };
    /// The thumbnail whose longer side has longest device pixels: a view of
    /// thumbnail_size(size of what is shown, longest).
    [[nodiscard]] Thumbnail thumbnail(int longest) const;
    /// The size of a picture of an image of the size whose longer side has longest pixels, the
    /// shorter one in proportion, rounded up (at least 1 pixel each).
    [[nodiscard]] static QSize thumbnail_size(QSize image, int longest);

    /// An image of the size of what is shown, such as a layer's pixels, converted as the view
    /// converts what it shows now, for every pixel of the view from the image point shift further
    /// on: what the view would show of image if it were moved by shift (in image pixels).
    /// Transparent where that point lies outside the image, and wholly transparent for an image
    /// of another size or number of channels.
    [[nodiscard]] QImage converted_shifted(const Image& image, QPointF shift) const;

    /// The colour on the screen of a pixel with these sample values (one per channel of what is
    /// shown; missing ones count as 0), converted as the view converts what it shows now, with
    /// the display stretch in use.
    [[nodiscard]] QColor display_colour(std::span<const double> values) const;

    /// Duration of the last conversion of the image for the screen, in milliseconds.
    [[nodiscard]] double last_render_milliseconds() const noexcept { return render_ms_; }

    /// Colours of the preview marker: the accent for the workspace grey around the image.
    [[nodiscard]] static QColor preview_colour();

    /// An image shown in place of what is shown (see the top of this file): its pixel (i, j)
    /// covers the image from origin + (i, j) * step to origin + (i + 1, j + 1) * step, in image
    /// pixels. It has the channels of what is shown; marker is the words of the preview marker.
    struct StandIn {
        std::shared_ptr<const Image> image;
        /// The transformed active layer's mask, on the same grid as image.
        std::shared_ptr<const Image> mask;
        QPointF origin;
        double step = 1.0;
        QString marker;
    };
    /// Shows the stand-in, replacing the one shown; one without an image takes it away.
    void set_stand_in(StandIn stand_in);
    /// Takes the stand-in away: the view shows what it showed before.
    void clear_stand_in();
    [[nodiscard]] const StandIn& stand_in() const noexcept { return stand_in_; }
    /// Changes the words of the stand-in's marker, such as when a newer one is computing.
    void set_stand_in_marker(const QString& marker);

    /// How the selection is shown (Selection menu).
    [[nodiscard]] SelectionOverlay selection_overlay() const noexcept { return overlay_; }
    void set_selection_overlay(SelectionOverlay overlay);
    /// Hide or show just the active layer's mask until the next global overlay choice.
    void toggle_mask_overlay();
    [[nodiscard]] QColor selection_tint() const noexcept { return tint_; }
    void set_selection_tint(QColor colour);
    /// The opacity of the tint over what is fully protected, in per cent (0..100).
    [[nodiscard]] int selection_tint_opacity() const noexcept { return tint_opacity_; }
    void set_selection_tint_opacity(int percent);
    /// The overlay for the selection or layer mask, hidden when neither is present.
    [[nodiscard]] SelectionOverlay overlay_in_use() const;
    /// The words identifying the selection or displayed layer mask at the bottom left.
    [[nodiscard]] QString selection_mark_text() const;
    /// The words of the mark over a preview or a stand-in, whole; empty while neither shows.
    [[nodiscard]] QString preview_mark_text() const;
    /// Duration of the last composition of the overlay (the selection converted for the screen
    /// and composed with the image), in milliseconds; 0 if the last frame had no overlay.
    [[nodiscard]] double last_overlay_milliseconds() const noexcept { return overlay_ms_; }

    /// The mark of the session's steps on the view (step_feedback.h).
    [[nodiscard]] StepMark& step_mark() const noexcept { return *step_mark_; }

  signals:
    /// Dragging moved the image inside the view.
    void panned();
    /// The zoom, position or display stretch changed.
    void view_changed();
    /// The image pixel under the pointer, or none when the pointer is not on the image; also
    /// when the image under a pointer that stands still changes (zoom, pan, another size).
    void pointer_moved(std::optional<QPoint> pixel);

  protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

  private:
    /// The zoom and position for one size of what is shown.
    struct Placement {
        QSize size;
        double scale = 1.0;
        double left = 0.0;
        double top = 0.0;
        Fit fit = Fit::whole;
    };

    void shown_changed();
    /// Remembers the placement of the old size and places the new one (see the top of the file).
    void size_changed(QSize old_size, QSize new_size);
    void fit_now();
    void clamp_view();
    /// Keeps the zoom within its limits for the image shown.
    void clamp_scale();
    [[nodiscard]] double smallest_scale() const;
    /// Emits pointer_moved for the pointer's position, if it is over the view.
    void report_pointer();
    void render();
    /// Draws the stand-in over frame_, converted as what is shown.
    void render_stand_in(const ImageSession::Shown& shown);
    [[nodiscard]] DisplayView stand_in_view() const;
    /// Draws the quick result of a preview over frame_ where it covers the view
    /// (ImageSession::quick_preview).
    void render_quick(const ImageSession::Shown& shown);
    /// The words of the preview marker while the quick result is shown, after what.
    [[nodiscard]] QString quick_marker(const QString& what) const;
    /// The display stretch of what is shown: for a preview that of the document's state
    /// (display_stretch.h, "Previews").
    [[nodiscard]] DisplayStretch stretch_for(const ImageSession::Shown& shown) const;
    /// The same with another choice than the window's.
    [[nodiscard]] DisplayStretch stretch_for(const ImageSession::Shown& shown,
                                             const DisplayStretchChoice& choice) const;
    /// The display stretch of a state by its own statistics (and the file's display function
    /// while it is the state the file holds), with the choice.
    [[nodiscard]] DisplayStretch stretch_of_state(const ImageSession::Shown& shown,
                                                  const DisplayStretchChoice& choice) const;
    /// The display function of the image's file while it describes the state: shown is the state
    /// the file holds, the display stretch is automatic with its default settings, the window
    /// links the channels as the function was made (see display_stretch.h, "Channels"), and the
    /// function is not one of a stretch set by hand; otherwise none.
    [[nodiscard]] std::optional<DisplayFunction>
    file_function_for(const ImageSession::Shown& shown, const DisplayStretchChoice& choice) const;
    [[nodiscard]] ImageSession::Shown shown_with_overlay() const;
    [[nodiscard]] SelectionOverlay overlay_for(const ImageSession::Shown& shown) const;
    void render_overlay(const ImageSession::Shown& shown, SelectionOverlay overlay);
    void paint_selection_mark(QPainter& painter, const ImageSession::Shown& shown);
    /// Paints the line of a running step along the top edge, the light of the frame after an
    /// applied one, and the step's mark with its top at top (StepMark).
    void paint_step_mark(QPainter& painter, int top);
    /// Paints a text of a mark with its top left at a point, and notes where a click opens it.
    void paint_mark_text(QPainter& painter, const CutText& shown, const QPoint& at,
                         const QColor& ink, const QString& text, std::size_t which);
    /// Puts the places of clicks where the texts were painted last.
    void place_mark_texts();
    /// What takes the mouse above a place of clicks that is shown, or null; not what stays there.
    [[nodiscard]] QWidget* covers_mark_texts() const;
    /// Repaints what the step's mark changed.
    void step_mark_changed();
    void set_scale(double scale, QPointF device_anchor);
    [[nodiscard]] double fit_scale() const;
    [[nodiscard]] QSizeF device_size() const;
    [[nodiscard]] QSizeF device_room() const;
    /// The device size of the view at the zoom once the layout has given the bars it needs
    /// their room (scroll_bars_needed); its own size without a room.
    [[nodiscard]] QSizeF laid_out_size() const;
    void changed();
    /// Switches the display stretch for a step of the image (a stretch applied, or undone and
    /// redone: ImageSession::set_display_stretch_switch), which is not the user's doing.
    void switch_display_stretch_for_step(bool on);
    /// Lets go of the image dragged with the pointer.
    void end_drag();

    ImageSession& session_;
    double scale_ = 1.0;
    /// What the wheel turned beyond whole notches, in eighths of a degree.
    int wheel_rest_ = 0;
    /// The room set by the image window's layout, and the thickness of its bars.
    std::optional<QSize> room_;
    int bar_thickness_ = 0;
    /// Image coordinates of the top left corner of the widget.
    double left_ = 0.0;
    double top_ = 0.0;
    Fit fit_ = Fit::whole;
    DisplayStretchChoice choice_;

    QImage frame_;
    bool dirty_ = true;
    /// The grey around the image in the base (workspace_colour() when it was drawn).
    QRgb outside_ = 0;
    /// What is shown, converted, without the stand-in and the selection overlay: kept so that a
    /// new stand-in does not convert the image again. stand_in_dirty_ says that only the
    /// stand-in changed since the last frame.
    QImage base_;
    StandIn stand_in_;
    bool stand_in_dirty_ = false;
    /// The quick result of a preview changed since the last frame.
    bool quick_dirty_ = false;
    double render_ms_ = 0.0;

    SelectionOverlay overlay_ = SelectionOverlay::tint;
    /// Layers whose mask visibility differs from the Selection menu's setting.
    std::set<LayerId> mask_visibility_overrides_;
    QColor tint_ = QColor::fromRgb(selection_tint_choices[0].colour);
    int tint_opacity_ = selection_tint_opacity_default;
    /// The selection's samples converted for the screen.
    QImage samples_;
    double overlay_ms_ = 0.0;

    /// The size of the image shown at the last change, and the placements of other sizes,
    /// the most recent first.
    QSize shown_size_;
    std::vector<Placement> placements_;
    /// The pointer's position over the view, in widget coordinates.
    std::optional<QPointF> pointer_;
    /// The tooltip says why the preview failed.
    QString preview_problem_;

    /// The mark of the session's steps, the box it was painted in last, the widest words of the
    /// running mark (so that the box does not twitch as the share grows) and the state painted.
    StepMark* step_mark_;
    QRect step_box_;
    int step_words_ = 0;
    int step_state_ = 0;

    /// The texts of the marks that are cut, as painted last, and the widgets over them that take
    /// the clicks: the reason of a failed preview, and the message of a step's end.
    struct CutMark {
        QRect rect;
        QString text;
        bool operator==(const CutMark&) const = default;
    };
    static constexpr std::size_t preview_reason = 0;
    static constexpr std::size_t step_message = 1;
    std::array<CutMark, 2> cut_marks_;
    std::array<CutMark, 2> placed_marks_;
    std::array<MarkText*, 2> mark_texts_{};
    /// What was in front of the widgets even after they were raised, since it raises itself.
    QPointer<QWidget> stays_in_front_;

    bool dragging_ = false;
    QPointF drag_start_;
    double drag_left_ = 0.0;
    double drag_top_ = 0.0;
};

} // namespace starbench::app
