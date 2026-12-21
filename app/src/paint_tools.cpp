// SPDX-License-Identifier: GPL-3.0-or-later

#include "paint_tools.h"

#include "clone_stamp.h"
#include "file_io.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "numbers.h"
#include "spacing.h"
#include "style.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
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
#include <utility>

namespace starbench::app {

namespace {

/// The least distance between two points of a stroke, in pixels of the screen.
constexpr double stroke_step = 1.0;
/// How strongly the preview of the eraser, and of the brush on a mask, covers the image at full
/// opacity: the result shows what lies below, which the preview cannot show cheaply.
constexpr double mask_tint = 0.5;
/// How far around the pixel under the pointer Ctrl+click takes the mean, in pixels.
constexpr int pick_reach = 2;
/// How strongly the falloff's tint covers the image where the brush paints fully.
constexpr double falloff_tint = 0.45;

/// The footprint of a brush as starbench/brush.h defines it: 1 out to the distance a from its
/// centre (in pixels of the image), a smoothstep down to 0 at b.
struct Footprint {
    double a = 0.0;
    double b = 0.0;

    explicit Footprint(const Brush& brush) {
        const double radius = brush.diameter / 2.0;
        a = brush.hardness * radius;
        b = radius;
        if (b - a < 1.0) {
            const double middle = (a + b) / 2.0;
            a = middle - 0.5;
            b = middle + 0.5;
        }
    }

    [[nodiscard]] double at(double r) const {
        if (r <= a) {
            return 1.0;
        }
        if (r >= b) {
            return 0.0;
        }
        const double t = (b - r) / (b - a);
        return t * t * (3.0 - 2.0 * t);
    }
};

/// The pointer that picks the paint: a cross with a filled square.
QCursor pick_cursor() {
    constexpr int size = 32;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    const QPointF centre(10.5, 10.5);
    const auto cross = [&painter, centre](const QColor& colour, double width) {
        painter.setPen(QPen(colour, width, Qt::SolidLine, Qt::FlatCap));
        painter.drawLine(QPointF(centre.x(), 1), QPointF(centre.x(), 8));
        painter.drawLine(QPointF(centre.x(), 13), QPointF(centre.x(), 20));
        painter.drawLine(QPointF(1, centre.y()), QPointF(8, centre.y()));
        painter.drawLine(QPointF(13, centre.y()), QPointF(20, centre.y()));
    };
    cross(Qt::black, 3.0);
    cross(Qt::white, 1.0);
    painter.setPen(QPen(Qt::black, 1.0));
    painter.setBrush(Qt::white);
    painter.drawRect(QRectF(18.5, 18.5, 11, 11));
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    painter.drawRect(QRectF(21, 21, 6, 6));
    painter.end();
    return QCursor(pixmap, 10, 10);
}

/// Draws a circle as the outlines of the selection tools are drawn: a black line under white
/// dashes, visible on any image.
void outline_circle(QPainter& painter, QPointF centre, double radius) {
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0, 0, 0, 220), 1.0));
    painter.drawEllipse(centre, radius, radius);
    QPen dashes(Qt::white, 1.0, Qt::CustomDashLine, Qt::FlatCap);
    dashes.setDashPattern({4.0, 4.0});
    painter.setPen(dashes);
    painter.drawEllipse(centre, radius, radius);
}

