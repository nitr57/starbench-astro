// SPDX-License-Identifier: GPL-3.0-or-later

#include "line_profile_plot.h"

#include "histogram_plot.h"
#include "numbers.h"
#include "style.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <limits>

namespace starbench::app {

namespace {

/// The share of the range of the values that is air above and below them.
constexpr double air = 0.05;
/// Values closer together than this share of them are one value: what is left is rounding.
constexpr double same_share = 1.0e-9;
/// How far the axis of values that are all the same reaches from them, as a share of them, and
/// where they are 0.
constexpr double constant_share = 0.1;

/// The marks of an axis and how their numbers are written.
struct Ticks {
    std::vector<double> values;
    char format = 'f';
    int digits = 0;

    [[nodiscard]] QString text(double value) const {
        return number_locale().toString(value, format, digits);
    }
};

/// Marks at 1, 2 or 5 times a power of ten, about as many as wanted.
Ticks ticks_between(double low, double high, double wanted) {
    Ticks ticks;
    const double span = high - low;
    if (!(span > 0.0) || !std::isfinite(span)) {
        return ticks;
    }
    const double rough = span / std::max(wanted, 1.0);
    const double decade = std::pow(10.0, std::floor(std::log10(rough)));
    double step = decade * 10.0;
    for (const double factor : {1.0, 2.0, 5.0}) {
        if (decade * factor >= rough) {
            step = decade * factor;
            break;
        }
    }
    const int decimals = -static_cast<int>(std::floor(std::log10(step) + 1.0e-9));
    const double largest = std::max(std::abs(low), std::abs(high));
    if (largest >= 1.0e6 || decimals > 7) {
        ticks.format = 'e';
        ticks.digits =
            std::clamp(static_cast<int>(std::floor(std::log10(largest))) + decimals, 0, 12);
    } else {
        ticks.digits = std::max(decimals, 0);
    }
    const double first = std::ceil(low / step - 1.0e-9);
    const double last = std::floor(high / step + 1.0e-9);
    for (double k = first; k <= last; k += 1.0) {
        // Never the negative zero.
        ticks.values.push_back(k * step + 0.0);
    }
    return ticks;
}

/// How the curve of a channel is drawn. The curves of red, green and blue are solid: in a pattern
/// a curve would seem to have gaps, which mean something here. A letter at the end of each tells
/// them apart without their colours (paint_letters).
ChannelLook curve_look(std::size_t channel, std::size_t channels) {
    ChannelLook look = channel_look(channel, channels);
    if (channels == 1) {
        look.colour = text_colour();
    }
    if (channels == 1 || channels == 3) {
        look.pattern = Qt::SolidLine;
    }
    return look;
}

} // namespace

LineProfilePlot::LineProfilePlot(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("line_profile_plot"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("Values along the line"));
    setToolTip(tr("The values along the line (up) against the distance from its start (across), "
                  "a curve for each channel. The curve is broken where there is no value: outside "
                  "the image, or where it holds no numbers. The pointer reads the values, and so "
                  "do Left, Right, Home and End; a ring on the image marks the place."));
}

void LineProfilePlot::set_profile(std::shared_ptr<const LineProfile> profile,
                                  std::size_t channels) {
    profile_ = std::move(profile);
    channels_ = profile_ != nullptr ? channels : 0;
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    if (profile_ != nullptr) {
        for (std::size_t c = 0; c < channels_; ++c) {
            for (std::size_t k = 0; k < profile_->samples.size(); ++k) {
                if (const double value = value_at(c, k); std::isfinite(value)) {
                    low = std::min(low, value);
                    high = std::max(high, value);
                }
            }
        }
    }
    if (!(low <= high)) {
        range_ = {0.0, 1.0};
    } else {
        const double largest = std::max(std::abs(low), std::abs(high));
        const double around = high - low > largest * same_share
                                  ? (high - low) * air
                                  : (largest > 0.0 ? largest * constant_share : constant_share);
        range_ = {low - around, high + around};
    }
    if (profile_ == nullptr || profile_->samples.empty()) {
        chosen_.reset();
    } else if (chosen_) {
        chosen_ = std::min(*chosen_, profile_->samples.size() - 1);
    }
    marker_moved();
}

void LineProfilePlot::set_scale(std::optional<double> arcsec_per_pixel) {
    if (scale_ != arcsec_per_pixel) {
        scale_ = arcsec_per_pixel;
        update();
    }
}

void LineProfilePlot::set_note(const QString& note) {
    if (note_ != note) {
        note_ = note;
        update();
    }
}

void LineProfilePlot::set_dimmed(bool dimmed) {
    if (dimmed_ != dimmed) {
        dimmed_ = dimmed;
        update();
    }
}

std::optional<std::size_t> LineProfilePlot::marker() const {
    if (pointer_) {
        if (const std::optional<std::size_t> under = sample_at(*pointer_)) {
            return under;
        }
    }
    return hasFocus() ? chosen_ : std::nullopt;
}

double LineProfilePlot::value_at(std::size_t channel, std::size_t sample) const {
    const ProfileSample& read = profile_->samples[sample];
    if (read.count == 0 || channel >= read.values.size()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    return read.values[channel];
}

QRectF LineProfilePlot::area() const {
    if (profile_ == nullptr || !(profile_->length > 0.0)) {
        return {};
    }
    const double line = fontMetrics().height();
    // Room for the numbers of the values at the left, for the legend and the name of the values
    // above, and for the numbers and the name of the distance below. The room at the left is the
    // same for every number that fits it, so that the curves do not move while the line does.
    const Ticks ticks = ticks_between(range_.first, range_.second, 5.0);
    int widest = fontMetrics().horizontalAdvance(QStringLiteral("0.00000"));
    for (const double value : ticks.values) {
        widest = std::max(widest, fontMetrics().horizontalAdvance(ticks.text(value)));
    }
    return QRectF(rect()).adjusted(widest + line * 0.7, line * 1.6, -line * 1.2, -line * 2.5);
}

QString LineProfilePlot::distance_title() const {
    return scale_ ? tr("distance from the start (arcsec)") : tr("distance from the start (px)");
}

double LineProfilePlot::x_of(double distance) const {
    const QRectF room = area();
    return room.left() + distance / profile_->length * room.width();
}

double LineProfilePlot::y_of(double value) const {
    const QRectF room = area();
    return room.bottom() - (value - range_.first) / (range_.second - range_.first) * room.height();
}

std::optional<std::size_t> LineProfilePlot::sample_at(QPointF point) const {
    const QRectF room = area();
    if (!room.isValid() || profile_->samples.empty() || !room.contains(point)) {
        return std::nullopt;
    }
    const double distance = (point.x() - room.left()) / room.width() * profile_->length;
    const double index = std::round(distance / profile_->spacing);
    return static_cast<std::size_t>(
        std::clamp(index, 0.0, static_cast<double>(profile_->samples.size() - 1)));
}

std::vector<std::pair<std::size_t, std::size_t>> LineProfilePlot::runs(std::size_t channel) const {
    std::vector<std::pair<std::size_t, std::size_t>> found;
    if (profile_ == nullptr) {
        return found;
    }
    bool open = false;
    for (std::size_t k = 0; k < profile_->samples.size(); ++k) {
        if (!std::isfinite(value_at(channel, k))) {
            open = false;
        } else if (open) {
            found.back().second = k;
        } else {
            found.emplace_back(k, k);
            open = true;
        }
    }
    return found;
}

QSize LineProfilePlot::sizeHint() const {
    const int line = fontMetrics().height();
    return {line * 34, line * 17};
}

QSize LineProfilePlot::minimumSizeHint() const {
    const int line = fontMetrics().height();
    return {line * 18, line * 9};
}

void LineProfilePlot::marker_moved() {
    update();
    emit marker_changed();
}

bool LineProfilePlot::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        // The keys of the marker rather than shortcuts of the program.
        const auto* key = static_cast<QKeyEvent*>(event);
        const int code = key->key();
        if ((key->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier &&
            (code == Qt::Key_Left || code == Qt::Key_Right || code == Qt::Key_Home ||
             code == Qt::Key_End)) {
            event->accept();
            return true;
        }
    }
    return QWidget::event(event);
}

void LineProfilePlot::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (const std::optional<std::size_t> under = sample_at(event->position())) {
            pointer_ = event->position();
            chosen_ = under;
            marker_moved();
        }
    }
    QWidget::mousePressEvent(event);
}

