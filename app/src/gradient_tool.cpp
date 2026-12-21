// SPDX-License-Identifier: GPL-3.0-or-later

#include "gradient_tool.h"

#include "file_io.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "numbers.h"
#include "paint_tools.h"
#include "spacing.h"
#include "style.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineF>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QRadialGradient>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolBar>
#include <QToolButton>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

namespace starbench::app {

namespace {

/// How far the pointer must move, in pixels of the screen, before a press becomes a drag.
constexpr double drag_distance = 3.0;
/// How strongly the preview of a gradient on a mask tints the image at full opacity: the result
/// shows what lies below, which the preview cannot show cheaply.
constexpr double mask_tint = 0.5;
/// How far around the pixel under the pointer Ctrl+click takes the mean, in pixels.
constexpr int pick_reach = 2;
/// Colour stops of the preview of the smooth ramp.
constexpr int smooth_stops = 12;

/// The gradient over the view; mouse events pass through it.
class GradientOverlay final : public QWidget {
  public:
    GradientOverlay(const GradientTool& tool, QWidget* view) : QWidget(view), tool_(tool) {
        setObjectName(QStringLiteral("gradient_overlay"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setGeometry(view->rect());
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        if (!tool_.drawing() && !tool_.painting()) {
            return;
        }
        QPainter painter(this);
        tool_.paint(painter);
    }

  private:
    const GradientTool& tool_;
};

/// A label and a field in a row of the options.
void add_field(QHBoxLayout* row, const QString& text, QWidget* field) {
    auto* label = new QLabel(text);
    label->setBuddy(field);
    label->setContentsMargins(spacing::option_label_indent, 0, 0, 0);
    row->addWidget(label);
    row->addWidget(field);
}

QWidget* options_row(QToolBar& bar, QHBoxLayout*& row) {
    auto* widget = new QWidget(&bar);
    row = new QHBoxLayout(widget);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(spacing::tight);
    return widget;
}

/// A field of a value of the gradient for pixels.
QDoubleSpinBox* value_box(QWidget* parent, const QString& name, const QString& tip) {
    auto* box = new DecimalSpinBox(parent);
    box->setObjectName(name);
    box->setDecimals(5);
    box->setSingleStep(0.01);
    // Six of these stand in the strip: without step buttons they fit on a small screen. The
    // arrow keys and the wheel still step the value.
    box->setButtonSymbols(QAbstractSpinBox::NoButtons);
    box->setToolTip(tip);
    return box;
}

/// The mean of each channel over the pixels of image within pick_reach of pixel, leaving out
/// samples that are not finite.
std::vector<double> pick_mean(const Image& image, QPoint pixel) {
    const auto range = [](int centre, std::size_t size) {
        const int last = static_cast<int>(size) - 1;
        return std::pair{static_cast<std::size_t>(std::clamp(centre - pick_reach, 0, last)),
                         static_cast<std::size_t>(std::clamp(centre + pick_reach, 0, last))};
    };
    const auto [x0, x1] = range(pixel.x(), image.width());
    const auto [y0, y1] = range(pixel.y(), image.height());
    std::vector<double> means(image.channels(), 0.0);
    for (std::size_t c = 0; c < means.size(); ++c) {
        double sum = 0.0;
        std::size_t count = 0;
        for (std::size_t y = y0; y <= y1; ++y) {
            for (std::size_t x = x0; x <= x1; ++x) {
                const float sample = image.at(x, y, c);
                if (std::isfinite(sample)) {
                    sum += sample;
                    ++count;
                }
            }
        }
        means[c] = count > 0 ? sum / static_cast<double>(count) : 0.0;
    }
    return means;
}

/// Draws a line or a circle as the selection tools draw outlines: a black line under white
/// dashes, visible on any image.
void outline(QPainter& painter, const QPainterPath& path) {
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0, 0, 0, 220), 1.0));
    painter.drawPath(path);
    QPen dashes(Qt::white, 1.0, Qt::CustomDashLine, Qt::FlatCap);
    dashes.setDashPattern({4.0, 4.0});
    painter.setPen(dashes);
    painter.drawPath(path);
}

/// a + (b - a) t for colours, channel by channel and in alpha.
QColor blend(const QColor& a, const QColor& b, double t) {
    const auto at = [t](float x, float y) {
        return static_cast<float>(static_cast<double>(x) + (static_cast<double>(y) - x) * t);
    };
    return QColor::fromRgbF(at(a.redF(), b.redF()), at(a.greenF(), b.greenF()),
                            at(a.blueF(), b.blueF()), at(a.alphaF(), b.alphaF()));
}

} // namespace

