// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_review_plot.h"

#include "style.h"

#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace starbench::app {

namespace {

/// The width of a strip's histogram, the room between strips and between a strip and its
/// histogram, and how close the pointer must come to a limit line to take it.
constexpr double histogram_width = 56.0;
constexpr double strip_gap = 4.0;
constexpr double grab_distance = 4.0;
/// The height a strip needs at least.
constexpr int least_strip_height = 40;

/// The runs of consecutive points of one group: first and last point of each.
std::vector<std::pair<int, int>> group_runs(const std::vector<int>& groups) {
    std::vector<std::pair<int, int>> runs;
    const int n = static_cast<int>(groups.size());
    int first = 0;
    for (int point = 1; point <= n; ++point) {
        if (point == n ||
            groups[static_cast<std::size_t>(point)] != groups[static_cast<std::size_t>(first)]) {
            runs.emplace_back(first, point - 1);
            first = point;
        }
    }
    return runs;
}

} // namespace

FrameReviewPlot::FrameReviewPlot(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("review_plot"));
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QString FrameReviewPlot::legend() {
    return tr("A dot for each frame measured: in the problem colour where a rule rejects it, a "
              "cross where it is rejected by hand, a ring where it is kept by hand against a "
              "rule. The line is the median with a band of ± k σ; dashed lines are the limits of "
              "the rules, which can be dragged. A click shows the frame; the right button adds a "
              "rule at a value.");
}

bool FrameReviewPlot::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        hover(help->pos());
        QToolTip::showText(help->globalPos(), hover_text_.isEmpty() ? legend() : hover_text_, this);
        return true;
    }
    return QWidget::event(event);
}

QSize FrameReviewPlot::sizeHint() const { return {520, 220}; }

QSize FrameReviewPlot::minimumSizeHint() const {
    const int strips = std::max<int>(1, static_cast<int>(data_.strips.size()));
    return {240, strips * least_strip_height + static_cast<int>(axis_height())};
}

void FrameReviewPlot::set_data(PlotData data) {
    data_ = std::move(data);
    if (drag_ && drag_->strip >= static_cast<int>(data_.strips.size())) {
        drag_.reset();
    }
    // While a limit is dragged its strip keeps its scale, so that the line follows the pointer.
    const std::vector<Range> kept = ranges_;
    find_ranges();
    if (drag_ && drag_->strip < static_cast<int>(kept.size())) {
        ranges_[static_cast<std::size_t>(drag_->strip)] =
            kept[static_cast<std::size_t>(drag_->strip)];
    }
    updateGeometry();
    update();
}

void FrameReviewPlot::set_current(int point) {
    if (point != data_.current) {
        data_.current = point;
        update();
    }
}

void FrameReviewPlot::find_ranges() {
    ranges_.clear();
    for (const PlotStrip& strip : data_.strips) {
        double low = std::numeric_limits<double>::infinity();
        double high = -low;
        for (const double value : strip.values) {
            if (std::isfinite(value)) {
                low = std::min(low, value);
                high = std::max(high, value);
            }
        }
        Range range;
        if (!std::isfinite(low)) {
            ranges_.push_back(range);
            continue;
        }
        // Limits within a span of the values are shown.
        const double span = std::max(high - low, std::abs(high) * 0.05);
        double with_low = low;
        double with_high = high;
        for (const PlotStrip::Limit& limit : strip.limits) {
            for (const double value : limit.per_group) {
                if (std::isfinite(value) && value >= low - span && value <= high + span) {
                    with_low = std::min(with_low, value);
                    with_high = std::max(with_high, value);
                }
            }
        }
        const double margin = with_high > with_low ? (with_high - with_low) * 0.08
                                                   : std::max(std::abs(with_low) * 0.05, 0.5);
        range.low = with_low - margin;
        range.high = with_high + margin;
        ranges_.push_back(range);
    }
}

double FrameReviewPlot::label_width() const {
    return fontMetrics().horizontalAdvance(QStringLiteral("0.00000")) + 8.0;
}

double FrameReviewPlot::axis_height() const { return fontMetrics().height() + 4.0; }

QRectF FrameReviewPlot::strip_area(int strip) const {
    const int strips = std::max<int>(1, static_cast<int>(data_.strips.size()));
    const double top = 1.0;
    const double room = height() - axis_height() - top;
    const double each = (room - strip_gap * (strips - 1)) / strips;
    const double left = label_width();
    const double right = width() - histogram_width - strip_gap - 1.0;
    return {left, top + strip * (each + strip_gap), std::max(1.0, right - left),
            std::max(1.0, each)};
}

