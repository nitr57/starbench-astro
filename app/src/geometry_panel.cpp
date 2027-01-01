// SPDX-License-Identifier: GPL-3.0-or-later

#include "geometry_panel.h"

#include "file_io.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "layers_panel.h"
#include "parameter_form.h"
#include "process_window.h"
#include "small_widgets.h"
#include "steady_text.h"
#include "style.h"
#include "transform_handles.h"

#include <starbench/common_area.h>
#include <starbench/document.h>
#include <starbench/geometry.h>

#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPolygonF>
#include <QPushButton>
#include <QVBoxLayout>

#include <array>
#include <cmath>
#include <string>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

constexpr double handle_half = 3.5;

/// The pointer that turns: a curved arrow, white over black, visible on any image.
QCursor turn_cursor() {
    QPixmap pixmap(24, 24);
    pixmap.fill(Qt::transparent);
    {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath arc;
        arc.arcMoveTo(QRectF(5.0, 5.0, 14.0, 14.0), 110.0);
        arc.arcTo(QRectF(5.0, 5.0, 14.0, 14.0), 110.0, 250.0);
        const QPolygonF head{QPointF(13.0, 1.5), QPointF(9.5, 5.6), QPointF(14.6, 8.4)};
        for (const auto& [colour, width] :
             {std::pair{QColor(Qt::black), 3.5}, std::pair{QColor(Qt::white), 1.5}}) {
            painter.setPen(QPen(colour, width, Qt::SolidLine, Qt::FlatCap));
            painter.setBrush(Qt::NoBrush);
            painter.drawPath(arc);
            painter.setPen(QPen(colour, width - 1.5));
            painter.setBrush(colour);
            painter.drawPolygon(head);
        }
    }
    return QCursor(pixmap, 12, 12);
}

QString method_text(const GeometryPlan& plan) {
    switch (plan.method) {
    case GeometryMethod::copy:
        return GeometryPanel::tr("samples copied unchanged");
    case GeometryMethod::interpolate:
        return GeometryPanel::tr("interpolated with %1")
            .arg(to_qstring(resampling_kernel_name(plan.kernel)));
    case GeometryMethod::bin:
        return GeometryPanel::tr("blocks of %1 × %1 pixels combined").arg(plan.factor);
    case GeometryMethod::replicate:
        return GeometryPanel::tr("each pixel repeated %1 × %1 times").arg(plan.factor);
    }
    return {};
}

} // namespace

/// The frame on the image: a child of the target's view, over the image, that draws the frame
/// and takes the presses on it; others go on to the view.
class CropOverlay final : public QWidget {
  public:
    CropOverlay(GeometryPanel& panel, ImageView& view)
        : QWidget(&view), panel_(panel), view_(view) {
        setObjectName(QStringLiteral("crop_overlay"));
        setAttribute(Qt::WA_NoSystemBackground);
        setMouseTracking(true);
        setGeometry(view.rect());
        view.installEventFilter(this);
        connect(&view, &ImageView::view_changed, this, qOverload<>(&QWidget::update));
    }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == &view_ && event->type() == QEvent::Resize) {
            setGeometry(view_.rect());
        }
        return false;
    }

    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        panel_.paint_frame(painter, view_);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton &&
            panel_.press(event->position(), event->modifiers())) {
            event->accept();
            return;
        }
        event->ignore();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (panel_.dragging()) {
            panel_.drag_to(event->position(), event->modifiers());
            event->accept();
            return;
        }
        panel_.hover(event->position());
        // The view reads the values under the pointer.
        event->ignore();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && panel_.dragging()) {
            panel_.release(event->position(), event->modifiers());
            event->accept();
            return;
        }
        event->ignore();
    }

    void leaveEvent(QEvent* /*event*/) override { panel_.hover(std::nullopt); }

  private:
    GeometryPanel& panel_;
    ImageView& view_;
};

