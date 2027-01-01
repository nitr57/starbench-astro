// SPDX-License-Identifier: GPL-3.0-or-later

#include "image_view.h"

#include "file_io.h"
#include "icons.h"
#include "image_view_layout.h"
#include "live_histogram.h"
#include "steady_text.h"
#include "step_feedback.h"
#include "style.h"
#include "text_popup.h"

#include <starbench/display.h>

#include <QFontMetrics>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPointer>
#include <QScopeGuard>
#include <QTextDocument>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

/// Zoom factor of one step of the wheel or of Zoom In.
/// Largest zoom: image pixels shown 32 screen pixels wide.
constexpr double largest_scale = 50.0;
/// The smallest zoom, 1:50; an image so large that it fits only below that may be fitted.
constexpr double smallest_ratio = 1.0 / 50.0;
/// Width of the preview border in pixels.
constexpr double preview_border = 3.0;
/// Sizes whose zoom and position the view remembers.
constexpr std::size_t remembered_sizes = 8;
/// The boxes of words over the image (the preview marker and the selection mark): black and
/// white, so that they show on any image, and alike: the padding around their contents, square
/// corners, semibold words after an icon of the program's set.
constexpr int mark_padding_x = 6;
constexpr int mark_padding_y = 3;
constexpr int mark_icon = 16;
constexpr int mark_icon_gap = 6;
/// Distance of a box from the edges of the view.
constexpr int mark_inset = 8;
/// Room between the preview's mark and the step's mark below it.
constexpr int mark_gap = 4;
/// The line of a running step along the top edge, and the light of the frame after an applied
/// step.
constexpr int step_line = 3;
constexpr double step_flash_width = 3.0;
/// The most lines the message of a step's end and the reason of a failed preview take.
constexpr int mark_message_lines = 3;
/// The symbol of a failed step in its mark: the problem orange of the dark theme, which shows on
/// the black of the mark in either theme.
constexpr QRgb step_problem = 0xff9e80;

QFont mark_font(const QFont& font) {
    QFont semibold = font;
    semibold.setWeight(QFont::DemiBold);
    return semibold;
}

/// The height of the first line of a box: the icon or a line of the words, whichever is higher.
int mark_line_height(const QFontMetrics& metrics) { return std::max(metrics.height(), mark_icon); }

/// Paints the box of a mark with its top left at corner and the given size, its icon and its
/// words in the first line (cut with an ellipsis where they do not fit), in white on black.
void paint_mark(QPainter& painter, const QRect& box, Icon icon, const QString& text) {
    painter.save();
    painter.fillRect(box, QColor(0, 0, 0, 200));
    const QFont font = mark_font(painter.font());
    const QFontMetrics metrics(font);
    const int line = mark_line_height(metrics);
    const QRect first(box.left() + mark_padding_x, box.top() + mark_padding_y,
                      box.width() - 2 * mark_padding_x, line);
    draw_icon(painter, icon,
              QRectF(first.left(), first.top() + (line - mark_icon) / 2.0, mark_icon, mark_icon),
              Qt::white);
    const QRect words = first.adjusted(mark_icon + mark_icon_gap, 0, 0, 0);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(words, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                     metrics.elidedText(text, Qt::ElideRight, words.width()));
    painter.restore();
}

/// The width of a box whose words need advance pixels.
int mark_width(int advance) { return 2 * mark_padding_x + mark_icon + mark_icon_gap + advance; }

double milliseconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
        .count();
}

QSize size_of(const Image& image) {
    return QSize(static_cast<int>(image.width()), static_cast<int>(image.height()));
}

/// The image coordinate of the view's first pixel along one axis, for the origin wanted, when
/// visible image pixels of extent show: centred when the whole extent fits, otherwise within it.
double clamp_axis(double origin, double visible, double extent) {
    if (extent <= visible) {
        return (extent - visible) / 2.0;
    }
    return std::clamp(origin, 0.0, extent - visible);
}

} // namespace

/// The place of a cut text in a mark over the image, which the view paints: a click opens the
/// text whole. A widget of its own, since a tool that works in the view takes the clicks on it
/// before the view sees them. Everything else goes on to the view.
class MarkText : public QWidget {
  public:
    MarkText(const QString& name, ImageView& view) : QWidget(&view) {
        setObjectName(name);
        setCursor(Qt::PointingHandCursor);
        // The view goes on reading the values under the pointer.
        setMouseTracking(true);
        hide();
    }

    /// Puts it over a cut text, in front of what the tools lay over the view; away for an empty
    /// one. While a button that went on to the view is down it stays, without a text: Qt would
    /// drop the release of a button whose widget is hidden, and the view would go on dragging.
    void place(const QRect& rect, const QString& text) {
        text_ = text;
        rect_ = rect;
        if (passed_) {
            if (QGuiApplication::mouseButtons() != Qt::NoButton) {
                return;
            }
            passed_ = false;
            setCursor(Qt::PointingHandCursor);
        }
        if (!text_.isEmpty()) {
            setGeometry(rect_);
            raise();
        }
        setVisible(!text_.isEmpty());
    }

  protected:
    bool event(QEvent* event) override {
        if (event->type() == QEvent::ToolTip) {
            QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(),
                               Qt::mightBeRichText(text_) ? Qt::convertFromPlainText(text_) : text_,
                               this);
            return true;
        }
        return QWidget::event(event);
    }

    void mousePressEvent(QMouseEvent* event) override {
        pressed_ = event->button() == Qt::LeftButton && !passed_;
        if (!pressed_) {
            // The view's from here to the release, with its pointer.
            passed_ = true;
            unsetCursor();
        }
        event->setAccepted(pressed_);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (passed_ && event->buttons() == Qt::NoButton) {
            // The release went elsewhere.
            take_back();
        }
        event->setAccepted(pressed_);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (!pressed_ || event->button() != Qt::LeftButton) {
            if (event->buttons() == Qt::NoButton) {
                take_back();
            }
            event->ignore();
            return;
        }
        pressed_ = false;
        if (rect().contains(event->position().toPoint())) {
            TextPopup::open(text_, *this);
        }
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) {
            // The second press of two starts a drag as the first does.
            mousePressEvent(event);
            return;
        }
        event->accept();
    }

    void hideEvent(QHideEvent* event) override {
        pressed_ = false;
        QWidget::hideEvent(event);
    }

  private:
    /// Takes the clicks again, or goes away with its text, once the view has had the event.
    void take_back() {
        QMetaObject::invokeMethod(this, [this] { place(rect_, text_); }, Qt::QueuedConnection);
    }

    QRect rect_;
    QString text_;
    /// The left button went down on the text; a button went down that is the view's.
    bool pressed_ = false;
    bool passed_ = false;
};