void LineProfilePlot::mouseMoveEvent(QMouseEvent* event) {
    const std::optional<std::size_t> before = marker();
    pointer_ = event->position();
    if (marker() != before) {
        marker_moved();
    }
    QWidget::mouseMoveEvent(event);
}

void LineProfilePlot::leaveEvent(QEvent* event) {
    pointer_.reset();
    marker_moved();
    QWidget::leaveEvent(event);
}

void LineProfilePlot::keyPressEvent(QKeyEvent* event) {
    if (profile_ == nullptr || profile_->samples.empty() ||
        (event->modifiers() & ~Qt::KeypadModifier) != Qt::NoModifier) {
        QWidget::keyPressEvent(event);
        return;
    }
    const std::size_t last = profile_->samples.size() - 1;
    const std::optional<std::size_t> from = marker();
    std::size_t to = 0;
    switch (event->key()) {
    case Qt::Key_Left:
        to = from && *from > 0 ? *from - 1 : 0;
        break;
    case Qt::Key_Right:
        to = from ? std::min(*from + 1, last) : 0;
        break;
    case Qt::Key_Home:
        break;
    case Qt::Key_End:
        to = last;
        break;
    default:
        QWidget::keyPressEvent(event);
        return;
    }
    chosen_ = to;
    // A pointer that rests over the plot reads again once it moves.
    pointer_.reset();
    marker_moved();
    event->accept();
}

