// SPDX-License-Identifier: GPL-3.0-or-later

#include "curve_editor.h"
#include "mask_brush_tool.h"

#include "background.h"
#include "file_io.h"
#include "form_layout.h"
#include "image_session.h"
#include "live_histogram.h"
#include "numbers.h"
#include "section_title.h"
#include "small_widgets.h"
#include "spacing.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/point_curve.h>
#include <starbench/process.h>
#include <starbench/tone_range.h>

#include <QAction>
#include <QButtonGroup>
#include <QEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QList>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QSignalBlocker>
#include <QThreadPool>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <initializer_list>
#include <limits>
#include <utility>

namespace starbench::app {

namespace {

/// Distance in pixels within which a click takes a point.
constexpr double reach = 7.0;

/// Margin around the plot area, in pixels, so that points at the edges are drawn whole.
constexpr double margin = 6.0;

/// Steps of the arrow keys without Shift: this fraction of the range.
constexpr double coarse_fraction = 0.01;

/// Most characters of the text of an example in the menu.
constexpr int example_characters = 48;

/// How far the parts of the plot outside a range are dimmed: the opacity of the panel's colour
/// over a part the range does not take in at all.
constexpr double range_dimming = 0.6;

/// Half the width of a handle of the range, in pixels.
constexpr double handle_half_width = 5.0;

QString shortened(const QString& text, int characters) {
    return text.size() <= characters ? text : text.left(characters - 1) + QChar(0x2026);
}

/// A layout that lays its items out in a row and wraps them onto further rows where the width
/// is short, an item at a time, so that it never makes its widget wider than its widest item.
class WrapLayout : public QLayout {
  public:
    WrapLayout(int across, int down) : across_(across), down_(down) {
        setContentsMargins(0, 0, 0, 0);
    }
    WrapLayout(const WrapLayout&) = delete;
    WrapLayout& operator=(const WrapLayout&) = delete;
    WrapLayout(WrapLayout&&) = delete;
    WrapLayout& operator=(WrapLayout&&) = delete;
    ~WrapLayout() override {
        while (QLayoutItem* item = takeAt(0)) {
            delete item;
        }
    }

    void addItem(QLayoutItem* item) override { items_.append(item); }
    [[nodiscard]] int count() const override { return static_cast<int>(items_.size()); }
    [[nodiscard]] QLayoutItem* itemAt(int index) const override {
        return index >= 0 && index < items_.size() ? items_.at(index) : nullptr;
    }
    QLayoutItem* takeAt(int index) override {
        return index >= 0 && index < items_.size() ? items_.takeAt(index) : nullptr;
    }
    [[nodiscard]] Qt::Orientations expandingDirections() const override { return {}; }
    [[nodiscard]] bool hasHeightForWidth() const override { return true; }
    [[nodiscard]] int heightForWidth(int width) const override {
        return arrange(QRect(0, 0, width, 0), false);
    }
    void setGeometry(const QRect& rect) override {
        QLayout::setGeometry(rect);
        arrange(rect, true);
    }
    /// All items in one row.
    [[nodiscard]] QSize sizeHint() const override {
        int width = 0;
        int height = 0;
        for (const QLayoutItem* item : items_) {
            width += item->sizeHint().width() + (width > 0 ? across_ : 0);
            height = std::max(height, item->sizeHint().height());
        }
        return {width, height};
    }
    /// The widest item.
    [[nodiscard]] QSize minimumSize() const override {
        QSize size;
        for (const QLayoutItem* item : items_) {
            size = size.expandedTo(item->sizeHint());
        }
        return size;
    }

  private:
    /// Places the items within the rectangle's width, if place; returns the height they take.
    int arrange(const QRect& rect, bool place) const {
        int x = rect.x();
        int y = rect.y();
        int line = 0;
        for (QLayoutItem* item : items_) {
            const QSize hint = item->sizeHint();
            if (x > rect.x() && x + hint.width() > rect.right() + 1) {
                x = rect.x();
                y += line + down_;
                line = 0;
            }
            if (place) {
                item->setGeometry(QRect(QPoint(x, y), hint));
            }
            x += hint.width() + across_;
            line = std::max(line, hint.height());
        }
        return y + line - rect.y();
    }

    QList<QLayoutItem*> items_;
    int across_;
    int down_;
};

/// The names of a target, by what its x stands for: the text of its button, its full name and
/// its group (0 the channels, 1 the brightness, 2 the colour).
struct TargetNames {
    QString short_text;
    QString full;
    int group;
};

TargetNames target_names(PointInput input) {
    switch (input) {
    case PointInput::samples:
        return {CurveEditor::tr("RGB"), CurveEditor::tr("RGB, every channel alike"), 0};
    case PointInput::red:
        return {CurveEditor::tr("R"), CurveEditor::tr("Red channel"), 0};
    case PointInput::green:
        return {CurveEditor::tr("G"), CurveEditor::tr("Green channel"), 0};
    case PointInput::blue:
        return {CurveEditor::tr("B"), CurveEditor::tr("Blue channel"), 0};
    case PointInput::luminance:
        return {CurveEditor::tr("Luminance"), CurveEditor::tr("Luminance, keep colour"), 1};
    case PointInput::lightness:
        return {CurveEditor::tr("L*"), CurveEditor::tr("Lightness (CIE L*), keep colour"), 1};
    case PointInput::lab_a:
        return {CurveEditor::tr("a*"), CurveEditor::tr("a* (CIE), green to red"), 2};
    case PointInput::lab_b:
        return {CurveEditor::tr("b*"), CurveEditor::tr("b* (CIE), blue to yellow"), 2};
    case PointInput::chroma:
        return {CurveEditor::tr("c*"), CurveEditor::tr("Chroma (CIE C*), keep lightness"), 2};
    case PointInput::relative_chroma:
        // The chroma as a share of the most there can be; nothing like the S of HSV.
        return {CurveEditor::tr("c*%"),
                CurveEditor::tr("Relative chroma (CIE), keep lightness and hue"), 2};
    case PointInput::hue:
        return {CurveEditor::tr("H"), CurveEditor::tr("Hue (HSV), keep lightness"), 2};
    case PointInput::saturation:
        return {CurveEditor::tr("S"), CurveEditor::tr("Saturation (HSV), keep lightness"), 2};
    }
    return {};
}

QString group_heading(int group) {
    switch (group) {
    case 0:
        return CurveEditor::tr("Channels");
    case 1:
        return CurveEditor::tr("Brightness");
    default:
        return CurveEditor::tr("Colour");
    }
}

/// The note about the curves of targets the image does not take, by their buttons' texts.
QString kept_note(const QStringList& targets) {
    return CurveEditor::tr("Kept, not applied to this image: the curves of %1.")
        .arg(targets.join(QStringLiteral(", ")));
}

/// Whether an input needs a single channel of an image of three or more, or the colour of one
/// of three.
bool needs_channel(PointInput input) {
    return input == PointInput::red || input == PointInput::green || input == PointInput::blue;
}

bool needs_colour(PointInput input) {
    return input == PointInput::lab_a || input == PointInput::lab_b ||
           input == PointInput::chroma || input == PointInput::hue ||
           input == PointInput::saturation || input == PointInput::relative_chroma;
}

} // namespace

// --- PointListEditing -------------------------------------------------------------------------

PointListEditing::PointListEditing(const PointListParameter& kind)
    : kind_(kind), points_(kind.default_value.points()),
      scale_(std::pow(10.0, std::clamp(kind.decimals, 0, 12))) {
    resolution_ = 1.0 / scale_;
}

void PointListEditing::set(const PointList& points) {
    points_ = points.points();
    selected_.reset();
}

void PointListEditing::set_kind(const PointListParameter& kind, const PointList& points) {
    const PointCurve curve = kind_.curve;
    kind_ = kind;
    kind_.curve = curve;
    set(points);
}

void PointListEditing::select(std::optional<std::size_t> index) {
    selected_ = index && *index < points_.size() ? index : std::nullopt;
}

double PointListEditing::rounded(double value) const { return std::round(value * scale_) / scale_; }

std::optional<std::pair<double, double>> PointListEditing::range_between(const Point* before,
                                                                         const Point* after) const {
    double low = kind_.x_minimum;
    double high = kind_.x_maximum;
    if (before != nullptr) {
        double above = (std::floor(before->x * scale_) + 1.0) / scale_;
        if (!(above > before->x)) {
            above += resolution_;
        }
        low = std::max(low, above);
    }
    if (after != nullptr) {
        double below = (std::ceil(after->x * scale_) - 1.0) / scale_;
        if (!(below < after->x)) {
            below -= resolution_;
        }
        high = std::min(high, below);
    }
    if (low > high) {
        return std::nullopt;
    }
    return std::pair{low, high};
}

std::optional<std::pair<double, double>> PointListEditing::x_range(std::size_t index) const {
    if (index >= points_.size()) {
        return std::nullopt;
    }
    return range_between(index > 0 ? &points_[index - 1] : nullptr,
                         index + 1 < points_.size() ? &points_[index + 1] : nullptr);
}

std::optional<std::size_t> PointListEditing::add(Point point) {
    if (!can_add()) {
        return std::nullopt;
    }
    const auto at = std::upper_bound(points_.begin(), points_.end(), point.x,
                                     [](double x, const Point& p) { return x < p.x; });
    const auto index = static_cast<std::size_t>(at - points_.begin());
    const auto range = range_between(index > 0 ? &points_[index - 1] : nullptr,
                                     index < points_.size() ? &points_[index] : nullptr);
    if (!range) {
        return std::nullopt;
    }
    const double x = std::clamp(rounded(point.x), range->first, range->second);
    const double y = std::clamp(rounded(point.y), kind_.y_minimum, kind_.y_maximum);
    points_.insert(at, Point{x, y});
    selected_ = index;
    return index;
}

bool PointListEditing::move(std::size_t index, Point to, bool round) {
    if (index >= points_.size()) {
        return false;
    }
    Point& point = points_[index];
    const Point before = point;
    if (const auto range = x_range(index)) {
        point.x = std::clamp(round ? rounded(to.x) : to.x, range->first, range->second);
    }
    point.y = std::clamp(round ? rounded(to.y) : to.y, kind_.y_minimum, kind_.y_maximum);
    return !(point == before);
}

bool PointListEditing::remove(std::size_t index) {
    if (!can_remove() || index >= points_.size()) {
        return false;
    }
    points_.erase(points_.begin() + static_cast<std::ptrdiff_t>(index));
    selected_ = index > 0 ? index - 1 : 0;
    return true;
}

// --- CurvePlot --------------------------------------------------------------------------------

CurvePlot::CurvePlot(PointListEditing& editing, QWidget* parent)
    : QWidget(parent), editing_(editing) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setCursor(Qt::CrossCursor);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
}