QRectF FrameReviewPlot::histogram_area(int strip) const {
    const QRectF area = strip_area(strip);
    return {area.right() + strip_gap, area.top(), histogram_width, area.height()};
}

double FrameReviewPlot::x_of(double place) const {
    const QRectF area = strip_area(0);
    const double span = data_.high > data_.low ? data_.high - data_.low : 1.0;
    return area.left() + (place - data_.low) / span * area.width();
}

double FrameReviewPlot::height_of(int strip, double value) const {
    const QRectF area = strip_area(strip);
    const Range range = strip < static_cast<int>(ranges_.size())
                            ? ranges_[static_cast<std::size_t>(strip)]
                            : Range{};
    return area.bottom() - (value - range.low) / (range.high - range.low) * area.height();
}

double FrameReviewPlot::value_at(int strip, double y) const {
    const QRectF area = strip_area(strip);
    const Range range = strip >= 0 && strip < static_cast<int>(ranges_.size())
                            ? ranges_[static_cast<std::size_t>(strip)]
                            : Range{};
    return range.low + (area.bottom() - y) / area.height() * (range.high - range.low);
}

QPointF FrameReviewPlot::place_of(int strip, int point) const {
    const double x = x_of(data_.places[static_cast<std::size_t>(point)]);
    const double value =
        data_.strips[static_cast<std::size_t>(strip)].values[static_cast<std::size_t>(point)];
    return {x, std::isfinite(value) ? height_of(strip, value) : strip_area(strip).center().y()};
}

int FrameReviewPlot::strip_at(QPointF point) const {
    for (int strip = 0; strip < static_cast<int>(data_.strips.size()); ++strip) {
        const QRectF area = strip_area(strip);
        if (point.y() >= area.top() - strip_gap / 2.0 &&
            point.y() <= area.bottom() + strip_gap / 2.0) {
            return strip;
        }
    }
    return -1;
}

int FrameReviewPlot::point_at(QPointF point) const {
    if (data_.places.empty()) {
        return -1;
    }
    // The places are in ascending order.
    const double span = data_.high > data_.low ? data_.high - data_.low : 1.0;
    const QRectF area = strip_area(0);
    const double place = data_.low + (point.x() - area.left()) / area.width() * span;
    const auto found = std::lower_bound(data_.places.begin(), data_.places.end(), place);
    int best = static_cast<int>(found - data_.places.begin());
    if (best >= static_cast<int>(data_.places.size())) {
        best = static_cast<int>(data_.places.size()) - 1;
    } else if (best > 0 && place - data_.places[static_cast<std::size_t>(best - 1)] <
                               data_.places[static_cast<std::size_t>(best)] - place) {
        --best;
    }
    return best;
}

std::optional<FrameReviewPlot::Drag> FrameReviewPlot::limit_at(QPointF point) const {
    const int strip = strip_at(point);
    if (strip < 0 || data_.places.empty()) {
        return std::nullopt;
    }
    const PlotStrip& shown = data_.strips[static_cast<std::size_t>(strip)];
    const int at = point_at(point);
    const int group = at >= 0 ? data_.groups[static_cast<std::size_t>(at)] : 0;
    std::optional<Drag> best;
    double nearest = grab_distance;
    for (const PlotStrip::Limit& limit : shown.limits) {
        if (group < 0 || group >= static_cast<int>(limit.per_group.size())) {
            continue;
        }
        const double value = limit.per_group[static_cast<std::size_t>(group)];
        if (!std::isfinite(value)) {
            continue;
        }
        const double distance = std::abs(height_of(strip, value) - point.y());
        if (distance <= nearest) {
            nearest = distance;
            best = Drag{strip, limit.rule, group};
        }
    }
    return best;
}

void FrameReviewPlot::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), panel_colour());
    if (data_.strips.empty()) {
        painter.setPen(muted_text_colour());
        painter.drawText(rect(), Qt::AlignCenter, tr("No measure is chosen for the plots"));
        return;
    }
    for (int strip = 0; strip < static_cast<int>(data_.strips.size()); ++strip) {
        paint_strip(painter, strip);
    }
    paint_axis(painter);
}

