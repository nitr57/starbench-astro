// SPDX-License-Identifier: GPL-3.0-or-later

#include "halo_panel.h"

#include "background.h"
#include "form_layout.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "style.h"

#include <starbench/document.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <string>
#include <variant>

namespace starbench::app {

namespace {

/// The ring of the background reaches from the reach to this many times it.
constexpr double background_ring = 1.25;
/// A free halo centre is marked where it lies at least this far from the star's, in pixels.
constexpr double apart = 0.05;
/// The arms of the crosses that mark the centres, in pixels of the screen.
constexpr double cross_arm = 7.0;
/// The share of the plot's floor below the background's noise.
constexpr double floor_share = 0.1;

const double not_a_number = std::numeric_limits<double>::quiet_NaN();

QString significant(double value) {
    return std::isfinite(value) ? QString::number(value, 'g', 3) : QStringLiteral("–");
}

QString fixed(double value, int decimals) { return QString::number(value, 'f', decimals); }

/// A line visible on any image: a black line beneath, the colour over it.
void stroke(QPainter& painter, const QPainterPath& path, const QColor& colour, bool dashed) {
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(Qt::black), 3.0, Qt::SolidLine, Qt::RoundCap));
    painter.drawPath(path);
    QPen pen(colour, 1.5, Qt::SolidLine, Qt::FlatCap);
    if (dashed) {
        pen.setStyle(Qt::CustomDashLine);
        pen.setDashPattern({4.0, 3.0});
    }
    painter.setPen(pen);
    painter.drawPath(path);
}

QPainterPath cross_path(QPointF at, double arm) {
    QPainterPath path;
    path.moveTo(at - QPointF(arm, 0.0));
    path.lineTo(at + QPointF(arm, 0.0));
    path.moveTo(at - QPointF(0.0, arm));
    path.lineTo(at + QPointF(0.0, arm));
    return path;
}

/// The channel names of the choice for a measurement of channels channels.
QStringList channel_names(std::size_t channels) {
    if (channels == 3) {
        return {HaloPanel::tr("Red"), HaloPanel::tr("Green"), HaloPanel::tr("Blue")};
    }
    QStringList names;
    for (std::size_t c = 0; c < channels; ++c) {
        names << HaloPanel::tr("Channel %1").arg(c + 1);
    }
    return names;
}

} // namespace

// --- Without widgets ----------------------------------------------------------------------------

HaloFit halo_channel_fit(const HaloRemovalFindings& findings, std::size_t channel) {
    if (channel < findings.fits.size()) {
        return findings.fits[channel];
    }
    return HaloFit{.fitted = findings.fitted,
                   .alpha = findings.alpha,
                   .r0 = findings.r0,
                   .blend_radius = findings.blend_radius};
}

HaloProfileSeries halo_profile_series(const HaloRemovalFindings& findings,
                                      std::optional<std::size_t> channel) {
    const std::size_t channels = findings.channels.size();
    // One channel's value, or the sum of all; NaN where a channel has none.
    const auto pick = [&](const std::vector<double>& values) {
        if (channel) {
            return *channel < values.size() ? values[*channel] : not_a_number;
        }
        if (channels == 0 || values.size() < channels) {
            return not_a_number;
        }
        double sum = 0.0;
        for (std::size_t c = 0; c < channels; ++c) {
            sum += values[c];
        }
        return sum;
    };
    // All channels of a shared shape: the profile of the summed channels it was measured from.
    const bool summed = !channel && findings.shared;
    HaloProfileSeries series;
    for (const HaloRing& ring : findings.rings) {
        series.radius.push_back(ring.radius);
        // A channel's fit is NaN where that channel has none.
        series.median.push_back(summed ? ring.shared_median : pick(ring.median));
        series.fit.push_back(summed ? ring.shared_fit : pick(ring.fit));
        const double cap = pick(ring.cap);
        series.cap.push_back(std::isfinite(cap) ? cap : not_a_number);
        series.model.push_back(pick(ring.model));
        series.disc.push_back(pick(ring.disc));
    }
    series.core = findings.core_radius;
    if (channel) {
        series.blend = halo_channel_fit(findings, *channel).blend_radius;
    } else {
        // Independent channels blend each at its own radius.
        series.blend = findings.shared ? findings.blend_radius : not_a_number;
    }
    series.reach = findings.reach;
    if (channel) {
        series.noise = *channel < findings.background_noise.size()
                           ? findings.background_noise[*channel]
                           : not_a_number;
    } else if (channels > 0 && findings.background_noise.size() >= channels) {
        // The noise of the sum of independent channels.
        double squares = 0.0;
        for (std::size_t c = 0; c < channels; ++c) {
            squares += findings.background_noise[c] * findings.background_noise[c];
        }
        series.noise = std::sqrt(squares);
    } else {
        series.noise = not_a_number;
    }
    return series;
}

std::vector<HaloStarPosition> halo_star_positions(const ParameterSet& parameters) {
    std::vector<HaloStarPosition> positions{{parameters.real("x"), parameters.real("y")}};
    for (const HaloStarPosition& position :
         read_halo_stars(parameters.text("more_stars")).positions) {
        positions.push_back(position);
    }
    return positions;
}

void set_halo_star_positions(ParameterSet& parameters,
                             const std::vector<HaloStarPosition>& positions) {
    if (positions.empty()) {
        return;
    }
    parameters.set("x", positions.front().x);
    parameters.set("y", positions.front().y);
    parameters.set("more_stars", halo_stars_text(std::span(positions).subspan(1)));
}

const HaloRemovalFindings& halo_star_findings(const HaloRemovalFindings& findings,
                                              std::size_t star) {
    // One star: the findings themselves, which hold its entry's values.
    return findings.stars.size() > 1 && star < findings.stars.size() ? findings.stars[star]
                                                                     : findings;
}

HaloMarks halo_marks(const ParameterSet& parameters, const HaloRemovalFindings* all,
                     std::size_t chosen) {
    HaloMarks marks;
    using Kind = HaloMarks::Kind;
    if (all == nullptr) {
        const std::vector<HaloStarPosition> positions = halo_star_positions(parameters);
        for (std::size_t s = 0; s < positions.size(); ++s) {
            const QPointF at(positions[s].x, positions[s].y);
            if (s != chosen && at.x() >= 0.0 && at.y() >= 0.0) {
                marks.others.push_back(at);
                marks.circles.push_back({at, halo_search_radius, Kind::search});
            }
        }
        const HaloStarPosition& star = positions[std::min(chosen, positions.size() - 1)];
        if (star.x < 0.0 || star.y < 0.0) {
            return marks;
        }
        const QPointF given(star.x, star.y);
        marks.given = given;
        marks.circles.push_back({given, halo_search_radius, Kind::search});
        if (const double reach = parameters.real("reach"); reach > 0.0) {
            marks.circles.push_back({given, reach, Kind::reach});
            marks.circles.push_back({given, reach * background_ring, Kind::background});
        }
        if (parameters.boolean("disc") && chosen == 0) {
            const double disc_x = parameters.real("disc_x");
            const double disc_y = parameters.real("disc_y");
            const QPointF start = disc_x >= 0.0 && disc_y >= 0.0 ? QPointF(disc_x, disc_y) : given;
            marks.circles.push_back({start, parameters.real("disc_bound"), Kind::disc_search});
        }
        return marks;
    }
    for (std::size_t s = 0; s < all->stars.size(); ++s) {
        const HaloRemovalFindings& other = all->stars[s];
        if (s == chosen || other.same_as) {
            continue;
        }
        marks.others.emplace_back(other.star_x, other.star_y);
        if (other.measured && other.reach > 0.0) {
            marks.circles.push_back(
                {QPointF(other.halo_x, other.halo_y), other.reach, Kind::other});
        }
    }
    const HaloRemovalFindings* findings = &halo_star_findings(*all, chosen);
    const QPointF star(findings->star_x, findings->star_y);
    const QPointF halo(findings->halo_x, findings->halo_y);
    marks.star = star;
    if (std::hypot(halo.x() - star.x(), halo.y() - star.y()) >= apart) {
        marks.halo = halo;
    }
    marks.circles.push_back({star, findings->core_radius, Kind::core});
    if (findings->reach > 0.0) {
        marks.circles.push_back({halo, findings->reach, Kind::reach});
        marks.circles.push_back({halo, findings->reach * background_ring, Kind::background});
    }
    for (const HaloNeighbour& source : findings->neighbours) {
        marks.circles.push_back({QPointF(source.x, source.y), source.radius, Kind::source});
    }
    if (const HaloDisc& disc = findings->disc; disc.found) {
        const QPointF centre(disc.x, disc.y);
        marks.disc = centre;
        marks.circles.push_back({centre, disc.outer, Kind::disc});
        if (disc.inner > 0.0) {
            marks.circles.push_back({centre, disc.inner, Kind::disc});
        }
    }
    const double outer = findings->reach * background_ring;
    for (const HaloSpoke& spoke : findings->spokes) {
        for (const double degrees : {spoke.from, spoke.to}) {
            const double angle = degrees * std::numbers::pi / 180.0;
            const QPointF direction(std::cos(angle), std::sin(angle));
            marks.spokes.emplace_back(star + direction * findings->spoke_inner,
                                      star + direction * outer);
        }
    }
    return marks;
}