// Square, as the curve maps a range onto the same range.
QSize CurvePlot::sizeHint() const { return {360, 360}; }

QSize CurvePlot::minimumSizeHint() const { return {200, 150}; }

QRectF CurvePlot::plot_rect() const {
    // A range has its handles in a band below the plot area.
    return QRectF(rect()).adjusted(margin, margin, -margin, -margin - (range_ ? handle_band : 0.0));
}

QPointF CurvePlot::to_widget(Point point) const {
    const QRectF area = plot_rect();
    const PointListParameter& kind = editing_.kind();
    const double fx = (point.x - kind.x_minimum) / (kind.x_maximum - kind.x_minimum);
    const double fy = (point.y - kind.y_minimum) / (kind.y_maximum - kind.y_minimum);
    return {area.left() + fx * area.width(), area.bottom() - fy * area.height()};
}

Point CurvePlot::from_widget(QPointF position) const {
    const QRectF area = plot_rect();
    const PointListParameter& kind = editing_.kind();
    const double fx = area.width() > 0.0 ? (position.x() - area.left()) / area.width() : 0.0;
    const double fy = area.height() > 0.0 ? (area.bottom() - position.y()) / area.height() : 0.0;
    return {kind.x_minimum + fx * (kind.x_maximum - kind.x_minimum),
            kind.y_minimum + fy * (kind.y_maximum - kind.y_minimum)};
}

std::vector<Point> CurvePlot::curve_samples() const {
    const QRectF area = plot_rect();
    const PointListParameter& kind = editing_.kind();
    const int columns = std::max(2, static_cast<int>(std::ceil(area.width())) + 1);
    std::vector<double> xs;
    xs.reserve(static_cast<std::size_t>(columns) + 1);
    for (int i = 0; i < columns; ++i) {
        const double fraction = static_cast<double>(i) / (columns - 1);
        xs.push_back(i + 1 == columns
                         ? kind.x_maximum
                         : kind.x_minimum + fraction * (kind.x_maximum - kind.x_minimum));
    }
    std::vector<Point> samples;
    try {
        const std::vector<double> values = point_curve_values(kind.curve, editing_.value(), xs);
        samples.reserve(xs.size());
        for (std::size_t i = 0; i < xs.size(); ++i) {
            samples.push_back(Point{xs[i], values[i]});
        }
    } catch (const std::exception&) {
        // Points that are no valid value have no curve; the editor never holds such points.
        samples.clear();
    }
    return samples;
}

void CurvePlot::set_histogram(std::shared_ptr<const SampleHistogram> histogram,
                              std::optional<std::size_t> channel) {
    histogram_ = std::move(histogram);
    columns_.clear();
    if (histogram_ && !histogram_->counts.empty()) {
        // Into the columns of the plot by the edges of the bins, which reach over the gaps
        // between values that lie apart: no comb for an image from an integer file.
        const PointListParameter& kind = editing_.kind();
        columns_ = transferred_histogram(*histogram_, histogram_->edges, histogram_columns,
                                         kind.x_minimum, kind.x_maximum);
        if (channel && *channel < 3 && columns_.size() == 1) {
            // In the place, and so the colour, of its channel; the others are not drawn.
            std::vector<std::vector<double>> placed(3);
            placed[*channel] = std::move(columns_.front());
            columns_ = std::move(placed);
        }
    }
    update();
}

void CurvePlot::set_output(const SampleHistogram* histogram, std::optional<std::size_t> channel) {
    output_.clear();
    if (histogram) {
        const auto& kind = editing_.kind();
        output_ = transferred_histogram(*histogram, histogram->edges, histogram_columns,
                                        kind.x_minimum, kind.x_maximum);
        if (channel && *channel < output_.size()) {
            for (std::size_t c = 0; c < output_.size(); ++c) {
                if (c != *channel) {
                    output_[c].clear();
                }
            }
        }
    }
    update();
}

void CurvePlot::set_axis_strip(PointInput input) {
    const PointListParameter& kind = editing_.kind();
    std::vector<double> xs;
    for (std::size_t i = 0; i < strip_steps; ++i) {
        xs.push_back(kind.x_minimum + (kind.x_maximum - kind.x_minimum) *
                                          (static_cast<double>(i) + 0.5) /
                                          static_cast<double>(strip_steps));
    }
    std::vector<QColor> strip;
    for (const auto& colour : point_input_colours(input, xs)) {
        strip.push_back(QColor::fromRgbF(colour[0], colour[1], colour[2]));
    }
    const bool middle = input == PointInput::lab_a || input == PointInput::lab_b;
    if (strip != strip_ || middle != neutral_middle_) {
        strip_ = std::move(strip);
        neutral_middle_ = middle;
        update();
    }
}

void CurvePlot::draw_strips(QPainter& painter, const QRectF& area) const {
    if (strip_.empty()) {
        return;
    }
    // Along the bottom for x and along the left for y, both axes alike.
    const double step = area.width() / static_cast<double>(strip_.size());
    const double rise = area.height() / static_cast<double>(strip_.size());
    painter.save();
    painter.setPen(Qt::NoPen);
    for (std::size_t i = 0; i < strip_.size(); ++i) {
        const double left = area.left() + step * static_cast<double>(i);
        painter.fillRect(QRectF(left, area.bottom() - strip_thickness, step + 0.5, strip_thickness),
                         strip_[i]);
        const double bottom = area.bottom() - rise * static_cast<double>(i);
        painter.fillRect(QRectF(area.left(), bottom - rise - 0.5, strip_thickness, rise + 0.5),
                         strip_[i]);
    }
    painter.restore();
}

void CurvePlot::set_other_curves(std::vector<OtherCurve> curves) {
    const bool same = curves.size() == others_.size() &&
                      std::equal(curves.begin(), curves.end(), others_.begin(),
                                 [](const OtherCurve& a, const OtherCurve& b) {
                                     return a.points == b.points && a.channel == b.channel;
                                 });
    if (!same) {
        others_ = std::move(curves);
        update();
    }
}

QColor CurvePlot::other_curve_colour(std::optional<std::size_t> channel) {
    // Pale: well behind the curve being edited, which is drawn in the text colour.
    const QColor ink = channel && *channel < 3 ? channel_colour(*channel) : text_colour();
    return mix(ink, field_colour(), 0.45);
}

void CurvePlot::draw_other_curves(QPainter& painter, const QRectF& area) const {
    if (others_.empty()) {
        return;
    }
    const PointListParameter& kind = editing_.kind();
    const int columns = std::max(2, static_cast<int>(std::ceil(area.width())) + 1);
    std::vector<double> xs;
    for (int i = 0; i < columns; ++i) {
        xs.push_back(kind.x_minimum + (kind.x_maximum - kind.x_minimum) * i / (columns - 1));
    }
    painter.save();
    painter.setClipRect(area.adjusted(-1.0, -1.0, 1.0, 1.0));
    for (const OtherCurve& other : others_) {
        std::vector<double> ys;
        try {
            ys = point_curve_values(kind.curve, other.points, xs);
        } catch (const std::exception&) {
            continue;
        }
        QPolygonF line;
        for (std::size_t i = 0; i < xs.size(); ++i) {
            line << to_widget(Point{xs[i], ys[i]});
        }
        painter.setPen(QPen(other_curve_colour(other.channel), 1.5, Qt::SolidLine, Qt::RoundCap,
                            Qt::RoundJoin));
        painter.drawPolyline(line);
    }
    painter.restore();
}