/// The strokes over the view; mouse events pass through it.
class PaintOverlay final : public QWidget {
  public:
    PaintOverlay(const PaintTool& tool, QWidget* view) : QWidget(view), tool_(tool) {
        setObjectName(QStringLiteral("paint_overlay"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setGeometry(view->rect());
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        tool_.paint(painter);
    }

  private:
    const PaintTool& tool_;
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

QSpinBox* percent_box(QWidget* parent, const QString& name, int minimum, const QString& tip) {
    auto* box = new WholeSpinBox(parent);
    box->setObjectName(name);
    box->setRange(minimum, 100);
    box->setSuffix(QStringLiteral(" %"));
    box->setToolTip(tip);
    return box;
}

int percent(double fraction) { return static_cast<int>(std::lround(fraction * 100.0)); }

/// The mean of each channel over the pixels of image within pick_reach of pixel (a square of
/// 5 × 5 where the image has them), so that the noise of one pixel does not decide the paint;
/// samples that are not finite are left out.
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

} // namespace

// --- PaintTools ---------------------------------------------------------------------------------

PaintTools::PaintTools(SelectionTools& tools, MainWindow& window, QToolBar& bar)
    : QObject(&tools), tools_(tools), window_(window) {
    QHBoxLayout* row = nullptr;

    // Size, hardness, opacity and flow.
    brush_options_.push_back(bar.addSeparator());
    QWidget* brush = options_row(bar, row);
    size_box_ = new DecimalSpinBox(brush);
    size_box_->setObjectName(QStringLiteral("brush_size"));
    size_box_->setRange(smallest_brush_diameter, largest_brush_diameter);
    size_box_->setDecimals(1);
    size_box_->setSuffix(tr(" px"));
    size_box_->setToolTip(
        tr("The diameter of the brush in pixels of the image; ] makes it a quarter larger, [ "
           "a fifth smaller; Alt+drag on the image to the right or left makes it larger or "
           "smaller."));
    add_field(row, tr("Size:"), size_box_);
    hardness_box_ = percent_box(brush, QStringLiteral("brush_hardness"), 0,
                                tr("How much of the brush paints fully: at 100 % its edge is "
                                   "sharp, below it the paint fades out towards the edge. "
                                   "Alt+drag on the image up makes the brush softer, down "
                                   "harder."));
    add_field(row, tr("Hardness:"), hardness_box_);
    opacity_box_ = percent_box(brush, QStringLiteral("brush_opacity"), 1,
                               tr("The most a stroke covers, however often it crosses itself."));
    add_field(row, tr("Opacity:"), opacity_box_);
    flow_box_ = percent_box(brush, QStringLiteral("brush_flow"), 1,
                            tr("How much one pass covers; where the stroke passes again, the "
                               "paint builds up towards the opacity."));
    add_field(row, tr("Flow:"), flow_box_);
    brush_options_.push_back(bar.addWidget(brush));
    clone_ = new CloneOptions(bar, this);
    connect(clone_, &CloneOptions::aligned_changed, this, &PaintTools::update_target);
    connect(clone_, &CloneOptions::source_changed, this, &PaintTools::update_target);
    connect(size_box_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        Brush changed = brush_;
        changed.diameter = value;
        set_brush(changed);
    });
    connect(hardness_box_, &QSpinBox::valueChanged, this, [this](int value) {
        Brush changed = brush_;
        changed.hardness = value / 100.0;
        set_brush(changed);
    });
    connect(opacity_box_, &QSpinBox::valueChanged, this, [this](int value) {
        Brush changed = brush_;
        changed.opacity = value / 100.0;
        set_brush(changed);
    });
    connect(flow_box_, &QSpinBox::valueChanged, this, [this](int value) {
        Brush changed = brush_;
        changed.flow = value / 100.0;
        set_brush(changed);
    });

    // The paint for pixels: a value per channel, and how it looks.
    QWidget* pixels = options_row(bar, row);
    value_label_ = new QLabel(tr("Paint:"), pixels);
    value_label_->setContentsMargins(spacing::option_label_indent, 0, 0, 0);
    row->addWidget(value_label_);
    const QString channel_names[] = {tr("R "), tr("G "), tr("B ")};
    for (std::size_t c = 0; c < 3; ++c) {
        auto* box = new DecimalSpinBox(pixels);
        box->setObjectName(QStringLiteral("brush_value_%1").arg(c));
        box->setDecimals(5);
        box->setSingleStep(0.01);
        // Without step buttons, so that the strip fits a small screen; the arrow keys and the
        // wheel still step the value.
        box->setButtonSymbols(QAbstractSpinBox::NoButtons);
        box->setPrefix(channel_names[c]);
        box->setToolTip(tr("The value the brush paints into this channel, in the range of the "
                           "image's samples; Ctrl+click on the image picks it."));
        row->addWidget(box);
        value_boxes_.push_back(box);
        connect(box, &QDoubleSpinBox::valueChanged, this, [this, c](double value) {
            std::vector<double> changed = values_;
            changed[c] = value;
            set_values(std::move(changed));
        });
    }
    value_label_->setBuddy(value_boxes_.front());
    swatch_ = new QLabel(pixels);
    swatch_->setObjectName(QStringLiteral("brush_swatch"));
    swatch_->setFixedSize(18, 18);
    swatch_->setToolTip(tr("The paint as the image window shows it now."));
    row->addWidget(swatch_);
    pixel_options_ = bar.addWidget(pixels);

    // The paint for masks: a grey, and white and black at a click.
    QWidget* masks = options_row(bar, row);
    grey_box_ = new DecimalSpinBox(masks);
    grey_box_->setObjectName(QStringLiteral("brush_grey"));
    grey_box_->setRange(0.0, 1.0);
    grey_box_->setDecimals(3);
    grey_box_->setSingleStep(0.1);
    grey_box_->setToolTip(tr("The grey the brush paints into the mask: 1 (white) shows the layer, "
                             "0 (black) hides it."));
    add_field(row, tr("Grey:"), grey_box_);
    for (const bool white : {true, false}) {
        auto* button = new QToolButton(masks);
        button->setObjectName(white ? QStringLiteral("brush_white")
                                    : QStringLiteral("brush_black"));
        button->setText(white ? tr("White") : tr("Black"));
        button->setToolTip(white ? tr("Paint white: show the layer where you paint.")
                                 : tr("Paint black: hide the layer where you paint."));
        row->addWidget(button);
        connect(button, &QToolButton::clicked, this,
                [this, white] { set_grey(white ? 1.0 : 0.0); });
    }
    connect(grey_box_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { set_grey(value); });
    mask_options_ = bar.addWidget(masks);

    // The keys of the brackets, and Ö and # at their places on a German keyboard, where the
    // brackets need AltGr; with Shift the same keys change the hardness.
    smaller_ = new QAction(tr("S&maller Brush"), this);
    smaller_->setObjectName(QStringLiteral("brush_smaller"));
    smaller_->setShortcuts({QKeySequence(Qt::Key_BracketLeft), QKeySequence(Qt::Key_Odiaeresis)});
    smaller_->setStatusTip(tr("Makes the brush a fifth smaller."));
    larger_ = new QAction(tr("L&arger Brush"), this);
    larger_->setObjectName(QStringLiteral("brush_larger"));
    larger_->setShortcuts({QKeySequence(Qt::Key_BracketRight), QKeySequence(Qt::Key_NumberSign)});
    larger_->setStatusTip(tr("Makes the brush a quarter larger."));
    softer_ = new QAction(tr("S&ofter Brush"), this);
    softer_->setObjectName(QStringLiteral("brush_softer"));
    softer_->setShortcuts({QKeySequence(Qt::SHIFT | Qt::Key_BracketLeft),
                           QKeySequence(Qt::SHIFT | Qt::Key_Odiaeresis)});
    softer_->setStatusTip(tr("Lowers the hardness of the brush by 25 %."));
    harder_ = new QAction(tr("&Harder Brush"), this);
    harder_->setObjectName(QStringLiteral("brush_harder"));
    harder_->setShortcuts({QKeySequence(Qt::SHIFT | Qt::Key_BracketRight),
                           QKeySequence(Qt::SHIFT | Qt::Key_NumberSign)});
    harder_->setStatusTip(tr("Raises the hardness of the brush by 25 %."));
    for (QAction* action : {smaller_, larger_, softer_, harder_}) {
        window_.addAction(action);
    }
    connect(smaller_, &QAction::triggered, this, [this] { scale_brush(1.0 / brush_size_factor); });
    connect(larger_, &QAction::triggered, this, [this] { scale_brush(brush_size_factor); });
    connect(softer_, &QAction::triggered, this, [this] { harden_brush(-brush_hardness_step); });
    connect(harder_, &QAction::triggered, this, [this] { harden_brush(brush_hardness_step); });

    set_brush(brush_);
    set_values(values_);
    set_grey(grey_);
    show_options(tools_.tool());

    connect(&window_, &MainWindow::image_opened, this, &PaintTools::image_opened);
    connect(&window_, &MainWindow::active_image_changed, this, &PaintTools::active_image_changed);
    for (ImageWindow* image : window_.image_windows()) {
        image_opened(image);
    }
    active_image_changed(window_.active_image_window());
}

void PaintTools::set_brush(const Brush& brush) {
    const auto finite_or = [](double value, double fallback) {
        return std::isfinite(value) ? value : fallback;
    };
    Brush clamped;
    clamped.diameter = std::clamp(finite_or(brush.diameter, brush_.diameter),
                                  smallest_brush_diameter, largest_brush_diameter);
    clamped.hardness = std::clamp(finite_or(brush.hardness, brush_.hardness), 0.0, 1.0);
    clamped.opacity = std::clamp(finite_or(brush.opacity, brush_.opacity), 0.01, 1.0);
    clamped.flow = std::clamp(finite_or(brush.flow, brush_.flow), 0.01, 1.0);
    const bool changed = !(clamped == brush_);
    brush_ = clamped;
    {
        const QSignalBlocker size(size_box_);
        const QSignalBlocker hardness(hardness_box_);
        const QSignalBlocker opacity(opacity_box_);
        const QSignalBlocker flow(flow_box_);
        size_box_->setValue(brush_.diameter);
        hardness_box_->setValue(percent(brush_.hardness));
        opacity_box_->setValue(percent(brush_.opacity));
        flow_box_->setValue(percent(brush_.flow));
    }
    if (changed) {
        emit brush_changed();
    }
}

void PaintTools::scale_brush(double factor) {
    Brush changed = brush_;
    changed.diameter = scaled_brush_diameter(brush_.diameter, factor, 10.0);
    set_brush(changed);
}

void PaintTools::harden_brush(double change) {
    Brush changed = brush_;
    changed.hardness = std::clamp(brush_.hardness + change, 0.0, 1.0);
    set_brush(changed);
}

void PaintTools::set_values(std::vector<double> values) {
    if (values.empty()) {
        values.push_back(0.0);
    }
    // A single value (from a grey image) goes into every channel.
    values.resize(3, values.back());
    for (double& value : values) {
        if (!std::isfinite(value)) {
            value = 0.0;
        }
    }
    const bool changed = values != values_;
    values_ = std::move(values);
    for (std::size_t c = 0; c < value_boxes_.size(); ++c) {
        const QSignalBlocker blocker(value_boxes_[c]);
        value_boxes_[c]->setValue(values_[c]);
    }
    update_swatch();
    if (changed) {
        emit brush_changed();
    }
}

void PaintTools::set_grey(double grey) {
    grey = std::isfinite(grey) ? std::clamp(grey, 0.0, 1.0) : grey_;
    const bool changed = grey != grey_;
    grey_ = grey;
    {
        const QSignalBlocker blocker(grey_box_);
        grey_box_->setValue(grey_);
    }
    if (changed) {
        emit brush_changed();
    }
}

std::vector<double> PaintTools::paint_for(const Document& document) const {
    if (paint_target(document).part == TargetPart::mask) {
        return {grey_};
    }
    std::vector<double> paint(document.channels());
    for (std::size_t c = 0; c < paint.size(); ++c) {
        paint[c] = values_[std::min(c, values_.size() - 1)];
    }
    return paint;
}

QString PaintTools::hint(bool drawing) const {
    if (cloning()) {
        const PaintTool* tool =
            active_ != nullptr ? active_->view().findChild<PaintTool*>() : nullptr;
        return clone_->hint(active_ != nullptr ? &active_->session() : nullptr,
                            tool != nullptr ? tool->clone_source() : std::nullopt,
                            tool != nullptr ? tool->clone_offset() : std::nullopt, drawing,
                            clone_mode());
    }
    const QString tool = erasing() ? tr("Eraser") : tr("Brush");
    if (active_ == nullptr) {
        return erasing() ? tr("Eraser: open an image to erase on it.")
                         : tr("Brush: open an image to paint on it.");
    }
    const ImageSession& session = active_->session();
    const Document& document = session.document();
    const Target target = paint_target(document);
    const Layer& layer = document.layer(target.layer);
    const QString on =
        target.part == TargetPart::mask
            ? tr("%1 on %2 › mask of %3").arg(tool, session.name(), to_qstring(layer.name()))
            : tr("%1 on %2 › %3").arg(tool, session.name(), to_qstring(layer.name()));
    if (const QString problem = paint_problem(document, erasing()); !problem.isEmpty()) {
        return tr("%1: %2").arg(on, problem);
    }
    if (drawing) {
        return tr("%1: release to paint the stroke; Esc cancels it.").arg(on);
    }
    if (erasing()) {
        if (target.part == TargetPart::mask) {
            return tr("%1: drag to paint black into the mask; [ and ] or Alt+drag change the "
                      "brush; Esc cancels.")
                .arg(on);
        }
        if (!layer.mask()) {
            return tr("%1: drag to hide the layer where you paint (adds a mask to it); [ and ] or "
                      "Alt+drag change the brush; Esc cancels.")
                .arg(on);
        }
        return tr("%1: drag to hide the layer where you paint, in its mask; [ and ] or Alt+drag "
                  "change the brush; Esc cancels.")
            .arg(on);
    }
    if (target.part == TargetPart::mask) {
        return tr("%1: drag to paint the grey into the mask; Ctrl+click picks it; [ and ] or "
                  "Alt+drag change the brush; Esc cancels.")
            .arg(on);
    }
    return tr("%1: drag to paint; Ctrl+click picks the value; [ and ] or Alt+drag change the "
              "brush; Esc cancels.")
        .arg(on);
}

void PaintTools::show_options(SelectionTool tool) {
    const bool painting = is_paint_tool(tool);
    for (QAction* action : brush_options_) {
        action->setVisible(painting);
    }
    for (QAction* action : {smaller_, larger_, softer_, harder_}) {
        action->setEnabled(painting);
    }
    update_target();
}

void PaintTools::image_opened(ImageWindow* window) {
    if (window->view().findChild<PaintTool*>() == nullptr) {
        new PaintTool(*this, *window);
    }
}

void PaintTools::active_image_changed(ImageWindow* window) {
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
                connect(&session, signal, this, &PaintTools::update_target));
        }
        active_connections_.push_back(
            connect(&window->view(), &ImageView::view_changed, this, &PaintTools::update_swatch));
    }
    update_target();
}

