// SPDX-License-Identifier: GPL-3.0-or-later

#include "continuum_panel.h"

#include "file_io.h"
#include "form_layout.h"
#include "style.h"

#include <starbench/continuum.h>

#include <QLabel>
#include <QPainter>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <string>
#include <vector>

namespace starbench::app {

namespace {

QString fixed(double value, int decimals) { return QString::number(value, 'f', decimals); }

QString significant(double value, int digits) { return QString::number(value, 'g', digits); }

void set_text_colour(QLabel& label, const QColor& colour) {
    QPalette colours = label.palette();
    colours.setColor(QPalette::WindowText, colour);
    label.setPalette(colours);
}

QLabel* text_label(QWidget* parent, const char* name) {
    auto* label = new QLabel(parent);
    label->setObjectName(QString::fromLatin1(name));
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

/// Whether the part keeps its room in the layout while it is hidden.
void retain_room(QWidget& part, bool retain) {
    QSizePolicy policy = part.sizePolicy();
    policy.setRetainSizeWhenHidden(retain);
    part.setSizePolicy(policy);
}

/// A star of the fit as the plot draws it.
struct PlotPoint {
    double continuum = 0.0;
    double narrowband = 0.0;
    bool used = false;
};

std::vector<PlotPoint> points_of(const ContinuumSubtraction& findings) {
    std::vector<PlotPoint> points;
    for (const ContinuumStar& star : findings.report.stars) {
        if ((star.fate == ContinuumStarFate::used || star.fate == ContinuumStarFate::rejected) &&
            star.fitted > 0.0 && star.narrowband > 0.0 && std::isfinite(star.fitted) &&
            std::isfinite(star.narrowband)) {
            points.push_back(PlotPoint{.continuum = std::log10(star.fitted),
                                       .narrowband = std::log10(star.narrowband),
                                       .used = star.fate == ContinuumStarFate::used});
        }
    }
    return points;
}

} // namespace

QString continuum_summary(const ContinuumSubtraction& findings) {
    const ContinuumReport& report = findings.report;
    QStringList lines;
    for (const ContinuumCandidate& candidate : report.candidates) {
        const QString label = to_qstring(continuum_candidate_label(candidate));
        if (candidate.weight > 0.0) {
            lines << ContinuumPanel::tr("%1: weight %2 ± %3, %4 % of the stars' continuum")
                         .arg(label, significant(candidate.weight, 5),
                              significant(candidate.weight_error, 2),
                              fixed(100.0 * candidate.share, 1));
        } else {
            lines << ContinuumPanel::tr("%1: weight 0, it does not help and is not subtracted")
                         .arg(label);
        }
    }
    const std::size_t left_out = report.faint + report.saturated + report.blended + report.edge +
                                 report.not_found + report.not_positive;
    lines << ContinuumPanel::tr("Stars: %1 used, %2 rejected by the fit, %3 left out (%4 faint, "
                                "%5 saturated, %6 blended, %7 at the edge, %8 not found)")
                 .arg(report.used)
                 .arg(report.rejected)
                 .arg(left_out)
                 .arg(report.faint)
                 .arg(report.saturated)
                 .arg(report.blended)
                 .arg(report.edge)
                 .arg(report.not_found + report.not_positive);
    if (std::isfinite(report.scatter)) {
        lines << ContinuumPanel::tr("Scatter around the fit: %1 % (%2 % beyond the measurement "
                                    "errors)")
                     .arg(fixed(100.0 * report.scatter, 1),
                          fixed(100.0 * report.intrinsic_scatter, 1));
    }
    for (std::size_t r = 0; r < report.alignment.size(); ++r) {
        const ContinuumAlignment& alignment = report.alignment[r];
        QString line = ContinuumPanel::tr("%1: %2 stars matched, shift %3, %4 px, stars %5 px "
                                          "against %6 px")
                           .arg(to_qstring(alignment.image))
                           .arg(alignment.matched)
                           .arg(fixed(alignment.shift_x, 2), fixed(alignment.shift_y, 2),
                                fixed(alignment.fwhm, 2), fixed(report.narrowband_fwhm, 2));
        if (r < findings.blur.size() && findings.blur[r] > 0.0) {
            line += ContinuumPanel::tr(", blurred by %1 px").arg(fixed(findings.blur[r], 2));
        }
        lines << line;
    }
    if (findings.narrowband_blur > 0.0) {
        lines << ContinuumPanel::tr("Narrowband image blurred by %1 px to match the star sizes")
                     .arg(fixed(findings.narrowband_blur, 2));
    }
    if (findings.line_share > 0.0) {
        lines << ContinuumPanel::tr("Share of the line in the subtracted continuum: %1")
                     .arg(fixed(findings.line_share, 4));
    }
    return lines.join(QLatin1Char('\n'));
}

// --- The plot -----------------------------------------------------------------------------------

ContinuumFitPlot::ContinuumFitPlot(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("continuum_fit_plot"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setToolTip(tr("The flux of the stars in the narrowband image (up) against the continuum that "
                  "the weights give them from the continuum images (across), on logarithmic "
                  "axes. The fit puts them on the dashed line; stars above it shine in the line "
                  "themselves. Hollow: stars the fit rejected."));
}

void ContinuumFitPlot::set_findings(std::shared_ptr<const ContinuumSubtraction> findings) {
    findings_ = std::move(findings);
    update();
}

std::size_t ContinuumFitPlot::points() const {
    return findings_ == nullptr ? 0 : points_of(*findings_).size();
}

QSize ContinuumFitPlot::sizeHint() const {
    const int line = fontMetrics().height();
    return {line * 18, line * 11};
}

QSize ContinuumFitPlot::minimumSizeHint() const {
    const int line = fontMetrics().height();
    return {line * 12, line * 11};
}

void ContinuumFitPlot::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const int line = fontMetrics().height();
    const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    painter.setPen(border_colour());
    painter.setBrush(field_colour());
    painter.drawRect(frame);
    if (findings_ == nullptr) {
        return;
    }
    const std::vector<PlotPoint> points = points_of(*findings_);
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (const PlotPoint& point : points) {
        low = std::min({low, point.continuum, point.narrowband});
        high = std::max({high, point.continuum, point.narrowband});
    }
    if (!(low <= high)) {
        return;
    }
    // The same range on both axes, so that the line of equality runs at 45 degrees; a little
    // room around the points.
    const double room = std::max(0.05, (high - low) * 0.06);
    low -= room;
    high += room;
    const QRectF area = frame.adjusted(line * 0.6, line * 1.6, -line * 0.6, -line * 1.4);
    const auto place = [&](double continuum, double narrowband) {
        return QPointF(area.left() + (continuum - low) / (high - low) * area.width(),
                       area.bottom() - (narrowband - low) / (high - low) * area.height());
    };

    painter.setPen(secondary_text_colour());
    painter.drawText(QRectF(area.left(), area.bottom() + line * 0.2, area.width(), line),
                     Qt::AlignHCenter | Qt::AlignTop, tr("fitted continuum"));
    painter.drawText(QRectF(area.left(), frame.top() + line * 0.2, area.width(), line),
                     Qt::AlignRight | Qt::AlignTop, tr("narrowband flux"));

    painter.save();
    painter.setClipRect(area.adjusted(-line * 0.3, -line * 0.3, line * 0.3, line * 0.3));
    painter.setPen(QPen(secondary_text_colour(), 1.0, Qt::DashLine));
    painter.drawLine(place(low, low), place(high, high));
    const QColor ink = accent_colour();
    const qreal radius = std::max(2.0, line * 0.18);
    for (const PlotPoint& point : points) {
        painter.setPen(QPen(point.used ? ink : problem_colour(), 1.0));
        painter.setBrush(point.used ? QBrush(ink) : QBrush(Qt::NoBrush));
        painter.drawEllipse(place(point.continuum, point.narrowband), radius, radius);
    }
    painter.restore();
}

// --- The panel ----------------------------------------------------------------------------------

ContinuumPanel::ContinuumPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("continuum_panel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    note_ = text_label(this, "continuum_note");
    note_->setText(tr("No live preview: Apply measures the stars and reads the continuum "
                      "images."));
    set_text_colour(*note_, secondary_text_colour());
    layout->addWidget(note_);
    summary_ = text_label(this, "continuum_summary");
    layout->addWidget(summary_);
    cautions_ = text_label(this, "continuum_cautions");
    set_text_colour(*cautions_, problem_colour());
    layout->addWidget(cautions_);
    plot_ = new ContinuumFitPlot(this);
    layout->addWidget(plot_);
    // No findings were shown yet, so they keep no room (clear_findings).
    for (QWidget* part : std::initializer_list<QWidget*>{summary_, cautions_, plot_}) {
        part->hide();
    }
    clear_findings();
}

void ContinuumPanel::show_findings(const std::any& findings) {
    const auto* found = std::any_cast<std::shared_ptr<const ContinuumSubtraction>>(&findings);
    if (found == nullptr || *found == nullptr) {
        drop_findings();
        return;
    }
    // The room the findings take is theirs again: hidden cautions keep none.
    for (QWidget* part : std::initializer_list<QWidget*>{summary_, cautions_, plot_}) {
        retain_room(*part, false);
    }
    summary_->setText(continuum_summary(**found));
    summary_->show();
    QStringList cautions;
    for (const std::string& caution : (*found)->report.cautions) {
        // The engine's sentences are English, as its messages are.
        cautions << to_qstring(caution);
    }
    cautions_->setText(cautions.join(QLatin1Char('\n')));
    cautions_->setVisible(!cautions.isEmpty());
    plot_->set_findings(*found);
    plot_->show();
    emit size_changed();
    emit findings_shown(summary_);
}

void ContinuumPanel::clear_findings() {
    // Findings shown before keep their room while the next run goes on, so that the window does
    // not shrink and move its buttons under the pointer when Apply starts the run.
    bool shown = false;
    for (QWidget* part : std::initializer_list<QWidget*>{summary_, cautions_, plot_}) {
        // Hidden already, it keeps what room it has: Apply to several images clears for each.
        if (!part->isHidden()) {
            retain_room(*part, true);
            shown = true;
        }
    }
    // Hidden with their texts, whose height is the room they keep.
    summary_->hide();
    cautions_->hide();
    plot_->set_findings(nullptr);
    plot_->hide();
    emit size_changed();
    if (shown) {
        emit findings_cleared();
    }
}

void ContinuumPanel::drop_findings() {
    clear_findings();
    // The run has ended without findings: nothing comes into the room of the last ones.
    for (QWidget* part : std::initializer_list<QWidget*>{summary_, cautions_, plot_}) {
        retain_room(*part, false);
    }
    emit size_changed();
}

const std::shared_ptr<const ContinuumSubtraction>& ContinuumPanel::findings() const {
    return plot_->findings();
}

} // namespace starbench::app