void LineProfilePlot::focusInEvent(QFocusEvent* event) {
    QWidget::focusInEvent(event);
    marker_moved();
}

void LineProfilePlot::focusOutEvent(QFocusEvent* event) {
    QWidget::focusOutEvent(event);
    marker_moved();
}

void LineProfilePlot::paint_axes(QPainter& painter, const QRectF& room) const {
    const double line = fontMetrics().height();
    const double factor = scale_.value_or(1.0);
    const double length = profile_->length * factor;
    const Ticks across = ticks_between(0.0, length, room.width() / (line * 5.0));
    double free_from = 0.0;
    for (const double distance : across.values) {
        const double x = room.left() + distance / length * room.width();
        painter.setPen(divider_colour());
        painter.drawLine(QPointF(x, room.top()), QPointF(x, room.bottom()));
        const QString text = across.text(distance);
        const double wide = fontMetrics().horizontalAdvance(text);
        // A number that would touch the one before it is left out.
        const double left = std::min(x - wide / 2.0, width() - wide - 2.0);
        if (left < free_from) {
            continue;
        }
        free_from = left + wide + line * 0.4;
        painter.setPen(secondary_text_colour());
        painter.drawText(QRectF(left, room.bottom() + line * 0.2, wide + 1.0, line),
                         Qt::AlignLeft | Qt::AlignTop, text);
    }
    const Ticks up = ticks_between(range_.first, range_.second, 5.0);
    for (const double value : up.values) {
        const double y = y_of(value);
        painter.setPen(divider_colour());
        painter.drawLine(QPointF(room.left(), y), QPointF(room.right(), y));
        painter.setPen(secondary_text_colour());
        painter.drawText(QRectF(0.0, y - line / 2.0, room.left() - line * 0.3, line),
                         Qt::AlignRight | Qt::AlignVCenter, up.text(value));
    }
    painter.setPen(secondary_text_colour());
    painter.drawText(QRectF(room.left(), room.bottom() + line * 1.25, room.width(), line),
                     Qt::AlignHCenter | Qt::AlignTop, distance_title());
    painter.drawText(QRectF(line * 0.4, line * 0.3, room.right() - line * 0.4, line),
                     Qt::AlignLeft | Qt::AlignVCenter, tr("sample value"));

    // The legend at the right above the curves.
    if (channels_ < 2) {
        return;
    }
    const QStringList names{tr("red"), tr("green"), tr("blue")};
    double x = room.right();
    for (std::size_t c = channels_; c-- > 0;) {
        const QString name =
            channels_ == 3 ? names[static_cast<qsizetype>(c)] : tr("channel %1").arg(c + 1);
        const double wide = fontMetrics().horizontalAdvance(name);
        x -= wide;
        if (x < room.left() + fontMetrics().horizontalAdvance(tr("sample value"))) {
            break;
        }
        painter.setPen(secondary_text_colour());
        painter.drawText(QRectF(x, line * 0.3, wide + 1.0, line), Qt::AlignLeft | Qt::AlignVCenter,
                         name);
        const ChannelLook look = curve_look(c, channels_);
        painter.setPen(QPen(look.colour, 1.5, look.pattern));
        painter.drawLine(QPointF(x - line * 1.5, line * 0.8), QPointF(x - line * 0.3, line * 0.8));
        x -= line * 2.2;
    }
}