bool halo_same_measurement(const ParameterSet& measured, const ParameterSet& now) {
    if (measured.declaration().identifier != now.declaration().identifier) {
        return false;
    }
    ParameterSet compared = now;
    for (const char* identifier : {"result", "strength"}) {
        compared.set(identifier, measured.value(identifier));
    }
    return compared == measured;
}

// --- The plot -----------------------------------------------------------------------------------

HaloProfilePlot::HaloProfilePlot(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("halo_profile_plot"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMouseTracking(true);
    setToolTip(tr("The halo's brightness above the background (up) against the distance from its "
                  "centre (across), both on logarithmic axes: the points are the medians of the "
                  "rings, the dashed line the fitted power law, the dotted line the cap of each "
                  "ring, and the line in the accent colour the model that is subtracted (at "
                  "Strength 1); with a reflection disc found, the dash-dotted line is the disc's "
                  "part of each ring, subtracted besides. The vertical lines mark the core, where "
                  "the model goes over from "
                  "the rings to the fit, and the reach. Values at or below a tenth of the "
                  "background's noise lie on the floor."));
}

void HaloProfilePlot::set_findings(std::shared_ptr<const HaloRemovalFindings> findings,
                                   std::optional<std::size_t> channel, bool current) {
    findings_ = std::move(findings);
    series_ = findings_ != nullptr ? halo_profile_series(*findings_, channel) : HaloProfileSeries{};
    current_ = current;
    // The ring under the pointer on the new axes, which may have other rings in other places.
    const std::optional<std::size_t> ring = pointer_ ? ring_at(*pointer_) : std::nullopt;
    if (ring != hovered_) {
        hovered_ = ring;
        emit ring_hovered(ring);
    }
    update();
}

void HaloProfilePlot::set_note(const QString& note) {
    note_ = note;
    update();
}

QSize HaloProfilePlot::sizeHint() const {
    const int line = fontMetrics().height();
    return {line * 18, line * 12};
}

QSize HaloProfilePlot::minimumSizeHint() const {
    const int line = fontMetrics().height();
    return {line * 12, line * 12};
}

std::optional<HaloProfilePlot::Axes> HaloProfilePlot::axes() const {
    if (findings_ == nullptr || !(series_.reach > 0.0)) {
        return std::nullopt;
    }
    Axes axes;
    axes.left = std::log10(std::max(1.0, std::min(series_.core, series_.reach) * 0.8));
    axes.right = std::log10(series_.reach * 1.1);
    if (!(axes.right > axes.left)) {
        axes.right = axes.left + 1.0;
    }
    double highest = 0.0;
    for (const std::vector<double>* values :
         {&series_.median, &series_.fit, &series_.cap, &series_.model, &series_.disc}) {
        for (const double value : *values) {
            if (std::isfinite(value)) {
                highest = std::max(highest, value);
            }
        }
    }
    const double floor_value = std::isfinite(series_.noise) && series_.noise > 0.0
                                   ? series_.noise * floor_share
                                   : (highest > 0.0 ? highest * 1.0e-4 : 1.0e-4);
    // The floor stays where it is said to be; the top is raised to a decade above it at least.
    axes.floor = std::log10(floor_value);
    axes.top = highest > floor_value ? std::log10(highest * 2.0) : axes.floor + 3.0;
    axes.top = std::max(axes.top, axes.floor + 1.0);
    return axes;
}

QRectF HaloProfilePlot::area() const {
    if (!axes()) {
        return {};
    }
    const double line = fontMetrics().height();
    const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    // Room for the numbers of the values at the left, the legend above and the numbers and the
    // name of the distance below.
    const double left = fontMetrics().horizontalAdvance(QStringLiteral("0.0001")) + line * 0.6;
    return frame.adjusted(left, line * 1.5, -line * 0.6, -line * 2.3);
}

std::optional<double> HaloProfilePlot::x_of(double radius) const {
    const std::optional<Axes> shown = axes();
    if (!shown || !(radius > 0.0)) {
        return std::nullopt;
    }
    const QRectF room = area();
    return room.left() +
           (std::log10(radius) - shown->left) / (shown->right - shown->left) * room.width();
}

std::optional<double> HaloProfilePlot::y_of(double value) const {
    const std::optional<Axes> shown = axes();
    if (!shown || std::isnan(value)) {
        return std::nullopt;
    }
    const QRectF room = area();
    const double level = value > 0.0 ? std::max(std::log10(value), shown->floor) : shown->floor;
    return room.bottom() - (level - shown->floor) / (shown->top - shown->floor) * room.height();
}

std::optional<std::size_t> HaloProfilePlot::ring_at(QPointF point) const {
    const QRectF room = area();
    if (series_.radius.empty() || !room.isValid() || point.x() < room.left() ||
        point.x() > room.right() || point.y() < room.top() || point.y() > room.bottom()) {
        return std::nullopt;
    }
    std::optional<std::size_t> nearest;
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < series_.radius.size(); ++i) {
        if (const std::optional<double> x = x_of(series_.radius[i])) {
            if (std::abs(*x - point.x()) < best) {
                best = std::abs(*x - point.x());
                nearest = i;
            }
        }
    }
    return nearest;
}

void HaloProfilePlot::mouseMoveEvent(QMouseEvent* event) {
    pointer_ = event->position();
    const std::optional<std::size_t> ring = ring_at(event->position());
    if (ring != hovered_) {
        hovered_ = ring;
        update();
        emit ring_hovered(ring);
    }
    QWidget::mouseMoveEvent(event);
}

void HaloProfilePlot::leaveEvent(QEvent* event) {
    pointer_.reset();
    if (hovered_) {
        hovered_.reset();
        update();
        emit ring_hovered(std::nullopt);
    }
    QWidget::leaveEvent(event);
}

