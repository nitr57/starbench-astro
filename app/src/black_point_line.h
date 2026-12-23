// SPDX-License-Identifier: GPL-3.0-or-later

// The row "Clipped to black" below Shadow clipping in the window of Statistical Stretch: what the
// black points of the window's settings clip on the target image before Apply, measured as the
// process measures (starbench::statistical_stretch_clipping): how many of the samples above 0 lie
// at or below the black point, which the stretch makes black, and their share, written as the
// clipping line of the stretch editors writes it, "1234 (0.031 %)". "nothing" where a black
// point clips no sample; with the channels each on their own one count and share per channel
// ("R: 12 (0.00031 %) · G: ..."), in the luminance mode one for the linked stretch and one for the
// luminance, which counts pixels. A share above 0 never reads as 0: it has two significant digits
// and at least two decimals.
//
// What is measured. The target layer's pixels or its selected mask (Document::target).
// With All layers the composite serves as a common reference for the individual layers. A
// window bound to an adjustment layer measures what the layer's process receives
// (Document::adjustment_input, obtained by LayerInput), not the image, which holds the layer's
// own stretch. "no image" without a target, and a dash where the process would refuse the image
// (no sample above 0, a sky at or above 1), where a layer receives nothing, or where it leaves
// what it receives as it is (a sky at or above 1), with the reason in the tooltip.
//
// Threads. The measurement runs on a thread of the global pool, one at a time. The line measures
// again when the image changes (another target, a step, undo or redo; for a bound window another
// input) or when a setting the black points depend on changes (Shadow clipping, Channels), not
// for the others. A change while a measurement runs cancels it (its cancellation flag), and when
// it has stopped the latest state is measured; a result of a cancelled measurement is never
// shown. While it measures, or while the image to measure is obtained (set_waiting), the figures
// shown are dimmed. A hidden line measures nothing and catches up when it is shown.
//
// The figures are in the font of one width, in a place of fixed height that holds the longest
// figures it can show (three channels each with a count of nine digits and a share of 1 in 100
// million) at the width the window gives it, on as many lines as they need there, so that the
// window keeps its size; a text that does not fit is cut, and whole in the tooltip.

#pragma once

#include "background.h"
#include "steady_text.h"

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/stretch_curve.h>

#include <QString>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace starbench::app {

class ParameterForm;

class BlackPointLine : public SteadyText {
    Q_OBJECT

  public:
    /// Measures what the black points of the parameters clip on the image and calls done with
    /// it, on the GUI thread, later; the work stops early once cancel is set. The default
    /// measures on the global pool. Tests replace it to decide when each measurement ends. done
    /// must not be called after the line is gone.
    using Computation =
        std::function<void(std::shared_ptr<const Image> image, ParameterSet parameters,
                           std::shared_ptr<std::atomic<bool>> cancel,
                           std::function<void(Outcome<BlackPointClipping>)> done)>;

    /// The line for the form of statistical_stretch.
    explicit BlackPointLine(ParameterForm& form, QWidget* parent = nullptr);
    ~BlackPointLine() override;

    BlackPointLine(const BlackPointLine&) = delete;
    BlackPointLine& operator=(const BlackPointLine&) = delete;
    BlackPointLine(BlackPointLine&&) = delete;
    BlackPointLine& operator=(BlackPointLine&&) = delete;

    /// The image to measure; null for none. composite: it is what an adjustment layer receives
    /// (ExecutionContext::composite).
    void set_image(std::shared_ptr<const Image> image, bool composite = false);
    /// Measures nothing and shows a dash, with the reason in the tooltip (for a window bound to
    /// an adjustment layer that receives nothing); set_image ends it.
    void set_unmeasured(const QString& reason);
    /// The image to measure is being obtained, and set_image or set_unmeasured follows: until
    /// then the figures shown stay, dimmed ("measuring" where none are shown). If set_image
    /// then gives the image measured, they are current again without a new measurement.
    void set_waiting();
    void set_computation(Computation computation);

    /// Whether a measurement runs.
    [[nodiscard]] bool measuring() const noexcept { return running_; }
    /// What the figures shown say; nothing while none are shown (no image, a refusal, a picture
    /// that a layer leaves as it is).
    [[nodiscard]] const std::optional<BlackPointClipping>& clipping() const noexcept {
        return shown_;
    }

    /// The explanation of the row, for its tooltip.
    [[nodiscard]] static QString help_text();
    /// The label of the row.
    [[nodiscard]] static QString label_text();
    /// The figures for what the black points clip, as the line shows them.
    [[nodiscard]] static QString figures(const BlackPointClipping& clipping);
    /// What one black point clips: "nothing", or the count and the share, "1234 (0.031 %)".
    [[nodiscard]] static QString clip_text(const BlackPointClip& clip);
    /// A share from 0 to 1 in percent, as the figures give it: two significant digits, at least
    /// two decimals, so that a share above 0 never reads as 0.
    [[nodiscard]] static QString percent(double share);

  protected:
    void showEvent(QShowEvent* event) override;

  private:
    /// Measures the current state, unless it is the one measured or measuring.
    void follow();
    /// Starts measuring the current state.
    void start();
    /// A measurement of the state of the generation has ended.
    void finished(std::uint64_t generation, const Outcome<BlackPointClipping>& outcome);
    /// The settings the black points depend on.
    [[nodiscard]] std::string key() const;
    /// Shows the text of the line's state, dimmed unless current (and always while waiting).
    void show_figures(const QString& text, bool current);
    /// Ends set_waiting: where nothing is measured now, the state's text is current again.
    void end_waiting();

    ParameterForm& form_;
    std::shared_ptr<const Image> image_;
    /// See set_image.
    bool composite_ = false;
    /// See set_unmeasured; empty otherwise.
    QString unmeasured_;
    Computation computation_;
    /// The flag of the running measurement.
    std::shared_ptr<std::atomic<bool>> cancel_;
    bool running_ = false;
    /// The image and settings of the figures shown or being measured, and their generation,
    /// which counts the changes of the state; a result of an older one is not shown.
    std::shared_ptr<const Image> measured_image_;
    std::string measured_key_;
    std::uint64_t generation_ = 0;
    std::optional<BlackPointClipping> shown_;
    /// The text of the state, as show_figures was last given it.
    QString state_text_;
    /// See set_waiting.
    bool waiting_ = false;
};

} // namespace starbench::app