ImageView::ImageView(ImageSession& session, QWidget* parent) : QWidget(parent), session_(session) {
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::ClickFocus);
    setMinimumSize(120, 90);
    mark_texts_[preview_reason] = new MarkText(QStringLiteral("preview_reason"), *this);
    mark_texts_[step_message] = new MarkText(QStringLiteral("step_message"), *this);
    connect(&session_, &ImageSession::shown_changed, this, &ImageView::shown_changed);
    // Choosing a layer's mask, or its pixels again, changes what the overlay shows.
    connect(&session_, &ImageSession::active_layer_changed, this, [this] { changed(); });
    // A file saved with a display stretch says so (display_stretch.h); any other image starts
    // with the samples as they are. A copy of a window takes the look of the window instead.
    choice_ = starting_choice(session_.file_display_function(),
                              display_channel_count(*session_.shown().image));
    // A stretch applied to the image switches the display stretch off, and undoing it on again
    // (display_stretch.h, "Stretches"): the session, which knows the steps, asks for both.
    session_.set_display_stretch_switch(
        {[view = QPointer<ImageView>(this)] { return view != nullptr && view->choice_.on; },
         [view = QPointer<ImageView>(this)](bool on) {
             if (view != nullptr) {
                 view->switch_display_stretch_for_step(on);
             }
         }});
    connect(&session_, &ImageSession::preview_busy_changed, this, [this] { update(); });
    step_mark_ = new StepMark(session_, this);
    connect(step_mark_, &StepMark::changed, this, &ImageView::step_mark_changed);
    connect(&session_, &ImageSession::full_preview_waits_changed, this, [this] { update(); });
    connect(&session_, &ImageSession::quick_preview_changed, this, [this] {
        quick_dirty_ = true;
        update();
        report_pointer();
    });
    connect(&LiveHistogram::of(session_), &LiveHistogram::overlay_changed, this, [this] {
        quick_dirty_ = true;
        update();
    });
    shown_size_ = size_of(*session_.shown().image);
}

QColor ImageView::preview_colour() { return workspace_accent_colour(); }

QSizeF ImageView::device_size() const { return QSizeF(size()) * devicePixelRatioF(); }

QSize ImageView::room() const { return room_.value_or(size()); }

QSizeF ImageView::device_room() const { return QSizeF(room()) * devicePixelRatioF(); }

QSizeF ImageView::laid_out_size() const {
    if (!room_) {
        return device_size();
    }
    const ScrollBarsNeeded needed = scroll_bars_needed(size_for(scale_), *room_, bar_thickness_);
    const QSize size(std::max(1, room_->width() - (needed.vertical ? bar_thickness_ : 0)),
                     std::max(1, room_->height() - (needed.horizontal ? bar_thickness_ : 0)));
    return QSizeF(size) * devicePixelRatioF();
}

void ImageView::set_room(QSize room, int bar_thickness) {
    if (room_ == room && bar_thickness_ == bar_thickness) {
        return;
    }
    room_ = room;
    bar_thickness_ = bar_thickness;
    // Fitting is for the room: the image fits it, so no scroll bar takes from it.
    if (fit_ != Fit::none) {
        const double before = scale_;
        fit_now();
        if (scale_ != before) {
            changed();
        }
    }
}

double ImageView::fit_scale() const {
    const QSizeF room = device_room();
    if (room.width() <= 0.0 || room.height() <= 0.0) {
        return 1.0;
    }
    return fitting_scale(room, Fit::whole);
}

double ImageView::fitting_scale(QSizeF device_size, Fit rule) const {
    const Image& image = *session_.shown().image;
    if (rule == Fit::none) {
        return scale_;
    }
    if (image.empty() || device_size.width() <= 0.0 || device_size.height() <= 0.0) {
        return 1.0;
    }
    const auto width = static_cast<double>(image.width());
    const auto height = static_cast<double>(image.height());
    const double whole = std::min(device_size.width() / width, device_size.height() / height);
    if (rule == Fit::whole) {
        return whole;
    }
    if (whole >= 1.0) {
        return 1.0;
    }
    // The fewest image pixels per screen pixel, a whole number, with which all of it fits.
    const double step =
        std::max(std::ceil(width / device_size.width()), std::ceil(height / device_size.height()));
    return 1.0 / std::max(1.0, step);
}

QSize ImageView::size_for(double scale) const {
    const Image& image = *session_.shown().image;
    const double ratio = devicePixelRatioF();
    // A product that should be whole but lies a rounding error above it is not rounded up.
    constexpr double slack = 1e-6;
    return QSize(
        static_cast<int>(std::ceil(static_cast<double>(image.width()) * scale / ratio - slack)),
        static_cast<int>(std::ceil(static_cast<double>(image.height()) * scale / ratio - slack)));
}

void ImageView::shown_changed() {
    const ImageSession::Shown shown = session_.shown();
    const QSize size = size_of(*shown.image);
    if (size != shown_size_) {
        const QSize old_size = shown_size_;
        shown_size_ = size;
        size_changed(old_size, size);
    } else if (fit_ != Fit::none) {
        fit_now();
    } else {
        clamp_view();
    }
    const QString problem = shown.preview_failed ? shown.preview_problem : QString();
    if (problem != preview_problem_) {
        preview_problem_ = problem;
        setToolTip(problem.isEmpty() ? QString() : tr("The preview failed: %1").arg(problem));
    }
    dirty_ = true;
    update();
    report_pointer();
}

void ImageView::size_changed(QSize old_size, QSize new_size) {
    std::erase_if(placements_,
                  [&](const Placement& placement) { return placement.size == old_size; });
    const auto known =
        std::find_if(placements_.begin(), placements_.end(),
                     [&](const Placement& placement) { return placement.size == new_size; });
    std::optional<Placement> placement;
    if (known != placements_.end()) {
        placement = *known;
        placements_.erase(known);
    }
    placements_.insert(placements_.begin(), Placement{old_size, scale_, left_, top_, fit_});
    if (placements_.size() > remembered_sizes) {
        placements_.resize(remembered_sizes);
    }
    if (placement && placement->fit == Fit::none) {
        scale_ = placement->scale;
        left_ = placement->left;
        top_ = placement->top;
        fit_ = Fit::none;
        clamp_scale();
        clamp_view();
    } else {
        fit_ = placement ? placement->fit : Fit::whole;
        fit_now();
    }
    if (dragging_) {
        // The drag goes on from here, in the coordinates of the new image.
        drag_start_ = pointer_.value_or(drag_start_);
        drag_left_ = left_;
        drag_top_ = top_;
    }
    emit view_changed();
}

void ImageView::changed() {
    dirty_ = true;
    update();
    emit view_changed();
    report_pointer();
}

void ImageView::report_pointer() {
    if (!pointer_) {
        return;
    }
    // The pointer is on a pixel of the screen; it reads the image pixel shown there, which is
    // the one under that pixel's centre.
    const double ratio = devicePixelRatioF();
    const QPointF centre((std::floor(pointer_->x() * ratio) + 0.5) / ratio,
                         (std::floor(pointer_->y() * ratio) + 0.5) / ratio);
    emit pointer_moved(image_pixel_at(centre));
}

void ImageView::fit_now() {
    if (const QSizeF room = device_room(); room.width() > 0.0 && room.height() > 0.0) {
        scale_ = fitting_scale(room, fit_ == Fit::none ? Fit::whole : fit_);
    } else {
        scale_ = 1.0;
    }
    clamp_view();
}