void HaloProfilePlot::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const double line = fontMetrics().height();
    const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    painter.setPen(border_colour());
    painter.setBrush(field_colour());
    painter.drawRect(frame);
    const std::optional<Axes> shown = axes();
    if (!shown) {
        painter.setPen(muted_text_colour());
        painter.drawText(frame.adjusted(line, line, -line, -line),
                         Qt::AlignCenter | Qt::TextWordWrap, note_);
        return;
    }
    const QRectF room = area();
    // Grey throughout for a measurement with other settings.
    const auto ink = [this](const QColor& colour) {
        return current_ ? colour : disabled_text_colour();
    };

    // Decades, with 2 and 5 between them where the axis spans less than two.
    painter.setFont(font());
    const auto ticks = [](double low, double high) {
        std::vector<double> values;
        const bool fine = high - low < 2.0;
        for (int power = static_cast<int>(std::floor(low)); power <= static_cast<int>(high);
             ++power) {
            for (const double factor : {1.0, 2.0, 5.0}) {
                if (factor != 1.0 && !fine) {
                    continue;
                }
                const double value = factor * std::pow(10.0, power);
                if (std::log10(value) >= low && std::log10(value) <= high) {
                    values.push_back(value);
                }
            }
        }
        return values;
    };
    for (const double radius : ticks(shown->left, shown->right)) {
        const double x = *x_of(radius);
        painter.setPen(divider_colour());
        painter.drawLine(QPointF(x, room.top()), QPointF(x, room.bottom()));
        painter.setPen(secondary_text_colour());
        painter.drawText(QRectF(x - line * 2.0, room.bottom() + line * 0.1, line * 4.0, line),
                         Qt::AlignHCenter | Qt::AlignTop, QString::number(radius, 'g', 4));
    }
    std::vector<double> levels = ticks(shown->floor, shown->top);
    if (levels.size() > 6) {
        // Every second decade.
        std::vector<double> fewer;
        for (std::size_t i = 0; i < levels.size(); i += 2) {
            fewer.push_back(levels[i]);
        }
        levels = fewer;
    }
    for (const double level : levels) {
        const double y = *y_of(level);
        painter.setPen(divider_colour());
        painter.drawLine(QPointF(room.left(), y), QPointF(room.right(), y));
        painter.setPen(secondary_text_colour());
        painter.drawText(
            QRectF(frame.left(), y - line / 2.0, room.left() - frame.left() - line * 0.3, line),
            Qt::AlignRight | Qt::AlignVCenter, QString::number(level, 'g', 2));
    }
    painter.setPen(secondary_text_colour());
    painter.drawText(QRectF(room.left(), room.bottom() + line * 1.1, room.width(), line),
                     Qt::AlignHCenter | Qt::AlignTop, tr("distance from the centre (px)"));

    // The legend above the curves: what each kind of line is.
    const bool with_disc = findings_->disc.found;
    {
        QStringList words{tr("rings"), tr("fit"), tr("cap"), tr("model")};
        if (with_disc) {
            words << tr("disc");
        }
        double x = room.left();
        const double y = frame.top() + line * 0.75;
        for (int k = 0; k < words.size(); ++k) {
            const QPointF from(x, y);
            const QPointF to(x + line * 1.2, y);
            switch (k) {
            case 0:
                painter.setPen(Qt::NoPen);
                painter.setBrush(ink(text_colour()));
                painter.drawEllipse((from + to) / 2.0, 2.2, 2.2);
                break;
            case 1:
                painter.setPen(QPen(ink(secondary_text_colour()), 1.2, Qt::DashLine));
                painter.drawLine(from, to);
                break;
            case 2:
                painter.setPen(QPen(ink(muted_text_colour()), 1.2, Qt::DotLine));
                painter.drawLine(from, to);
                break;
            case 3:
                painter.setPen(QPen(ink(accent_colour()), 2.0));
                painter.drawLine(from, to);
                break;
            default:
                painter.setPen(QPen(ink(accent_colour()), 1.5, Qt::DashDotLine));
                painter.drawLine(from, to);
                break;
            }
            painter.setPen(secondary_text_colour());
            const QString& word = words[k];
            painter.drawText(QPointF(to.x() + line * 0.3, y + fontMetrics().ascent() / 2.5), word);
            x = to.x() + line * 0.3 + fontMetrics().horizontalAdvance(word) + line * 0.8;
        }
    }

    painter.save();
    painter.setClipRect(room.adjusted(-3.0, -3.0, 3.0, 3.0));
    // The radii marked: the core, the blend from the rings to the fit, the reach.
    const auto mark = [&](double radius, const QString& word, Qt::PenStyle style) {
        const std::optional<double> x = x_of(radius);
        if (!x || *x < room.left() || *x > room.right()) {
            return;
        }
        painter.setPen(QPen(ink(secondary_text_colour()), 1.0, style));
        painter.drawLine(QPointF(*x, room.top()), QPointF(*x, room.bottom()));
        painter.setPen(ink(secondary_text_colour()));
        painter.drawText(QPointF(*x + line * 0.2, room.top() + fontMetrics().ascent()), word);
    };
    mark(series_.core, tr("core"), Qt::SolidLine);
    if (std::isfinite(series_.blend) && series_.blend > series_.core * 1.5 &&
        series_.blend < series_.reach) {
        mark(series_.blend, tr("blend"), Qt::DashLine);
    }
    mark(series_.reach, tr("reach"), Qt::SolidLine);
    if (hovered_ && *hovered_ < series_.radius.size()) {
        const double x = *x_of(series_.radius[*hovered_]);
        painter.setPen(QPen(focus_colour(), 1.0));
        painter.drawLine(QPointF(x, room.top()), QPointF(x, room.bottom()));
    }
    // A series as a line through its rings, broken where a ring has no value.
    const auto curve = [&](const std::vector<double>& values) {
        QPainterPath path;
        bool open = false;
        for (std::size_t i = 0; i < values.size(); ++i) {
            const std::optional<double> x = x_of(series_.radius[i]);
            const std::optional<double> y = y_of(values[i]);
            if (!x || !y) {
                open = false;
                continue;
            }
            if (open) {
                path.lineTo(*x, *y);
            } else {
                path.moveTo(*x, *y);
                open = true;
            }
        }
        return path;
    };
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(ink(muted_text_colour()), 1.2, Qt::DotLine));
    painter.drawPath(curve(series_.cap));
    painter.setPen(QPen(ink(secondary_text_colour()), 1.2, Qt::DashLine));
    painter.drawPath(curve(series_.fit));
    painter.setPen(Qt::NoPen);
    painter.setBrush(ink(text_colour()));
    for (std::size_t i = 0; i < series_.median.size(); ++i) {
        const std::optional<double> x = x_of(series_.radius[i]);
        const std::optional<double> y = y_of(series_.median[i]);
        if (x && y) {
            painter.drawEllipse(QPointF(*x, *y), 1.8, 1.8);
        }
    }
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(ink(accent_colour()), 2.0));
    painter.drawPath(curve(series_.model));
    if (with_disc) {
        painter.setPen(QPen(ink(accent_colour()), 1.5, Qt::DashDotLine));
        painter.drawPath(curve(series_.disc));
    }
    painter.restore();
}

// --- The marks on the image ---------------------------------------------------------------------

/// The marks on the image: a child of the target's view, over the image, that draws them and,
/// while the panel picks, takes the clicks; otherwise every event of the mouse goes through it
/// to the view.
class HaloOverlay final : public QWidget {
  public:
    HaloOverlay(HaloPanel& panel, ImageView& view) : QWidget(&view), panel_(panel), view_(view) {
        setObjectName(QStringLiteral("halo_overlay"));
        setAttribute(Qt::WA_NoSystemBackground);
        setMouseTracking(true);
        setGeometry(view.rect());
        set_picking(false);
        view.installEventFilter(this);
        connect(&view, &ImageView::view_changed, this, qOverload<>(&QWidget::update));
    }