// --- GradientTools ------------------------------------------------------------------------------

GradientTools::GradientTools(SelectionTools& tools, MainWindow& window, QToolBar& bar)
    : QObject(&tools), tools_(tools), window_(window) {
    QHBoxLayout* row = nullptr;

    // Shape, opacity and the smooth ramp.
    options_.push_back(bar.addSeparator());
    QWidget* common = options_row(bar, row);
    shape_box_ = new QComboBox(common);
    shape_box_->setObjectName(QStringLiteral("gradient_shape"));
    shape_box_->addItem(tr("Linear"));
    shape_box_->addItem(tr("Radial"));
    shape_box_->setToolTip(tr("Linear: along the line you drag, the same across it. Radial: "
                              "around where you start, out to the circle where you stop."));
    // The items name the shape; a label would take room the strip needs.
    shape_box_->setAccessibleName(tr("Shape"));
    row->addWidget(shape_box_);
    auto* opacity = new WholeSpinBox(common);
    opacity->setObjectName(QStringLiteral("gradient_opacity"));
    opacity->setRange(1, 100);
    opacity->setSuffix(QStringLiteral(" %"));
    opacity->setToolTip(tr("How much the gradient covers what it is painted on."));
    opacity_box_ = opacity;
    // The percentage identifies the field. Leave room for all six colour values in the strip.
    opacity_box_->setAccessibleName(tr("Opacity:"));
    row->addWidget(opacity_box_);
    smooth_box_ = new QCheckBox(tr("Smooth"), common);
    smooth_box_->setObjectName(QStringLiteral("gradient_smooth"));
    smooth_box_->setToolTip(tr("Eases in and out at both ends, so that no edge shows where the "
                               "gradient meets the even parts beyond it."));
    row->addWidget(smooth_box_);
    options_.push_back(bar.addWidget(common));
    connect(shape_box_, &QComboBox::currentIndexChanged, this, [this](int index) {
        set_shape(index == 1 ? GradientShape::radial : GradientShape::linear);
    });
    connect(opacity_box_, &QSpinBox::valueChanged, this,
            [this](int value) { set_opacity(value / 100.0); });
    connect(smooth_box_, &QCheckBox::toggled, this, [this](bool on) { set_smooth(on); });

    // The values for pixels: a field per channel and a swatch, at the start and at the end.
    QWidget* pixels = options_row(bar, row);
    const QString channel_names[] = {tr("red"), tr("green"), tr("blue")};
    for (const bool end : {false, true}) {
        auto* label = new QLabel(end ? tr("To:") : tr("From:"), pixels);
        label->setContentsMargins(spacing::option_label_indent, 0, 0, 0);
        row->addWidget(label);
        std::vector<QDoubleSpinBox*>& boxes = end ? end_boxes_ : start_boxes_;
        for (std::size_t c = 0; c < 3; ++c) {
            QDoubleSpinBox* box = value_box(
                pixels,
                QStringLiteral("gradient_%1_%2")
                    .arg(end ? QStringLiteral("end") : QStringLiteral("start"))
                    .arg(c),
                end ? tr("The value of the gradient's end in the %1 channel (the single channel "
                         "of a grey image); Shift+Ctrl+click on the image picks it.")
                          .arg(channel_names[c])
                    : tr("The value of the gradient's start in the %1 channel (the single "
                         "channel of a grey image); Ctrl+click on the image picks it.")
                          .arg(channel_names[c]));
            row->addWidget(box);
            boxes.push_back(box);
            connect(box, &QDoubleSpinBox::valueChanged, this, [this, end, c](double value) {
                std::vector<double> start = start_;
                std::vector<double> finish = end_;
                (end ? finish : start)[c] = value;
                set_values(std::move(start), std::move(finish));
            });
        }
        label->setBuddy(boxes.front());
        auto* swatch = new QLabel(pixels);
        swatch->setObjectName(end ? QStringLiteral("gradient_end_swatch")
                                  : QStringLiteral("gradient_start_swatch"));
        swatch->setFixedSize(18, 18);
        swatch->setToolTip(tr("The value as the image window shows it now."));
        row->addWidget(swatch);
        (end ? end_swatch_ : start_swatch_) = swatch;
    }
    const auto swap_button = [this](QWidget* parent, const QString& name) {
        auto* button = new QToolButton(parent);
        button->setObjectName(name);
        button->setText(tr("Swap"));
        button->setToolTip(tr("Exchanges the start and the end of the gradient."));
        connect(button, &QToolButton::clicked, this, &GradientTools::swap);
        return button;
    };
    row->addWidget(swap_button(pixels, QStringLiteral("gradient_swap")));
    pixel_options_ = bar.addWidget(pixels);

    // The greys for masks.
    QWidget* masks = options_row(bar, row);
    for (const bool end : {false, true}) {
        auto* box = new DecimalSpinBox(masks);
        box->setObjectName(end ? QStringLiteral("gradient_end_grey")
                               : QStringLiteral("gradient_start_grey"));
        box->setRange(0.0, 1.0);
        box->setDecimals(3);
        box->setSingleStep(0.1);
        box->setToolTip(end ? tr("The grey at the gradient's end: 1 (white) shows the layer, 0 "
                                 "(black) hides it.")
                            : tr("The grey at the gradient's start: 1 (white) shows the layer, "
                                 "0 (black) hides it."));
        add_field(row, end ? tr("To:") : tr("From:"), box);
        (end ? end_grey_box_ : start_grey_box_) = box;
        connect(box, &QDoubleSpinBox::valueChanged, this, [this, end](double value) {
            set_greys(end ? start_grey_ : value, end ? value : end_grey_);
        });
    }
    row->addWidget(swap_button(masks, QStringLiteral("gradient_swap_grey")));
    mask_options_ = bar.addWidget(masks);

    // Fill: in the Layer menu. The tool strip has no room left for it next to the brush's
    // options at the width of a small screen.
    fill_ = new QAction(tr("Fill with the Brush's &Paint"), this);
    fill_->setObjectName(QStringLiteral("fill"));
    fill_->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F));
    fill_->setStatusTip(tr("Fills the active layer, or its mask when the mask is chosen, with the "
                           "brush's paint at the brush's opacity; the selection limits it."));
    fill_->setToolTip(tr("Fill with the brush's paint at its opacity, through the selection "
                         "(%1)")
                          .arg(fill_->shortcut().toString(QKeySequence::NativeText)));
    window_.addAction(fill_);
    connect(fill_, &QAction::triggered, this, &GradientTools::fill);

    update_fields();
    connect(&window_, &MainWindow::image_opened, this, &GradientTools::image_opened);
    connect(&window_, &MainWindow::active_image_changed, this,
            &GradientTools::active_image_changed);
    for (ImageWindow* image : window_.image_windows()) {
        image_opened(image);
    }
    active_image_changed(window_.active_image_window());
    show_options(tools_.tool());
}

