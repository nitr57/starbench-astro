// SPDX-License-Identifier: GPL-3.0-or-later

// The editor of the stretches that map every sample through one curve: the histogram of the
// image the process acts on (histogram_plot.h) with the transfer curve over it, handles on its
// lower edge for the parameters that are brightness values, the histogram of the result below it,
// and, for a stretch with black and white points, how many samples they clip.
//
// Which processes have such an editor, and how their parameters map to handles, is one table in
// stretch_editor.cpp, keyed by the process's identifier; the engine's declarations know nothing
// of it. The parameter form (parameter_form.h) puts the editor above the rows of the parameters,
// which stay: it passes every change of the parameters to show_parameters and takes the edits
// the editor reports (edited) into the rows, so that both ways go through the same values.
//
// The histogram of the image has the bins of FloatBins over 0 to 1, each a 4096th of its
// brightness wide, fine enough for the peak of the sky background of a linear image, which may be
// narrower than a 50000th of the range. The first view of an image shows its sky background:
// from ten widths of the middle half of its samples (the interquartile range, over all channels,
// leaving out samples at 0) below their median to twenty above it, or the whole range where that
// reaches over half of it. The histogram of the result is computed from those bins through the
// curve (transferred_histogram), not from the image, so that it follows the handles at once; it is
// the histogram of the stretched image to within the spread of the samples inside one input bin.
//
// A selection made from a range of values (brightness_selection, Range Selection) has an editor
// of the same kind: its histogram is that of the values its limits apply to, as Select by and
// Measured on choose them (starbench/selection_curve.h, computed on a worker thread and again
// when those two change), shown over the whole range from 0 to 1, with the weights of the
// selection as the curve, handles for the lower and the upper limit, and below it the histogram
// of the weights before the blur. Its Pointer marks the value of the pixel under the pointer.
//
// Only the handles of parameters that the current values use are shown (the black point of the
// hyperbolic stretch with its linear curve, its protections and symmetry point with the others).
// A click on the plot away from the handles sets the parameter the table names for a click, the
// symmetry point (or the black point of the linear curve), to the brightness clicked; a drag pans
// as before. Points set by a handle, a click or "Peak" are rounded to the decimals of their
// parameter (seven for the points of both stretches) and to nothing coarser.
//
// Histogram Stretch and Generalised Hyperbolic Stretch have a stretch for all channels and one for
// each of red, green and blue (StretchTarget, starbench/stretch_curve.h), whose parameters end in
// _red, _green and _blue. The editor edits one target at a time, as the curve editor edits the
// targets of Curves: a row of text buttons below the plots chooses it (RGB, R, G, B; one exclusive
// group, Tab reaches it, the arrow keys move along it and choose), a target whose stretch is
// changed is underlined, and "Reset Stretch" and "Reset All Stretches" set the stretch of the
// target, or of every target, back to its defaults. The handles, the curve, the clipping, a click
// and "Peak" are those of the target edited: the editor gives the binding the parameters with the
// target's values in the places of those of all channels (target_values) and turns its edits back
// into the target's identifiers. The form shows the rows of the target edited and hides those of
// the others (row_shown). The stretches of the other targets that are changed are drawn pale behind
// the curve, a single channel in its colour; the histogram of a single channel's target draws
// that channel strongly and the others faintly. The histogram is that of the target's input, as
// the stretches before it in the step's order leave the image (the single channels before all
// channels, the reverse with the inverse of the hyperbolic stretch), computed as the curve editor
// computes the input of a target of Curves (at most chain_pixels of the image), and the pointer's
// marker goes through the same stretches; the histogram of the result goes through the rest of
// the step, channel by channel. On an image of fewer than three channels the buttons of the single
// channels are disabled, with the reason in their tooltips, and a line below them says which
// stretches are kept but not applied, as the process applies none of them there. With Each channel
// by itself (channels_apart, the earlier way of giving Histogram Stretch's channels their own
// points) they are disabled as well, and the row of that switch is shown only while it is on.
//
// The arcsinh stretch has the black point as its handle and draws its curve on each channel, the
// curve its colour mode applies to the brightness. It can find its black point and strength from
// the image (starbench::arcsinh_stretch_settings, on a worker thread): "Black point" and
// "Strength" fill in what they find and switch their settings to given values, so that the user
// sees the numbers and can change them; while a setting is to be found from the image when the
// process runs, the editor finds it as well, draws the curve with it and says what it found.

#pragma once

#include "histogram_plot.h"
#include "small_widgets.h"

#include <starbench/balanced_stretch.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/stretch_curve.h>

#include <QString>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QAction;
class QButtonGroup;
class QLabel;
class QToolButton;

namespace starbench::app {

/// A value for a parameter, as the editor sets it: a number, or for a choice the identifier of
/// an option (option not empty; value is then not used).
struct StretchEdit {
    std::string parameter;
    double value;
    std::string option = {};