    [[nodiscard]] HaloPanel& panel() const noexcept { return panel_; }

    void set_picking(bool picking) {
        setAttribute(Qt::WA_TransparentForMouseEvents, !picking);
        if (picking) {
            setCursor(Qt::CrossCursor);
        } else {
            unsetCursor();
        }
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
        panel_.paint_marks(painter, view_);
    }

    void mousePressEvent(QMouseEvent* event) override {
        picked_ = false;
        if (event->button() == Qt::LeftButton && panel_.picking() &&
            panel_.pick_at(event->position())) {
            // The rest of the click is the pick's too (it comes here, where the press went): the
            // view's tool sees none of it.
            picked_ = true;
            // Adding goes on for the next star.
            if (!panel_.adding()) {
                panel_.set_picking(false);
            }
            event->accept();
            return;
        }
        // Outside the image, or another button: the view's (a drag pans).
        event->ignore();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (picked_ && event->button() == Qt::LeftButton) {
            picked_ = false;
            event->accept();
            return;
        }
        event->ignore();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        panel_.hover(event->position());
        // The view reads the values under the pointer, but not a drag of the pick's click.
        event->setAccepted(picked_);
    }

    void leaveEvent(QEvent* /*event*/) override { panel_.hover(std::nullopt); }

  private:
    HaloPanel& panel_;
    ImageView& view_;
    /// Whether the left button went down on a pick and is still down.
    bool picked_ = false;
};

// --- The panel ----------------------------------------------------------------------------------

namespace {

/// The texts of the image hint and the readout that do not depend on a measurement.
QString suspended_hint() {
    return HaloPanel::tr("Another window's preview is shown on the image, in its own coordinates: "
                         "the marks and Pick on Image wait until it ends.");
}

QString ring_text() { return HaloPanel::tr("%1 px: median %2 · fit %3 · cap %4 · model %5"); }

QString ring_disc_text() {
    return HaloPanel::tr("%1 px: median %2 · fit %3 · cap %4 · model %5 · disc %6");
}

QString disc_text() { return HaloPanel::tr(" · disc at %1, %2, radius %3 px"); }

QString disc_hole_text() { return HaloPanel::tr(" · disc at %1, %2, radius %3 px, hole %4 px"); }

QString other_settings_text() {
    return HaloPanel::tr("Measured with other settings: the Preview measures again with these, "
                         "and so does Apply.");
}

QString other_source_text() {
    return HaloPanel::tr("Measured on another layer or another state of the image: the Preview "
                         "measures again, and so does Apply.");
}

QString star_item_text() { return HaloPanel::tr("%1: %2, %3"); }

QString full_text() {
    return HaloPanel::tr("The list holds %1 stars, the most one run removes: Remove one to add "
                         "another.")
        .arg(halo_most_stars);
}

QString finding_text() { return HaloPanel::tr("Find Stars: looking for stars with a halo…"); }

QString found_text(int found, int added) {
    return HaloPanel::tr("Find Stars: %n star(s) with a halo worth removing, %1 of them added to "
                         "the list.",
                         nullptr, found)
        .arg(added);
}

QString incomplete_text() {
    return HaloPanel::tr("The mask lies in too many pieces to tint every pixel left out; the "
                         "measurement left out all of them. Without Show masked pixels this line "
                         "says what it found.");
}

} // namespace

HaloPanel::HaloPanel(ParameterForm& form, ProcessWindow& window)
    : QWidget(&window), form_(form), window_(window) {
    setObjectName(QStringLiteral("halo_panel"));

    // Pick on Image, in a row of the settings below Star y, at the left of the controls.
    auto* pick_field = new QWidget(&form);
    auto* pick_row = new QHBoxLayout(pick_field);
    form_layout::set_row(*pick_row);
    pick_ = new QPushButton(tr("Pick on Image"), pick_field);
    pick_->setObjectName(QStringLiteral("halo_pick"));
    pick_->setCheckable(true);
    set_button_look(*pick_, ButtonLook::normal);
    pick_row->addWidget(pick_);
    // Add on Image and Find Stars, for several stars.
    add_ = new QPushButton(tr("Add on Image"), pick_field);
    add_->setObjectName(QStringLiteral("halo_add"));
    add_->setCheckable(true);
    set_button_look(*add_, ButtonLook::normal);
    pick_row->addWidget(add_);
    find_ = new QPushButton(tr("Find Stars"), pick_field);
    find_->setObjectName(QStringLiteral("halo_find"));
    set_button_look(*find_, ButtonLook::normal);
    pick_row->addWidget(find_);
    pick_row->addStretch(1);
    form_.add_row(tr("Position"), pick_field, QStringLiteral("y"));
    connect(pick_, &QPushButton::toggled, this, &HaloPanel::set_picking);
    connect(add_, &QPushButton::toggled, this, &HaloPanel::set_adding);
    connect(find_, &QPushButton::clicked, this, &HaloPanel::find_stars);
    // The list of the stars in the place of More stars, whose text it shows and edits (the
    // window hides that row).
    auto* stars_field = new QWidget(&form);
    auto* stars_row = new QHBoxLayout(stars_field);
    form_layout::set_row(*stars_row);
    stars_ = new QComboBox(stars_field);
    stars_->setObjectName(QStringLiteral("halo_stars"));
    // As wide as its widest item, so that the row keeps its place whatever the list.
    stars_->addItem(star_item_text().arg(QString::number(halo_most_stars),
                                         QStringLiteral("88888.8"), QStringLiteral("88888.8")));
    stars_->setMinimumWidth(stars_->sizeHint().width());
    stars_->clear();
    remove_ = new QPushButton(tr("Remove"), stars_field);
    remove_->setObjectName(QStringLiteral("halo_remove"));
    set_button_look(*remove_, ButtonLook::normal);
    stars_row->addWidget(stars_);
    stars_row->addWidget(remove_);
    stars_row->addStretch(1);
    form_.add_row(tr("Stars"), stars_field, QStringLiteral("more_stars"))->setBuddy(stars_);
    connect(remove_, &QPushButton::clicked, this, &HaloPanel::remove_chosen_star);
    connect(stars_, &QComboBox::currentIndexChanged, this, [this] {
        hovered_ring_.reset();
        update_overlay();
        update_plot();
        update_readout();
    });
    // Pick on Image for the disc, below Disc y, in the section of the disc.
    auto* disc_field = new QWidget(&form);
    auto* disc_row = new QHBoxLayout(disc_field);
    form_layout::set_row(*disc_row);
    pick_disc_ = new QPushButton(tr("Pick on Image"), disc_field);
    pick_disc_->setObjectName(QStringLiteral("halo_pick_disc"));
    pick_disc_->setCheckable(true);
    set_button_look(*pick_disc_, ButtonLook::normal);
    disc_row->addWidget(pick_disc_);
    disc_row->addStretch(1);
    form_.add_row(tr("Disc position"), disc_field, QStringLiteral("disc_y"));
    connect(pick_disc_, &QPushButton::toggled, this, &HaloPanel::set_picking_disc);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    auto* channel_label = new QLabel(tr("Profile"), this);
    channel_ = new QComboBox(this);
    channel_->setObjectName(QStringLiteral("halo_channel"));
    channel_label->setBuddy(channel_);
    // As wide as its widest item, so that the row keeps its place whatever the image.
    channel_->addItem(tr("All channels"), -1);
    for (const QString& name : channel_names(3)) {
        channel_->addItem(name);
    }
    channel_->addItem(tr("The image"), 0);
    channel_->setMinimumWidth(channel_->sizeHint().width());
    channel_->clear();
    channel_->addItem(tr("All channels"), -1);
    masked_ = new QCheckBox(tr("Show masked pixels"), this);
    masked_->setObjectName(QStringLiteral("halo_masked"));
    row->addWidget(channel_label);
    row->addWidget(channel_);
    row->addStretch(1);
    row->addWidget(masked_);
    layout->addLayout(row);
    plot_ = new HaloProfilePlot(this);
    plot_->set_note(tr("Not measured yet. The Preview measures the halo, and so does Apply: its "
                       "profile then shows here, and its circles on the image."));
    layout->addWidget(plot_);
    readout_ = new SteadyText(this);
    readout_->setObjectName(QStringLiteral("halo_readout"));
    readout_->set_least_lines(2);
    readout_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(readout_);

    escape_ = new QShortcut(QKeySequence(Qt::Key_Escape), &window_);
    escape_->setContext(Qt::WidgetWithChildrenShortcut);
    escape_->setEnabled(false);
    connect(escape_, &QShortcut::activated, this, [this] { set_picking(false); });
    connect(masked_, &QCheckBox::toggled, this, [this] {
        if (overlay_ != nullptr) {
            overlay_->update();
        }
        update_readout();
    });
    connect(channel_, &QComboBox::currentIndexChanged, this, [this] {
        update_plot();
        update_readout();
    });
    connect(plot_, &HaloProfilePlot::ring_hovered, this, [this](std::optional<std::size_t> ring) {
        hovered_ring_ = ring;
        update_readout();
    });
    const QString summary =
        tr("Centre %1, %2 · core %3 px · reach %4 px, found from the profile · power law α %5, "
           "r0 %6 px")
            .arg(QStringLiteral("88888.8"), QStringLiteral("88888.8"), QStringLiteral("888.8"),
                 QStringLiteral("88888"), QStringLiteral("8.88"), QStringLiteral("888.8"));
    const QString figure = QStringLiteral("0.000888");
    readout_->set_possible_texts(
        {ring_text().arg(QStringLiteral("8888.8"), figure, figure, figure, figure),
         ring_disc_text().arg(QStringLiteral("8888.8"), figure, figure, figure, figure, figure),
         summary + disc_hole_text().arg(QStringLiteral("88888.8"), QStringLiteral("88888.8"),
                                        QStringLiteral("8888.8"), QStringLiteral("8888.8")),
         incomplete_text(), other_settings_text(), other_source_text()});
    update_state();
}