void FrameReviewPlot::paint_strip(QPainter& painter, int strip) const {
    const PlotStrip& shown = data_.strips[static_cast<std::size_t>(strip)];
    const QRectF area = strip_area(strip);
    const QRectF bars = histogram_area(strip);
    painter.setPen(QPen(quiet_border_colour(), 1.0));
    painter.setBrush(field_colour());
    painter.drawRect(area);
    painter.drawRect(bars);
    painter.setBrush(Qt::NoBrush);
    const Range range = strip < static_cast<int>(ranges_.size())
                            ? ranges_[static_cast<std::size_t>(strip)]
                            : Range{};
    const bool any = std::any_of(shown.values.begin(), shown.values.end(),
                                 [](double value) { return std::isfinite(value); });
    painter.setPen(secondary_text_colour());
    painter.drawText(area.adjusted(6.0, 2.0, -6.0, -2.0), Qt::AlignLeft | Qt::AlignTop,
                     shown.title);
    if (!any) {
        painter.setPen(muted_text_colour());
        painter.drawText(area, Qt::AlignCenter, tr("Nothing measured yet"));
        return;
    }
    const QRectF labels(0.0, area.top(), area.left() - 4.0, area.height());
    painter.drawText(labels, Qt::AlignRight | Qt::AlignTop, QString::number(range.high, 'g', 4));
    painter.drawText(labels, Qt::AlignRight | Qt::AlignBottom, QString::number(range.low, 'g', 4));

    painter.save();
    painter.setClipRect(area.adjusted(0.5, 0.5, -0.5, -0.5));
    const auto runs = group_runs(data_.groups);
    const double step = data_.by_time || data_.places.size() < 2
                            ? 3.0
                            : std::max(1.0, (x_of(1.0) - x_of(0.0)) / 2.0);
    const auto run_left = [&](int first) {
        return x_of(data_.places[static_cast<std::size_t>(first)]) - step;
    };
    const auto run_right = [&](int last) {
        return x_of(data_.places[static_cast<std::size_t>(last)]) + step;
    };
    // The band and the median of each group over its frames.
    QColor band = secondary_text_colour();
    band.setAlphaF(0.14F);
    for (const auto& [first, last] : runs) {
        const int group = data_.groups[static_cast<std::size_t>(first)];
        if (group < 0 || group >= static_cast<int>(shown.statistics.size())) {
            continue;
        }
        const review::Statistics& statistics = shown.statistics[static_cast<std::size_t>(group)];
        if (statistics.count == 0) {
            continue;
        }
        const double left = run_left(first);
        const double right = run_right(last);
        const double top = height_of(strip, statistics.median + shown.band * statistics.sigma);
        const double bottom = height_of(strip, statistics.median - shown.band * statistics.sigma);
        painter.fillRect(QRectF(left, top, right - left, bottom - top), band);
        painter.setPen(QPen(secondary_text_colour(), 1.0));
        const double y = height_of(strip, statistics.median);
        painter.drawLine(QPointF(left, y), QPointF(right, y));
    }
    // The limits of the rules.
    for (const PlotStrip::Limit& limit : shown.limits) {
        QPen pen(problem_colour(), limit.chosen ? 2.0 : 1.0);
        if (!limit.chosen) {
            pen.setStyle(Qt::DashLine);
        }
        painter.setPen(pen);
        for (const auto& [first, last] : runs) {
            const int group = data_.groups[static_cast<std::size_t>(first)];
            if (group < 0 || group >= static_cast<int>(limit.per_group.size())) {
                continue;
            }
            const double value = limit.per_group[static_cast<std::size_t>(group)];
            if (!std::isfinite(value)) {
                continue;
            }
            const double y = height_of(strip, value);
            painter.drawLine(QPointF(run_left(first), y), QPointF(run_right(last), y));
        }
    }
    // The frame shown.
    if (data_.current >= 0 && data_.current < static_cast<int>(data_.places.size())) {
        painter.setPen(QPen(accent_colour(), 2.0));
        const double x = x_of(data_.places[static_cast<std::size_t>(data_.current)]);
        painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
    }
    // The frames.
    const std::size_t n = data_.places.size();
    const double radius = n <= 300 ? 2.5 : (n <= 1500 ? 2.0 : 1.5);
    for (int point = 0; point < static_cast<int>(n); ++point) {
        if (!std::isfinite(shown.values[static_cast<std::size_t>(point)])) {
            continue;
        }
        const QPointF place = place_of(strip, point);
        switch (data_.marks[static_cast<std::size_t>(point)]) {
        case PlotMark::kept:
            painter.setPen(Qt::NoPen);
            painter.setBrush(text_colour());
            painter.drawEllipse(place, radius, radius);
            break;
        case PlotMark::rule:
            painter.setPen(Qt::NoPen);
            painter.setBrush(problem_colour());
            painter.drawEllipse(place, radius, radius);
            break;
        case PlotMark::hand:
            painter.setPen(QPen(problem_colour(), 1.5));
            painter.drawLine(place + QPointF(-radius, -radius), place + QPointF(radius, radius));
            painter.drawLine(place + QPointF(-radius, radius), place + QPointF(radius, -radius));
            break;
        case PlotMark::kept_by_hand:
            painter.setPen(QPen(text_colour(), 1.2));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(place, radius + 0.5, radius + 0.5);
            break;
        }
    }
    if (data_.current >= 0 && data_.current < static_cast<int>(n) &&
        std::isfinite(shown.values[static_cast<std::size_t>(data_.current)])) {
        painter.setPen(QPen(accent_colour(), 1.5));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(place_of(strip, data_.current), radius + 2.5, radius + 2.5);
    }
    // The names of the groups at the start of their runs, where there is room.
    if (strip == 0 && data_.group_names.size() > 1) {
        painter.setPen(muted_text_colour());
        double free_from = area.left();
        for (const auto& [first, last] : runs) {
            const int group = data_.groups[static_cast<std::size_t>(first)];
            if (group < 0 || group >= data_.group_names.size()) {
                continue;
            }
            const QString name =
                data_.group_names[group].isEmpty() ? tr("no filter") : data_.group_names[group];
            const double left = std::max(run_left(first) + 2.0, free_from);
            const double wide = fontMetrics().horizontalAdvance(name);
            if (left + wide <= run_right(last) + 2.0 * step) {
                painter.drawText(QRectF(left, area.bottom() - fontMetrics().height() - 2.0,
                                        wide + 2.0, fontMetrics().height()),
                                 Qt::AlignLeft | Qt::AlignVCenter, name);
                free_from = left + wide + 6.0;
            }
        }
    }
    // The pauses of a plot by time.
    if (data_.by_time) {
        QPen pen(muted_text_colour(), 1.0);
        pen.setStyle(Qt::DotLine);
        painter.setPen(pen);
        for (const double gap : data_.gaps) {
            const double x = x_of(gap);
            painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        }
    }
    painter.restore();

    // The histogram, on the strip's scale.
    painter.save();
    painter.setClipRect(bars.adjusted(0.5, 0.5, -0.5, -0.5));
    const int bins = std::max(6, static_cast<int>(bars.height() / 6.0));
    std::vector<int> counts(static_cast<std::size_t>(bins), 0);
    for (const double value : shown.values) {
        if (!std::isfinite(value)) {
            continue;
        }
        const double share = (value - range.low) / (range.high - range.low);
        const int bin = std::clamp(static_cast<int>(share * bins), 0, bins - 1);
        ++counts[static_cast<std::size_t>(bin)];
    }
    const int most = std::max(1, *std::max_element(counts.begin(), counts.end()));
    const double bin_height = bars.height() / bins;
    for (int bin = 0; bin < bins; ++bin) {
        const int count = counts[static_cast<std::size_t>(bin)];
        if (count == 0) {
            continue;
        }
        const double length = (bars.width() - 4.0) * count / most;
        const double bottom = bars.bottom() - bin * bin_height;
        painter.fillRect(QRectF(bars.left() + 1.0, bottom - bin_height + 0.5, std::max(1.0, length),
                                std::max(1.0, bin_height - 1.0)),
                         secondary_text_colour());
    }
    for (const review::Statistics& statistics : shown.statistics) {
        if (statistics.count > 0) {
            painter.setPen(QPen(text_colour(), 1.0));
            const double y = height_of(strip, statistics.median);
            painter.drawLine(QPointF(bars.left(), y), QPointF(bars.right(), y));
        }
    }
    for (const PlotStrip::Limit& limit : shown.limits) {
        QPen pen(problem_colour(), limit.chosen ? 2.0 : 1.0);
        if (!limit.chosen) {
            pen.setStyle(Qt::DashLine);
        }
        painter.setPen(pen);
        for (const double value : limit.per_group) {
            if (std::isfinite(value)) {
                const double y = height_of(strip, value);
                painter.drawLine(QPointF(bars.left(), y), QPointF(bars.right(), y));
            }
        }
    }
    painter.restore();
}