    friend bool operator==(const StretchEdit&, const StretchEdit&) = default;
};

class StretchEditor : public QWidget {
    Q_OBJECT

  public:
    /// Bins of the histogram of the result, of equal width over 0 to 1.
    static constexpr std::size_t result_bins = 1024;

    /// The table entry of a process: how its parameters map to the handles, and its curve.
    struct Binding;

    /// Where a curve clips: samples at or below black become black, those at or above white (if
    /// there is a white point) white.
    struct ClipPoints {
        double black;
        std::optional<double> white;
    };

    /// Whether the window of the process has a fine adjustment (fine_adjustment.h) as well.
    [[nodiscard]] static bool has_fine_adjustment(std::string_view process);

    /// Whether the process has an editor of this kind.
    [[nodiscard]] static bool has_editor(std::string_view process);
    /// The editor for the process, or null if it has none. Its object name is
    /// "<identifier>_stretch".
    [[nodiscard]] static StretchEditor* create(const ProcessDeclaration& declaration,
                                               QWidget* parent = nullptr);
    ~StretchEditor() override;

    StretchEditor(const StretchEditor&) = delete;
    StretchEditor& operator=(const StretchEditor&) = delete;
    StretchEditor(StretchEditor&&) = delete;
    StretchEditor& operator=(StretchEditor&&) = delete;

    /// The parameters to show: the handles, the curve, the result and the clipping follow them.
    void show_parameters(const ParameterSet& parameters);
    [[nodiscard]] const ParameterSet& parameters() const noexcept { return parameters_; }

    /// The image whose histogram is shown, or null; computed on a worker thread. composite: it is
    /// what an adjustment layer receives (ExecutionContext::composite), of which Balanced Stretch
    /// leaves one with a sky at or above white as it is.
    void set_image(std::shared_ptr<const Image> image, bool composite = false);
    [[nodiscard]] bool histogram_pending() const noexcept {
        return measuring_ || deriving_ || worker_->pending();
    }
    [[nodiscard]] const std::shared_ptr<const SampleHistogram>& histogram() const noexcept {
        return worker_->histogram();
    }

    /// The samples of the pixel under the pointer in the image window, or nothing; marked while
    /// "Pointer" is on. The editor of a selection marks instead the value at the pixel, if it is
    /// given and the values are computed.
    void set_pointer_samples(std::optional<std::vector<float>> samples,
                             std::optional<std::pair<std::size_t, std::size_t>> pixel = {});
    [[nodiscard]] bool marker_on() const;
    void set_marker_on(bool on);

    /// Samples at or below the black point and at or above the white point, over all channels,
    /// from the histogram (the bin that holds a point counts with the part of it beyond the
    /// point); nothing for a curve without these points or without a histogram. A curve that
    /// clips only to black has no white point and counts 0 to white.
    struct Clipping {
        double black = 0.0;
        double white = 0.0;
        double total = 0.0;
        bool white_point = true;
    };
    [[nodiscard]] std::optional<Clipping> clipping() const;

    /// The brightness of the highest peak of the histogram (summed over the channels, leaving
    /// out the first and last bin, which hold clipped samples), or nothing without a histogram.
    [[nodiscard]] std::optional<double> peak() const;

    /// The value kept between the neighbours of the parameter's handle, as a drag keeps it, if the
    /// parameter has a handle that is shown; otherwise the value itself.
    [[nodiscard]] double within_neighbours(const std::string& parameter, double value) const;

    /// Whether the process has a stretch for each colour channel as well (StretchTarget).
    [[nodiscard]] bool has_targets() const noexcept { return !target_names_.empty(); }
    /// The target being edited: all channels at first.
    [[nodiscard]] StretchTarget target() const noexcept { return target_; }
    /// Edits another target, as its button does.
    void set_target(StretchTarget target);
    /// Whether the target can be edited: all channels always, a single channel unless the image
    /// has fewer than three channels or Each channel by itself is on.
    [[nodiscard]] bool target_enabled(StretchTarget target) const;
    /// Whether the stretch of the target is changed: for a single channel, whether the process
    /// applies one to it; for all channels, whether a parameter differs from its default.
    [[nodiscard]] bool stretch_changed(StretchTarget target) const;
    /// The target whose stretch the parameter belongs to, or nothing for another parameter.
    [[nodiscard]] std::optional<StretchTarget> target_of(std::string_view parameter) const;
    /// The identifier of all channels' parameter for the target being edited, such as
    /// "black_point_red" for "black_point" while red is edited; other identifiers as they are.
    [[nodiscard]] std::string target_parameter(std::string_view parameter) const;
    /// The identifier of all channels' parameter of a target's parameter, such as "black_point"
    /// for "black_point_red"; other identifiers as they are.
    [[nodiscard]] std::string all_channels_parameter(std::string_view parameter) const;
    /// The parameters with the values of the target in the places of those of all channels.
    [[nodiscard]] ParameterSet target_values(StretchTarget target) const;
    /// Whether the editor decides whether the form shows the row of the parameter (the
    /// parameters of the targets and Each channel by itself), and whether it shows it: the rows
    /// of the target being edited, and the switch while it is on.
    [[nodiscard]] bool decides_row(std::string_view parameter) const;
    [[nodiscard]] bool row_shown(std::string_view parameter) const;