HaloPanel::~HaloPanel() {
    // Find Stars stops early; its result is not delivered.
    if (cancel_ != nullptr) {
        cancel_->store(true);
    }
    set_watching_keys(false);
    if (filtered_ != nullptr) {
        filtered_->removeEventFilter(this);
    }
    delete overlay_.data();
}

ImageSession* HaloPanel::session() const { return window_.target(); }

HaloPanel::Source HaloPanel::source_of(ImageSession* session) {
    Source source;
    source.session = session;
    if (session == nullptr) {
        return source;
    }
    const Document& document = session->document();
    try {
        const Target target = document.target();
        const Layer& layer = document.layer(target.layer);
        source.target = target;
        source.samples = target.part == TargetPart::mask ? layer.mask() : layer.pixels();
    } catch (const DocumentError&) {
        // Nothing processes act on: no measurement is of it.
    }
    return source;
}

bool HaloPanel::same_source() const {
    if (!measured_on_ || measured_on_->session == nullptr ||
        measured_on_->session.data() != session() || !measured_on_->target) {
        return false;
    }
    const Source now = source_of(session());
    const std::shared_ptr<const Image> measured = measured_on_->samples.lock();
    return now.target == measured_on_->target && measured != nullptr &&
           measured == now.samples.lock();
}

bool HaloPanel::current() const {
    return findings_ != nullptr && measured_ && same_source() &&
           halo_same_measurement(*measured_, form_.parameters());
}

bool HaloPanel::suspended() const {
    const ImageSession* target = session();
    return target != nullptr && target->preview_owner() != nullptr &&
           target->preview_owner() != &window_;
}

void HaloPanel::update_state() {
    watch_target();
    if (findings_ != nullptr && (!measured_on_ || measured_on_->session == nullptr ||
                                 measured_on_->session.data() != session())) {
        // Another image: the measurement is not of it.
        findings_.reset();
        measured_.reset();
        measured_on_.reset();
        update_channels();
    }
    update_star_list();
    pick_->setEnabled(session() != nullptr);
    const bool with_disc = form_.parameters().boolean("disc");
    pick_disc_->setEnabled(session() != nullptr && with_disc);
    if (picking_ && mode_ == PickMode::disc && !with_disc) {
        set_picking(false);
    }
    update_suspension();
    update_overlay();
    update_plot();
    update_readout();
}

void HaloPanel::update_suspension() {
    const bool now = suspended();
    if (now == suspended_) {
        return;
    }
    suspended_ = now;
    if (now && picking_) {
        set_picking(false);
    }
    emit hint_changed(now ? suspended_hint() : QString());
}

void HaloPanel::watch_target() {
    ImageSession* target = session();
    if (watched_.data() == target) {
        return;
    }
    for (const QMetaObject::Connection& connection : target_connections_) {
        disconnect(connection);
    }
    target_connections_.clear();
    watched_ = target;
    if (target != nullptr) {
        target_connections_.push_back(
            connect(target, &ImageSession::shown_changed, this, &HaloPanel::take_preview_findings));
        // Another window's preview begins or ends.
        target_connections_.push_back(connect(target, &ImageSession::preview_owner_changed, this,
                                              [this] { update_state(); }));
        take_preview_findings();
    }
}

void HaloPanel::take_preview_findings() {
    ImageSession* target = session();
    if (target == nullptr || target->preview_owner() != &window_) {
        return;
    }
    const auto* found =
        std::any_cast<std::shared_ptr<const HaloRemovalFindings>>(&target->preview_findings());
    if (found == nullptr || *found == nullptr ||
        (*found == findings_ && target->exact_generation() == taken_generation_)) {
        return;
    }
    taken_generation_ = target->exact_generation();
    // The latest preview was asked for with the form's settings as they are: every change asks
    // for a new one, and the session keeps no findings of an earlier request. Its result is shown
    // only for the state it was computed from, which is the state now.
    show_findings(*found, form_.parameters(), target);
    previewed_ = true;
    emit preview_measured(*found);
}

void HaloPanel::show_step_findings(const std::any& findings, const ParameterSet& parameters,
                                   ImageSession* session) {
    if (session == nullptr || session != this->session()) {
        // A step that ended on an image the window no longer acts on: the measurement shown is
        // of the target.
        return;
    }
    const auto* found = std::any_cast<std::shared_ptr<const HaloRemovalFindings>>(&findings);
    if (found != nullptr && *found != nullptr) {
        // Of the state the step left, which undo leaves.
        show_findings(*found, parameters, session);
        previewed_ = false;
    }
}

void HaloPanel::show_findings(std::shared_ptr<const HaloRemovalFindings> findings,
                              const ParameterSet& parameters, ImageSession* session) {
    findings_ = std::move(findings);
    measured_ = parameters;
    measured_on_ = source_of(session);
    update_channels();
    update_overlay();
    update_plot();
    update_readout();
}