void PaintTools::update_target() {
    const SelectionTool tool = tools_.tool();
    const bool painting = is_paint_tool(tool);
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
        for (QDoubleSpinBox* box : value_boxes_) {
            const QSignalBlocker blocker(box);
            box->setRange(lowest, highest);
        }
        std::vector<double> clamped = values_;
        for (std::size_t c = 0; c < clamped.size(); ++c) {
            clamped[c] = std::clamp(clamped[c], lowest, highest);
        }
        set_values(std::move(clamped));
    }
    const bool colour = channels >= 3;
    for (std::size_t c = 0; c < value_boxes_.size(); ++c) {
        value_boxes_[c]->setVisible(c == 0 || colour);
    }
    // The RGB prefixes identify the colour fields. Leave room for all three beside
    // the painting tools on a small screen. The single grey field needs its label.
    value_label_->setVisible(!colour);
    value_boxes_.front()->setPrefix(colour ? tr("R ") : QString());
    pixel_options_->setVisible(painting && tool == SelectionTool::brush && !mask);
    mask_options_->setVisible(painting && tool == SelectionTool::brush && mask);
    clone_->set_visible(cloning(), automatic_source());
    update_swatch();
    if (painting) {
        tools_.show_activity({});
    }
}

void PaintTools::update_swatch() {
    QColor colour;
    if (active_ != nullptr) {
        std::vector<double> paint(active_->session().shown().image->channels());
        for (std::size_t c = 0; c < paint.size(); ++c) {
            paint[c] = values_[std::min(c, values_.size() - 1)];
        }
        colour = active_->view().display_colour(paint);
    } else {
        colour = QColor::fromRgbF(static_cast<float>(std::clamp(values_[0], 0.0, 1.0)),
                                  static_cast<float>(std::clamp(values_[1], 0.0, 1.0)),
                                  static_cast<float>(std::clamp(values_[2], 0.0, 1.0)));
    }
    QPixmap pixmap(swatch_->size());
    pixmap.fill(colour);
    QPainter painter(&pixmap);
    painter.setPen(border_colour());
    painter.drawRect(QRect(QPoint(0, 0), pixmap.size() - QSize(1, 1)));
    painter.end();
    swatch_->setPixmap(pixmap);
}

