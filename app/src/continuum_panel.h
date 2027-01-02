// SPDX-License-Identifier: GPL-3.0-or-later

// The part of the process window of Continuum Subtraction below its settings
// (process_window.h): what the latest run measured from the stars.
//
// The process has no live preview: it reads other images, as Linear Fit does, and a run measures
// the stars, which takes too long for every change of a setting. After a run that applied, the
// panel shows the measurement (ContinuumSubtraction, starbench/continuum.h): the
// weight of every candidate with its error and its share of the stars' continuum, the stars used,
// rejected and left out with the reasons, the scatter around the fit, the alignment and star
// size of each continuum image, and the cautions; and a plot of the narrowband flux of the stars
// against the continuum the weights give them, on logarithmic axes, with the line of equality
// that the fit puts them on. The window's message line says why a run failed; the panel then
// shows nothing of an earlier run. The plot is a plot of its own rather than the colour
// calibration's (ColourFitPlot): that one draws two colours with the kinds of catalogue stars,
// this one fluxes; both are drawn in the same way.

#pragma once

#include <QString>
#include <QWidget>

#include <any>
#include <cstddef>
#include <memory>

class QLabel;

namespace starbench {
struct ContinuumSubtraction;
} // namespace starbench

namespace starbench::app {

/// The narrowband flux of the stars (up) against the continuum the fitted weights give them
/// (across), both on logarithmic axes, with the line of equality; stars the fit rejected are
/// drawn hollow.
class ContinuumFitPlot : public QWidget {
    Q_OBJECT

  public:
    explicit ContinuumFitPlot(QWidget* parent = nullptr);

    /// The measurement to show; null for none.
    void set_findings(std::shared_ptr<const ContinuumSubtraction> findings);
    [[nodiscard]] const std::shared_ptr<const ContinuumSubtraction>& findings() const noexcept {
        return findings_;
    }
    /// The stars drawn, used and rejected.
    [[nodiscard]] std::size_t points() const;

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

  protected:
    void paintEvent(QPaintEvent* event) override;

  private:
    std::shared_ptr<const ContinuumSubtraction> findings_;
};

class ContinuumPanel : public QWidget {
    Q_OBJECT

  public:
    explicit ContinuumPanel(QWidget* parent = nullptr);

    /// What a run found (ExecutionContext::findings, StepResult::findings); anything else, or
    /// nothing, hides the result.
    void show_findings(const std::any& findings);
    /// Hides the findings and keeps their room, for those of the run that starts.
    void clear_findings();
    [[nodiscard]] const std::shared_ptr<const ContinuumSubtraction>& findings() const;

    [[nodiscard]] QLabel* note() const noexcept { return note_; }
    [[nodiscard]] QLabel* summary() const noexcept { return summary_; }
    [[nodiscard]] QLabel* cautions() const noexcept { return cautions_; }
    [[nodiscard]] ContinuumFitPlot* plot() const noexcept { return plot_; }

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

    QLabel* note_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* cautions_ = nullptr;
    ContinuumFitPlot* plot_ = nullptr;
};

/// What the measurement found, for the user, one line each: the weights with their errors and
/// shares, the stars, the scatter, the alignment and star size of each continuum image.
[[nodiscard]] QString continuum_summary(const ContinuumSubtraction& findings);

} // namespace starbench::app