void GradientTools::set_shape(GradientShape shape) {
    if (shape == shape_) {
        return;
    }
    shape_ = shape;
    update_fields();
    emit options_changed();
    tools_.show_activity({});
}

void GradientTools::set_opacity(double opacity) {
    opacity = std::isfinite(opacity) ? std::clamp(opacity, 0.01, 1.0) : opacity_;
    if (opacity == opacity_) {
        update_fields();
        return;
    }
    opacity_ = opacity;
    update_fields();
    emit options_changed();
}

void GradientTools::set_smooth(bool smooth) {
    if (smooth == smooth_) {
        return;
    }
    smooth_ = smooth;
    update_fields();
    emit options_changed();
}

void GradientTools::set_values(std::vector<double> start, std::vector<double> end) {
    for (std::vector<double>* values : {&start, &end}) {
        if (values->empty()) {
            values->push_back(0.0);
        }
        // A single value (from a grey image) goes into every channel.
        values->resize(3, values->back());
        for (double& value : *values) {
            if (!std::isfinite(value)) {
                value = 0.0;
            }
        }
    }
    const bool changed = start != start_ || end != end_;
    start_ = std::move(start);
    end_ = std::move(end);
    update_fields();
    if (changed) {
        emit options_changed();
    }
}

void GradientTools::set_greys(double start, double end) {
    start = std::isfinite(start) ? std::clamp(start, 0.0, 1.0) : start_grey_;
    end = std::isfinite(end) ? std::clamp(end, 0.0, 1.0) : end_grey_;
    const bool changed = start != start_grey_ || end != end_grey_;
    start_grey_ = start;
    end_grey_ = end;
    update_fields();
    if (changed) {
        emit options_changed();
    }
}