// --- PaintTool ----------------------------------------------------------------------------------

PaintTool::PaintTool(PaintTools& tools, ImageWindow& window)
    : QObject(&window.view()), tools_(tools), window_(&window) {
    ImageView& view = window.view();
    overlay_ = new PaintOverlay(*this, &view);
    overlay_->show();
    view.installEventFilter(this);
    connect(&view, &ImageView::view_changed, this, &PaintTool::update_view);
    connect(&tools_, &PaintTools::brush_changed, this, &PaintTool::update_view);
    connect(&tools_.tools(), &SelectionTools::tool_changed, this, [this] {
        cancel();
        // The brush is shared by the painting tools: a change of it stays.
        adjust_.reset();
        update_cursor();
        update_view();
    });
    ImageSession& session = window.session();
    // busy_changed(false) precedes step_finished. Starting another stroke there would
    // let the previous stroke's completion dismiss the new one's feedback.
    connect(&session, &ImageSession::step_finished, this, [this](QObject* owner) {
        if (owner == tools_.tools().owner()) {
            step_ended();
        }
    });
    // A step that changes the size of what is shown (a crop) leaves the stroke behind, and the
    // clone stamp's source point with it.
    connect(&session, &ImageSession::shown_changed, this, [this] {
        if (window_ != nullptr && drawing_) {
            const Image& shown = *window_->session().shown().image;
            const Document& document = window_->session().document();
            if (shown.width() != document.width() || shown.height() != document.height()) {
                cancel();
            }
        }
        if (window_ != nullptr && source_) {
            const Document& document = window_->session().document();
            if (QSize(static_cast<int>(document.width()), static_cast<int>(document.height())) !=
                source_size_) {
                set_clone_source(std::nullopt);
            }
        }
    });
    connect(&tools_.clone_options(), &CloneOptions::aligned_changed, this, [this] {
        offset_.reset();
        update_view();
    });
    update_cursor();
}