void HaloPanel::update_channels() {
    const std::size_t channels = findings_ != nullptr ? findings_->channels.size() : 0;
    // The items: all channels together and each channel, or the one channel of a grey image.
    std::vector<std::pair<QString, int>> items;
    if (channels == 1) {
        items.emplace_back(tr("The image"), 0);
    } else {
        items.emplace_back(tr("All channels"), -1);
        const QStringList names = channel_names(channels);
        for (std::size_t c = 0; c < channels; ++c) {
            items.emplace_back(names[static_cast<qsizetype>(c)], static_cast<int>(c));
        }
    }
    bool same = channel_->count() == static_cast<int>(items.size());
    for (int i = 0; same && i < channel_->count(); ++i) {
        same = channel_->itemText(i) == items[static_cast<std::size_t>(i)].first &&
               channel_->itemData(i).toInt() == items[static_cast<std::size_t>(i)].second;
    }
    channel_->setEnabled(channels > 1);
    if (same) {
        return;
    }
    const int index = channel_->currentIndex();
    const QSignalBlocker blocker(channel_);
    channel_->clear();
    for (const auto& [name, channel] : items) {
        channel_->addItem(name, channel);
    }
    channel_->setCurrentIndex(index > 0 && index < channel_->count() ? index : 0);
}

std::optional<std::size_t> HaloPanel::chosen_channel() const {
    const int channel = channel_->currentData().toInt();
    if (channel < 0) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(channel);
}

const HaloRemovalFindings* HaloPanel::star_findings() const {
    return findings_ != nullptr ? &halo_star_findings(*findings_, chosen_star()) : nullptr;
}

void HaloPanel::update_plot() {
    // The chosen star's entry, kept alive by the measurement.
    plot_->set_findings(findings_ != nullptr
                            ? std::shared_ptr<const HaloRemovalFindings>(findings_, star_findings())
                            : nullptr,
                        chosen_channel(), current());
}

std::size_t HaloPanel::chosen_star() const {
    return static_cast<std::size_t>(std::max(stars_->currentIndex(), 0));
}

void HaloPanel::choose_star(std::size_t star) {
    if (star < static_cast<std::size_t>(stars_->count())) {
        stars_->setCurrentIndex(static_cast<int>(star));
    }
}

void HaloPanel::update_star_list() {
    const std::vector<HaloStarPosition> positions = halo_star_positions(form_.parameters());
    QStringList items;
    for (std::size_t s = 0; s < positions.size(); ++s) {
        const bool set = positions[s].x >= 0.0 && positions[s].y >= 0.0;
        items << star_item_text().arg(QString::number(s + 1),
                                      set ? fixed(positions[s].x, 1) : QStringLiteral("–"),
                                      set ? fixed(positions[s].y, 1) : QStringLiteral("–"));
    }
    bool same = stars_->count() == items.size();
    for (int i = 0; same && i < stars_->count(); ++i) {
        same = stars_->itemText(i) == items[i];
    }
    if (!same) {
        const int index = stars_->currentIndex();
        {
            const QSignalBlocker blocker(stars_);
            stars_->clear();
            stars_->addItems(items);
            stars_->setCurrentIndex(std::clamp(index, 0, static_cast<int>(items.size()) - 1));
        }
        if (stars_->currentIndex() != index) {
            hovered_ring_.reset();
        }
    }
    stars_->setEnabled(positions.size() > 1);
    remove_->setEnabled(positions.size() > 1);
    const bool room = positions.size() < halo_most_stars;
    add_->setEnabled(session() != nullptr && room);
    if (adding() && !room) {
        set_picking(false);
        emit hint_changed(full_text());
    }
    find_->setEnabled(session() != nullptr && cancel_ == nullptr && room);
}

void HaloPanel::remove_chosen_star() {
    std::vector<HaloStarPosition> positions = halo_star_positions(form_.parameters());
    const std::size_t chosen = chosen_star();
    if (positions.size() < 2 || chosen >= positions.size()) {
        return;
    }
    positions.erase(positions.begin() + static_cast<std::ptrdiff_t>(chosen));
    ParameterSet parameters = form_.parameters();
    set_halo_star_positions(parameters, positions);
    form_.set_parameters(parameters);
    update_state();
}

void HaloPanel::find_stars() {
    ImageSession* target = session();
    if (target == nullptr || cancel_ != nullptr) {
        return;
    }
    std::shared_ptr<const Image> image = source_of(target).samples.lock();
    if (image == nullptr) {
        return;
    }
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    cancel_ = cancel;
    find_->setEnabled(false);
    emit stars_found(finding_text());
    const QPointer<ImageSession> on(target);
    run_in_background<std::vector<HaloStarProposal>>(
        *QThreadPool::globalInstance(), this,
        [image = std::move(image), cancel](const std::function<void(double)>& /*progress*/) {
            ExecutionContext context;
            context.cancel = cancel.get();
            return propose_halo_stars(*image, halo_proposed_stars, context);
        },
        [this, cancel, on](const Outcome<std::vector<HaloStarProposal>>& outcome) {
            if (cancel_ != cancel) {
                return;
            }
            cancel_.reset();
            update_star_list();
            if (on.data() != session()) {
                // The window acts on another image now: the stars are not of it.
                emit stars_found(QString());
                return;
            }
            if (const auto* proposal = std::get_if<0>(&outcome)) {
                add_proposed_stars(*proposal);
            } else {
                emit stars_found(failure_message(std::get<1>(outcome)));
            }
        });
}

std::size_t HaloPanel::add_proposed_stars(const std::vector<HaloStarProposal>& proposal) {
    std::vector<HaloStarPosition> positions = halo_star_positions(form_.parameters());
    bool unset = positions.front().x < 0.0 || positions.front().y < 0.0;
    std::size_t added = 0;
    for (const HaloStarProposal& star : proposal) {
        if (positions.size() >= halo_most_stars && !unset) {
            break;
        }
        const bool listed = std::any_of(
            positions.begin() + (unset ? 1 : 0), positions.end(), [&](const HaloStarPosition& p) {
                return std::hypot(p.x - star.x, p.y - star.y) <= halo_search_radius;
            });
        if (listed) {
            continue;
        }
        // To a tenth of a pixel, as the fields show it.
        const HaloStarPosition position{std::round(star.x * 10.0) / 10.0,
                                        std::round(star.y * 10.0) / 10.0};
        if (unset) {
            positions.front() = position;
            unset = false;
        } else {
            positions.push_back(position);
        }
        ++added;
    }
    if (added > 0) {
        ParameterSet parameters = form_.parameters();
        set_halo_star_positions(parameters, positions);
        form_.set_parameters(parameters);
    }
    update_state();
    emit stars_found(found_text(static_cast<int>(proposal.size()), static_cast<int>(added)));
    return added;
}