void GradientTools::swap() {
    std::swap(start_, end_);
    std::swap(start_grey_, end_grey_);
    update_fields();
    emit options_changed();
}

std::pair<std::vector<double>, std::vector<double>>
GradientTools::values_for(const Document& document) const {
    if (paint_target(document).part == TargetPart::mask) {
        return {{start_grey_}, {end_grey_}};
    }
    std::vector<double> start(document.channels());
    std::vector<double> end(document.channels());
    for (std::size_t c = 0; c < start.size(); ++c) {
        start[c] = start_[std::min(c, start_.size() - 1)];
        end[c] = end_[std::min(c, end_.size() - 1)];
    }
    return {std::move(start), std::move(end)};
}

Gradient GradientTools::gradient(ShapePoint start, ShapePoint end) const {
    return Gradient{
        .shape = shape_, .start = start, .end = end, .smooth = smooth_, .opacity = opacity_};
}

QString GradientTools::hint(const std::optional<Gradient>& dragged) const {
    if (active_ == nullptr) {
        return tr("Gradient: open an image to paint a gradient on it.");
    }
    const ImageSession& session = active_->session();
    const Document& document = session.document();
    const Target target = paint_target(document);
    const QString layer = to_qstring(document.layer(target.layer).name());
    const QString on = target.part == TargetPart::mask
                           ? tr("Gradient on %1 › mask of %2").arg(session.name(), layer)
                           : tr("Gradient on %1 › %2").arg(session.name(), layer);
    if (const QString problem = paint_problem(document, false); !problem.isEmpty()) {
        return tr("%1: %2").arg(on, problem);
    }
    const bool linear = shape_ == GradientShape::linear;
    if (dragged) {
        const auto point = [](const ShapePoint& p) {
            return QStringLiteral("(%1, %2)").arg(p.x, 0, 'f', 1).arg(p.y, 0, 'f', 1);
        };
        const double length =
            std::hypot(dragged->end.x - dragged->start.x, dragged->end.y - dragged->start.y);
        const QString what = linear ? tr("linear from %1 to %2, %3 px long")
                                          .arg(point(dragged->start), point(dragged->end))
                                          .arg(length, 0, 'f', 1)
                                    : tr("radial around %1, radius %2 px")
                                          .arg(point(dragged->start))
                                          .arg(length, 0, 'f', 1);
        return tr("%1: %2. Release to paint it; Shift keeps 45° steps, Esc cancels.").arg(on, what);
    }
    return linear ? tr("%1: drag from where the gradient starts to where it ends; Ctrl+click "
                       "picks the start value, Shift+Ctrl+click the end value.")
                        .arg(on)
                  : tr("%1: drag from the centre of the gradient to where it ends; Ctrl+click "
                       "picks the start value, Shift+Ctrl+click the end value.")
                        .arg(on);
}

void GradientTools::show_options(SelectionTool tool) {
    shown_tool_ = tool;
    update_target();
}