bool PaintTool::active() const { return is_paint_tool(tools_.tools().tool()); }

void PaintTool::set_clone_source(std::optional<QPoint> pixel) {
    source_ = pixel;
    offset_.reset();
    if (window_ != nullptr) {
        const Document& document = window_->session().document();
        source_size_ =
            QSize(static_cast<int>(document.width()), static_cast<int>(document.height()));
    }
    update_view();
    if (active() && tools_.cloning()) {
        tools_.tools().show_activity({});
    }
}

void PaintTool::cancel() {
    if (!drawing_) {
        return;
    }
    drawing_ = false;
    current_ = Stroke{};
    update_view();
    update_activity();
}

std::optional<QPointF> PaintTool::outline_centre() const {
    if (window_ == nullptr || !active()) {
        return std::nullopt;
    }
    if (adjusting()) {
        return adjust_->start;
    }
    if (!hover_ || space_ || (control_ && tools_.can_pick())) {
        return std::nullopt;
    }
    return hover_;
}

void PaintTool::start_adjusting(Qt::MouseButton button, QPointF position) {
    adjust_ = BrushAdjustment{.button = button, .start = position, .before = tools_.brush()};
    hover_ = position;
    update_cursor();
    update_view();
    update_activity();
}

void PaintTool::adjust(QPointF position) {
    const ImageView& view = window_->view();
    const auto previous_axis = adjust_->axis;
    Brush brush = tools_.brush();
    if (!adjust_->update(brush, position, view.scale() / view.devicePixelRatioF(), 10.0)) {
        return;
    }
    if (adjust_->axis != previous_axis) {
        update_cursor();
    }
    tools_.set_brush(brush);
    update_activity();
}

void PaintTool::stop_adjusting() {
    adjust_.reset();
    update_cursor();
    update_view();
    update_activity();
}

QColor PaintTool::colour_of(bool erase, const std::vector<double>& paint) const {
    if (erase) {
        return accent_colour();
    }
    if (paint_target(window_->session().document()).part == TargetPart::mask) {
        const auto grey = static_cast<float>(paint.front());
        return QColor::fromRgbF(grey, grey, grey);
    }
    return window_->view().display_colour(paint);
}

void PaintTool::press(QPointF position) {
    ImageSession& session = window_->session();
    const bool erase = tools_.erasing();
    const bool clone = tools_.cloning();
    // While a stroke of this tool is computed the next one may be drawn: it waits for it.
    if (clone) {
        if (!tools_.automatic_source() && !source_) {
            session.may_clone(tools_.tools().owner(), false, tools_.clone_mode());
            return;
        }
        if (!running_ && !session.may_clone(tools_.tools().owner(), true, tools_.clone_mode())) {
            return;
        }
    } else if (!running_ && !session.may_paint(tools_.tools().owner(), erase)) {
        return;
    }
    current_ = Stroke{};
    current_.stroke.brush = tools_.brush();
    current_.erase = erase;
    const QPointF point = window_->view().image_point_at(position);
    current_.stroke.points.push_back(ShapePoint{point.x(), point.y()});
    if (clone) {
        const CloneOptions& options = tools_.clone_options();
        current_.clone = true;
        current_.mode = tools_.clone_mode();
        current_.source = options.source();
        if (!tools_.automatic_source()) {
            current_.offset = options.aligned() && offset_
                                  ? *offset_
                                  : starbench::app::clone_offset(*source_, point);
        }
        if (current_.mode != CloneMode::copy) {
            // The background match runs on the worker. Mark the footprint until it finishes.
            current_.colour = accent_colour();
        } else {
            const Document& document = session.document();
            current_.source_image = current_.source == CloneSource::layer
                                        ? document.layer(paint_target(document).layer).pixels()
                                        : session.shown().image;
        }
    } else {
        if (!erase) {
            current_.paint = tools_.paint_for(session.document());
        }
        current_.colour = colour_of(erase, current_.paint);
        current_.on_mask = erase || paint_target(session.document()).part == TargetPart::mask;
    }
    last_ = position;
    drawing_ = true;
    update_view();
    update_activity();
}