double ImageView::smallest_scale() const { return std::min(fit_scale(), smallest_ratio); }

void ImageView::clamp_scale() { scale_ = std::clamp(scale_, smallest_scale(), largest_scale); }

void ImageView::clamp_view() {
    const Image& image = *session_.shown().image;
    // At the size the layout gives the view for this zoom: a look applied before the bars are
    // laid out keeps an origin that is valid with them.
    const QSizeF size = laid_out_size();
    left_ = clamp_axis(left_, size.width() / scale_, static_cast<double>(image.width()));
    top_ = clamp_axis(top_, size.height() / scale_, static_cast<double>(image.height()));
}

void ImageView::zoom_to_fit() {
    fit_ = Fit::whole;
    fit_now();
    changed();
}

void ImageView::zoom_to_whole_ratio_fit() {
    fit_ = Fit::whole_ratio;
    fit_now();
    changed();
}

void ImageView::set_scale_at_centre(double scale) {
    const QSizeF size = device_size();
    set_scale(scale, QPointF(size.width() / 2.0, size.height() / 2.0));
}

ImageView::Look ImageView::look() const {
    return Look{scale_, QPointF(left_, top_), fit_, choice_, overlay_, tint_, tint_opacity_};
}

void ImageView::set_look(const Look& look) {
    choice_ = look.display_stretch;
    overlay_ = look.overlay;
    mask_visibility_overrides_.clear();
    if (look.tint.isValid()) {
        tint_ = look.tint;
    }
    tint_opacity_ = std::clamp(look.tint_opacity, 0, 100);
    fit_ = look.fit;
    if (fit_ != Fit::none) {
        fit_now();
    } else {
        scale_ = look.scale;
        left_ = look.origin.x();
        top_ = look.origin.y();
        clamp_scale();
        clamp_view();
    }
    changed();
}

void ImageView::zoom_actual_pixels() { set_scale_at_centre(1.0); }

double next_whole_ratio(double scale, int direction) {
    // A scale that is a whole ratio but for rounding counts as that ratio.
    constexpr double slack = 1e-9;
    if (direction > 0) {
        if (scale < 1.0 - slack) {
            // 1:n to the next smaller n; between two ratios, to the nearer one above.
            const double pixels = 1.0 / scale;
            return 1.0 / std::max(1.0, std::ceil(pixels * (1.0 - slack)) - 1.0);
        }
        return std::floor(scale * (1.0 + slack)) + 1.0;
    }
    if (scale > 1.0 + slack) {
        return std::max(1.0, std::ceil(scale * (1.0 - slack)) - 1.0);
    }
    return 1.0 / (std::floor(1.0 / scale * (1.0 + slack)) + 1.0);
}

void ImageView::zoom_in() { zoom_steps(1, QPointF(width() / 2.0, height() / 2.0)); }

void ImageView::zoom_out() { zoom_steps(-1, QPointF(width() / 2.0, height() / 2.0)); }

void ImageView::zoom_steps(int steps, QPointF anchor) {
    const int direction = steps > 0 ? 1 : -1;
    double scale = scale_;
    for (int step = 0; step != steps; step += direction) {
        const double next = next_whole_ratio(scale, direction);
        // Not beyond the limits of the view: the last whole ratio within them is the end.
        if (next > largest_scale || next < smallest_scale()) {
            break;
        }
        scale = next;
    }
    if (scale == scale_) {
        return;
    }
    set_scale(scale, anchor * devicePixelRatioF());
    // At the ratio that fits the view the image is fitted again, as by the command.
    if (scale_ == fitting_scale(device_room(), Fit::whole_ratio)) {
        fit_ = Fit::whole_ratio;
        fit_now();
        changed();
    }
}

void ImageView::zoom_by(double factor, QPointF anchor) {
    double scale = scale_ * factor;
    // Passing 1:1 stops there, so that it is easy to reach.
    if ((scale_ < 1.0 && scale > 1.0) || (scale_ > 1.0 && scale < 1.0)) {
        scale = 1.0;
    }
    set_scale(scale, anchor * devicePixelRatioF());
}

void ImageView::set_scale(double scale, QPointF device_anchor) {
    scale = std::clamp(scale, smallest_scale(), largest_scale);
    const double x = left_ + device_anchor.x() / scale_;
    const double y = top_ + device_anchor.y() / scale_;
    scale_ = scale;
    left_ = x - device_anchor.x() / scale_;
    top_ = y - device_anchor.y() / scale_;
    fit_ = Fit::none;
    clamp_view();
    changed();
}

void ImageView::set_origin(QPointF image_point) {
    left_ = image_point.x();
    top_ = image_point.y();
    fit_ = Fit::none;
    clamp_view();
    changed();
}

void ImageView::center_on(QPointF image_point) {
    const QSizeF size = device_size();
    left_ = image_point.x() - size.width() / scale_ / 2.0;
    top_ = image_point.y() - size.height() / scale_ / 2.0;
    fit_ = Fit::none;
    clamp_view();
    changed();
}

void ImageView::set_display_stretch(bool on) {
    if (on != choice_.on) {
        choice_.on = on;
        // The user's choice stands, wherever the image goes in its history.
        session_.display_stretch_set_by_user();
        changed();
    }
}

void ImageView::switch_display_stretch_for_step(bool on) {
    if (on != choice_.on) {
        choice_.on = on;
        changed();
    }
}

void ImageView::set_link_channels(bool linked) {
    if (linked == choice_.linked()) {
        return;
    }
    if (choice_.kind == DisplayStretchKind::automatic) {
        choice_.automatic.link_channels = linked;
    } else if (linked) {
        // The first channel's transfer serves all.
        choice_.by_hand.resize(1);
    } else {
        choice_.by_hand.assign(3, choice_.by_hand.empty() ? DisplayTransfer{}
                                                          : choice_.by_hand.front());
    }
    changed();
}

void ImageView::set_display_stretch_choice(const DisplayStretchChoice& choice) {
    if (choice == choice_) {
        return;
    }
    if (choice.on != choice_.on) {
        // The user's choice stands, wherever the image goes in its history.
        session_.display_stretch_set_by_user();
    }
    choice_ = choice;
    if (choice_.by_hand.size() != 1 && choice_.by_hand.size() != 3) {
        choice_.by_hand.assign(1, DisplayTransfer{});
    }
    changed();
}

std::optional<DisplayFunction>
ImageView::file_function_for(const ImageSession::Shown& shown,
                             const DisplayStretchChoice& choice) const {
    const std::optional<DisplayFunction>& function = session_.file_display_function();
    if (!shown.opened_state || !function || choice.kind != DisplayStretchKind::automatic ||
        function->name == hand_function_name || !choice.automatic_defaults()) {
        return std::nullopt;
    }
    const std::size_t channels = display_channel_count(*shown.image);
    // A choice the user changed shows: the stored function was made the other way.
    if (channels == 3 &&
        choice.automatic.link_channels != starts_with_linked_channels(function, channels)) {
        return std::nullopt;
    }
    return function;
}