    /// The explanations of the parts, shown in their tooltips.
    [[nodiscard]] std::vector<std::pair<QWidget*, QString>> help_texts() const;

    // The parts, for tests.
    [[nodiscard]] HistogramPlot* plot() const noexcept { return plot_; }
    [[nodiscard]] HistogramPlot* result_plot() const noexcept { return result_; }
    [[nodiscard]] QToolButton* whole_button() const noexcept { return whole_; }
    [[nodiscard]] QToolButton* logarithmic_button() const noexcept { return logarithmic_; }
    [[nodiscard]] QToolButton* marker_button() const noexcept { return marker_button_; }
    /// "Peak" (the symmetry point at the histogram's peak); null where the stretch has none.
    [[nodiscard]] QToolButton* peak_button() const noexcept { return peak_; }
    [[nodiscard]] QLabel* range_label() const noexcept { return range_; }
    [[nodiscard]] QLabel* clipping_label() const noexcept { return clipping_label_; }
    /// "Black point" and "Strength", which find them from the image, and the line that says
    /// what was found; null where the stretch finds nothing.
    [[nodiscard]] QToolButton* find_black_point_button() const noexcept { return find_black_; }
    [[nodiscard]] QToolButton* find_strength_button() const noexcept { return find_strength_; }
    [[nodiscard]] QLabel* found_label() const noexcept { return found_label_; }
    /// The button of a target; Reset, whose click sets the stretch of the target chosen back and
    /// whose menu holds Reset Stretch, which does the same, and Reset All Stretches; and the line
    /// about the stretches kept but not applied; null where the process has no targets.
    [[nodiscard]] QToolButton* target_button(StretchTarget target) const;
    [[nodiscard]] QToolButton* reset_button() const noexcept { return reset_target_; }
    [[nodiscard]] QAction* reset_target_action() const noexcept { return reset_one_; }
    [[nodiscard]] QAction* reset_all_action() const noexcept { return reset_all_; }
    [[nodiscard]] QLabel* kept_note() const noexcept { return kept_note_; }
    /// Whether settings are being found from the image.
    [[nodiscard]] bool finding() const noexcept { return finding_; }
    /// The settings found from the image for the current parameters, where they find any.
    [[nodiscard]] const std::optional<ArcsinhSettings>& found() const noexcept { return found_; }

  signals:
    /// The user set parameters with the handles, a click or the buttons.
    void edited(const std::vector<StretchEdit>& edits);
    /// The editor wants another height: the line of the clipping came or went.
    void layout_changed();
    /// The pointer came onto a handle (its explanation) or left it (empty text).
    void help_requested(const QString& text);
    /// Another target is edited: the form shows its rows.
    void target_changed();

  private:
    StretchEditor(const ProcessDeclaration& declaration, const Binding& binding, QWidget* parent);