void FrameReviewPlot::paint_axis(QPainter& painter) const {
    const QRectF last = strip_area(static_cast<int>(data_.strips.size()) - 1);
    const QRectF line(last.left(), last.bottom() + 2.0, last.width(), axis_height() - 2.0);
    painter.setPen(muted_text_colour());
    if (data_.by_time) {
        if (!data_.first_date.isEmpty()) {
            painter.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, data_.first_date);
        }
        double free_from = line.left() + fontMetrics().horizontalAdvance(data_.first_date) + 8.0;
        for (std::size_t k = 0;
             k < data_.gaps.size() && k < static_cast<std::size_t>(data_.gap_dates.size()); ++k) {
            const QString& date = data_.gap_dates[static_cast<qsizetype>(k)];
            const double x = x_of(data_.gaps[k]) + 3.0;
            const double wide = fontMetrics().horizontalAdvance(date);
            if (x >= free_from && x + wide <= line.right()) {
                painter.drawText(QRectF(x, line.top(), wide + 2.0, line.height()),
                                 Qt::AlignLeft | Qt::AlignVCenter, date);
                free_from = x + wide + 8.0;
            }
        }
    } else if (!data_.places.empty()) {
        painter.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("1"));
        painter.drawText(line, Qt::AlignRight | Qt::AlignVCenter,
                         QString::number(data_.places.size()));
    }
    QString note = data_.by_time ? tr("by time") : tr("in the order of the list");
    if (data_.by_time && data_.without_time > 0) {
        note +=
            QStringLiteral(" · ") + tr("%n without a time left out", nullptr, data_.without_time);
    }
    painter.drawText(line, Qt::AlignHCenter | Qt::AlignVCenter, note);
}