GeometryPanel::GeometryPanel(ParameterForm& form, ProcessWindow& window)
    : QWidget(&window), form_(form), window_(window),
      crop_(window.process().declaration().identifier == "crop") {
    setObjectName(QStringLiteral("geometry_panel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    result_ = new ElidedLabel(this);
    result_->setObjectName(QStringLiteral("geometry_result"));
    // One line whatever it says: the window keeps its size.
    result_->setFixedHeight(result_->fontMetrics().height());
    result_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    layout->addWidget(result_);
    if (crop_) {
        area_button_ = new QPushButton(tr("To the Area All Frames Cover"), this);
        area_button_->setObjectName(QStringLiteral("common_area_button"));
        area_button_->setToolTip(
            tr("Sets the rectangle in pixels to the area all frames of a stack cover: the "
               "largest upright rectangle where the frames Integration or Drizzle Integration "
               "asked for have data, as the stack records it in its header. For an image that "
               "records none (an older stack, a mosaic of Join Fields, an image from another "
               "program) it looks for the largest rectangle whose pixels all hold values. Apply "
               "then crops as a step of the history, which Undo takes back."));
        connect(area_button_, &QPushButton::clicked, this, [this] { take_common_area(); });
        auto* row = new QHBoxLayout();
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(area_button_);
        row->addStretch(1);
        layout->addLayout(row);
        area_line_ = new SteadyText(this);
        area_line_->setObjectName(QStringLiteral("common_area_line"));
        area_line_->setWordWrap(true);
        area_line_->set_least_lines(2);
        layout->addWidget(area_line_);
    }
    update_result();
    update_area_line();
}

GeometryPanel::~GeometryPanel() {
    if (filtered_ != nullptr) {
        filtered_->removeEventFilter(this);
    }
    delete overlay_.data();
}

ImageSession* GeometryPanel::session() const { return window_.target(); }

void GeometryPanel::update_state() {
    update_result();
    update_area_line();
    update_overlay();
}

void GeometryPanel::update_area_line() {
    if (area_line_ == nullptr) {
        return;
    }
    const ImageSession* target = session();
    area_button_->setEnabled(target != nullptr);
    if (target == nullptr) {
        area_line_->setText(QString());
        return;
    }
    const Document& document = target->document();
    if (const auto record =
            read_common_area(document.metadata(), document.width(), document.height())) {
        const PixelRectangle& r = record->rectangle;
        area_line_->setText(
            tr("The stack records the area all frames cover: %1 × %2 pixels from %3, %4, where "
               "%5 of its %6 frames have data.")
                .arg(r.width)
                .arg(r.height)
                .arg(r.x)
                .arg(r.y)
                .arg(record->required)
                .arg(record->frames));
        return;
    }
    if (area_found_for_ == &document && !area_found_.isEmpty()) {
        area_line_->setText(area_found_);
        return;
    }
    area_found_.clear();
    area_found_for_ = nullptr;
    area_line_->setText(tr("The image records no area all frames cover. The button looks for the "
                           "largest rectangle whose pixels all hold values; of a stack that "
                           "takes away only the border no frame covers."));
}

void GeometryPanel::take_common_area() {
    ImageSession* target = session();
    if (target == nullptr) {
        return;
    }
    const Document& document = target->document();
    const std::size_t width = document.width();
    const std::size_t height = document.height();
    std::optional<PixelRectangle> rectangle;
    if (const auto record = read_common_area(document.metadata(), width, height)) {
        rectangle = record->rectangle;
    } else {
        // The image as rendered; with a preview of another size the search waits for it off.
        const std::shared_ptr<const Image>& image = target->image();
        if (!image || image->width() != width || image->height() != height) {
            area_line_->setText(tr("Switch the preview off to look for the area in the image."));
            return;
        }
        const SampleArea found = find_area_with_values(*image);
        area_found_for_ = &document;
        if (!found.refusal.empty()) {
            area_found_ = tr("The image records no area all frames cover, and its border "
                             "cannot be told from the picture: %1")
                              .arg(QString::fromStdString(found.refusal));
        } else if (found.border == EmptyBorder::none) {
            area_found_ = tr("The image records no area all frames cover, and every pixel at "
                             "its edge holds a value: there is no border to crop.");
        } else {
            rectangle = found.rectangle;
            const QString empty = found.border == EmptyBorder::zero ? tr("pixels of exactly 0")
                                                                    : tr("pixels without a value");
            area_found_ = tr("From the samples: %1 × %2 pixels from %3, %4, without the %5 "
                             "joined to the edge (%6 pixels inside kept).")
                              .arg(found.rectangle.width)
                              .arg(found.rectangle.height)
                              .arg(found.rectangle.x)
                              .arg(found.rectangle.y)
                              .arg(empty)
                              .arg(found.kept_empty_pixels);
        }
        area_line_->setText(area_found_);
    }
    if (!rectangle) {
        return;
    }
    ParameterSet parameters = form_.parameters();
    parameters.set("mode", std::string("rectangle"));
    parameters.set("left", static_cast<std::int64_t>(rectangle->x));
    parameters.set("top", static_cast<std::int64_t>(rectangle->y));
    parameters.set("width", static_cast<std::int64_t>(rectangle->width));
    parameters.set("height", static_cast<std::int64_t>(rectangle->height));
    if (parameters != form_.parameters()) {
        form_.set_parameters(parameters);
    }
}

void GeometryPanel::update_result() {
    const ImageSession* target = session();
    QString text;
    if (target == nullptr) {
        text = tr("Result: no image");
    } else {
        const Document& document = target->document();
        const ImageSize size{document.width(), document.height(), document.channels()};
        std::variant<GeometryPlan, std::string> plan;
        try {
            plan = geometry_plan(form_.parameters(), size);
        } catch (const std::exception&) {
            plan = std::string();
        }
        if (const auto* found = std::get_if<GeometryPlan>(&plan)) {
            const std::size_t bytes = found->width * found->height * size.channels * sizeof(float);
            text = tr("Result: %1 × %2 pixels, %3 a layer; %4")
                       .arg(found->width)
                       .arg(found->height)
                       .arg(memory_text(bytes), method_text(*found));
        } else {
            text = tr("Result: –");
        }
    }
    result_->setText(text);
    result_->setToolTip(text);
}

std::optional<CropFrame> GeometryPanel::frame() const {
    const ImageSession* target = session();
    if (!crop_ || target == nullptr || !isVisible() || window_.preview_on() ||
        target->shown().size_preview) {
        // Not on a preview of another size either, where the frame would lie elsewhere.
        return std::nullopt;
    }
    const Document& document = target->document();
    return crop_frame(form_.parameters(), document.width(), document.height());
}

ImageView* GeometryPanel::frame_view() const {
    return overlay_ != nullptr ? static_cast<ImageView*>(overlay_->parentWidget()) : nullptr;
}

void GeometryPanel::update_overlay() {
    if (!crop_) {
        return;
    }
    ImageView* view = nullptr;
    if (ImageSession* target = session(); target != nullptr && frame()) {
        if (auto* image_window = qobject_cast<ImageWindow*>(target->parent())) {
            view = &image_window->view();
        }
    }
    if (overlay_ != nullptr && overlay_->parentWidget() != view) {
        if (drag_) {
            drag_.reset();
        }
        delete overlay_.data();
    }
    if (filtered_ != nullptr && filtered_.data() != view) {
        filtered_->removeEventFilter(this);
        filtered_ = nullptr;
        space_ = false;
    }
    if (view != nullptr && overlay_ == nullptr) {
        overlay_ = new CropOverlay(*this, *view);
        overlay_->show();
    }
    if (view != nullptr && filtered_ == nullptr) {
        filtered_ = view;
        view->installEventFilter(this);
    }
    // Settings changed otherwise than by a drag: the changes on the image start again.
    if (!drag_ && after_drag_ && form_.parameters() != *after_drag_) {
        before_drags_.reset();
        after_drag_.reset();
    }
    if (overlay_ != nullptr) {
        overlay_->raise();
        overlay_->update();
    }
    show_pointer();
}

void GeometryPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    update_overlay();
}

void GeometryPanel::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    drag_.reset();
    update_overlay();
}