DisplayStretch ImageView::stretch_of_state(const ImageSession::Shown& shown,
                                           const DisplayStretchChoice& choice) const {
    const std::size_t channels = display_channel_count(*shown.image);
    std::vector<DisplayTransfer> stored;
    if (const std::optional<DisplayFunction> function = file_function_for(shown, choice)) {
        stored = display_transfers_of(*function, channels);
    }
    if (!shown.statistics) {
        return choose_display_stretch(choice, {}, channels, stored);
    }
    return choose_display_stretch(choice, *shown.statistics, channels, stored);
}

DisplayStretch ImageView::stretch_for(const ImageSession::Shown& shown) const {
    return stretch_for(shown, choice_);
}

DisplayStretch ImageView::stretch_for(const ImageSession::Shown& shown,
                                      const DisplayStretchChoice& choice) const {
    if (!shown.preview || !choice.on) {
        return stretch_of_state(shown, choice);
    }
    if (shown.stretch_preview) {
        // The preview of a stretch is shown as the stretch leaves the image, which is how the
        // image is shown once the step is applied (display_stretch.h, "Stretches"): the switch
        // stays on, and nothing is brightened.
        DisplayStretch aside = stretch_of_state(session_.document_shown(), choice);
        aside.transfers.clear();
        aside.from_file = false;
        aside.aside = true;
        return aside;
    }
    // The transfers of the state the preview starts from, so that a slider shows its effect
    // and the quick pass needs no statistics of its result; a result with another number of
    // channels has its own.
    const ImageSession::Shown document = session_.document_shown();
    if (display_channel_count(*document.image) != display_channel_count(*shown.image)) {
        ImageSession::Shown own = shown;
        own.opened_state = false;
        return stretch_of_state(own, choice);
    }
    return stretch_of_state(document, choice);
}

DisplayStretch ImageView::shown_display_stretch() const { return stretch_for(session_.shown()); }

DisplayStretch ImageView::document_display_stretch() const {
    return stretch_for(session_.document_shown());
}

DisplayStretch ImageView::document_display_stretch(const DisplayStretchChoice& choice) const {
    return stretch_for(session_.document_shown(), choice);
}

ProjectViewSettings ImageView::project_view_settings() const {
    return {{"stretch", choice_.on ? "on" : "off"},
            {"choice", choice_.kind == DisplayStretchKind::by_hand ? "by-hand" : "automatic"},
            {"together", link_channels() ? "true" : "false"}};
}

std::optional<DisplayFunction> ImageView::display_function_to_save() const {
    const ImageSession::Shown shown = session_.document_shown();
    return app::display_function_to_save(stretch_for(shown), file_function_for(shown, choice_));
}

void ImageView::set_selection_overlay(SelectionOverlay overlay) {
    if (overlay != overlay_ || !mask_visibility_overrides_.empty()) {
        mask_visibility_overrides_.clear();
        overlay_ = overlay;
        changed();
    }
}

void ImageView::toggle_mask_overlay() {
    const Document& document = session_.document();
    const LayerId layer = document.active_layer();
    if (!document.layer(layer).mask() || !session_.shown().mask) {
        return;
    }
    if (!mask_visibility_overrides_.erase(layer)) {
        mask_visibility_overrides_.insert(layer);
    }
    changed();
}

void ImageView::set_selection_tint(QColor colour) {
    if (colour.rgb() != tint_.rgb()) {
        tint_ = colour;
        changed();
    }
}

void ImageView::set_selection_tint_opacity(int percent) {
    percent = std::clamp(percent, 0, 100);
    if (percent != tint_opacity_) {
        tint_opacity_ = percent;
        changed();
    }
}

ImageSession::Shown ImageView::shown_with_overlay() const {
    ImageSession::Shown shown = session_.shown();
    // Free Transform can move an existing mask or create one where the layer no longer
    // covers the image. Keep the selection in front if it owns the overlay.
    if (stand_in_.mask && !shown.selection_preview && (shown.mask || !shown.selection.weights)) {
        if (!shown.mask) {
            const Document& document = session_.document();
            shown.mask_layer = to_qstring(document.layer(document.active_layer()).name());
        }
        shown.mask = stand_in_.mask;
    }
    return shown;
}

SelectionOverlay ImageView::overlay_for(const ImageSession::Shown& shown) const {
    if (shown.mask) {
        if (mask_visibility_overrides_.contains(session_.document().active_layer())) {
            return overlay_ == SelectionOverlay::hidden ? SelectionOverlay::tint
                                                        : SelectionOverlay::hidden;
        }
        return overlay_;
    }
    if (!shown.selection.weights) {
        return SelectionOverlay::hidden;
    }
    if (shown.selection_preview && overlay_ == SelectionOverlay::hidden) {
        return SelectionOverlay::tint;
    }
    return overlay_;
}

SelectionOverlay ImageView::overlay_in_use() const { return overlay_for(shown_with_overlay()); }

QString ImageView::selection_mark_text() const {
    const ImageSession::Shown shown = shown_with_overlay();
    const SelectionOverlay overlay = overlay_for(shown);
    QString mask_words;
    if (shown.mask && overlay != SelectionOverlay::hidden) {
        // A mask that is switched off weighs nothing in the picture: the line says so.
        if (shown.mask_off) {
            mask_words =
                overlay == SelectionOverlay::tint
                    ? tr("Mask of '%1', switched off, shown as a tint").arg(shown.mask_layer)
                    : tr("Mask of '%1', switched off, shown alone").arg(shown.mask_layer);
        } else {
            mask_words = overlay == SelectionOverlay::tint
                             ? tr("Mask of '%1' shown as a tint").arg(shown.mask_layer)
                             : tr("Mask of '%1' shown alone").arg(shown.mask_layer);
        }
    }
    if (!shown.selection.weights) {
        return mask_words;
    }
    QString text;
    if (shown.selection_preview) {
        text = shown.selection.inverted ? tr("New selection, inverted (preview)")
                                        : tr("New selection (preview)");
    } else if (!shown.selection.enabled) {
        text = tr("Selection off: processes act everywhere");
    } else {
        text = shown.selection.inverted ? tr("Selection on, inverted") : tr("Selection on");
    }
    if (!mask_words.isEmpty()) {
        text = tr("%1; %2").arg(text, mask_words);
    } else if (overlay == SelectionOverlay::selection_only) {
        text = tr("%1; the view shows the selection only").arg(text);
    }
    return text;
}

std::optional<QPoint> ImageView::image_pixel_at(QPointF widget_point) const {
    const Image& image = *session_.shown().image;
    const QPointF device = widget_point * devicePixelRatioF();
    const double x = std::floor(left_ + device.x() / scale_);
    const double y = std::floor(top_ + device.y() / scale_);
    if (x < 0.0 || y < 0.0 || x >= static_cast<double>(image.width()) ||
        y >= static_cast<double>(image.height())) {
        return std::nullopt;
    }
    return QPoint(static_cast<int>(x), static_cast<int>(y));
}