void CurvePlot::set_range(std::optional<ToneRange> range, int decimals) {
    range_scale_ = std::pow(10.0, decimals);
    if (range == range_) {
        return;
    }
    const bool geometry = range.has_value() != range_.has_value();
    range_ = range;
    if (!range_) {
        range_drag_.reset();
    }
    if (geometry) {
        updateGeometry();
    }
    update();
}

void CurvePlot::set_range_source(const QString& name) {
    if (name != range_source_) {
        range_source_ = name;
        update();
    }
}

QPointF CurvePlot::handle_tip(RangeHandle handle) const {
    const QRectF area = plot_rect();
    if (!range_) {
        return area.bottomLeft();
    }
    const double value = handle == RangeHandle::lower ? range_->lower : range_->upper;
    return {to_widget(Point{value, editing_.kind().y_minimum}).x(), area.bottom() + 1.0};
}

std::optional<CurvePlot::RangeHandle> CurvePlot::handle_at(QPointF position) const {
    if (!range_) {
        return std::nullopt;
    }
    const QRectF area = plot_rect();
    // In the band below the plot area, which the points do not reach into far.
    if (position.y() < area.bottom() + 2.0 || position.y() > rect().bottom() + 1.0) {
        return std::nullopt;
    }
    const double lower = handle_tip(RangeHandle::lower).x();
    const double upper = handle_tip(RangeHandle::upper).x();
    const double to_lower = std::abs(position.x() - lower);
    const double to_upper = std::abs(position.x() - upper);
    if (std::min(to_lower, to_upper) > reach) {
        return std::nullopt;
    }
    if (to_lower == to_upper) {
        // Handles on top of each other: the one on the side of the pointer.
        return position.x() <= lower ? RangeHandle::lower : RangeHandle::upper;
    }
    return to_lower < to_upper ? RangeHandle::lower : RangeHandle::upper;
}

QString CurvePlot::handle_tooltip(QPointF position) const {
    const auto handle = handle_at(position);
    if (!handle || !range_) {
        return {};
    }
    const QString softness = number_locale().toString(range_->softness, 'f', 3);
    if (*handle == RangeHandle::lower) {
        return tr("Lower limit of the range: %1. Drag to move it; with Shift, to set the "
                  "softness (%2).")
            .arg(number_locale().toString(range_->lower, 'f', 3), softness);
    }
    return tr("Upper limit of the range: %1. Drag to move it; with Shift, to set the softness "
              "(%2).")
        .arg(number_locale().toString(range_->upper, 'f', 3), softness);
}

std::vector<double> CurvePlot::range_weights() const {
    if (!range_ || !range_->limits()) {
        return {};
    }
    const QRectF area = plot_rect();
    const PointListParameter& kind = editing_.kind();
    const int columns = std::max(1, static_cast<int>(std::ceil(area.width())));
    std::vector<double> xs;
    xs.reserve(static_cast<std::size_t>(columns));
    for (int i = 0; i < columns; ++i) {
        xs.push_back(kind.x_minimum +
                     (kind.x_maximum - kind.x_minimum) * (i + 0.5) / static_cast<double>(columns));
    }
    return tone_range_weights(*range_, xs);
}

void CurvePlot::draw_range(QPainter& painter, const QRectF& area) const {
    const std::vector<double> weights = range_weights();
    if (weights.empty()) {
        return;
    }
    painter.save();
    painter.setPen(Qt::NoPen);
    const double step = area.width() / static_cast<double>(weights.size());
    QColor dim = panel_colour();
    for (std::size_t i = 0; i < weights.size(); ++i) {
        if (weights[i] >= 1.0) {
            continue;
        }
        dim.setAlphaF(static_cast<float>(range_dimming * (1.0 - weights[i])));
        painter.fillRect(QRectF(area.left() + step * static_cast<double>(i), area.top(), step + 0.5,
                                area.height()),
                         dim);
    }
    // The limits, quietly, and the value the range reads in the lower left corner.
    painter.setPen(QPen(secondary_text_colour(), 1.0, Qt::DashLine));
    for (const RangeHandle handle : {RangeHandle::lower, RangeHandle::upper}) {
        const double x = handle_tip(handle).x();
        if (x > area.left() + 0.5 && x < area.right() - 0.5) {
            painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        }
    }
    if (!range_source_.isEmpty()) {
        painter.setPen(secondary_text_colour());
        painter.drawText(area.adjusted(4.0 + strip_thickness, 2.0, -4.0, -2.0 - strip_thickness),
                         Qt::AlignLeft | Qt::AlignBottom, tr("Range: %1").arg(range_source_));
    }
    painter.restore();
}

void CurvePlot::draw_handles(QPainter& painter, const QRectF& area) const {
    if (!range_) {
        return;
    }
    painter.save();
    const bool limits = range_->limits();
    for (const RangeHandle handle : {RangeHandle::lower, RangeHandle::upper}) {
        const QPointF tip = handle_tip(handle);
        const bool dragged = range_drag_ && range_drag_->handle == handle;
        // Quiet at the ends of the axis, firmer once the range limits, the accent while dragged.
        const QColor ink =
            dragged ? accent_colour() : (limits ? text_colour() : secondary_text_colour());
        QPolygonF triangle;
        triangle << tip << QPointF(tip.x() - handle_half_width, area.bottom() + handle_band)
                 << QPointF(tip.x() + handle_half_width, area.bottom() + handle_band);
        painter.setPen(QPen(ink, 1.0));
        painter.setBrush(limits || dragged ? QBrush(ink) : QBrush(field_colour()));
        painter.drawPolygon(triangle);
    }
    painter.restore();
}

void CurvePlot::drag_range(QPointF position, bool softness) {
    if (!range_drag_ || !range_) {
        return;
    }
    const PointListParameter& kind = editing_.kind();
    const double x = std::clamp(from_widget(position).x, kind.x_minimum, kind.x_maximum);
    const double value = std::round(x * range_scale_) / range_scale_;
    constexpr double most_softness = 0.5;
    ToneRange range = *range_;
    const bool lower = range_drag_->handle == RangeHandle::lower;
    if (softness) {
        const double outside = lower ? range.lower - value : value - range.upper;
        const double width = range.inward ? -outside : outside;
        range.softness =
            std::clamp(std::round(width * range_scale_) / range_scale_, 0.0, most_softness);
    } else if (lower) {
        range.lower = std::clamp(value, 0.0, range.upper);
    } else {
        range.upper = std::clamp(value, range.lower, 1.0);
    }
    if (range != *range_) {
        range_ = range;
        emit range_moved();
        update();
    }
}

void CurvePlot::set_axis_name(const QString& name) {
    if (name != axis_name_) {
        axis_name_ = name;
        update();
    }
}

QString CurvePlot::point_tooltip(QPointF position) const {
    const auto hit = point_at(position);
    if (!hit) {
        return {};
    }
    const Point point = editing_.points()[*hit];
    const int decimals = editing_.kind().decimals;
    const QString x = number_locale().toString(point.x, 'f', decimals);
    const QString y = number_locale().toString(point.y, 'f', decimals);
    if (axis_name_.isEmpty()) {
        return tr("Point %1: x %2 becomes y %3").arg(*hit + 1).arg(x, y);
    }
    return tr("Point %1: %2 %3 becomes %4").arg(*hit + 1).arg(axis_name_, x, y);
}

bool CurvePlot::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        QString text = handle_tooltip(QPointF(help->pos()));
        if (text.isEmpty()) {
            text = point_tooltip(QPointF(help->pos()));
        }
        if (text.isEmpty()) {
            QToolTip::hideText();
            event->ignore();
        } else {
            QToolTip::showText(help->globalPos(), text, this);
        }
        return true;
    }
    return QWidget::event(event);
}

void CurvePlot::set_marker(std::optional<std::vector<float>> samples) {
    if (samples != marker_) {
        marker_ = std::move(samples);
        update();
    }
}

std::optional<std::size_t> CurvePlot::point_at(QPointF position) const {
    std::optional<std::size_t> nearest;
    double best = reach;
    const auto& points = editing_.points();
    for (std::size_t i = 0; i < points.size(); ++i) {
        const QPointF at = to_widget(points[i]);
        const double distance = std::hypot(at.x() - position.x(), at.y() - position.y());
        if (distance <= best) {
            best = distance;
            nearest = i;
        }
    }
    return nearest;
}

void CurvePlot::set_logarithmic(bool logarithmic) {
    if (logarithmic != logarithmic_) {
        logarithmic_ = logarithmic;
        update();
    }
}

void CurvePlot::draw_histogram(QPainter& painter, const QRectF& area) const {
    painter.save();
    if (!output_.empty()) {
        painter.setOpacity(painter.opacity() * 0.35);
    }
    draw_histogram_columns(painter, area, columns_, logarithmic_);
    painter.restore();
    draw_histogram_columns(painter, area, output_, logarithmic_);
}

