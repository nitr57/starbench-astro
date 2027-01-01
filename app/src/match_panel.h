// SPDX-License-Identifier: GPL-3.0-or-later

// The part of the process window of Match Fields below its settings (process_window.h): what the
// latest run found (MatchReport, starbench/field_matching.h).
//
// The process has no live preview: it reads every field and solves them together, which takes
// too long for every change of a setting. After a run that applied, the panel shows a table
// with a row per field: its gain per channel with its error (or "held" where the stars did not
// pin it), the stars that measured it, its offset, the slopes held at 0, its noise after the
// correction and its misfit; below it the steps of the overlaps before and after, the worst of
// them, the overlaps that disagree, and the cautions. Apply to All Fields shows the report once:
// every step gives the same. The console holds the full report. The panel stands below the settings
// in their scroll area (ParameterForm::set_trailing_part), so that the message, the target line and
// the buttons stay in sight however many fields there are.

#pragma once

#include <QString>
#include <QWidget>

#include <any>
#include <memory>

class QLabel;
class QTableWidget;

namespace starbench {
struct MatchReport;
} // namespace starbench

namespace starbench::app {

class MatchPanel : public QWidget {
    Q_OBJECT

  public:
    explicit MatchPanel(QWidget* parent = nullptr);

    /// What a run found (ExecutionContext::findings, StepResult::findings); anything else, or
    /// nothing, hides the result.
    void show_findings(const std::any& findings);
    /// Hides the findings and keeps their room, for those of the run that starts.
    void clear_findings();
    [[nodiscard]] const std::shared_ptr<const MatchReport>& findings() const noexcept {
        return findings_;
    }

    [[nodiscard]] QLabel* note() const noexcept { return note_; }
    [[nodiscard]] QTableWidget* table() const noexcept { return table_; }
    [[nodiscard]] QLabel* summary() const noexcept { return summary_; }
    [[nodiscard]] QLabel* cautions() const noexcept { return cautions_; }

  signals:
    /// The panel shows more or less: the window may need another height.
    void size_changed();
    /// New findings are shown, from this widget on, after size_changed.
    void findings_shown(QWidget* from);
    /// Findings that were shown are not any more, and leave their room empty.
    void findings_cleared();

  private:
    /// Hides the findings and the room they had.
    void drop_findings();

    std::shared_ptr<const MatchReport> findings_;
    QLabel* note_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* cautions_ = nullptr;
};

/// The overlaps for the user: the steps before and after in units of the noise (the largest of
/// the channels, the largest of the overlaps), and the overlaps that disagree.
[[nodiscard]] QString match_summary(const MatchReport& report);

} // namespace starbench::app
