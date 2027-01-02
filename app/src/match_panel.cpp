// SPDX-License-Identifier: GPL-3.0-or-later

#include "match_panel.h"

#include "file_io.h"
#include "form_layout.h"
#include "style.h"

#include <starbench/field_matching.h>

#include <QHeaderView>
#include <QLabel>
#include <QScrollBar>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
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

QTableWidgetItem* cell(const QString& text, bool number) {
    auto* item = new QTableWidgetItem(text);
    item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
    if (number) {
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    return item;
}

/// Values of the channels, one after the other.
QString channels_text(const std::vector<QString>& values) {
    QStringList list;
    for (const QString& value : values) {
        list << value;
    }
    return list.join(QStringLiteral(", "));
}

/// The largest absolute value of the channels.
double largest(const std::vector<double>& values) {
    double result = 0.0;
    for (const double value : values) {
        if (std::isfinite(value)) {
            result = std::max(result, std::abs(value));
        }
    }
    return result;
}

} // namespace

QString match_summary(const MatchReport& report) {
    QStringList lines;
    double before = 0.0;
    double after = 0.0;
    const MatchedOverlap* worst = nullptr;
    QStringList disagreeing;
    for (const MatchedOverlap& overlap : report.overlaps) {
        before = std::max(before, largest(overlap.step_before));
        const double step = largest(overlap.step_after);
        if (worst == nullptr || step > largest(worst->step_after)) {
            worst = &overlap;
        }
        after = std::max(after, step);
        if (overlap.disagrees) {
            disagreeing << MatchPanel::tr("%1 and %2")
                               .arg(to_qstring(report.fields[overlap.first].name),
                                    to_qstring(report.fields[overlap.second].name));
        }
    }
    if (worst != nullptr) {
        lines << MatchPanel::tr("%n overlap(s): steps up to %1 times the noise before, %2 after "
                                "(largest between %3 and %4)",
                                nullptr, static_cast<int>(report.overlaps.size()))
                     .arg(fixed(before, 2), fixed(after, 2),
                          to_qstring(report.fields[worst->first].name),
                          to_qstring(report.fields[worst->second].name));
    }
    if (!disagreeing.isEmpty()) {
        lines << MatchPanel::tr("The fields disagree in: %1")
                     .arg(disagreeing.join(QStringLiteral("; ")));
    }
    return lines.join(QLatin1Char('\n'));
}

MatchPanel::MatchPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("match_panel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    note_ = text_label(this, "match_note");
    note_->setText(tr("No live preview: Apply reads every field and solves them together; the "
                      "console holds the full report."));
    set_text_colour(*note_, secondary_text_colour());
    layout->addWidget(note_);
    const QStringList titles{tr("Field"),  tr("Gain"),      tr("Error %"),     tr("Stars"),
                             tr("Offset"), tr("Held at 0"), tr("Noise after"), tr("Misfit")};
    table_ = new QTableWidget(0, static_cast<int>(titles.size()), this);
    table_->setObjectName(QStringLiteral("match_fields_table"));
    table_->setHorizontalHeaderLabels(titles);
    table_->verticalHeader()->setVisible(false);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    // Tab goes on to the buttons, the arrow keys through the rows.
    table_->setTabKeyNavigation(false);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->setToolTip(
        tr("Per field: the gain of each channel and its error (held: the stars of its overlaps "
           "do not pin it, and it stays 1), the stars that measured it, the offset of its "
           "background, the slopes held at 0 for want of overlaps on both sides, its noise after "
           "the correction, and how badly it fits its neighbours (about 1 where the model "
           "fits)."));
    layout->addWidget(table_);
    summary_ = text_label(this, "match_summary");
    layout->addWidget(summary_);
    cautions_ = text_label(this, "match_cautions");
    set_text_colour(*cautions_, problem_colour());
    layout->addWidget(cautions_);
    // No findings were shown yet, so they keep no room (clear_findings).
    for (QWidget* part : std::initializer_list<QWidget*>{table_, summary_, cautions_}) {
        part->hide();
    }
    clear_findings();
}