bool GeometryPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched != filtered_.data() || overlay_ == nullptr) {
        return QWidget::eventFilter(watched, event);
    }
    const QEvent::Type type = event->type();
    if (type == QEvent::FocusOut) {
        space_ = false;
        return false;
    }
    if (type != QEvent::ShortcutOverride && type != QEvent::KeyPress &&
        type != QEvent::KeyRelease) {
        return false;
    }
    auto* key = static_cast<QKeyEvent*>(event);
    const int code = key->key();
    const bool enter = code == Qt::Key_Return || code == Qt::Key_Enter;
    const bool escape = code == Qt::Key_Escape;
    // Enter and Escape are the frame's only while it has been dragged since its settings were
    // set otherwise: there is something to apply or to take back.
    const bool ours = (enter || escape) && (drag_ || before_drags_);
    if (type == QEvent::ShortcutOverride) {
        if (ours) {
            event->accept();
            return true;
        }
        return false;
    }
    if (code == Qt::Key_Space) {
        if (!key->isAutoRepeat()) {
            space_ = type == QEvent::KeyPress;
            show_pointer();
        }
        return false;
    }
    if (code == Qt::Key_Shift && drag_ && pointer_) {
        drag_to(*pointer_, key->modifiers());
        return false;
    }
    if (type != QEvent::KeyPress || !ours) {
        return false;
    }
    if (escape) {
        if (!cancel_drag()) {
            take_back_changes();
        }
    } else if (!drag_) {
        emit apply_requested();
    }
    return true;
}