void GradientTools::image_opened(ImageWindow* window) {
    if (window->view().findChild<GradientTool*>() == nullptr) {
        new GradientTool(*this, *window);
    }
}

void GradientTools::active_image_changed(ImageWindow* window) {
    for (const QMetaObject::Connection& connection : active_connections_) {
        disconnect(connection);
    }
    active_connections_.clear();
    active_ = window;
    if (window != nullptr) {
        ImageSession& session = window->session();
        for (const auto signal :
             {&ImageSession::history_changed, &ImageSession::active_layer_changed,
              &ImageSession::shown_changed}) {
            active_connections_.push_back(
                connect(&session, signal, this, &GradientTools::update_target));
        }
        active_connections_.push_back(connect(&window->view(), &ImageView::view_changed, this,
                                              &GradientTools::update_swatches));
    }
    update_target();
}

void GradientTools::fill() {
    if (active_ == nullptr) {
        return;
    }
    const PaintTools& paint = tools_.paint_tools();
    ImageSession& session = active_->session();
    session.fill(tools_.owner(), paint.paint_for(session.document()), paint.brush().opacity);
}

void GradientTools::update_target() {
    const bool chosen = shown_tool_ == SelectionTool::gradient;
    bool mask = false;
    std::size_t channels = 3;
    if (active_ != nullptr) {
        const Document& document = active_->session().document();
        mask = paint_target(document).part == TargetPart::mask;
        channels = document.channels();
        // The fields take the range of the image's samples, and at least 0 to 1.
        double lowest = 0.0;
        double highest = 1.0;
        if (const auto& statistics = active_->session().statistics()) {
            for (const ChannelStatistics& channel : *statistics) {
                if (channel.finite_count > 0) {
                    lowest = std::min(lowest, channel.minimum);
                    highest = std::max(highest, channel.maximum);
                }
            }
        }
        for (const auto* boxes : {&start_boxes_, &end_boxes_}) {
            for (QDoubleSpinBox* box : *boxes) {
                const QSignalBlocker blocker(box);
                box->setRange(lowest, highest);
            }
        }
        std::vector<double> start = start_;
        std::vector<double> end = end_;
        for (std::size_t c = 0; c < start.size(); ++c) {
            start[c] = std::clamp(start[c], lowest, highest);
            end[c] = std::clamp(end[c], lowest, highest);
        }
        set_values(std::move(start), std::move(end));
    }
    const bool colour = channels >= 3;
    for (const auto* boxes : {&start_boxes_, &end_boxes_}) {
        for (std::size_t c = 0; c < boxes->size(); ++c) {
            (*boxes)[c]->setVisible(c == 0 || colour);
        }
    }
    for (QAction* action : options_) {
        action->setVisible(chosen);
    }
    pixel_options_->setVisible(chosen && !mask);
    mask_options_->setVisible(chosen && mask);
    fill_->setEnabled(active_ != nullptr);
    update_swatches();
    if (chosen) {
        tools_.show_activity({});
    }
}

void GradientTools::update_fields() {
    const QSignalBlocker shape(shape_box_);
    const QSignalBlocker opacity(opacity_box_);
    const QSignalBlocker smooth(smooth_box_);
    shape_box_->setCurrentIndex(shape_ == GradientShape::radial ? 1 : 0);
    opacity_box_->setValue(static_cast<int>(std::lround(opacity_ * 100.0)));
    smooth_box_->setChecked(smooth_);
    for (std::size_t c = 0; c < 3; ++c) {
        const QSignalBlocker start(start_boxes_[c]);
        const QSignalBlocker end(end_boxes_[c]);
        start_boxes_[c]->setValue(start_[c]);
        end_boxes_[c]->setValue(end_[c]);
    }
    const QSignalBlocker start_grey(start_grey_box_);
    const QSignalBlocker end_grey(end_grey_box_);
    start_grey_box_->setValue(start_grey_);
    end_grey_box_->setValue(end_grey_);
    update_swatches();
}