void CurvePlot::draw_marker(QPainter& painter, const QRectF& area) const {
    if (!marker_ || marker_->empty()) {
        return;
    }
    const PointListParameter& kind = editing_.kind();
    std::vector<double> xs;
    for (const float sample : *marker_) {
        xs.push_back(static_cast<double>(sample));
    }
    std::vector<double> ys;
    try {
        ys = point_curve_values(kind.curve, editing_.value(), xs);
    } catch (const std::exception&) {
        return;
    }
    std::vector<MarkerLine> lines;
    for (std::size_t c = 0; c < xs.size(); ++c) {
        const double x = xs[c];
        MarkerLine line{std::numeric_limits<double>::quiet_NaN(), std::nullopt};
        if (std::isfinite(x) && x >= kind.x_minimum && x <= kind.x_maximum) {
            const QPointF on_curve = to_widget(Point{x, ys[c]});
            line.x = on_curve.x();
            if (std::isfinite(ys[c])) {
                line.y = on_curve.y();
            }
        }
        lines.push_back(line);
    }
    draw_pointer_marker(painter, area, lines);
}

void CurvePlot::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF area = plot_rect();
    // A field on the panel: darker, with a quiet frame that the keyboard focus draws in the
    // focus colour.
    painter.fillRect(rect(), palette().color(QPalette::Window));
    painter.fillRect(area, field_colour());

    draw_histogram(painter, area);

    // A quiet grid at the quarters of both ranges, and where x and y share their range the
    // diagonal, on which a curve changes nothing: in a colour of its own, to be found at once.
    const QColor grid = quiet_border_colour();
    painter.setPen(QPen(grid, 1.0, Qt::DotLine));
    for (int i = 1; i < 4; ++i) {
        const double x = area.left() + area.width() * i / 4.0;
        const double y = area.top() + area.height() * i / 4.0;
        painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
    }
    const PointListParameter& kind = editing_.kind();
    if (kind.x_minimum == kind.y_minimum && kind.x_maximum == kind.y_maximum) {
        painter.setPen(QPen(guide_colour(), 1.0, Qt::DashLine));
        painter.drawLine(area.bottomLeft(), area.topRight());
    }
    if (neutral_middle_) {
        // The grey of a* and b*: the middle of both axes, firmer than the grid.
        painter.setPen(QPen(secondary_text_colour(), 1.0, Qt::DashLine));
        const QPointF middle = area.center();
        painter.drawLine(QPointF(middle.x(), area.top()), QPointF(middle.x(), area.bottom()));
        painter.drawLine(QPointF(area.left(), middle.y()), QPointF(area.right(), middle.y()));
    }
    draw_strips(painter, area);
    painter.setPen(QPen(hasFocus() ? focus_colour() : quiet_border_colour(), 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(area);
    if (!axis_name_.isEmpty()) {
        // What x stands for, quietly in the lower right corner, along the axis it names.
        painter.setPen(secondary_text_colour());
        painter.drawText(area.adjusted(4.0, 2.0, -4.0, -2.0), Qt::AlignRight | Qt::AlignBottom,
                         axis_name_);
    }

    // Where the range does not take the curves in fully, dimmed.
    draw_range(painter, area);
    draw_handles(painter, area);

    // The changed curves of the other targets, pale, behind the one being edited.
    draw_other_curves(painter, area);

    // The curve the engine computes, clipped to the plot.
    const std::vector<Point> samples = curve_samples();
    if (!samples.empty()) {
        QPolygonF line;
        line.reserve(static_cast<qsizetype>(samples.size()));
        for (const Point& sample : samples) {
            line << to_widget(sample);
        }
        painter.save();
        painter.setClipRect(area.adjusted(-1.0, -1.0, 1.0, 1.0));
        painter.setPen(QPen(text_colour(), 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(line);
        painter.restore();
    }

    draw_marker(painter, area);

    // The points: squares in the colour of the curve; the chosen one larger, in the accent
    // colour and ringed by it.
    const auto& points = editing_.points();
    for (std::size_t i = 0; i < points.size(); ++i) {
        const QPointF at = to_widget(points[i]);
        const bool chosen = editing_.selected() == i;
        const double half = chosen ? 5.0 : 3.5;
        painter.setPen(QPen(chosen ? accent_colour() : text_colour(), 1.5));
        painter.setBrush(chosen ? accent_colour() : field_colour());
        painter.drawRect(QRectF(at.x() - half, at.y() - half, 2.0 * half, 2.0 * half));
        if (chosen) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(accent_colour(), 1.0));
            painter.drawEllipse(at, half + 4.0, half + 4.0);
        }
    }
}

void CurvePlot::refuse_removal() {
    const std::size_t fewest = editing_.kind().minimum_count;
    emit refused(fewest == 1 ? tr("At least one point must stay.")
                             : tr("At least %1 points must stay.").arg(fewest));
}

void CurvePlot::refuse_addition() {
    emit refused(
        tr("At most %1 points are possible; remove one first.").arg(editing_.kind().maximum_count));
}

void CurvePlot::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    setFocus(Qt::MouseFocusReason);
    const QPointF position = event->position();
    if (const auto handle = handle_at(position); handle && range_) {
        range_drag_ = RangeDrag{*handle, *range_, (event->modifiers() & Qt::ShiftModifier) != 0};
        update();
        return;
    }
    if (const auto hit = point_at(position)) {
        editing_.select(*hit);
        drag_ = Drag{*hit, editing_.points()[*hit], false};
        emit selection_changed();
        update();
        return;
    }
    if (!plot_rect().adjusted(-reach, -reach, reach, reach).contains(position)) {
        return;
    }
    if (!editing_.can_add()) {
        refuse_addition();
        return;
    }
    const auto added = editing_.add(from_widget(position));
    if (!added) {
        emit refused(tr("There is no room for another point between its neighbours here."));
        return;
    }
    drag_ = Drag{*added, editing_.points()[*added], true};
    emit selection_changed();
    emit points_changed();
    update();
}

void CurvePlot::mouseMoveEvent(QMouseEvent* event) {
    if (range_drag_) {
        drag_range(event->position(), range_drag_->softness);
        return;
    }
    if (drag_) {
        if (editing_.move(drag_->index, from_widget(event->position()))) {
            drag_->moved = true;
            emit points_changed();
            update();
        }
        return;
    }
    if (handle_at(event->position())) {
        setCursor(Qt::SizeHorCursor);
        return;
    }
    setCursor(point_at(event->position()) ? Qt::SizeAllCursor : Qt::CrossCursor);
}

void CurvePlot::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && range_drag_) {
        range_drag_.reset();
        update();
        emit range_drag_finished();
        return;
    }
    if (event->button() == Qt::LeftButton && drag_) {
        drag_.reset();
        emit drag_finished();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void CurvePlot::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseDoubleClickEvent(event);
        return;
    }
    drag_.reset();
    const auto hit = point_at(event->position());
    if (!hit) {
        return;
    }
    if (!editing_.remove(*hit)) {
        refuse_removal();
        return;
    }
    emit selection_changed();
    emit points_changed();
    update();
}

void CurvePlot::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && range_drag_) {
        const ToneRange start = range_drag_->start;
        range_drag_.reset();
        if (range_ != start) {
            range_ = start;
            emit range_moved();
        }
        emit range_drag_finished();
        update();
        return;
    }
    const auto& points = editing_.points();
    if (points.empty()) {
        QWidget::keyPressEvent(event);
        return;
    }
    const int key = event->key();
    const bool fine = (event->modifiers() & Qt::ShiftModifier) != 0;
    const bool choose = (event->modifiers() & Qt::ControlModifier) != 0;
    const auto select = [&](std::size_t index) {
        editing_.select(index);
        emit selection_changed();
        update();
    };
    if (key == Qt::Key_Escape && drag_) {
        editing_.move(drag_->index, drag_->start, false);
        drag_.reset();
        emit points_changed();
        emit drag_finished();
        update();
        return;
    }
    const bool arrow =
        key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down;
    if (!editing_.selected() &&
        (arrow || key == Qt::Key_Delete || key == Qt::Key_Backspace || key == Qt::Key_Insert)) {
        // The first key selects a point.
        select(0);
        return;
    }
    const std::size_t index = editing_.selected().value_or(0);
    if (key == Qt::Key_Home || key == Qt::Key_End) {
        select(key == Qt::Key_Home ? 0 : points.size() - 1);
        return;
    }
    if (choose && (key == Qt::Key_Left || key == Qt::Key_Right)) {
        if (key == Qt::Key_Left) {
            select(index > 0 ? index - 1 : 0);
        } else {
            select(std::min(index + 1, points.size() - 1));
        }
        return;
    }
    if (arrow) {
        const PointListParameter& kind = editing_.kind();
        const double dx =
            fine ? editing_.resolution()
                 : editing_.rounded((kind.x_maximum - kind.x_minimum) * coarse_fraction);
        const double dy =
            fine ? editing_.resolution()
                 : editing_.rounded((kind.y_maximum - kind.y_minimum) * coarse_fraction);
        Point to = points[index];
        switch (key) {
        case Qt::Key_Left:
            to.x -= dx;
            break;
        case Qt::Key_Right:
            to.x += dx;
            break;
        case Qt::Key_Up:
            to.y += dy;
            break;
        default:
            to.y -= dy;
            break;
        }
        if (editing_.move(index, to)) {
            emit points_changed();
            update();
        }
        return;
    }
    if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
        if (!editing_.remove(index)) {
            refuse_removal();
            return;
        }
        emit selection_changed();
        emit points_changed();
        update();
        return;
    }
    if (key == Qt::Key_Insert) {
        if (!editing_.can_add()) {
            refuse_addition();
            return;
        }
        // Halfway to the next point, or to the previous one from the last point, on the curve.
        const std::size_t other = index + 1 < points.size() ? index + 1 : index - 1;
        if (points.size() < 2 || other >= points.size()) {
            return;
        }
        const double x = (points[index].x + points[other].x) / 2.0;
        const std::array<double, 1> at{x};
        double y = points[index].y;
        try {
            y = point_curve_values(editing_.kind().curve, editing_.value(), at).front();
        } catch (const std::exception&) {
            return;
        }
        if (!editing_.add(Point{x, y})) {
            emit refused(tr("There is no room for another point between its neighbours here."));
            return;
        }
        emit selection_changed();
        emit points_changed();
        update();
        return;
    }
    QWidget::keyPressEvent(event);
}