void FrameReviewPlot::hover(QPointF point) {
    hover_text_.clear();
    const int strip = strip_at(point);
    const int at = point_at(point);
    if (strip < 0 || at < 0 || point.x() < strip_area(0).left() ||
        point.x() > strip_area(0).right()) {
        return;
    }
    const PlotStrip& shown = data_.strips[static_cast<std::size_t>(strip)];
    const double value = shown.values[static_cast<std::size_t>(at)];
    QStringList parts;
    parts << data_.names.value(at);
    parts << (std::isfinite(value)
                  ? QStringLiteral("%1 %2%3").arg(review::measure_name(shown.measure),
                                                  review::measure_value_text(shown.measure, value),
                                                  review::measure_unit(shown.measure))
                  : tr("%1 not measured").arg(review::measure_name(shown.measure)));
    const QString reason = data_.reasons.value(at);
    if (!reason.isEmpty()) {
        parts << reason;
    }
    hover_text_ = parts.join(QStringLiteral(" · "));
}

void FrameReviewPlot::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    event->accept();
    if (const auto grabbed = limit_at(event->position())) {
        drag_ = grabbed;
        return;
    }
    if (strip_at(event->position()) < 0) {
        return;
    }
    const int at = point_at(event->position());
    if (at >= 0) {
        emit point_clicked(data_.rows[static_cast<std::size_t>(at)]);
    }
}

void FrameReviewPlot::mouseMoveEvent(QMouseEvent* event) {
    if (drag_) {
        const double value = value_at(drag_->strip, event->position().y());
        emit limit_dragged(drag_->rule, drag_->group, value);
        event->accept();
        return;
    }
    hover(event->position());
    setCursor(limit_at(event->position()) ? Qt::SizeVerCursor : Qt::ArrowCursor);
}

void FrameReviewPlot::mouseReleaseEvent(QMouseEvent* event) {
    if (drag_ && event->button() == Qt::LeftButton) {
        drag_.reset();
        find_ranges();
        update();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void FrameReviewPlot::leaveEvent(QEvent* event) {
    hover_text_.clear();
    QWidget::leaveEvent(event);
}

void FrameReviewPlot::contextMenuEvent(QContextMenuEvent* event) {
    const int strip = strip_at(event->pos());
    if (strip < 0) {
        return;
    }
    const PlotStrip& shown = data_.strips[static_cast<std::size_t>(strip)];
    const bool any = std::any_of(shown.values.begin(), shown.values.end(),
                                 [](double value) { return std::isfinite(value); });
    if (!any) {
        return;
    }
    // Copied: while the menu is open, new data may replace the strips.
    const review::Measure measure = shown.measure;
    const double value = value_at(strip, event->pos().y());
    const QString number = QString::number(value, 'g', 4);
    const QString name = review::measure_name(measure);
    QMenu menu(this);
    QAction* rule_above = menu.addAction(tr("Add Rule: %1 Above %2").arg(name, number));
    QAction* rule_below = menu.addAction(tr("Add Rule: %1 Below %2").arg(name, number));
    menu.addSeparator();
    QAction* above = menu.addAction(tr("Reject Frames Above %1 by Hand").arg(number));
    QAction* below = menu.addAction(tr("Reject Frames Below %1 by Hand").arg(number));
    QAction* chosen = menu.exec(event->globalPos());
    if (chosen == rule_above) {
        emit add_rule(measure, review::Side::above, value);
    } else if (chosen == rule_below) {
        emit add_rule(measure, review::Side::below, value);
    } else if (chosen == above) {
        emit reject_beyond(measure, value, true);
    } else if (chosen == below) {
        emit reject_beyond(measure, value, false);
    }
}

} // namespace starbench::app