    void histogram_ready();
    /// Balanced Stretch measures the image once for all settings.
    void measure_balance();
    void update_curve();
    /// Asks for the histogram of the image, through the values of a selection if the binding
    /// has them.
    void request_histogram();
    /// Marks the pointer's samples, or the value at its pixel.
    void update_marker();
    void handle_moved(std::size_t index, double value);
    /// The value rounded to the decimals of the parameter; a value that rounding would put back
    /// to the one before moves one step from it instead.
    [[nodiscard]] double rounded(const std::string& parameter, double value, double before) const;
    void update_handles();
    void update_result();
    void update_texts();
    void fit_view();
    void take_peak();
    /// Sets the point to the value, rounded, keeping the protections of the hyperbolic stretch
    /// on either side of its symmetry point.
    void set_point(const std::string& parameter, double value);
    void plot_clicked(double value);
    /// Whether the parameter is used with the current values; true for one not declared.
    [[nodiscard]] bool used(const char* parameter) const;
    /// The parameters whose curve is drawn: the current ones, with the settings found from the
    /// image in place of those to be found.
    [[nodiscard]] ParameterSet drawn_parameters() const;
    /// What the found settings depend on: the parameters that choose and find them.
    [[nodiscard]] ParameterSet finding_key(const ParameterSet& parameters) const;
    /// Finds the settings for the current parameters where they are to be found from the image
    /// and were not found for them yet.
    void update_found();
    /// Finds the settings for the parameters asked on a worker thread; with fill, emits them as
    /// edits (given values), otherwise keeps them as found().
    void find(const ParameterSet& asked, bool fill);
    void update_find_controls();
    /// Shows the text in the line of the settings found, which is hidden while it is empty.
    void show_found_text(const QString& text);
    /// The row of the buttons of the targets, below the plots.
    void build_target_row();
    /// Shows the state of the targets: the checked button, underlines, enabled buttons, their
    /// tooltips, the pale curves, the emphasis of the histogram and the note; edits all channels
    /// where the target edited cannot be edited.
    void update_targets();
    /// The edits that set the stretch of the target back to its defaults.
    [[nodiscard]] std::vector<StretchEdit> reset_edits(StretchTarget target) const;
    /// The edits of the binding (for all channels' identifiers) for the target being edited.
    [[nodiscard]] std::vector<StretchEdit> for_target(std::vector<StretchEdit> edits) const;
    /// The parameters with the stretches of the target's pass of the step at their defaults, as
    /// the stretches before the target leave the image, or nothing where none of those changes
    /// the image (the target edited is in the first pass, or the earlier pass is the identity).
    [[nodiscard]] std::optional<ParameterSet> earlier_stretches() const;
    /// The values of the curve through the stretches from the input of the target being edited
    /// to the end of the step, for each channel of an image of the given number.
    [[nodiscard]] std::vector<std::vector<double>> rest_of_step(std::span<const double> xs,
                                                                std::size_t channels) const;
    /// Asks for the histogram of the input of the target being edited.
    void request_input();
    /// The channel of a single channel's target, or nothing.
    [[nodiscard]] static std::optional<std::size_t> channel_of(StretchTarget target);
    /// The number of channels of the image, 3 without one.
    [[nodiscard]] std::size_t image_channels() const;

    const ProcessDeclaration& declaration_;
    const Binding& binding_;
    ParameterSet parameters_;
    std::optional<BalancedStretchMeasurement> balance_;
    /// See set_image.
    bool composite_ = false;
    /// Whether the image stays as it is; there is no balance_ then.
    bool left_as_it_is_ = false;
    std::shared_ptr<std::atomic<bool>> balance_cancel_;
    std::function<std::vector<double>(std::span<const double>)> curve_;
    std::optional<ClipPoints> points_;
    HistogramWorker* worker_;
    HistogramPlot* plot_;
    HistogramPlot* result_;
    QToolButton* whole_;
    QToolButton* logarithmic_;
    QToolButton* marker_button_;
    QToolButton* peak_ = nullptr;
    ElidedLabel* range_;
    SteadyText* clipping_label_;
    /// The handles shown, as indices into the binding's handles, in the order of the plot's.
    std::vector<std::size_t> shown_;
    /// The range shown before "Whole range" was switched on.
    std::pair<double, double> zoomed_{0.0, 1.0};
    /// Whether the view was fitted to the current image's histogram, or changed by the user.
    bool view_settled_ = false;
    std::optional<std::vector<float>> pointer_samples_;
    std::optional<std::pair<std::size_t, std::size_t>> pointer_pixel_;
    /// The image the process acts on, and for a selection its values with the key of the
    /// parameters they were computed for, and whether they are being computed.
    std::shared_ptr<const Image> image_;
    std::shared_ptr<const Image> values_;
    std::string values_key_;
    std::uint64_t values_generation_ = 0;
    bool measuring_ = false;
    QToolButton* find_black_ = nullptr;
    QToolButton* find_strength_ = nullptr;
    SteadyText* found_label_ = nullptr;
    std::optional<ArcsinhSettings> found_;
    /// finding_key of the parameters found_ was found for, or of those being found.
    std::optional<ParameterSet> found_key_;
    std::uint64_t find_generation_ = 0;
    bool finding_ = false;
    /// Whether the search under way fills in what it finds (a button).
    bool filling_ = false;
    /// The parameters of all channels that each target has (stretch_target_parameters); empty
    /// for a process without targets.
    std::vector<std::string> target_names_;
    StretchTarget target_ = StretchTarget::all;
    QWidget* target_row_ = nullptr;
    QButtonGroup* target_group_ = nullptr;
    std::vector<QToolButton*> target_buttons_;
    QToolButton* reset_target_ = nullptr;
    QAction* reset_one_ = nullptr;
    QAction* reset_all_ = nullptr;
    SteadyText* kept_note_ = nullptr;
    /// The earlier stretches the histogram of the input was asked with, and whether it is being
    /// derived.
    std::optional<ParameterSet> input_chain_;
    std::uint64_t input_generation_ = 0;
    bool deriving_ = false;
};

} // namespace starbench::app