void HaloPanel::update_readout() {
    if (findings_ == nullptr) {
        readout_->setText(QString());
        return;
    }
    if (!same_source()) {
        readout_->setText(other_source_text());
        return;
    }
    if (!current()) {
        readout_->setText(other_settings_text());
        return;
    }
    const HaloProfileSeries& series = plot_->series();
    if (hovered_ring_ && *hovered_ring_ < series.radius.size()) {
        const std::size_t i = *hovered_ring_;
        if (star_findings()->disc.sought) {
            readout_->setText(
                ring_disc_text().arg(fixed(series.radius[i], 1), significant(series.median[i]),
                                     significant(series.fit[i]), significant(series.cap[i]),
                                     significant(series.model[i]), significant(series.disc[i])));
        } else {
            readout_->setText(
                ring_text().arg(fixed(series.radius[i], 1), significant(series.median[i]),
                                significant(series.fit[i]), significant(series.cap[i]),
                                significant(series.model[i])));
        }
        return;
    }
    const HaloRemovalFindings& found = *star_findings();
    if (masked_->isChecked() && !found.overlay_complete) {
        // The tint misses pixels that were left out: that comes first, in the room of the summary.
        readout_->setText(incomplete_text());
        return;
    }
    QString text = tr("Centre %1, %2 · core %3 px · reach %4 px, %5")
                       .arg(fixed(found.star_x, 1), fixed(found.star_y, 1),
                            fixed(found.core_radius, 1), fixed(found.reach, 0),
                            found.reach_automatic ? tr("found from the profile") : tr("as set"));
    const std::optional<std::size_t> channel = chosen_channel();
    if (!found.measured) {
        text += QLatin1Char('\n') + tr("The halo could not be measured: nothing would be "
                                       "subtracted.");
    } else if (!channel && !found.shared) {
        text += tr(" · each channel has its own power law: choose one to see it");
    } else if (const HaloFit fit = halo_channel_fit(found, channel.value_or(0)); fit.fitted) {
        text += tr(" · power law α %1, r0 %2 px").arg(fixed(fit.alpha, 2), fixed(fit.r0, 1));
    } else {
        text += tr(" · no power law (too few rings): the model follows the rings");
    }
    if (const HaloDisc& disc = found.disc; disc.sought) {
        if (disc.found) {
            text += disc.inner > 0.0
                        ? disc_hole_text().arg(fixed(disc.x, 1), fixed(disc.y, 1),
                                               fixed(disc.outer, 1), fixed(disc.inner, 1))
                        : disc_text().arg(fixed(disc.x, 1), fixed(disc.y, 1), fixed(disc.outer, 1));
        } else {
            text += tr(" · no reflection disc found");
        }
    }
    readout_->setText(text);
}

bool HaloPanel::pick_at(QPointF widget_point) {
    const ImageView* view = marks_view();
    const ImageSession* target = session();
    if (view == nullptr || target == nullptr || suspended()) {
        return false;
    }
    const QPointF point = view->image_point_at(widget_point);
    const auto width = static_cast<double>(target->document().width());
    const auto height = static_cast<double>(target->document().height());
    if (point.x() < 0.0 || point.y() < 0.0 || point.x() >= width || point.y() >= height) {
        return false;
    }
    // To a tenth of a pixel, as the fields show it, rounded down so that it stays on the image.
    ParameterSet parameters = form_.parameters();
    const HaloStarPosition at{std::floor(point.x() * 10.0) / 10.0,
                              std::floor(point.y() * 10.0) / 10.0};
    const PickMode mode = picking_ ? mode_ : PickMode::star;
    std::size_t chosen = chosen_star();
    if (mode == PickMode::disc) {
        parameters.set("disc_x", at.x);
        parameters.set("disc_y", at.y);
    } else {
        std::vector<HaloStarPosition> positions = halo_star_positions(parameters);
        if (mode == PickMode::add && (positions.front().x >= 0.0 && positions.front().y >= 0.0)) {
            if (positions.size() >= halo_most_stars) {
                emit hint_changed(full_text());
                return false;
            }
            positions.push_back(at);
            chosen = positions.size() - 1;
        } else {
            // Adding to an empty list sets the first star.
            chosen = mode == PickMode::add ? 0 : std::min(chosen, positions.size() - 1);
            positions[chosen] = at;
        }
        set_halo_star_positions(parameters, positions);
    }
    if (parameters != form_.parameters()) {
        form_.set_parameters(parameters);
    }
    update_star_list();
    choose_star(chosen);
    return true;
}

void HaloPanel::set_picking(bool picking) { set_pick_state(picking, PickMode::star); }

void HaloPanel::set_picking_disc(bool picking) { set_pick_state(picking, PickMode::disc); }

void HaloPanel::set_adding(bool adding) { set_pick_state(adding, PickMode::add); }

void HaloPanel::set_pick_state(bool picking, PickMode mode) {
    const bool refused = picking && suspended();
    if (picking && (marks_view() == nullptr || refused)) {
        // No image to pick on, or one that shows another window's preview.
        picking = false;
    }
    if (picking) {
        // One window picks on an image at a time.
        for (QObject* child : marks_view()->children()) {
            if (auto* other = dynamic_cast<HaloOverlay*>(child);
                other != nullptr && &other->panel() != this && other->panel().picking()) {
                other->panel().set_picking(false);
            }
        }
    }
    picking_ = picking;
    mode_ = picking ? mode : PickMode::star;
    for (const auto& [button, its] :
         {std::pair{pick_, PickMode::star}, std::pair{pick_disc_, PickMode::disc},
          std::pair{add_, PickMode::add}}) {
        const QSignalBlocker blocker(button);
        button->setChecked(picking && mode_ == its);
    }
    escape_->setEnabled(picking);
    set_watching_keys(picking);
    if (overlay_ != nullptr) {
        overlay_->set_picking(picking_ && !space_);
    }
    if (refused) {
        emit hint_changed(suspended_hint());
    } else {
        emit hint_changed(picking ? pick_hint() : QString());
    }
}

void HaloPanel::set_watching_keys(bool watching) {
    if (watching == watching_keys_) {
        return;
    }
    watching_keys_ = watching;
    space_ = false;
    if (watching) {
        qApp->installEventFilter(this);
    } else {
        qApp->removeEventFilter(this);
    }
}

QString HaloPanel::pick_hint() const {
    if (mode_ == PickMode::disc) {
        return disc_pick_hint();
    }
    if (mode_ == PickMode::add) {
        return add_hint();
    }
    return tr("Pick on Image: click on the star to set the position of the star chosen in Stars "
              "(Star x and Star y for the first); the process looks for its centre within %1 "
              "pixels of the click. Esc stops picking.")
        .arg(halo_search_radius);
}

QString HaloPanel::add_hint() {
    return tr("Add on Image: each click on a star adds it to the list of stars, whose halos are "
              "removed in one step; the process looks for its centre within %1 pixels of the "
              "click. Esc or the button again stop adding.")
        .arg(halo_search_radius);
}

QString HaloPanel::disc_pick_hint() {
    return tr("Pick on Image: click on the middle of the reflection disc to set Disc x and Disc "
              "y; the process looks for its centre within Disc bound of the click. Esc stops "
              "picking.");
}

void HaloPanel::hover(std::optional<QPointF> position) {
    if (picking_) {
        emit hint_changed(position ? pick_hint() : QString());
    }
}

ImageView* HaloPanel::marks_view() const {
    return overlay_ != nullptr ? static_cast<ImageView*>(overlay_->parentWidget()) : nullptr;
}

QWidget* HaloPanel::overlay() const { return overlay_.data(); }

void HaloPanel::update_overlay() {
    ImageView* view = nullptr;
    if (ImageSession* target = session(); target != nullptr && isVisible()) {
        if (auto* image_window = qobject_cast<ImageWindow*>(target->parent())) {
            view = &image_window->view();
        }
    }
    if (overlay_ != nullptr && overlay_->parentWidget() != view) {
        delete overlay_.data();
    }
    if (filtered_ != nullptr && filtered_.data() != view) {
        filtered_->removeEventFilter(this);
        filtered_ = nullptr;
    }
    if (view != nullptr && overlay_ == nullptr) {
        overlay_ = new HaloOverlay(*this, *view);
        overlay_->show();
    }
    if (view != nullptr && filtered_ == nullptr) {
        filtered_ = view;
        view->installEventFilter(this);
    }
    if (view == nullptr && picking_) {
        set_picking(false);
    }
    if (overlay_ != nullptr) {
        overlay_->set_picking(picking_ && !space_);
        overlay_->raise();
        overlay_->update();
    }
}

void HaloPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    update_overlay();
}

void HaloPanel::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    update_overlay();
}