void GradientTools::update_swatches() {
    for (const bool end : {false, true}) {
        const std::vector<double>& values = end ? end_ : start_;
        QColor colour;
        if (active_ != nullptr) {
            std::vector<double> paint(active_->session().shown().image->channels());
            for (std::size_t c = 0; c < paint.size(); ++c) {
                paint[c] = values[std::min(c, values.size() - 1)];
            }
            colour = active_->view().display_colour(paint);
        } else {
            colour = QColor::fromRgbF(static_cast<float>(std::clamp(values[0], 0.0, 1.0)),
                                      static_cast<float>(std::clamp(values[1], 0.0, 1.0)),
                                      static_cast<float>(std::clamp(values[2], 0.0, 1.0)));
        }
        QLabel* swatch = end ? end_swatch_ : start_swatch_;
        QPixmap pixmap(swatch->size());
        pixmap.fill(colour);
        QPainter painter(&pixmap);
        painter.setPen(border_colour());
        painter.drawRect(QRect(QPoint(0, 0), pixmap.size() - QSize(1, 1)));
        painter.end();
        swatch->setPixmap(pixmap);
    }
}

// --- GradientTool -------------------------------------------------------------------------------

GradientTool::GradientTool(GradientTools& tools, ImageWindow& window)
    : QObject(&window.view()), tools_(tools), window_(&window) {
    ImageView& view = window.view();
    overlay_ = new GradientOverlay(*this, &view);
    overlay_->show();
    view.installEventFilter(this);
    connect(&view, &ImageView::view_changed, this, &GradientTool::update_view);
    connect(&tools_, &GradientTools::options_changed, this, &GradientTool::update_view);
    connect(&tools_.tools(), &SelectionTools::tool_changed, this, [this] {
        cancel();
        update_cursor();
    });
    ImageSession& session = window.session();
    connect(&session, &ImageSession::busy_changed, this, [this](bool busy) {
        if (!busy && painting_) {
            painting_.reset();
            update_view();
        }
    });
    // A step that changes the size of what is shown (a crop) leaves the gradient behind.
    connect(&session, &ImageSession::shown_changed, this, [this] {
        if (window_ != nullptr && drawing_) {
            const Image& shown = *window_->session().shown().image;
            const Document& document = window_->session().document();
            if (shown.width() != document.width() || shown.height() != document.height()) {
                cancel();
            }
        }
    });
    update_cursor();
}

bool GradientTool::active() const { return tools_.tools().tool() == SelectionTool::gradient; }

std::optional<Gradient> GradientTool::gradient() const {
    if (!drawing_ || start_ == end_) {
        return std::nullopt;
    }
    return tools_.gradient(ShapePoint{start_.x(), start_.y()}, ShapePoint{end_.x(), end_.y()});
}

void GradientTool::cancel() {
    if (!drawing_) {
        return;
    }
    drawing_ = false;
    update_view();
    update_activity();
}

QPointF GradientTool::end_point(QPointF position, bool snap) const {
    const QPointF end = window_->view().image_point_at(position);
    if (!snap) {
        return end;
    }
    const QPointF delta = end - start_;
    const double length = std::hypot(delta.x(), delta.y());
    const double step = std::numbers::pi / 4.0;
    const double angle = std::round(std::atan2(delta.y(), delta.x()) / step) * step;
    // Along the axes and the diagonals exactly, without the rounding of the sine.
    const auto unit = [](double value) { return std::abs(value) < 1e-12 ? 0.0 : value; };
    return start_ + QPointF(unit(std::cos(angle)), unit(std::sin(angle))) * length;
}

void GradientTool::press(QPointF position, Qt::KeyboardModifiers modifiers) {
    ImageSession& session = window_->session();
    if (!session.may_paint(tools_.tools().owner(), false)) {
        return;
    }
    start_ = window_->view().image_point_at(position);
    end_ = start_;
    press_ = position;
    pointer_ = position;
    snap_ = modifiers.testFlag(Qt::ShiftModifier);
    drawing_ = true;
    update_view();
    update_activity();
}

void GradientTool::move(QPointF position, Qt::KeyboardModifiers modifiers) {
    pointer_ = position;
    if (!drawing_) {
        return;
    }
    snap_ = modifiers.testFlag(Qt::ShiftModifier);
    end_ = end_point(position, snap_);
    update_view();
    update_activity();
}