void CurvePlot::focusInEvent(QFocusEvent* event) {
    QWidget::focusInEvent(event);
    update();
}

void CurvePlot::focusOutEvent(QFocusEvent* event) {
    QWidget::focusOutEvent(event);
    update();
}

// --- CurveEditor ------------------------------------------------------------------------------

CurveEditor::CurveEditor(const ParameterDeclaration& parameter, QWidget* parent)
    : QWidget(parent), lists_{&parameter},
      values_{std::get<PointListParameter>(parameter.kind).default_value},
      editing_(std::get<PointListParameter>(parameter.kind)), input_(editing_.kind().input) {
    build(to_qstring(parameter.identifier));
}

CurveEditor::CurveEditor(const ProcessDeclaration& process,
                         std::vector<const ParameterDeclaration*> lists, QWidget* parent)
    : QWidget(parent), process_(&process), lists_(std::move(lists)),
      editing_(std::get<PointListParameter>(lists_.front()->kind)), input_(editing_.kind().input) {
    for (const ParameterDeclaration* list : lists_) {
        values_.push_back(std::get<PointListParameter>(list->kind).default_value);
    }
    const QString identifier = to_qstring(lists_.front()->identifier);
    build(identifier);
    if (lists_.size() > 1) {
        build_target_row(identifier);
    }
}

void CurveEditor::build(const QString& identifier) {
    const PointListParameter& kind = editing_.kind();
    setObjectName(identifier);
    const bool targets = lists_.size() > 1;

    plot_ = new CurvePlot(editing_, this);
    plot_->setObjectName(identifier + QStringLiteral("_plot"));
    // The fine bins of the stretch windows where the range is theirs, 0 to 1.
    const bool unit_range = kind.x_minimum == 0.0 && kind.x_maximum == 1.0;
    histogram_ =
        new HistogramWorker(unit_range ? 0 : histogram_bins, kind.x_minimum, kind.x_maximum, this);
    connect(histogram_, &HistogramWorker::ready, this,
            [this] { plot_->set_histogram(histogram_->histogram(), histogram_channel_); });

    const auto make_box = [&](const QString& suffix, double minimum, double maximum) {
        auto* box = new DecimalSpinBox(this);
        box->setObjectName(identifier + suffix);
        box->setDecimals(kind.decimals);
        box->setRange(minimum, maximum);
        box->setSingleStep(editing_.rounded((maximum - minimum) * coarse_fraction));
        // The point moves when the number is complete: on Enter, on leaving the field, or with
        // the arrows of the field.
        box->setKeyboardTracking(false);
        box->setEnabled(false);
        return box;
    };
    x_box_ = make_box(QStringLiteral("_x"), kind.x_minimum, kind.x_maximum);
    y_box_ = make_box(QStringLiteral("_y"), kind.y_minimum, kind.y_maximum);
    auto* x_label = new QLabel(tr("x"), this);
    x_label->setBuddy(x_box_);
    auto* y_label = new QLabel(tr("y"), this);
    y_label->setBuddy(y_box_);

    examples_ = new QToolButton(this);
    examples_->setObjectName(identifier + QStringLiteral("_examples"));
    examples_->setText(tr("Examples"));
    examples_->setPopupMode(QToolButton::InstantPopup);
    examples_->setToolTip(tr("Starts from one of these curves."));
    examples_->setMenu(new QMenu(examples_));
    update_examples();
    // The style draws the arrow of the menu in a corner; room for it beside the text.
    examples_->setMinimumWidth(examples_->sizeHint().width() +
                               examples_->fontMetrics().averageCharWidth());

    reset_ = new QToolButton(this);
    reset_->setObjectName(identifier + QStringLiteral("_default"));
    if (targets) {
        reset_->setText(tr("Reset Curve"));
    } else {
        reset_->setText(tr("Default"));
        reset_->setToolTip(tr("Sets these points back to their default."));
    }
    connect(reset_, &QToolButton::clicked, this,
            [this] { apply_example(editing_.kind().default_value); });

    marker_button_ = new QToolButton(this);
    marker_button_->setObjectName(identifier + QStringLiteral("_pointer"));
    marker_button_->setText(tr("Pointer"));
    marker_button_->setCheckable(true);
    marker_button_->setToolTip(
        tr("Marks the samples of the pixel under the pointer in the image window."));
    connect(marker_button_, &QToolButton::toggled, this, [this] { update_marker(); });

    // Counts as they are, as in the stretch windows: on a logarithmic scale the histogram of a
    // stretched image fills most of the plot, and its shape is hard to read.
    logarithmic_ = new QToolButton(this);
    logarithmic_->setObjectName(identifier + QStringLiteral("_logarithmic"));
    logarithmic_->setText(tr("Log"));
    logarithmic_->setCheckable(true);
    logarithmic_->setToolTip(tr("Counts on a logarithmic scale, so that the few samples of faint "
                                "or bright parts show beside the peak."));
    connect(logarithmic_, &QToolButton::toggled, plot_, &CurvePlot::set_logarithmic);

    // One row under the plot, every part as high as the fields, so that their texts share a base
    // line; the two fields have one width.
    form_layout::set_one_width({x_box_, y_box_});
    const int height = std::max({x_box_->sizeHint().height(), examples_->sizeHint().height(),
                                 reset_->sizeHint().height(), marker_button_->sizeHint().height(),
                                 logarithmic_->sizeHint().height()});
    for (QWidget* part : std::initializer_list<QWidget*>{
             x_box_, y_box_, examples_, reset_, marker_button_, logarithmic_, x_label, y_label}) {
        part->setFixedHeight(height);
    }
    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    row->addWidget(x_label);
    row->addWidget(x_box_);
    row->addSpacing(form_layout::column_spacing);
    row->addWidget(y_label);
    row->addWidget(y_box_);
    row->addStretch(1);
    row->addWidget(examples_);
    row->addWidget(reset_);
    row->addWidget(marker_button_);
    row->addWidget(logarithmic_);

    if (kind.range) {
        range_names_ = kind.range;
        plot_->set_range(ToneRange{});
        build_range_buttons(identifier);
        connect(plot_, &CurvePlot::range_moved, this, [this] {
            range_pending_ = true;
            update_range_buttons();
            if (!plot_->dragging_range()) {
                report_timer_.stop();
                flush_report();
            } else if (!report_timer_.isActive()) {
                flush_report();
                report_timer_.start();
            }
        });
        connect(plot_, &CurvePlot::range_drag_finished, this, [this] {
            report_timer_.stop();
            flush_report();
        });
    }

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    layout->addWidget(plot_, 1);
    layout->addLayout(row);

    report_timer_.setSingleShot(true);
    report_timer_.setInterval(drag_report_interval);
    connect(&report_timer_, &QTimer::timeout, this, [this] {
        if (report_pending_ || range_pending_) {
            flush_report();
            report_timer_.start();
        }
    });
    connect(plot_, &CurvePlot::points_changed, this, &CurveEditor::points_changed);
    connect(plot_, &CurvePlot::drag_finished, this, [this] {
        report_timer_.stop();
        flush_report();
    });
    connect(plot_, &CurvePlot::selection_changed, this, &CurveEditor::update_fields);
    connect(plot_, &CurvePlot::refused, this, &CurveEditor::refused);
    connect(x_box_, &QDoubleSpinBox::valueChanged, this, [this] { field_edited(true); });
    connect(y_box_, &QDoubleSpinBox::valueChanged, this, [this] { field_edited(false); });
    update_fields();
    update_input_texts();
}