QPointF ImageView::image_point_at(QPointF widget_point) const {
    const QPointF device = widget_point * devicePixelRatioF();
    return QPointF(left_ + device.x() / scale_, top_ + device.y() / scale_);
}

QPointF ImageView::widget_point_of(QPointF image_point) const {
    return QPointF((image_point.x() - left_) * scale_, (image_point.y() - top_) * scale_) /
           devicePixelRatioF();
}

void ImageView::render() {
    const auto start = std::chrono::steady_clock::now();
    const ImageSession::Shown shown = shown_with_overlay();
    const qreal ratio = devicePixelRatioF();
    const QSize size = (QSizeF(this->size()) * ratio).toSize();
    if (base_.size() != size) {
        base_ = QImage(size, QImage::Format_RGB32);
        dirty_ = true;
    }
    base_.setDevicePixelRatio(ratio);
    // The quick pass of a preview computes what the view shows (image_session.h).
    session_.show_view_area(ViewArea{left_, top_, scale_, static_cast<std::size_t>(size.width()),
                                     static_cast<std::size_t>(size.height())});
    if (size.isEmpty()) {
        frame_ = base_;
        return;
    }
    if (dirty_) {
        const std::vector<DisplayTransfer> transfers = stretch_for(shown).transfers;
        // Format_RGB32 holds 0xffRRGGBB per pixel, the layout the engine writes.
        auto* bits = reinterpret_cast<std::uint32_t*>(base_.bits());
        const auto stride = static_cast<std::size_t>(base_.bytesPerLine()) / sizeof(std::uint32_t);
        render_display(
            *shown.image, DisplayView{.left = left_, .top = top_, .scale = scale_}, transfers,
            DisplayBuffer{.pixels =
                              std::span(bits, stride * static_cast<std::size_t>(size.height())),
                          .width = static_cast<std::size_t>(size.width()),
                          .height = static_cast<std::size_t>(size.height()),
                          .stride = stride},
            workspace_colour().rgb());
        outside_ = workspace_colour().rgb();
    }
    // The frame shares the base's pixels until the stand-in or the overlay is drawn into it.
    frame_ = base_;
    render_quick(shown);
    render_stand_in(shown);
    const auto overlay = overlay_for(shown);
    render_overlay(shown, overlay);
    if (!stand_in_.image && overlay != SelectionOverlay::selection_only) {
        LiveHistogram::of(session_).draw(
            frame_, ViewArea{left_, top_, scale_, static_cast<std::size_t>(size.width()),
                             static_cast<std::size_t>(size.height())});
    }
    dirty_ = false;
    stand_in_dirty_ = false;
    quick_dirty_ = false;
    render_ms_ = milliseconds_since(start);
}

DisplayView ImageView::stand_in_view() const {
    return {.left = (left_ - stand_in_.origin.x()) / stand_in_.step,
            .top = (top_ - stand_in_.origin.y()) / stand_in_.step,
            .scale = scale_ * stand_in_.step};
}

void ImageView::render_stand_in(const ImageSession::Shown& shown) {
    if (stand_in_.image == nullptr || stand_in_.image->empty() || stand_in_.step <= 0.0 ||
        stand_in_.image->channels() != shown.image->channels()) {
        return;
    }
    QImage picture(frame_.size(), QImage::Format_ARGB32_Premultiplied);
    picture.fill(Qt::transparent);
    // Opaque pixels, 0xffRRGGBB, are valid premultiplied ones; where the stand-in does not reach
    // stays transparent (0), and the image shows there.
    auto* bits = reinterpret_cast<std::uint32_t*>(picture.bits());
    const auto stride = static_cast<std::size_t>(picture.bytesPerLine()) / sizeof(std::uint32_t);
    render_display(*stand_in_.image, stand_in_view(), stretch_for(shown).transfers,
                   DisplayBuffer{.pixels = std::span(
                                     bits, stride * static_cast<std::size_t>(picture.height())),
                                 .width = static_cast<std::size_t>(picture.width()),
                                 .height = static_cast<std::size_t>(picture.height()),
                                 .stride = stride},
                   0x00000000U);
    picture.setDevicePixelRatio(frame_.devicePixelRatio());
    QPainter painter(&frame_);
    painter.drawImage(QPointF(0.0, 0.0), picture);
}

void ImageView::render_quick(const ImageSession::Shown& shown) {
    const std::shared_ptr<const QuickPreview> quick = session_.quick_preview();
    if (!shown.quick || !quick || frame_.isNull()) {
        return;
    }
    // The display stretch of the document's state, as for the exact result (display_stretch.h).
    const std::vector<DisplayTransfer> transfers = stretch_for(shown).transfers;
    if (!transfers.empty() && transfers.size() != display_channel_count(*quick->result)) {
        // A result with other channels waits for the exact pass, which measures its own.
        return;
    }
    // Over the image shown, where the quick result covers the view; bits() detaches the frame
    // from the base.
    auto* bits = reinterpret_cast<std::uint32_t*>(frame_.bits());
    const auto stride = static_cast<std::size_t>(frame_.bytesPerLine()) / sizeof(std::uint32_t);
    const auto height = static_cast<std::size_t>(frame_.height());
    convert_quick(*quick,
                  ViewArea{left_, top_, scale_, static_cast<std::size_t>(frame_.width()), height},
                  std::span(bits, stride * height), stride, transfers);
}

void ImageView::set_stand_in(StandIn stand_in) {
    if (stand_in.image == nullptr) {
        clear_stand_in();
        return;
    }
    stand_in_ = std::move(stand_in);
    stand_in_dirty_ = true;
    update();
}

void ImageView::clear_stand_in() {
    if (stand_in_.image == nullptr) {
        return;
    }
    stand_in_ = StandIn{};
    stand_in_dirty_ = true;
    update();
}

void ImageView::set_stand_in_marker(const QString& marker) {
    if (stand_in_.image != nullptr && stand_in_.marker != marker) {
        stand_in_.marker = marker;
        update();
    }
}