void GradientTool::release(QPointF position, Qt::KeyboardModifiers modifiers) {
    if (!drawing_) {
        return;
    }
    snap_ = modifiers.testFlag(Qt::ShiftModifier);
    end_ = end_point(position, snap_);
    const bool dragged = QLineF(press_, position).length() >= drag_distance;
    const std::optional<Gradient> made = dragged ? gradient() : std::nullopt;
    std::optional<Preview> shown = preview();
    drawing_ = false;
    if (made && window_ != nullptr) {
        ImageSession& session = window_->session();
        auto [start, end] = tools_.values_for(session.document());
        if (session.paint_gradient(tools_.tools().owner(), *made, std::move(start),
                                   std::move(end))) {
            painting_ = std::move(shown);
        }
    }
    update_view();
    update_activity();
}

void GradientTool::pick(QPointF position, bool end) {
    const std::optional<QPoint> pixel = window_->view().image_pixel_at(position);
    if (!pixel) {
        return;
    }
    const ImageSession& session = window_->session();
    const Document& document = session.document();
    const Target target = paint_target(document);
    if (target.part == TargetPart::mask) {
        if (const auto& mask = document.layer(target.layer).mask()) {
            const double grey = pick_mean(*mask, *pixel).front();
            tools_.set_greys(end ? tools_.start_grey() : grey, end ? grey : tools_.end_grey());
        }
        return;
    }
    // From what the image window shows, as the status line reads it.
    const QPoint corner(std::max(0, pixel->x() - pick_reach), std::max(0, pixel->y() - pick_reach));
    std::vector<double> picked =
        pick_mean(session.shown_samples(QRect(corner, *pixel + QPoint(pick_reach, pick_reach))),
                  *pixel - corner);
    tools_.set_values(end ? tools_.start_values() : std::move(picked),
                      end ? std::move(picked) : tools_.end_values());
}

std::optional<GradientTool::Preview> GradientTool::preview() const {
    const std::optional<Gradient> shown = gradient();
    if (!shown || window_ == nullptr) {
        return std::nullopt;
    }
    const Document& document = window_->session().document();
    Preview preview{.gradient = *shown, .start = {}, .end = {}, .on_mask = false};
    preview.on_mask = paint_target(document).part == TargetPart::mask;
    const auto [start, end] = tools_.values_for(document);
    if (preview.on_mask) {
        const auto grey = [](double value) {
            const auto level = static_cast<float>(value);
            return QColor::fromRgbF(level, level, level);
        };
        preview.start = grey(start.front());
        preview.end = grey(end.front());
    } else {
        preview.start = window_->view().display_colour(start);
        preview.end = window_->view().display_colour(end);
    }
    return preview;
}

void GradientTool::paint_preview(QPainter& painter, const Preview& preview) const {
    const ImageView& view = window_->view();
    const Gradient& gradient = preview.gradient;
    const QPointF start = view.widget_point_of(QPointF(gradient.start.x, gradient.start.y));
    const QPointF end = view.widget_point_of(QPointF(gradient.end.x, gradient.end.y));
    double alpha = gradient.opacity;
    if (preview.on_mask) {
        alpha *= mask_tint;
    }
    QColor first = preview.start;
    QColor last = preview.end;
    first.setAlphaF(static_cast<float>(alpha));
    last.setAlphaF(static_cast<float>(alpha));
    QGradientStops stops;
    const int count = gradient.smooth ? smooth_stops : 1;
    for (int i = 0; i <= count; ++i) {
        const double t = static_cast<double>(i) / count;
        const double s = gradient.smooth ? t * t * (3.0 - 2.0 * t) : t;
        stops.append({t, blend(first, last, s)});
    }
    const double length = QLineF(start, end).length();
    QBrush brush;
    if (gradient.shape == GradientShape::linear) {
        QLinearGradient ramp(start, end);
        ramp.setStops(stops);
        ramp.setSpread(QGradient::PadSpread);
        brush = QBrush(ramp);
    } else {
        QRadialGradient ramp(start, length);
        ramp.setStops(stops);
        ramp.setSpread(QGradient::PadSpread);
        brush = QBrush(ramp);
    }
    // Over the part of the view that shows the image.
    const Document& document = window_->session().document();
    const QRectF image(view.widget_point_of(QPointF(0.0, 0.0)),
                       view.widget_point_of(QPointF(static_cast<double>(document.width()),
                                                    static_cast<double>(document.height()))));
    painter.fillRect(image.normalized() & QRectF(view.rect()), brush);

    // The line of the drag, and the circle of a radial gradient.
    QPainterPath path;
    path.moveTo(start);
    path.lineTo(end);
    if (gradient.shape == GradientShape::radial) {
        path.addEllipse(start, length, length);
    }
    outline(painter, path);
    painter.setPen(QPen(Qt::black, 1.0));
    painter.setBrush(Qt::white);
    painter.drawEllipse(start, 3.0, 3.0);
    painter.setBrush(accent_colour());
    painter.drawEllipse(end, 3.0, 3.0);
}