void PaintTool::move(QPointF position) {
    if (!drawing_ || QLineF(last_, position).length() < stroke_step) {
        return;
    }
    const QPointF point = window_->view().image_point_at(position);
    current_.stroke.points.push_back(ShapePoint{point.x(), point.y()});
    last_ = position;
}

void PaintTool::release(QPointF position) {
    if (!drawing_) {
        return;
    }
    if (QLineF(last_, position).length() > 0.0) {
        const QPointF point = window_->view().image_point_at(position);
        current_.stroke.points.push_back(ShapePoint{point.x(), point.y()});
    }
    drawing_ = false;
    if (current_.clone && current_.mode != CloneMode::spot_heal &&
        tools_.clone_options().aligned()) {
        // The following strokes keep this offset.
        offset_ = current_.offset;
    }
    waiting_.push_back(std::move(current_));
    current_ = Stroke{};
    if (!running_) {
        submit();
    }
    update_view();
    update_activity();
}

void PaintTool::pick(QPointF position) {
    const std::optional<QPoint> pixel = window_->view().image_pixel_at(position);
    if (!pixel) {
        return;
    }
    if (tools_.cloning()) {
        set_clone_source(*pixel);
        return;
    }
    const ImageSession& session = window_->session();
    const Document& document = session.document();
    const Target target = paint_target(document);
    if (target.part == TargetPart::mask) {
        if (const auto& mask = document.layer(target.layer).mask()) {
            tools_.set_grey(pick_mean(*mask, *pixel).front());
        }
        return;
    }
    // From what the image window shows, as the status line reads it.
    const QPoint corner(std::max(0, pixel->x() - pick_reach), std::max(0, pixel->y() - pick_reach));
    tools_.set_values(
        pick_mean(session.shown_samples(QRect(corner, *pixel + QPoint(pick_reach, pick_reach))),
                  *pixel - corner));
}

void PaintTool::submit() {
    if (window_ == nullptr || waiting_.empty()) {
        return;
    }
    const Stroke& next = waiting_.front();
    ImageSession& session = window_->session();
    QObject* owner = tools_.tools().owner();
    if (next.clone ? session.clone_stroke(owner, next.stroke, next.offset, next.source, next.mode)
                   : session.paint_stroke(owner, next.stroke, next.erase, next.paint)) {
        running_ = true;
    } else {
        waiting_.clear();
    }
    update_view();
}

void PaintTool::step_ended() {
    if (!running_) {
        return;
    }
    running_ = false;
    if (!waiting_.empty()) {
        waiting_.pop_front();
    }
    submit();
    update_view();
}

void PaintTool::update_view() {
    if (overlay_ != nullptr) {
        overlay_->update();
    }
}

void PaintTool::update_cursor() {
    if (window_ == nullptr || !active()) {
        return;
    }
    ImageView& view = window_->view();
    if (adjusting()) {
        // Which value follows the pointer, once the first pixels moved have chosen it.
        switch (adjust_->axis) {
        case BrushAdjustment::Axis::none:
            view.setCursor(Qt::SizeAllCursor);
            break;
        case BrushAdjustment::Axis::size:
            view.setCursor(Qt::SizeHorCursor);
            break;
        case BrushAdjustment::Axis::hardness:
            view.setCursor(Qt::SizeVerCursor);
            break;
        }
    } else if (space_) {
        view.setCursor(Qt::OpenHandCursor);
    } else if (control_ && tools_.can_pick()) {
        static const QCursor picking = pick_cursor();
        static const QCursor source = clone_source_cursor();
        view.setCursor(tools_.cloning() ? source : picking);
    } else {
        view.setCursor(Qt::CrossCursor);
    }
}

void PaintTool::update_activity() {
    if (!active()) {
        return;
    }
    if (adjusting()) {
        const Brush& brush = tools_.brush();
        tools_.tools().show_activity(
            tr("%1: size %2 px, hardness %3 %; release to keep them, Esc puts back the ones "
               "before.")
                .arg(SelectionTools::tool_name(tools_.tools().tool()),
                     QString::number(brush.diameter, 'f', 1),
                     QString::number(percent(brush.hardness))));
        return;
    }
    tools_.tools().show_activity(drawing_ ? tools_.hint(true) : QString());
}