CropTarget GeometryPanel::target_at(QPointF widget_point) const {
    const ImageView* view = frame_view();
    const std::optional<CropFrame> shown = frame();
    if (view == nullptr || !shown) {
        return {};
    }
    return crop_target_at(*shown, widget_point,
                          [view](QPointF point) { return view->widget_point_of(point); });
}

QString GeometryPanel::pointer_hint(CropTarget target) const {
    switch (target.grip) {
    case CropGrip::move:
        return tr("Crop frame: drag to move it (Shift keeps the move straight). Enter applies, "
                  "Esc takes changes on the image back.");
    case CropGrip::resize:
        if (target.handle % 2 == 0) {
            return tr("Crop frame: drag the corner, the opposite one stays (Shift keeps the "
                      "proportions). Enter applies, Esc takes changes on the image back.");
        }
        return tr("Crop frame: drag the edge, the opposite one stays (Shift keeps the "
                  "proportions). Enter applies, Esc takes changes on the image back.");
    case CropGrip::rotate:
        return tr("Crop frame: drag to turn it about its centre (Shift: steps of 15°). Enter "
                  "applies, Esc takes changes on the image back.");
    case CropGrip::none:
        break;
    }
    return tr("Crop frame: drag inside to move it, a handle to resize it, just outside a corner "
              "to turn it.");
}

void GeometryPanel::show_pointer() {
    if (overlay_ == nullptr) {
        return;
    }
    CropTarget target;
    if (drag_) {
        target = drag_->target;
    } else if (pointer_ && !space_) {
        target = target_at(*pointer_);
    }
    if (space_ && !drag_) {
        // The view pans.
        overlay_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        overlay_->unsetCursor();
        return;
    }
    overlay_->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    switch (target.grip) {
    case CropGrip::move:
        overlay_->setCursor(Qt::SizeAllCursor);
        break;
    case CropGrip::resize: {
        const std::optional<CropFrame> shown = frame();
        const ImageView* view = frame_view();
        if (shown && view != nullptr) {
            const auto handles = shown->handles();
            overlay_->setCursor(scale_cursor(
                view->widget_point_of(shown->centre),
                view->widget_point_of(handles[static_cast<std::size_t>(target.handle)])));
        }
        break;
    }
    case CropGrip::rotate:
        overlay_->setCursor(turn_cursor());
        break;
    case CropGrip::none:
        overlay_->unsetCursor();
        break;
    }
}

bool GeometryPanel::press(QPointF position, Qt::KeyboardModifiers /*modifiers*/) {
    const std::optional<CropFrame> shown = frame();
    const ImageView* view = frame_view();
    if (!shown || view == nullptr || space_) {
        return false;
    }
    const CropTarget target = target_at(position);
    if (target.grip == CropGrip::none) {
        return false;
    }
    if (!before_drags_) {
        before_drags_ = form_.parameters();
    }
    pressed_ = form_.parameters();
    drag_ = CropDrag{target, *shown, view->image_point_at(position)};
    pointer_ = position;
    show_pointer();
    emit hint_changed(pointer_hint(target));
    return true;
}