void CurveEditor::build_target_row(const QString& identifier) {
    target_row_ = new QWidget(this);
    target_row_->setObjectName(identifier + QStringLiteral("_targets"));
    auto* flow = new WrapLayout(form_layout::column_spacing, form_layout::row_spacing);
    target_row_->setLayout(flow);
    target_group_ = new QButtonGroup(this);
    target_group_->setExclusive(true);
    QPalette quiet = palette();
    quiet.setColor(QPalette::WindowText, secondary_text_colour());
    int group = -1;
    QHBoxLayout* buttons = nullptr;
    for (std::size_t i = 0; i < lists_.size(); ++i) {
        const PointInput input = std::get<PointListParameter>(lists_[i]->kind).input;
        const TargetNames names = target_names(input);
        if (names.group != group) {
            // A group: its small heading over its buttons.
            group = names.group;
            auto* part = new QWidget(target_row_);
            auto* column = new QVBoxLayout(part);
            column->setContentsMargins(0, 0, 0, 0);
            column->setSpacing(spacing::tight);
            auto* heading = new QLabel(group_heading(group), part);
            heading->setObjectName(identifier + QStringLiteral("_group_%1").arg(group));
            heading->setFont(section_title_font(font()));
            heading->setPalette(quiet);
            column->addWidget(heading);
            buttons = new QHBoxLayout;
            buttons->setContentsMargins(0, 0, 0, 0);
            buttons->setSpacing(spacing::tight);
            column->addLayout(buttons);
            flow->addWidget(part);
            headings_.push_back(heading);
        }
        auto* button = new TargetButton(target_row_);
        button->setObjectName(to_qstring(lists_[i]->identifier) + QStringLiteral("_target"));
        button->setText(names.short_text);
        button->setAccessibleName(names.full);
        button->setCheckable(true);
        button->setMinimumWidth(button->sizeHint().height());
        target_group_->addButton(button, static_cast<int>(i));
        buttons->addWidget(button);
        target_buttons_.push_back(button);
    }
    connect(target_group_, &QButtonGroup::idClicked, this,
            [this](int id) { set_target(static_cast<std::size_t>(id)); });

    // Below the buttons, the line about curves the image does not take, and Reset All Curves.
    auto* note = new SteadyText(this);
    note->setObjectName(identifier + QStringLiteral("_note"));
    note->setPalette(quiet);
    QStringList all;
    for (const ParameterDeclaration* list : lists_) {
        all << target_names(std::get<PointListParameter>(list->kind).input).short_text;
    }
    note->set_possible_texts({kept_note(all)});
    note->set_most_lines(2);
    note_ = note;
    reset_all_ = new QToolButton(this);
    reset_all_->setObjectName(identifier + QStringLiteral("_reset_all"));
    reset_all_->setText(tr("Reset All Curves"));
    reset_all_->setToolTip(
        tr("Sets the curves of every target back to the straight line; the curve shape stays."));
    reset_all_->setFixedHeight(reset_->minimumHeight());
    connect(reset_all_, &QToolButton::clicked, this, [this] {
        bool changed = false;
        for (std::size_t i = 0; i < lists_.size(); ++i) {
            const PointList& standard = std::get<PointListParameter>(lists_[i]->kind).default_value;
            if (target_value(i) != standard) {
                values_[i] = standard;
                changed = true;
            }
        }
        if (changed) {
            editing_.set(values_[current_]);
            update_fields();
            plot_->update();
            points_changed();
            refresh_chain();
        }
    });
    auto* note_row = new QHBoxLayout;
    form_layout::set_row(*note_row);
    note_row->addWidget(note_, 1);
    note_row->addWidget(reset_all_, 0, Qt::AlignTop);

    auto* layout = static_cast<QVBoxLayout*>(this->layout());
    layout->insertWidget(1, target_row_);
    layout->insertLayout(2, note_row);
    update_targets();
}