void ImageView::render_overlay(const ImageSession::Shown& shown, SelectionOverlay overlay) {
    overlay_ms_ = 0.0;
    if (overlay == SelectionOverlay::hidden) {
        samples_ = QImage();
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    const bool mask = shown.mask != nullptr;
    const Image& weights = mask ? *shown.mask : *shown.selection.weights;
    const bool transformed = mask && shown.mask == stand_in_.mask;
    const Image& image = transformed ? *stand_in_.image : *shown.image;
    if (weights.width() != image.width() || weights.height() != image.height()) {
        return;
    }
    if (samples_.size() != frame_.size()) {
        samples_ = QImage(frame_.size(), QImage::Format_RGB32);
    }
    auto* bits = reinterpret_cast<std::uint32_t*>(samples_.bits());
    const auto stride = static_cast<std::size_t>(samples_.bytesPerLine()) / sizeof(std::uint32_t);
    // Without a transfer: the grey of each pixel is its sample, clipped to 0..1.
    const DisplayView view = transformed ? stand_in_view() : DisplayView{left_, top_, scale_};
    render_display(weights, view, {},
                   DisplayBuffer{.pixels = std::span(
                                     bits, stride * static_cast<std::size_t>(samples_.height())),
                                 .width = static_cast<std::size_t>(samples_.width()),
                                 .height = static_cast<std::size_t>(samples_.height()),
                                 .stride = stride},
                   selection_outside_marker);
    compose_selection_overlay(frame_, samples_, !mask && shown.selection.inverted, overlay, tint_,
                              tint_opacity_);
    overlay_ms_ = milliseconds_since(start);
}

QImage ImageView::converted_shifted(const Image& image, QPointF shift) const {
    const qreal ratio = devicePixelRatioF();
    const QSize size = (QSizeF(this->size()) * ratio).toSize();
    QImage result(size, QImage::Format_ARGB32_Premultiplied);
    result.setDevicePixelRatio(ratio);
    result.fill(Qt::transparent);
    const ImageSession::Shown shown = session_.shown();
    if (size.isEmpty() || image.width() != shown.image->width() ||
        image.height() != shown.image->height() || image.channels() != shown.image->channels()) {
        return result;
    }
    // Opaque pixels, 0xffRRGGBB, are valid premultiplied ones; outside stays transparent (0).
    auto* bits = reinterpret_cast<std::uint32_t*>(result.bits());
    const auto stride = static_cast<std::size_t>(result.bytesPerLine()) / sizeof(std::uint32_t);
    render_display(
        image, DisplayView{.left = left_ + shift.x(), .top = top_ + shift.y(), .scale = scale_},
        stretch_for(shown).transfers,
        DisplayBuffer{.pixels = std::span(bits, stride * static_cast<std::size_t>(size.height())),
                      .width = static_cast<std::size_t>(size.width()),
                      .height = static_cast<std::size_t>(size.height()),
                      .stride = stride},
        0x00000000U);
    return result;
}

QSize ImageView::thumbnail_size(QSize image, int longest) {
    if (image.isEmpty() || longest <= 0) {
        return {};
    }
    const double reduce =
        static_cast<double>(longest) / static_cast<double>(std::max(image.width(), image.height()));
    // A product that should be whole but lies a rounding error above it is not rounded up.
    constexpr double slack = 1e-6;
    return QSize(std::max(1, static_cast<int>(std::ceil(image.width() * reduce - slack))),
                 std::max(1, static_cast<int>(std::ceil(image.height() * reduce - slack))));
}

ImageView::Thumbnail ImageView::thumbnail(int longest) const {
    const ImageSession::Shown shown = session_.shown();
    Thumbnail result;
    result.image = shown.image;
    result.transfers = stretch_for(shown).transfers;
    result.outside = workspace_colour().rgb();
    result.size = thumbnail_size(size_of(*shown.image), longest);
    if (result.size.isEmpty()) {
        return result;
    }
    // As fit_now and clamp_view place the image in a view of that size, from an origin of 0.
    const auto width = static_cast<double>(shown.image->width());
    const auto height = static_cast<double>(shown.image->height());
    result.scale = std::min(result.size.width() / width, result.size.height() / height);
    result.origin = QPointF(clamp_axis(0.0, result.size.width() / result.scale, width),
                            clamp_axis(0.0, result.size.height() / result.scale, height));
    return result;
}

QImage ImageView::Thumbnail::render() const {
    QImage picture(size, QImage::Format_RGB32);
    if (picture.isNull() || image == nullptr) {
        return picture;
    }
    // Format_RGB32 holds 0xffRRGGBB per pixel, the layout the engine writes.
    auto* bits = reinterpret_cast<std::uint32_t*>(picture.bits());
    const auto stride = static_cast<std::size_t>(picture.bytesPerLine()) / sizeof(std::uint32_t);
    render_display(
        *image, DisplayView{.left = origin.x(), .top = origin.y(), .scale = scale}, transfers,
        DisplayBuffer{.pixels = std::span(bits, stride * static_cast<std::size_t>(size.height())),
                      .width = static_cast<std::size_t>(size.width()),
                      .height = static_cast<std::size_t>(size.height()),
                      .stride = stride},
        outside);
    return picture;
}

bool ImageView::Thumbnail::same_as(const Thumbnail& other) const {
    return image == other.image && transfers == other.transfers && size == other.size &&
           scale == other.scale && origin == other.origin && outside == other.outside;
}

QColor ImageView::display_colour(std::span<const double> values) const {
    const ImageSession::Shown shown = session_.shown();
    Image pixel(1, 1, shown.image->channels());
    for (std::size_t c = 0; c < pixel.channels() && c < values.size(); ++c) {
        pixel.at(0, 0, c) = static_cast<float>(values[c]);
    }
    std::uint32_t colour = 0;
    render_display(
        pixel, DisplayView{}, stretch_for(shown).transfers,
        DisplayBuffer{.pixels = std::span(&colour, 1), .width = 1, .height = 1, .stride = 1});
    return QColor::fromRgb(colour);
}

QImage ImageView::converted() {
    if (dirty_ || stand_in_dirty_ || quick_dirty_ ||
        frame_.size() != (QSizeF(size()) * devicePixelRatioF()).toSize()) {
        render();
    }
    return frame_;
}

void ImageView::paintEvent(QPaintEvent* /*event*/) {
    if (outside_ != workspace_colour().rgb()) {
        // Another theme: another grey around the image.
        dirty_ = true;
    }
    if (dirty_ || stand_in_dirty_ || quick_dirty_) {
        render();
    }
    QPainter painter(this);
    painter.drawImage(QPointF(0.0, 0.0), frame_);
    cut_marks_ = {};
    const auto place = qScopeGuard([this] {
        // Not while the view paints: the places are widgets on it. Something that raises itself
        // in turn (the line of Line Profile) stays in front.
        if (cut_marks_ != placed_marks_ || covers_mark_texts() != nullptr) {
            QMetaObject::invokeMethod(this, &ImageView::place_mark_texts, Qt::QueuedConnection);
        }
    });

    const ImageSession::Shown shown = session_.shown();
    paint_selection_mark(painter, shown);
    // A stand-in is a preview too, with the words of its tool.
    const bool stand_in = stand_in_.image != nullptr && !shown.preview;
    if (!shown.preview && !stand_in) {
        paint_step_mark(painter, mark_inset);
        return;
    }
    // The preview is marked by form (a dashed border and words) as well as by colour.
    painter.setRenderHint(QPainter::Antialiasing, false);
    QPen pen(preview_colour(), preview_border, Qt::CustomDashLine, Qt::FlatCap);
    pen.setDashPattern({4.0, 2.0});
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    const double inset = preview_border / 2.0;
    painter.drawRect(QRectF(rect()).adjusted(inset, inset, -inset, -inset));

    const QString text = preview_mark_text();
    const QFontMetrics metrics(mark_font(painter.font()));
    // The box within the view; the words take what is left beside the icon.
    const int widest = std::max(0, width() - 2 * mark_inset);
    const int words_room = std::max(0, widest - mark_width(0));
    // The reason of a failure goes below the words, in at most three lines within the view; the
    // tooltip has all of it, and a click on it opens it.
    const CutText reason(shown.preview_failed ? shown.preview_problem : QString(), painter.font(),
                         words_room, mark_message_lines);
    const QSize reason_size =
        shown.preview_failed && !shown.preview_problem.isEmpty() ? reason.size() : QSize(0, 0);
    // One pixel more than the advance: elidedText measures with fractional advances.
    const int advance = std::min(metrics.horizontalAdvance(text) + 1, words_room);
    const int line = mark_line_height(metrics);
    const QRect box(mark_inset, mark_inset, mark_width(std::max(advance, reason_size.width())),
                    line + 2 * mark_padding_y +
                        (reason_size.isEmpty() ? 0 : reason_size.height() + 4));
    paint_mark(painter, box, shown.preview_failed ? Icon::warning : Icon::eye, text);
    if (!reason_size.isEmpty()) {
        paint_mark_text(painter, reason,
                        {box.left() + mark_padding_x + mark_icon + mark_icon_gap,
                         box.top() + mark_padding_y + line + 4},
                        Qt::white, shown.preview_problem, preview_reason);
    }
    // The step's mark below the preview's.
    paint_step_mark(painter, box.bottom() + 1 + mark_gap);
}

void ImageView::paint_mark_text(QPainter& painter, const CutText& shown, const QPoint& at,
                                const QColor& ink, const QString& text, std::size_t which) {
    // The link in the white of the words, which shows on the box over any image.
    shown.paint(painter, at, ink, ink);
    if (shown.cut()) {
        cut_marks_.at(which) = {QRect(at, shown.size()), text};
    }
}

QWidget* ImageView::covers_mark_texts() const {
    // Tools raise what they lay over the view whenever it changes, and the view paints then.
    bool shown = false;
    for (QObject* child : children()) {
        auto* widget = qobject_cast<QWidget*>(child);
        if (widget == nullptr || widget->isHidden() || widget == stays_in_front_) {
            continue;
        }
        if (std::find(mark_texts_.begin(), mark_texts_.end(), widget) != mark_texts_.end()) {
            shown = true;
        } else if (shown && !widget->isWindow() &&
                   !widget->testAttribute(Qt::WA_TransparentForMouseEvents)) {
            return widget;
        }
    }
    return nullptr;
}

void ImageView::place_mark_texts() {
    placed_marks_ = cut_marks_;
    for (std::size_t i = 0; i < mark_texts_.size(); ++i) {
        mark_texts_.at(i)->place(placed_marks_.at(i).rect, placed_marks_.at(i).text);
    }
    if (QGuiApplication::mouseButtons() == Qt::NoButton) {
        // Raised, unless a button is down on one of them (MarkText::place).
        stays_in_front_ = nullptr;
        stays_in_front_ = covers_mark_texts();
    }
}

void ImageView::step_mark_changed() {
    const auto state = static_cast<int>(step_mark_->state());
    if (state != step_state_ || step_mark_->flash() > 0.0) {
        // Another mark, or the frame lights up: all of the view.
        step_state_ = state;
        update();
        return;
    }
    // The same mark moving: the top line and the box, with room for the box to grow.
    update(QRect(0, 0, width(), std::max(step_box_.bottom() + 1, step_line) + mark_inset));
}

void ImageView::paint_step_mark(QPainter& painter, int top) {
    const StepMark::State state = step_mark_->state();
    if (state != StepMark::State::running) {
        step_words_ = 0;
    }
    if (state == StepMark::State::hidden) {
        step_box_ = QRect();
        return;
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QColor accent = workspace_accent_colour();
    const bool running = state == StepMark::State::running;
    if (running) {
        // The share done along the top edge; a segment that moves while none is known.
        if (const std::optional<double> fraction = step_mark_->fraction()) {
            painter.fillRect(QRectF(0.0, 0.0, width() * *fraction, step_line), accent);
        } else {
            const double segment = width() / 4.0;
            const double left = step_mark_->sweep() * (width() + segment) - segment;
            painter.fillRect(QRectF(left, 0.0, segment, step_line), accent);
        }
    }
    if (const double flash = step_mark_->flash(); flash > 0.0) {
        // The frame lights up in the accent and fades.
        QColor ink = accent;
        ink.setAlphaF(static_cast<float>(flash));
        painter.setPen(QPen(ink, step_flash_width));
        painter.setBrush(Qt::NoBrush);
        const double inset = step_flash_width / 2.0;
        painter.drawRect(QRectF(rect()).adjusted(inset, inset, -inset, -inset));
    }
    painter.setOpacity(step_mark_->opacity());

    const QFont bold = mark_font(painter.font());
    const QFont plain = painter.font();
    const QFontMetrics bold_metrics(bold);
    const QFontMetrics plain_metrics(plain);
    const int line = mark_line_height(bold_metrics);
    const int words_room = std::max(0, width() - 2 * mark_inset - mark_width(0));
    const QString text = step_mark_->text();
    QRect box;
    if (running) {
        // What runs with the share done, and below it the time.
        const QString detail = step_mark_->detail();
        const int advance = std::max(bold_metrics.horizontalAdvance(text),
                                     plain_metrics.horizontalAdvance(detail)) +
                            1;
        step_words_ = std::min(std::max(step_words_, advance), words_room);
        box = QRect(mark_inset, top, mark_width(step_words_),
                    line + plain_metrics.height() + 2 * mark_padding_y);
        const QRect words(box.left() + mark_padding_x + mark_icon + mark_icon_gap,
                          box.top() + mark_padding_y, step_words_, line);
        painter.fillRect(box, QColor(0, 0, 0, 200));
        const QRectF ring(box.left() + mark_padding_x,
                          box.top() + mark_padding_y + (line - mark_icon) / 2.0, mark_icon,
                          mark_icon);
        paint_progress_ring(painter, ring.adjusted(1.0, 1.0, -1.0, -1.0), step_mark_->fraction(),
                            step_mark_->angle(), accent, QColor(255, 255, 255, 70), 2.0);
        painter.setFont(bold);
        painter.setPen(Qt::white);
        painter.drawText(words, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                         bold_metrics.elidedText(text, Qt::ElideRight, words.width()));
        painter.setFont(plain);
        painter.setPen(QColor(255, 255, 255, 190));
        painter.drawText(
            QRect(words.left(), words.bottom() + 1, words.width(), plain_metrics.height()),
            Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
            plain_metrics.elidedText(detail, Qt::ElideRight, words.width()));
    } else {
        // The end: the message, in at most a few lines; a click opens a longer one.
        const CutText message(text, bold, words_room, mark_message_lines);
        box = QRect(mark_inset, top, mark_width(message.size().width()),
                    std::max(line, message.size().height()) + 2 * mark_padding_y);
        painter.fillRect(box, QColor(0, 0, 0, 200));
        const QRectF symbol(box.left() + mark_padding_x,
                            box.top() + mark_padding_y + (line - mark_icon) / 2.0, mark_icon,
                            mark_icon);
        switch (state) {
        case StepMark::State::applied:
            draw_icon(painter, Icon::check, symbol, accent);
            break;
        case StepMark::State::failed:
            draw_icon(painter, Icon::warning, symbol, QColor::fromRgb(step_problem));
            break;
        default:
            draw_icon(painter, Icon::close, symbol, QColor(255, 255, 255, 190));
            break;
        }
        paint_mark_text(
            painter, message,
            {box.left() + mark_padding_x + mark_icon + mark_icon_gap, box.top() + mark_padding_y},
            state == StepMark::State::cancelled ? QColor(255, 255, 255, 190) : QColor(Qt::white),
            text, step_message);
    }
    step_box_ = box;
    painter.restore();
}

QString ImageView::preview_mark_text() const {
    const ImageSession::Shown shown = session_.shown();
    if (!shown.preview) {
        return stand_in_.image != nullptr ? stand_in_.marker : QString();
    }
    if (shown.preview_failed) {
        return tr("Preview failed: the image is shown unchanged");
    }
    // A preview through the selection names it where it names what it shows.
    const bool through =
        shown.selection.weights && shown.selection.enabled && !shown.whole_image_preview;
    const QString what = shown.selection_preview ? tr("Preview of the selection: not applied")
                         : shown.layer_preview   ? tr("Preview: stored in the layer once settled")
                         : through               ? tr("Preview through the selection: not applied")
                                                 : tr("Preview: not applied");
    if (shown.quick) {
        return quick_marker(what);
    }
    if (!shown.preview_result) {
        return tr("%1, computing").arg(what);
    }
    return session_.preview_busy() ? tr("%1 (updating)").arg(what) : what;
}

QString ImageView::quick_marker(const QString& what) const {
    // Only the view's blocks are computed yet: exactly when each is a pixel (stride 1), otherwise
    // the means of blocks of k by k pixels, which are exact nowhere: "reduced to 1/k".
    // A reduced copy of a process that scales gives about what the result looks like. Where the
    // exact pass waits to be asked for, Full Preview in the process window asks for it.
    const std::shared_ptr<const QuickPreview> quick = session_.quick_preview();
    const bool waits = session_.full_preview_on_request();
    const int k = quick ? static_cast<int>(quick->grid.stride) : 1;
    if (quick && quick->kind == ReducedPreview::scaled) {
        return waits ? tr("%1 (reduced to 1/%2, lengths scaled; Full Preview for the exact one)")
                           .arg(what)
                           .arg(k)
                     : tr("%1 (reduced to 1/%2, lengths scaled; the exact one follows)")
                           .arg(what)
                           .arg(k);
    }
    if (quick && quick->approximate) {
        // A layer above the change ran with what it measured before it.
        if (k == 1) {
            return waits ? tr("%1 (for the view, approximate; Full Preview for the exact one)")
                               .arg(what)
                         : tr("%1 (for the view, approximate; the exact one follows)").arg(what);
        }
        return waits ? tr("%1 (reduced to 1/%2 for the view, approximate; Full Preview for the "
                          "exact one)")
                           .arg(what)
                           .arg(k)
                     : tr("%1 (reduced to 1/%2 for the view, approximate; the exact one follows)")
                           .arg(what)
                           .arg(k);
    }
    if (quick && quick->exact_on_screen()) {
        return waits ? tr("%1 (for the view; Full Preview for the whole image)").arg(what)
                     : tr("%1 (for the view; the whole image follows)").arg(what);
    }
    return waits ? tr("%1 (reduced to 1/%2 for the view; Full Preview for the exact one)")
                       .arg(what)
                       .arg(k)
                 : tr("%1 (reduced to 1/%2 for the view; the exact one follows)").arg(what).arg(k);
}

void ImageView::paint_selection_mark(QPainter& painter, const ImageSession::Shown& shown) {
    const QString text = selection_mark_text();
    if (text.isEmpty()) {
        return;
    }
    // Marked by form (a dashed frame, filled when the selection is on, half filled when it is
    // inverted; the mask's symbol for a mask shown alone) and by words, not by colour alone.
    const QFontMetrics metrics(mark_font(painter.font()));
    const int words_room = std::max(0, width() - 2 * mark_inset - mark_width(0));
    const int advance = std::min(metrics.horizontalAdvance(text) + 1, words_room);
    const int height = mark_line_height(metrics) + 2 * mark_padding_y;
    const QRect box(mark_inset, this->height() - mark_inset - height, mark_width(advance), height);
    const bool on = shown.selection.enabled || shown.selection_preview;
    paint_mark(painter, box,
               !shown.selection.weights   ? Icon::mask
               : !on                      ? Icon::selection_off
               : shown.selection.inverted ? Icon::selection_inverted
                                          : Icon::selection_on,
               text);
}

void ImageView::resizeEvent(QResizeEvent* /*event*/) {
    if (fit_ != Fit::none) {
        fit_now();
    } else {
        clamp_view();
    }
    dirty_ = true;
    emit view_changed();
    report_pointer();
}

void ImageView::wheelEvent(QWheelEvent* event) {
    step_mark_->dismiss();
    // One step per notch of the wheel; a device that reports finer turns adds them up.
    const int turned = event->angleDelta().y();
    if ((turned > 0 && wheel_rest_ < 0) || (turned < 0 && wheel_rest_ > 0)) {
        wheel_rest_ = 0;
    }
    wheel_rest_ += turned;
    const int steps = wheel_rest_ / 120;
    if (steps != 0) {
        wheel_rest_ -= steps * 120;
        zoom_steps(steps, event->position());
    }
    event->accept();
}

void ImageView::mousePressEvent(QMouseEvent* event) {
    step_mark_->dismiss();
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        dragging_ = true;
        drag_start_ = event->position();
        drag_left_ = left_;
        drag_top_ = top_;
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void ImageView::mouseMoveEvent(QMouseEvent* event) {
    pointer_ = event->position();
    if (dragging_ && event->buttons() == Qt::NoButton &&
        QGuiApplication::mouseButtons() == Qt::NoButton) {
        // The release went elsewhere, as to a dialog that opened during the drag. Qt itself sends
        // a move without buttons when a widget comes or goes under the pointer.
        end_drag();
    }
    if (dragging_) {
        const auto before = origin();
        const QPointF moved = (event->position() - drag_start_) * devicePixelRatioF();
        left_ = drag_left_ - moved.x() / scale_;
        top_ = drag_top_ - moved.y() / scale_;
        fit_ = Fit::none;
        clamp_view();
        dirty_ = true;
        update();
        if (origin() != before)
            emit panned();
        emit view_changed();
    }
    report_pointer();
}

void ImageView::mouseReleaseEvent(QMouseEvent* event) {
    if ((event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) && dragging_) {
        end_drag();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void ImageView::end_drag() {
    dragging_ = false;
    unsetCursor();
}

void ImageView::leaveEvent(QEvent* /*event*/) {
    pointer_.reset();
    emit pointer_moved(std::nullopt);
}

} // namespace starbench::app