void PaintTool::paint_stroke(QPainter& painter, const Stroke& stroke) const {
    const std::vector<ShapePoint>& points = stroke.stroke.points;
    if (points.empty()) {
        return;
    }
    if (stroke.clone && stroke.mode == CloneMode::copy) {
        paint_clone_stroke(painter, stroke);
        return;
    }
    const ImageView& view = window_->view();
    // Widget pixels per image pixel.
    const double pixels = view.scale() / view.devicePixelRatioF();
    const Brush& brush = stroke.stroke.brush;
    // One pass covers opacity x flow on its centre line.
    double opacity = brush.opacity * brush.flow;
    if (stroke.on_mask || stroke.mode != CloneMode::copy) {
        opacity *= mask_tint;
    }
    QPainterPath path;
    path.moveTo(view.widget_point_of(QPointF(points.front().x, points.front().y)));
    for (std::size_t i = 1; i < points.size(); ++i) {
        path.lineTo(view.widget_point_of(QPointF(points[i].x, points[i].y)));
    }
    // A path is filled once where it crosses itself, as the stroke paints it.
    const auto pass = [&painter, &path, &stroke](double diameter, double alpha) {
        QColor colour = stroke.colour;
        colour.setAlphaF(static_cast<float>(std::clamp(alpha, 0.0, 1.0)));
        if (path.length() <= 0.0) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(colour);
            painter.drawEllipse(path.pointAtPercent(0.0), diameter / 2.0, diameter / 2.0);
            return;
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(colour, diameter, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(path);
    };
    const double outer = brush.diameter * pixels;
    if (brush.hardness >= 1.0) {
        pass(outer, opacity);
        return;
    }
    // The soft edge, suggested: faintly out to the full size, then fully from where the
    // footprint falls to a half. The two passes give opacity where they overlap.
    const double faint = opacity / 3.0;
    pass(outer, faint);
    pass(outer * (1.0 + brush.hardness) / 2.0, 1.0 - (1.0 - opacity) / (1.0 - faint));
}

void PaintTool::paint(QPainter& painter) const {
    if (window_ == nullptr) {
        return;
    }
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (const Stroke& stroke : waiting_) {
        paint_stroke(painter, stroke);
    }
    if (drawing_) {
        paint_stroke(painter, current_);
    }
    const ImageView& view = window_->view();
    const double radius = tools_.brush().diameter * view.scale() / view.devicePixelRatioF() / 2.0;
    // While the brush changes, the marker of the source would follow the pointer away from the
    // outline: it is left out until the button is released.
    if (active() && tools_.cloning() && !tools_.automatic_source() && !adjusting()) {
        if (const std::optional<QPointF> marker = source_marker()) {
            draw_clone_source(painter, *marker, radius);
        }
    }
    const std::optional<QPointF> centre = outline_centre();
    if (!centre) {
        return;
    }
    if (adjusting()) {
        paint_falloff(painter, *centre, radius);
    }
    outline_circle(painter, *centre, radius);
    const double hardness = tools_.brush().hardness;
    if (hardness > 0.0 && hardness < 1.0 && radius * hardness >= 3.0) {
        painter.setOpacity(0.5);
        outline_circle(painter, *centre, radius * hardness);
        painter.setOpacity(1.0);
    }
}

void PaintTool::paint_falloff(QPainter& painter, QPointF centre, double radius) const {
    const Brush& brush = tools_.brush();
    // Screen pixels per image pixel.
    const double pixels = radius * 2.0 / brush.diameter;
    const Footprint footprint(brush);
    const double outer = footprint.b * pixels;
    if (outer < 1.0) {
        return;
    }
    // Full out to a, then the smoothstep sampled finely between a and b; the gradient
    // interpolates between the samples.
    constexpr int samples = 24;
    QRadialGradient gradient(centre, outer);
    QColor colour = accent_colour();
    const auto stop = [&](double r) {
        colour.setAlphaF(static_cast<float>(falloff_tint * footprint.at(r)));
        gradient.setColorAt(std::clamp(r / footprint.b, 0.0, 1.0), colour);
    };
    stop(0.0);
    for (int i = 0; i <= samples; ++i) {
        stop(footprint.a + (footprint.b - footprint.a) * i / samples);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(gradient);
    painter.drawEllipse(centre, outer, outer);
}

void PaintTool::paint_clone_stroke(QPainter& painter, const Stroke& stroke) const {
    const ImageView& view = window_->view();
    // The source as the view would show it moved by the offset: the cloned pixels, converted
    // again only when the view moved or zoomed.
    const QSize size = (QSizeF(view.size()) * view.devicePixelRatioF()).toSize();
    if (stroke.frame.size() != size || stroke.frame_origin != view.origin() ||
        stroke.frame_scale != view.scale()) {
        stroke.frame = view.converted_shifted(
            *stroke.source_image,
            QPointF(static_cast<double>(stroke.offset.x), static_cast<double>(stroke.offset.y)));
        stroke.frame_origin = view.origin();
        stroke.frame_scale = view.scale();
    }
    const std::vector<ShapePoint>& points = stroke.stroke.points;
    QPainterPath path;
    path.moveTo(view.widget_point_of(QPointF(points.front().x, points.front().y)));
    for (std::size_t i = 1; i < points.size(); ++i) {
        path.lineTo(view.widget_point_of(QPointF(points[i].x, points[i].y)));
    }
    // Drawn within the outline of the stroke, as the brush's preview is: one pass at the
    // opacity of one pass for a hard brush, the soft edge suggested by a faint wider one.
    const Brush& brush = stroke.stroke.brush;
    const double opacity = brush.opacity * brush.flow;
    const auto pass = [&](double diameter, double alpha) {
        QPainterPath area;
        if (path.length() <= 0.0) {
            area.addEllipse(path.pointAtPercent(0.0), diameter / 2.0, diameter / 2.0);
        } else {
            QPainterPathStroker stroker;
            stroker.setWidth(diameter);
            stroker.setCapStyle(Qt::RoundCap);
            stroker.setJoinStyle(Qt::RoundJoin);
            area = stroker.createStroke(path);
        }
        painter.save();
        painter.setClipPath(area);
        painter.setOpacity(std::clamp(alpha, 0.0, 1.0));
        painter.drawImage(QPointF(0.0, 0.0), stroke.frame);
        painter.restore();
    };
    const double outer = brush.diameter * view.scale() / view.devicePixelRatioF();
    if (brush.hardness >= 1.0) {
        pass(outer, opacity);
        return;
    }
    const double faint = opacity / 3.0;
    pass(outer, faint);
    pass(outer * (1.0 + brush.hardness) / 2.0, 1.0 - (1.0 - opacity) / (1.0 - faint));
}

std::optional<QPointF> PaintTool::source_marker() const {
    if (!source_) {
        return std::nullopt;
    }
    const ImageView& view = window_->view();
    // The widget point offset further on from a widget point.
    const auto moved = [&view](QPointF point, PixelOffset offset) {
        return point +
               view.widget_point_of(
                   QPointF(static_cast<double>(offset.x), static_cast<double>(offset.y))) -
               view.widget_point_of(QPointF(0.0, 0.0));
    };
    if (drawing_) {
        return moved(hover_.value_or(last_), current_.offset);
    }
    if (offset_ && tools_.clone_options().aligned() && !control_) {
        if (hover_ && !space_) {
            return moved(*hover_, *offset_);
        }
        return std::nullopt;
    }
    return view.widget_point_of(QPointF(source_->x() + 0.5, source_->y() + 0.5));
}

bool PaintTool::eventFilter(QObject* watched, QEvent* event) {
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
        swallow_menu_ = false;
        if (adjust_) {
            // Another button while the brush changes does nothing; once the button of the
            // change is up (its release went elsewhere), the change is over.
            if (mouse->buttons().testFlag(adjust_->button)) {
                return true;
            }
            stop_adjusting();
        }
        if (!on) {
            return false;
        }
        // Alt+drag changes the brush, and so does Ctrl+Alt+drag, which reaches the program
        // also where the desktop takes Alt with the mouse for moving and resizing windows;
        // Space with the left button pans.
        const Qt::MouseButton button = mouse->button();
        if (mouse->modifiers().testFlag(Qt::AltModifier) &&
            (button == Qt::RightButton || (button == Qt::LeftButton && !space_))) {
            swallow_menu_ = button == Qt::RightButton;
            if (!drawing_ && !pressing_ && !space_ && mouse->buttons() == button) {
                start_adjusting(button, mouse->position());
            }
            return true;
        }
        if (button != Qt::LeftButton || space_) {
            return false;
        }
        pressing_ = true;
        if (mouse->modifiers().testFlag(Qt::ControlModifier)) {
            if (tools_.can_pick()) {
                pick(mouse->position());
            }
            return true;
        }
        press(mouse->position());
        return true;
    }
    case QEvent::MouseMove: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        hover_ = mouse->position();
        if (adjusting()) {
            adjust(mouse->position());
            update_view();
            return false;
        }
        if (on) {
            const bool control = mouse->modifiers().testFlag(Qt::ControlModifier);
            if (control != control_) {
                control_ = control;
                update_cursor();
            }
            move(mouse->position());
            update_view();
        }
        // The view reads the values under the pointer, also while a stroke is drawn.
        return false;
    }
    case QEvent::MouseButtonRelease: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (adjust_) {
            // The brush stays as it is now; the outline follows the pointer again from here.
            if (mouse->button() == adjust_->button) {
                hover_ = mouse->position();
                stop_adjusting();
            }
            return true;
        }
        // Only the release of a press that the tool took; one that panned goes to the view.
        if (mouse->button() != Qt::LeftButton || !pressing_) {
            return false;
        }
        pressing_ = false;
        release(mouse->position());
        return true;
    }
    case QEvent::Leave:
        hover_.reset();
        update_view();
        return false;
    case QEvent::Wheel:
        // The zoom stays while the brush changes, since the size follows pixels of the screen.
        return adjust_.has_value();
    case QEvent::ContextMenu:
        // None after Alt with the right button, whether the platform sends it at the press or
        // at the release: swallowed until the next press. The keyboard's menu key still works.
        if (swallow_menu_ &&
            static_cast<QContextMenuEvent*>(event)->reason() == QContextMenuEvent::Mouse) {
            event->accept();
            return true;
        }
        return false;
    case QEvent::ShortcutOverride: {
        // Escape cancels a stroke in progress, or the change of the brush, rather than acting
        // as a shortcut.
        if ((drawing_ || adjusting()) && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            event->accept();
            return true;
        }
        return false;
    }
    case QEvent::KeyPress: {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Space && !key->isAutoRepeat()) {
            space_ = true;
            update_cursor();
            update_view();
            return false;
        }
        if (key->key() == Qt::Key_Control) {
            control_ = true;
            update_cursor();
            update_view();
            return false;
        }
        if (adjusting() && key->key() == Qt::Key_Escape) {
            // The brush as it was; the button stays held, and its release does nothing more.
            Brush brush = tools_.brush();
            brush.diameter = adjust_->before.diameter;
            brush.hardness = adjust_->before.hardness;
            tools_.set_brush(brush);
            adjust_->cancelled = true;
            update_cursor();
            update_view();
            update_activity();
            return true;
        }
        if (drawing_ && key->key() == Qt::Key_Escape) {
            cancel();
            return true;
        }
        return false;
    }
    case QEvent::KeyRelease: {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->isAutoRepeat()) {
            return false;
        }
        if (key->key() == Qt::Key_Space) {
            space_ = false;
        } else if (key->key() == Qt::Key_Control) {
            control_ = false;
        } else {
            return false;
        }
        update_cursor();
        update_view();
        return false;
    }
    case QEvent::FocusOut:
        // Keys released elsewhere are not seen.
        space_ = false;
        control_ = false;
        update_cursor();
        return false;
    default:
        return false;
    }
}

} // namespace starbench::app