CurveEditor::~CurveEditor() {
    // The parts are destroyed after the members; what they signal on the way must not reach the
    // editor any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

QToolButton* CurveEditor::target_button(std::size_t target) const {
    return target < target_buttons_.size() ? target_buttons_[target] : nullptr;
}

PointList CurveEditor::target_value(std::size_t target) const {
    return target == current_ ? editing_.value() : values_.at(target);
}

PointList CurveEditor::applied_value(std::size_t target) const {
    return target_enabled(target)
               ? target_value(target)
               : std::get<PointListParameter>(lists_.at(target)->kind).default_value;
}

bool CurveEditor::target_changed(std::size_t target) const {
    return target_value(target) !=
           std::get<PointListParameter>(lists_.at(target)->kind).default_value;
}

bool CurveEditor::target_enabled(std::size_t target) const {
    if (!image_channels_ || lists_.size() < 2) {
        return true;
    }
    const PointInput input = std::get<PointListParameter>(lists_.at(target)->kind).input;
    if (needs_channel(input)) {
        return *image_channels_ >= 3;
    }
    return !needs_colour(input) || *image_channels_ == 3;
}

void CurveEditor::set_target_value(std::size_t target, const PointList& points) {
    if (target == current_) {
        set_value(points);
        return;
    }
    if (values_.at(target) != points) {
        values_[target] = points;
        update_targets();
        refresh_chain();
    }
}

void CurveEditor::set_target(std::size_t target) {
    if (target >= lists_.size()) {
        return;
    }
    if (target != current_) {
        report_timer_.stop();
        flush_report();
        values_[current_] = editing_.value();
        current_ = target;
        const auto& kind = std::get<PointListParameter>(lists_[target]->kind);
        editing_.set_kind(kind, values_[target]);
        input_ = kind.input;
        update_examples();
        update_input_texts();
        request_histogram();
        update_marker();
        update_fields();
        plot_->update();
    }
    update_targets();
}

void CurveEditor::move_first_to(const std::string& option) {
    const auto& first = std::get<PointListParameter>(lists_.front()->kind);
    if (!first.input_choice) {
        return;
    }
    std::optional<PointInput> input;
    for (const auto& [name, chosen] : first.input_choice->inputs) {
        if (name == option) {
            input = chosen;
        }
    }
    for (std::size_t i = 1; i < lists_.size(); ++i) {
        if (input && std::get<PointListParameter>(lists_[i]->kind).input == *input) {
            const PointList points = target_value(0);
            set_target_value(0, first.default_value);
            set_target_value(i, points);
            set_target(i);
            return;
        }
    }
}

void CurveEditor::update_targets() {
    if (lists_.size() < 2) {
        return;
    }
    values_[current_] = editing_.value();
    std::vector<CurvePlot::OtherCurve> others;
    QStringList kept;
    for (std::size_t i = 0; i < lists_.size(); ++i) {
        const PointInput input = std::get<PointListParameter>(lists_[i]->kind).input;
        const TargetNames names = target_names(input);
        const bool changed = target_changed(i);
        const bool enabled = target_enabled(i);
        QToolButton* button = target_buttons_[i];
        {
            const QSignalBlocker blocker(button);
            button->setChecked(i == current_);
        }
        static_cast<TargetButton*>(button)->set_changed(changed);
        button->setEnabled(enabled);
        QString tip = names.full;
        if (changed) {
            tip += QLatin1Char('\n') + tr("Changed: not the straight line.");
        }
        if (!enabled) {
            const QString image = *image_channels_ == 1
                                      ? tr("a grey image")
                                      : tr("an image of %1 channels").arg(*image_channels_);
            tip += QLatin1Char('\n') +
                   (needs_channel(input)
                        ? tr("Not for %1, which has no colour channels: the curve is kept but "
                             "not applied.")
                              .arg(image)
                        : tr("Not for %1, which has no colour of three channels: the curve is "
                             "kept but not applied.")
                              .arg(image));
            if (changed) {
                kept << names.short_text;
            }
        }
        button->setToolTip(tip);
        if (i != current_ && changed) {
            std::optional<std::size_t> channel;
            if (input == PointInput::red || input == PointInput::green ||
                input == PointInput::blue) {
                channel = input == PointInput::red ? 0 : (input == PointInput::green ? 1 : 2);
            }
            others.push_back(CurvePlot::OtherCurve{values_[i], channel});
        }
    }
    plot_->set_other_curves(std::move(others));
    note_->setText(kept.isEmpty() ? QString() : kept_note(kept));
    reset_->setToolTip(
        tr("Sets the curve of %1 back to the straight line.").arg(target_names(input_).full));
}

void CurveEditor::update_examples() {
    QMenu* menu = examples_->menu();
    menu->clear();
    const PointListParameter& kind = editing_.kind();
    for (const PointList& example : kind.examples) {
        QAction* action = menu->addAction(shortened(
            to_qstring(parameter_value_text(ParameterValue(example))), example_characters));
        connect(action, &QAction::triggered, this, [this, example] { apply_example(example); });
    }
    update_example_pictures();
    examples_->setEnabled(!kind.examples.empty());
}

std::optional<ParameterSet> CurveEditor::earlier_curves() const {
    if (process_ == nullptr || lists_.size() < 2) {
        return std::nullopt;
    }
    const auto stage_of = [this](std::size_t i) {
        return std::get<PointListParameter>(lists_[i]->kind).stage.value_or(0);
    };
    ParameterSet set(*process_);
    bool any = false;
    for (std::size_t i = 0; i < lists_.size(); ++i) {
        if (stage_of(i) < stage_of(current_) && target_enabled(i) && target_changed(i)) {
            set.set(lists_[i]->identifier, target_value(i));
            any = true;
        }
    }
    if (!any) {
        return std::nullopt;
    }
    // Joined as the curves are.
    const auto& kind = std::get<PointListParameter>(lists_.front()->kind);
    if (kind.curve_choice) {
        for (const auto& [option, curve] : kind.curve_choice->curves) {
            if (curve == editing_.kind().curve) {
                set.set(kind.curve_choice->parameter, option);
            }
        }
    }
    return set;
}

void CurveEditor::set_value(const PointList& points) {
    report_timer_.stop();
    report_pending_ = false;
    const std::optional<std::size_t> selected = editing_.selected();
    editing_.set(points);
    if (selected && *selected < points.size()) {
        editing_.select(selected);
    }
    values_[current_] = points;
    update_fields();
    update_targets();
    plot_->update();
}

void CurveEditor::set_curve(PointCurve curve) {
    if (curve == editing_.kind().curve) {
        return;
    }
    editing_.set_curve(curve);
    update_example_pictures();
    plot_->update();
    // The curves before the one being edited are joined anew.
    refresh_chain();
}

void CurveEditor::update_example_pictures() {
    const PointListParameter& kind = editing_.kind();
    const QColor ink = text_colour();
    const QList<QAction*> actions = examples_->menu()->actions();
    for (qsizetype i = 0; i < actions.size(); ++i) {
        actions[i]->setIcon(
            QIcon(curve_picture(kind, kind.examples[static_cast<std::size_t>(i)], 32, ink)));
    }
}

void CurveEditor::points_changed() {
    update_fields();
    update_targets();
    report_pending_ = true;
    if (!plot_->dragging()) {
        report_timer_.stop();
        flush_report();
    } else if (!report_timer_.isActive()) {
        flush_report();
        report_timer_.start();
    }
}

void CurveEditor::flush_report() {
    if (report_pending_) {
        report_pending_ = false;
        emit changed();
    }
    if (range_pending_ && plot_->range()) {
        range_pending_ = false;
        emit range_edited(*plot_->range());
    }
}

void CurveEditor::build_range_buttons(const QString& identifier) {
    range_row_ = new QWidget(this);
    range_row_->setObjectName(identifier + QStringLiteral("_range_row"));
    range_row_->hide();
    auto* panel = new QVBoxLayout(range_row_);
    panel->setContentsMargins(0, 0, 0, 0);
    panel->setSpacing(form_layout::row_spacing);
    auto* row = new QHBoxLayout;
    panel->addLayout(row);
    form_layout::set_row(*row);
    row->setContentsMargins(0, 0, 0, 0);
    const auto make = [&](const QString& suffix, const QString& text, const QString& tip) {
        auto* button = new QToolButton(range_row_);
        button->setObjectName(identifier + suffix);
        button->setText(text);
        button->setToolTip(tip);
        button->setFixedHeight(reset_->minimumHeight());
        // Can be used while the range limits; always in its place, so that nothing moves.
        button->setEnabled(false);
        row->addWidget(button);
        return button;
    };
    show_range_ = make(QStringLiteral("_show_range"), tr("Show Range"),
                       tr("Shows on the image where the range acts: what it leaves as it is is "
                          "tinted as by a selection. Meanwhile the preview shows the range "
                          "instead of the curves' result."));
    show_range_->setCheckable(true);
    connect(show_range_, &QToolButton::toggled, this, [this] { emit range_view_changed(); });
    reset_range_ =
        make(QStringLiteral("_reset_range"), tr("Reset Range"),
             tr("Sets the range back to the whole range from 0 to 1, keeping brush edits, "
                "softness and the value it reads."));
    row->addStretch(1);
    if (process_ && process_->find_parameter(mask_strokes_key)) {
        mask_brush_ = new MaskBrushTool(range_row_);
        mask_brush_->hide();
        panel->addWidget(mask_brush_);
        connect(mask_brush_, &MaskBrushTool::activated, this, [this] {
            update_range_buttons();
            if (range_view_available_) {
                show_range_->setChecked(true);
            }
        });
        connect(mask_brush_, &MaskBrushTool::layout_changed, this,
                &CurveEditor::update_range_buttons);
    }
    connect(reset_range_, &QToolButton::clicked, this, [this] {
        if (!plot_->range()) {
            return;
        }
        ToneRange whole = *plot_->range();
        whole.lower = 0.0;
        whole.upper = 1.0;
        whole.invert = false;
        whole.inward = false;
        whole.blur = 0.0;
        plot_->set_range(whole);
        update_range_buttons();
        emit range_edited(whole);
    });
}

void CurveEditor::update_range_buttons() {
    if (reset_range_ == nullptr) {
        return;
    }
    const bool limits = plot_->range() && plot_->range()->limits();
    reset_range_->setEnabled(
        limits || (plot_->range() && (plot_->range()->blur > 0.0 || plot_->range()->inward)));
    const bool painted = mask_brush_ && (mask_brush_->active() || !mask_brush_->value().empty());
    show_range_->setEnabled(limits || painted);
    // Not there at all where the window cannot show the range.
    show_range_->setVisible(range_view_available_);
    if (((!limits && !painted) || !range_view_available_) && show_range_->isChecked()) {
        // Emits range_view_changed: nothing is left to show.
        show_range_->setChecked(false);
    }
}

void CurveEditor::show_range(const ParameterSet& values) {
    if (!range_names_) {
        return;
    }
    int decimals = 3;
    QString source;
    if (process_ != nullptr) {
        if (const ParameterDeclaration* lower = process_->find_parameter(range_names_->lower)) {
            if (const auto* real = std::get_if<RealParameter>(&lower->kind)) {
                decimals = real->decimals;
            }
        }
        if (const ParameterDeclaration* choice = process_->find_parameter(range_names_->source)) {
            if (const auto* options = std::get_if<ChoiceParameter>(&choice->kind)) {
                const std::string& chosen = values.choice(range_names_->source);
                for (const ChoiceOption& option : options->options) {
                    if (option.identifier == chosen) {
                        source = to_qstring(option.label);
                    }
                }
            }
        }
    }
    if (!plot_->dragging_range()) {
        plot_->set_range(tone_range_of(*range_names_, values), decimals);
    }
    if (mask_brush_) {
        mask_brush_->load(values.text(mask_strokes_key));
    }
    plot_->set_range_source(source);
    update_range_buttons();
}

bool CurveEditor::range_shown() const {
    return show_range_ && show_range_->isChecked();
}

void CurveEditor::set_range_view_available(bool available) {
    range_view_available_ = available;
    update_range_buttons();
}

void CurveEditor::update_fields() {
    const QSignalBlocker x_blocker(x_box_);
    const QSignalBlocker y_blocker(y_box_);
    const auto selected = editing_.selected();
    x_box_->setEnabled(selected.has_value());
    y_box_->setEnabled(selected.has_value());
    if (!selected) {
        x_box_->setSpecialValueText(QStringLiteral(" "));
        y_box_->setSpecialValueText(QStringLiteral(" "));
        x_box_->setValue(x_box_->minimum());
        y_box_->setValue(y_box_->minimum());
        return;
    }
    x_box_->setSpecialValueText(QString());
    y_box_->setSpecialValueText(QString());
    const Point point = editing_.points()[*selected];
    const PointListParameter& kind = editing_.kind();
    const auto range = editing_.x_range(*selected);
    x_box_->setRange(range ? range->first : point.x, range ? range->second : point.x);
    y_box_->setRange(kind.y_minimum, kind.y_maximum);
    x_box_->setValue(point.x);
    y_box_->setValue(point.y);
}

void CurveEditor::field_edited(bool x) {
    const auto selected = editing_.selected();
    if (!selected) {
        return;
    }
    Point to = editing_.points()[*selected];
    if (x) {
        to.x = x_box_->value();
    } else {
        to.y = y_box_->value();
    }
    if (editing_.move(*selected, to, false)) {
        plot_->update();
        points_changed();
    }
}

void CurveEditor::apply_example(const PointList& points) {
    if (points == editing_.value()) {
        return;
    }
    editing_.set(points);
    update_fields();
    plot_->update();
    points_changed();
}

void CurveEditor::set_input(PointInput input) {
    if (input == input_) {
        return;
    }
    input_ = input;
    update_input_texts();
    request_histogram();
    update_marker();
}

void CurveEditor::update_input_texts() {
    QString name;
    switch (input_) {
    case PointInput::samples:
        break;
    case PointInput::luminance:
        name = tr("Luminance");
        break;
    case PointInput::lightness:
        name = tr("Lightness L* / 100");
        break;
    case PointInput::chroma:
        name = tr("Chroma C* / 200");
        break;
    case PointInput::red:
        name = tr("Red");
        break;
    case PointInput::green:
        name = tr("Green");
        break;
    case PointInput::blue:
        name = tr("Blue");
        break;
    case PointInput::lab_a:
        name = tr("a* as 0.5 + a* / 256");
        break;
    case PointInput::lab_b:
        name = tr("b* as 0.5 + b* / 256");
        break;
    case PointInput::hue:
        name = tr("Hue H / 360 (HSV)");
        break;
    case PointInput::saturation:
        name = tr("Saturation S (HSV)");
        break;
    case PointInput::relative_chroma:
        name = tr("Relative chroma C* / C*max");
        break;
    }
    plot_->set_axis_name(name);
    plot_->set_axis_strip(input_);
    if (name.isEmpty()) {
        x_box_->setToolTip(tr("x of the selected point: the value the curve takes."));
        y_box_->setToolTip(tr("y of the selected point: the value the curve gives for it."));
    } else {
        x_box_->setToolTip(tr("x of the selected point: the %1 the curve takes.").arg(name));
        y_box_->setToolTip(tr("y of the selected point: the %1 the curve gives for it.").arg(name));
    }
}

std::optional<std::size_t> CurveEditor::input_channel(std::size_t channels) const {
    if (channels < 3) {
        return std::nullopt;
    }
    switch (input_) {
    case PointInput::red:
        return 0;
    case PointInput::green:
        return 1;
    case PointInput::blue:
        return 2;
    default:
        return std::nullopt;
    }
}

void CurveEditor::set_image(std::shared_ptr<const Image> image) {
    if (image == image_) {
        return;
    }
    image_ = std::move(image);
    const std::optional<std::size_t> channels =
        image_ ? std::optional<std::size_t>(image_->channels()) : std::nullopt;
    if (lists_.size() > 1 && channels != image_channels_) {
        // Which targets the image takes, and so the points the process gets, may change.
        std::vector<PointList> before;
        for (std::size_t i = 0; i < lists_.size(); ++i) {
            before.push_back(applied_value(i));
        }
        image_channels_ = channels;
        update_targets();
        for (std::size_t i = 0; i < lists_.size(); ++i) {
            if (applied_value(i) != before[i]) {
                emit changed();
                break;
            }
        }
    }
    image_channels_ = channels;
    request_histogram();
}

void CurveEditor::refresh_chain() {
    if (earlier_curves() != histogram_chain_) {
        request_histogram();
    }
}

void CurveEditor::follow_preview(ImageSession* session, QObject* owner) {
    preview_owner_ = owner;
    if (!warnings_) {
        auto* row = new QHBoxLayout;
        form_layout::set_row(*row);
        warnings_ = new ClippingBar(this);
        clipping_ = new ElidedLabel(this);
        clipping_->setMinimumWidth(0);
        clipping_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        clipping_->setToolTip(tr("The faint histogram shows the input and the bright one the "
                                 "preview. ≈ indicates an estimate of the whole image."));
        row->addWidget(warnings_);
        row->addWidget(clipping_, 1);
        static_cast<QVBoxLayout*>(layout())->insertLayout(0, row);
        connect(warnings_, &ClippingBar::changed, this, &CurveEditor::update_output);
    }
    warnings_->follow(session);
}

void CurveEditor::update_output() {
    const auto generation = ++output_generation_;
    const auto* live = warnings_ ? warnings_->live() : nullptr;
    if (!live || live->session().preview_owner() != preview_owner_ || !live->result().histogram) {
        if (clipping_) {
            clipping_->setText(live && live->session().preview_owner() != preview_owner_
                                   ? tr("Enable Preview for live counts")
                                   : QString());
        }
        plot_->set_output(nullptr, std::nullopt);
        return;
    }
    clipping_->setText(warnings_->summary());
    const auto& result = live->result();
    const auto channel = input_channel(result.image->channels());
    if (input_ == PointInput::samples || channel) {
        plot_->set_output(result.histogram.get(), channel);
        return;
    }
    // A luminance, Lab or HSV curve needs its own x coordinate on both histograms.
    const auto& kind = editing_.kind();
    run_in_background<SampleHistogram>(
        *QThreadPool::globalInstance(), this,
        [image = result.image, input = input_, low = kind.x_minimum,
         high = kind.x_maximum](const std::function<void(double)>&) {
            const Image values = point_input_image(input, *image);
            return low == 0.0 && high == 1.0 ? fine_sample_histogram(values)
                                              : sample_histogram(values, histogram_bins, low, high);
        },
        [this, generation](Outcome<SampleHistogram> outcome) {
            if (generation == output_generation_) {
                plot_->set_output(std::get_if<0>(&outcome), std::nullopt);
            }
        });
}

void CurveEditor::request_histogram() {
    plot_->set_output(nullptr, std::nullopt);
    update_output();
    // A newer request leaves the outcome of an older one unused.
    ++input_generation_;
    deriving_ = false;
    histogram_chain_ = earlier_curves();
    if (!image_ || (input_ == PointInput::samples && !histogram_chain_)) {
        histogram_channel_.reset();
        histogram_->set_image(image_);
        return;
    }
    deriving_ = true;
    const std::uint64_t generation = input_generation_;
    const Process* process = process_ != nullptr ? find_process(process_->identifier) : nullptr;
    run_in_background<std::shared_ptr<const Image>>(
        *QThreadPool::globalInstance(), this,
        [image = image_, input = input_, chain = histogram_chain_,
         process](const std::function<void(double)>& /*progress*/) {
            if (!chain || process == nullptr) {
                return input == PointInput::samples
                           ? image
                           : std::make_shared<const Image>(point_input_image(input, *image));
            }
            // What the curves before this one leave of the image, at most chain_pixels of it:
            // the process is pointwise, so that the pixels taken are exact.
            const std::size_t step = chain_step(image->width() * image->height());
            Image before = step > 1 ? every_step(*image, step) : *image;
            try {
                process->apply(before, *chain);
            } catch (const std::exception&) {
                // An image the curves refuse, such as one in data numbers: as it is.
                before = step > 1 ? every_step(*image, step) : *image;
            }
            if (input == PointInput::samples) {
                return std::make_shared<const Image>(std::move(before));
            }
            return std::make_shared<const Image>(point_input_image(input, before));
        },
        [this, generation,
         channels = image_->channels()](Outcome<std::shared_ptr<const Image>> outcome) {
            if (generation != input_generation_) {
                return;
            }
            deriving_ = false;
            std::shared_ptr<const Image> values;
            if (auto* derived = std::get_if<0>(&outcome);
                derived != nullptr && !(*derived)->empty()) {
                values = std::move(*derived);
            }
            histogram_channel_ = input_channel(channels);
            histogram_->set_image(values);
        });
}

void CurveEditor::set_pointer_samples(std::optional<std::vector<float>> samples) {
    pointer_samples_ = std::move(samples);
    update_marker();
}

bool CurveEditor::marker_on() const { return marker_button_->isChecked(); }

void CurveEditor::set_marker_on(bool on) { marker_button_->setChecked(on); }

void CurveEditor::update_marker() {
    if (!marker_on() || !pointer_samples_) {
        plot_->set_marker(marker_on() ? pointer_samples_ : std::nullopt);
        return;
    }
    // The pixel as the curves before this one leave it, as the histogram shows it.
    std::vector<float> samples = *pointer_samples_;
    const Process* process = process_ != nullptr ? find_process(process_->identifier) : nullptr;
    if (const std::optional<ParameterSet> chain = earlier_curves();
        chain && process != nullptr && !samples.empty()) {
        Image pixel(1, 1, samples.size());
        for (std::size_t c = 0; c < samples.size(); ++c) {
            pixel.at(0, 0, c) = samples[c];
        }
        try {
            process->apply(pixel, *chain);
            for (std::size_t c = 0; c < samples.size(); ++c) {
                samples[c] = pixel.at(0, 0, c);
            }
        } catch (const std::exception&) {
            // A pixel the curves refuse alone, such as one above 1 (data numbers): as it is.
        }
    }
    if (input_ == PointInput::samples) {
        plot_->set_marker(std::move(samples));
        return;
    }
    // The input of the pixel, as the histogram shows it; a single channel in its place.
    const std::vector<double> values = point_inputs(input_, samples);
    std::vector<float> marked;
    const auto channel = input_channel(samples.size());
    if (channel && values.size() == 1) {
        marked.assign(3, std::numeric_limits<float>::quiet_NaN());
        marked[*channel] = static_cast<float>(values.front());
    } else {
        for (const double value : values) {
            marked.push_back(static_cast<float>(value));
        }
    }
    plot_->set_marker(std::move(marked));
}

QPixmap curve_picture(const PointListParameter& kind, const PointList& points, int size,
                      const QColor& colour) {
    constexpr double ratio = 2.0;
    const int pixels = static_cast<int>(size * ratio);
    QPixmap pixmap(pixels, pixels);
    pixmap.fill(Qt::transparent);
    std::vector<double> xs;
    for (int i = 0; i <= pixels; ++i) {
        xs.push_back(kind.x_minimum + (kind.x_maximum - kind.x_minimum) * i / pixels);
    }
    std::vector<double> ys;
    try {
        ys = point_curve_values(kind.curve, points, xs);
    } catch (const std::exception&) {
        return pixmap;
    }
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF area(2.0, 2.0, pixels - 4.0, pixels - 4.0);
    QColor frame = colour;
    frame.setAlpha(90);
    painter.setPen(QPen(frame, 1.0));
    painter.drawRect(area);
    QPolygonF line;
    for (std::size_t i = 0; i < xs.size(); ++i) {
        const double fx = (xs[i] - kind.x_minimum) / (kind.x_maximum - kind.x_minimum);
        const double fy = (ys[i] - kind.y_minimum) / (kind.y_maximum - kind.y_minimum);
        line << QPointF(area.left() + fx * area.width(),
                        area.bottom() - std::clamp(fy, 0.0, 1.0) * area.height());
    }
    painter.setPen(QPen(colour, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolyline(line);
    painter.end();
    pixmap.setDevicePixelRatio(ratio);
    return pixmap;
}

} // namespace starbench::app