void GradientTool::paint(QPainter& painter) const {
    if (window_ == nullptr) {
        return;
    }
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (painting_) {
        paint_preview(painter, *painting_);
    }
    if (drawing_) {
        if (const std::optional<Preview> shown = preview()) {
            paint_preview(painter, *shown);
        }
    }
}

void GradientTool::update_view() {
    if (overlay_ != nullptr) {
        overlay_->update();
    }
}

void GradientTool::update_cursor() {
    if (window_ == nullptr || !active()) {
        return;
    }
    ImageView& view = window_->view();
    view.setCursor(space_ ? Qt::OpenHandCursor : Qt::CrossCursor);
}

void GradientTool::update_activity() {
    if (active()) {
        tools_.tools().show_activity(drawing_ ? tools_.hint(gradient()) : QString());
    }
}

bool GradientTool::eventFilter(QObject* watched, QEvent* event) {
    if (window_ == nullptr || watched != &window_->view()) {
        return false;
    }
    const bool on = active();
    switch (event->type()) {
    case QEvent::Resize:
        overlay_->setGeometry(window_->view().rect());
        return false;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (!on || mouse->button() != Qt::LeftButton || space_) {
            return false;
        }
        pressing_ = true;
        if (mouse->modifiers().testFlag(Qt::ControlModifier)) {
            pick(mouse->position(), mouse->modifiers().testFlag(Qt::ShiftModifier));
            return true;
        }
        press(mouse->position(), mouse->modifiers());
        return true;
    }
    case QEvent::MouseMove: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (on) {
            move(mouse->position(), mouse->modifiers());
        }
        // The view reads the values under the pointer, also while a gradient is dragged.
        return false;
    }
    case QEvent::MouseButtonRelease: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        // Only the release of a press that the tool took; one that panned goes to the view.
        if (mouse->button() != Qt::LeftButton || !pressing_) {
            return false;
        }
        pressing_ = false;
        release(mouse->position(), mouse->modifiers());
        return true;
    }
    case QEvent::ShortcutOverride: {
        // Escape cancels a gradient in progress rather than acting as a shortcut.
        if (drawing_ && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            event->accept();
            return true;
        }
        return false;
    }
    case QEvent::KeyPress:
    case QEvent::KeyRelease: {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->isAutoRepeat()) {
            return false;
        }
        const bool pressed = event->type() == QEvent::KeyPress;
        if (key->key() == Qt::Key_Space) {
            space_ = pressed;
            update_cursor();
            return false;
        }
        if (key->key() == Qt::Key_Shift && drawing_) {
            snap_ = pressed;
            end_ = end_point(pointer_, snap_);
            update_view();
            update_activity();
            return false;
        }
        if (pressed && drawing_ && key->key() == Qt::Key_Escape) {
            cancel();
            return true;
        }
        return false;
    }
    case QEvent::FocusOut:
        // Keys released elsewhere are not seen.
        space_ = false;
        update_cursor();
        return false;
    default:
        return false;
    }
}

} // namespace starbench::app