void MatchPanel::show_findings(const std::any& findings) {
    const auto* found = std::any_cast<std::shared_ptr<const MatchReport>>(&findings);
    if (found == nullptr || *found == nullptr) {
        drop_findings();
        return;
    }
    findings_ = *found;
    for (QWidget* part : std::initializer_list<QWidget*>{table_, summary_, cautions_}) {
        retain_room(*part, false);
    }
    const MatchReport& report = **found;
    table_->setRowCount(static_cast<int>(report.fields.size()));
    for (std::size_t row = 0; row < report.fields.size(); ++row) {
        const MatchedField& field = report.fields[row];
        std::vector<QString> gains;
        std::vector<QString> errors;
        std::vector<QString> stars;
        std::vector<QString> offsets;
        std::vector<QString> noise;
        for (std::size_t c = 0; c < field.gain.size(); ++c) {
            gains.push_back(fixed(field.gain[c], 4));
            errors.push_back(field.reference      ? tr("reference")
                             : field.gain_held[c] ? tr("held")
                                                  : fixed(100.0 * field.gain_error[c], 2));
            stars.push_back(QString::number(field.stars[c]));
            offsets.push_back(significant(field.background[c][0], 3));
            noise.push_back(significant(field.corrected_noise[c], 3));
        }
        const QString held = field.slope_x_held && field.slope_y_held ? tr("slopes x, y")
                             : field.slope_x_held                     ? tr("slope x")
                             : field.slope_y_held                     ? tr("slope y")
                                                                      : QString();
        const int r = static_cast<int>(row);
        table_->setItem(r, 0, cell(to_qstring(field.name), false));
        table_->setItem(r, 1, cell(channels_text(gains), true));
        table_->setItem(r, 2, cell(channels_text(errors), true));
        table_->setItem(r, 3, cell(channels_text(stars), true));
        table_->setItem(r, 4, cell(channels_text(offsets), true));
        table_->setItem(r, 5, cell(held, false));
        table_->setItem(r, 6, cell(channels_text(noise), true));
        auto* misfit = cell(fixed(field.misfit, 2), true);
        if (field.fits_no_neighbour) {
            misfit->setForeground(problem_colour());
        }
        table_->setItem(r, 7, misfit);
    }
    // Every row in view: the table is as tall as its rows, up to a dozen of them, with room for
    // the scroll bar that columns wider than the window bring.
    const int rows = std::min(static_cast<int>(report.fields.size()), 12);
    table_->setFixedHeight(table_->horizontalHeader()->sizeHint().height() +
                           rows * table_->verticalHeader()->defaultSectionSize() +
                           table_->horizontalScrollBar()->sizeHint().height() +
                           2 * table_->frameWidth());
    table_->show();
    summary_->setText(match_summary(report));
    summary_->setVisible(!summary_->text().isEmpty());
    QStringList cautions;
    for (const std::string& caution : report.cautions) {
        // The engine's sentences are English, as its messages are.
        cautions << to_qstring(caution);
    }
    cautions_->setText(cautions.join(QLatin1Char('\n')));
    cautions_->setVisible(!cautions.isEmpty());
    emit size_changed();
    emit findings_shown(this);
}

void MatchPanel::clear_findings() {
    // Findings shown before keep their room while the next run goes on, so that the window does
    // not shrink and move its buttons under the pointer when Apply starts the run.
    bool shown = false;
    for (QWidget* part : std::initializer_list<QWidget*>{table_, summary_, cautions_}) {
        // Hidden already, it keeps what room it has: Apply to several images clears for each.
        if (!part->isHidden()) {
            retain_room(*part, true);
            shown = true;
        }
    }
    findings_.reset();
    table_->setRowCount(0);
    table_->hide();
    // Hidden with their texts, whose height is the room they keep.
    summary_->hide();
    cautions_->hide();
    emit size_changed();
    if (shown) {
        emit findings_cleared();
    }
}

void MatchPanel::drop_findings() {
    clear_findings();
    // The run has ended without findings: nothing comes into the room of the last ones.
    for (QWidget* part : std::initializer_list<QWidget*>{table_, summary_, cautions_}) {
        retain_room(*part, false);
    }
    emit size_changed();
}

} // namespace starbench::app