void GeometryPanel::drag_to(QPointF position, Qt::KeyboardModifiers modifiers) {
    const ImageView* view = frame_view();
    const ImageSession* target = session();
    if (!drag_ || view == nullptr || target == nullptr) {
        return;
    }
    pointer_ = position;
    const Document& document = target->document();
    const bool shift = modifiers.testFlag(Qt::ShiftModifier);
    const CropFrame dragged = dragged_crop_frame(*drag_, view->image_point_at(position), shift,
                                                 document.width(), document.height());
    // A frame that has not moved keeps the settings as they were: those of a frame of its own
    // would be a rectangle on the image, without a border set by the margins or the canvas.
    const bool moved = dragged != dragged_crop_frame(*drag_, drag_->press, shift, document.width(),
                                                     document.height());
    const ParameterSet parameters = moved ? crop_parameters_for(form_.parameters(), dragged,
                                                                document.width(), document.height())
                                          : *pressed_;
    after_drag_ = parameters;
    if (parameters != form_.parameters()) {
        form_.set_parameters(parameters);
    }
    if (overlay_ != nullptr) {
        overlay_->update();
    }
}

void GeometryPanel::release(QPointF position, Qt::KeyboardModifiers modifiers) {
    drag_to(position, modifiers);
    drag_.reset();
    after_drag_ = form_.parameters();
    show_pointer();
}

void GeometryPanel::hover(std::optional<QPointF> position) {
    pointer_ = position;
    if (drag_) {
        return;
    }
    show_pointer();
    emit hint_changed(position && !space_ ? pointer_hint(target_at(*position)) : QString());
}

bool GeometryPanel::cancel_drag() {
    if (!drag_) {
        return false;
    }
    drag_.reset();
    after_drag_ = pressed_;
    form_.set_parameters(*pressed_);
    show_pointer();
    return true;
}

bool GeometryPanel::take_back_changes() {
    if (!before_drags_) {
        return false;
    }
    const ParameterSet parameters = *before_drags_;
    before_drags_.reset();
    after_drag_.reset();
    form_.set_parameters(parameters);
    return true;
}

void GeometryPanel::paint_frame(QPainter& painter, const ImageView& view) const {
    const std::optional<CropFrame> shown = frame();
    if (!shown) {
        return;
    }
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPolygonF outline;
    for (const QPointF& corner : shown->corners()) {
        outline << view.widget_point_of(corner);
    }
    QPainterPath frame_path;
    frame_path.addPolygon(outline);
    frame_path.closeSubpath();
    // The image outside the frame, shaded in the colour around the images.
    QPainterPath outside;
    outside.addRect(QRectF(view.rect()));
    QColor shade = workspace_colour();
    shade.setAlpha(150);
    painter.fillPath(outside.subtracted(frame_path), shade);
    // The frame: a black line under white dashes, visible on any image.
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(Qt::black), 1.5));
    painter.drawPath(frame_path);
    QPen dashes(QColor(Qt::white), 1.5, Qt::CustomDashLine, Qt::FlatCap);
    dashes.setDashPattern({4.0, 4.0});
    painter.setPen(dashes);
    painter.drawPath(frame_path);
    // The handles; the corner that becomes the result's top left in the accent colour.
    QPointF first;
    if (const ImageSession* target = session()) {
        try {
            const auto plan = geometry_plan(
                form_.parameters(), {target->document().width(), target->document().height(), 1});
            if (const auto* found = std::get_if<GeometryPlan>(&plan)) {
                first = QPointF(found->outline()[0].x, found->outline()[0].y);
            }
        } catch (const std::exception&) {
            first = QPointF();
        }
    }
    const std::array<QPointF, 8> handles = shown->handles();
    std::size_t marked = 0;
    for (std::size_t i = 0; i < handles.size(); i += 2) {
        const QPointF d = handles[i] - first;
        const QPointF best = handles[marked] - first;
        if (std::hypot(d.x(), d.y()) < std::hypot(best.x(), best.y())) {
            marked = i;
        }
    }
    painter.setPen(QPen(QColor(Qt::black), 1.0));
    for (std::size_t i = 0; i < handles.size(); ++i) {
        painter.setBrush(i == marked ? accent_colour() : QColor(Qt::white));
        const QPointF at = view.widget_point_of(handles[i]);
        painter.drawRect(
            QRectF(at - QPointF(handle_half, handle_half), QSizeF(handle_half, handle_half) * 2.0));
    }
}

} // namespace starbench::app