void LineProfilePlot::paint_curves(QPainter& painter, const QRectF& room) const {
    painter.save();
    painter.setClipRect(room.adjusted(-2.0, -2.0, 2.0, 2.0));
    const auto place = [&](std::size_t channel, std::size_t k) {
        const double up = (value_at(channel, k) - range_.first) / (range_.second - range_.first);
        return QPointF(room.left() +
                           profile_->samples[k].distance / profile_->length * room.width(),
                       room.bottom() - up * room.height());
    };
    const auto ink = [this](const QColor& colour) {
        return dimmed_ ? mix(colour, field_colour(), 0.4) : colour;
    };
    for (std::size_t c = 0; c < channels_; ++c) {
        const ChannelLook look = curve_look(c, channels_);
        const QColor colour = ink(look.colour);
        for (const auto& [first, last] : runs(c)) {
            if (first == last) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(colour);
                painter.drawEllipse(place(c, first), 1.8, 1.8);
                continue;
            }
            QPolygonF curve;
            curve.reserve(static_cast<qsizetype>(last - first + 1));
            for (std::size_t k = first; k <= last; ++k) {
                curve << place(c, k);
            }
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(colour, 1.5, look.pattern));
            painter.drawPolyline(curve);
        }
    }
    if (const std::optional<std::size_t> read = marker()) {
        const double x =
            room.left() + profile_->samples[*read].distance / profile_->length * room.width();
        painter.setPen(QPen(focus_colour(), 1.0));
        painter.drawLine(QPointF(x, room.top()), QPointF(x, room.bottom()));
        for (std::size_t c = 0; c < channels_; ++c) {
            if (std::isfinite(value_at(c, *read))) {
                painter.setPen(QPen(field_colour(), 1.0));
                painter.setBrush(curve_look(c, channels_).colour);
                painter.drawEllipse(place(c, *read), 3.0, 3.0);
            }
        }
    }
    painter.restore();
}

void LineProfilePlot::paint_letters(QPainter& painter, const QRectF& room) const {
    if (channels_ != 3) {
        return;
    }
    // Each beside the end of its curve, moved down where it would lie on the one above it.
    std::vector<std::pair<double, std::size_t>> places;
    for (std::size_t c = 0; c < channels_; ++c) {
        if (const auto parts = runs(c); !parts.empty()) {
            places.emplace_back(y_of(value_at(c, parts.back().second)), c);
        }
    }
    std::sort(places.begin(), places.end());
    const double line = fontMetrics().height();
    const double step = line * 0.85;
    double least = room.top();
    double left = static_cast<double>(places.size());
    for (auto& [y, c] : places) {
        left -= 1.0;
        y = std::clamp(y, least, std::max(least, room.bottom() - left * step));
        least = y + step;
        const ChannelLook look = curve_look(c, channels_);
        painter.setPen(look.colour);
        painter.drawText(QRectF(room.right() + line * 0.2, y - line / 2.0, line, line),
                         Qt::AlignLeft | Qt::AlignVCenter, QString::fromLatin1(look.letter));
    }
}

void LineProfilePlot::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(hasFocus() ? focus_colour() : border_colour());
    painter.setBrush(field_colour());
    painter.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
    const QRectF room = area();
    if (!room.isValid()) {
        const int line = fontMetrics().height();
        painter.setPen(muted_text_colour());
        painter.drawText(rect().adjusted(line, line, -line, -line),
                         Qt::AlignCenter | Qt::TextWordWrap, note_);
        return;
    }
    paint_axes(painter, room);
    paint_curves(painter, room);
    paint_letters(painter, room);
}

} // namespace starbench::app