bool HaloPanel::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    // While picking, the keys of the whole program: Space held pans, wherever the focus is.
    if (watching_keys_ && (type == QEvent::KeyPress || type == QEvent::KeyRelease)) {
        if (const auto* key = static_cast<QKeyEvent*>(event); key->key() == Qt::Key_Space) {
            if (!key->isAutoRepeat() && space_ != (type == QEvent::KeyPress)) {
                space_ = type == QEvent::KeyPress;
                if (overlay_ != nullptr) {
                    overlay_->set_picking(picking_ && !space_);
                }
            }
            // Space does not press the button while it picks: it is the pan's.
            return watched == pick_;
        }
    }
    if (watching_keys_ && type == QEvent::ApplicationDeactivate) {
        // A release elsewhere is not seen.
        space_ = false;
        if (overlay_ != nullptr) {
            overlay_->set_picking(picking_);
        }
        return false;
    }
    if (watched != filtered_.data() ||
        (type != QEvent::ShortcutOverride && type != QEvent::KeyPress)) {
        return QWidget::eventFilter(watched, event);
    }
    // Escape over the image is the picking's only while it picks.
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() != Qt::Key_Escape || !picking_) {
        return false;
    }
    if (type == QEvent::ShortcutOverride) {
        event->accept();
        return true;
    }
    set_picking(false);
    return true;
}

HaloMarks HaloPanel::marks() const {
    if (suspended()) {
        return {};
    }
    return halo_marks(form_.parameters(), current() ? findings_.get() : nullptr, chosen_star());
}

namespace {

/// The circles of the marks on the view, in its widget coordinates.
std::vector<HaloMarks::Circle> circles_on(const HaloMarks& marks, const ImageView& view) {
    // Widget pixels per image pixel.
    const double scale =
        view.widget_point_of(QPointF(1.0, 0.0)).x() - view.widget_point_of(QPointF()).x();
    std::vector<HaloMarks::Circle> circles;
    for (const HaloMarks::Circle& circle : marks.circles) {
        circles.push_back(
            {view.widget_point_of(circle.centre), circle.radius * scale, circle.kind});
    }
    return circles;
}

} // namespace

std::vector<HaloMarks::Circle> HaloPanel::circles_on_view() const {
    const ImageView* view = marks_view();
    return view != nullptr ? circles_on(marks(), *view) : std::vector<HaloMarks::Circle>{};
}

void HaloPanel::paint_marks(QPainter& painter, const ImageView& view) const {
    if (suspended()) {
        // The view shows another window's preview, in its own coordinates.
        return;
    }
    const HaloMarks shown = marks();
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (masked_->isChecked() && current()) {
        // Every pixel the measurement left out, as a tint in the colour of problems.
        QColor tint = problem_colour();
        tint.setAlpha(110);
        const QRectF seen(view.image_point_at(QPointF(0.0, 0.0)),
                          view.image_point_at(QPointF(view.width(), view.height())));
        painter.setPen(Qt::NoPen);
        painter.setBrush(tint);
        for (const HaloRun& run : star_findings()->masked) {
            const QRectF pixels(static_cast<double>(run.x_begin), static_cast<double>(run.y),
                                static_cast<double>(run.x_end - run.x_begin), 1.0);
            if (pixels.intersects(seen)) {
                painter.drawRect(QRectF(view.widget_point_of(pixels.topLeft()),
                                        view.widget_point_of(pixels.bottomRight())));
            }
        }
    }
    for (const HaloMarks::Circle& circle : circles_on(shown, view)) {
        QPainterPath path;
        path.addEllipse(circle.centre, circle.radius, circle.radius);
        switch (circle.kind) {
        case HaloMarks::Kind::search:
        case HaloMarks::Kind::background:
            stroke(painter, path, QColor(Qt::white), true);
            break;
        case HaloMarks::Kind::core:
            stroke(painter, path, QColor(Qt::white), false);
            break;
        case HaloMarks::Kind::reach:
            stroke(painter, path, accent_colour(), false);
            break;
        case HaloMarks::Kind::source:
            stroke(painter, path, problem_colour(), false);
            break;
        case HaloMarks::Kind::disc_search:
            stroke(painter, path, QColor(Qt::white), true);
            break;
        case HaloMarks::Kind::disc:
            stroke(painter, path, accent_colour(), true);
            break;
        case HaloMarks::Kind::other:
            stroke(painter, path, accent_colour(), true);
            break;
        }
    }
    for (const auto& [inner, outer] : shown.spokes) {
        QPainterPath path;
        path.moveTo(view.widget_point_of(inner));
        path.lineTo(view.widget_point_of(outer));
        stroke(painter, path, problem_colour(), false);
    }
    for (const QPointF& other : shown.others) {
        stroke(painter, cross_path(view.widget_point_of(other), cross_arm * 0.7), QColor(Qt::white),
               false);
    }
    if (shown.given) {
        stroke(painter, cross_path(view.widget_point_of(*shown.given), cross_arm),
               QColor(Qt::white), false);
    }
    if (shown.star) {
        stroke(painter, cross_path(view.widget_point_of(*shown.star), cross_arm), QColor(Qt::white),
               false);
    }
    if (shown.halo) {
        stroke(painter, cross_path(view.widget_point_of(*shown.halo), cross_arm * 0.7),
               accent_colour(), false);
    }
    if (shown.disc) {
        stroke(painter, cross_path(view.widget_point_of(*shown.disc), cross_arm * 0.5),
               accent_colour(), false);
    }
}

QStringList HaloPanel::message_texts() { return {finding_text(), found_text(88, 88)}; }

std::vector<std::pair<QWidget*, QString>> HaloPanel::helped_parts() const {
    return {
        {pick_, tr("Pick on Image: then a click on the star in the target image sets its position "
                   "(Star x and Star y for the first star of the list). Until a measurement shows "
                   "the centre found, the image shows the "
                   "position with the circle the process looks for the star in. Esc or the "
                   "button again stop picking; other clicks on the image stay the image's, and "
                   "Space held pans.")},
        {add_, tr("Add on Image: then each click on a star in the target image adds it to the "
                  "list of stars, whose halos are removed in one step, each measured with the "
                  "models of the others taken out. Esc or the button again stop adding.")},
        {find_, tr("Find Stars: proposes the brightest stars with a halo worth removing and adds "
                   "those not in the list yet. Remove takes out a star whose halo should stay.")},
        {stars_, tr("Stars: the stars whose halos are removed, Star x and Star y first; the one "
                    "chosen is the one the profile, the line below it and the full marks on the "
                    "image show, and the one Pick on Image moves.")},
        {remove_, tr("Remove: takes the chosen star out of the list; where it is the first, the "
                     "second takes its place.")},
        {pick_disc_, tr("Pick on Image for the disc, with Reflection disc on: then a click on "
                        "the middle of the reflection disc sets Disc x and Disc y, about which "
                        "the process looks for it within Disc bound. Esc or the button again "
                        "stop picking.")},
        {channel_, tr("Profile: one channel with its own fit, or all channels together: with "
                      "Shared the rings of the summed channels, from which the shape is "
                      "measured, with its fit; with Independent the sums of the channels' "
                      "values.")},
        {masked_, tr("Show masked pixels: tints on the image every pixel the measurement left "
                     "out: the sources and spokes, the clipped pixels and what lies around "
                     "them.")},
        {plot_, tr("The profile of the latest measurement, of the Preview or of Apply: the "
                   "brightness above the background against the distance from the centre, on "
                   "logarithmic axes. Grey when the settings or the image changed since; the "
                   "line below reads the ring under the pointer.")},
    };
}

} // namespace starbench::app
