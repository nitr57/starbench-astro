// SPDX-License-Identifier: GPL-3.0-or-later

// The editor of a point list parameter (PointListParameter): the points and the curve through
// them in a plot, two number fields for the exact coordinates of the selected point, the
// declaration's examples as presets, a reset to the default, and, behind the curve, the histogram
// of the target image and, on request, a marker at the samples of the pixel under the pointer in
// the image window.
//
// Everything comes from the declaration: the ranges of x and y, the fewest and most points, the
// decimals, the examples, and how the points are joined (PointListParameter::curve). Where a
// choice of the process chooses the curve (PointListParameter::curve_choice), the form that holds
// the editor sets the chosen curve (CurveEditor::set_curve). The curve drawn, also in the
// pictures of the examples, is computed by the engine (starbench/point_curve.h), by the same code
// the process uses, so that it is the curve the process applies; nothing of it is computed here.
// Where a choice says what x stands for (PointListParameter::input_choice, the Acts on of
// Curves), the form sets the chosen input (CurveEditor::set_input): the histogram, the marker,
// the name of the axis and the tooltips of the points and fields then show that quantity (the
// red channel, the luminance, L* / 100, C* / 200, a* or b*, the hue or saturation of HSV), as
// the engine computes it from the target
// (point_input_image, point_inputs); a single colour channel is drawn in its colour. For the
// hue and the CIE axes a* and b* a strip of the colours along both axes helps to read them, and
// the middle of a* and b*, their grey, is marked.
//
// Interaction with the plot:
// - a click on the curve area adds a point there and a drag moves it; a click on a point selects
//   it and a drag moves it; Escape during a drag puts the point back;
// - a double click on a point, or Delete, removes it (not below the fewest points);
// - with the keyboard (Tab to the plot): the arrow keys move the selected point by a hundredth of
//   the range, with Shift by the smallest step the decimals show; Ctrl with Left or Right, Home
//   and End select another point; Insert adds a point on the curve halfway to the next one.
// Every x stays strictly between the x of its neighbours and within its range; points placed with
// the pointer or the keys are rounded to the declared decimals, values set from outside are kept
// exactly.
//
// The editor reports every change of the points (changed); while a point is dragged, changes are
// reported at most every drag_report_interval, and the last one when the drag ends.
//
// Several point lists that are the curves of one process, one per target (PointListParameter::
// stage, the twelve curves of Curves), share one editor: it edits one of them at a time, chosen
// by a row of text buttons below the plot in three groups, each under a small heading (the
// channels RGB, R, G and B; the brightness, Luminance and L*; the colour, a*, b*, c*, c*%, H
// and S).
// The buttons are one exclusive group: Tab reaches them, the arrow keys move along the row and
// choose, as in the program's other rows of buttons. A short text names each button; its tooltip
// and accessible name give the target in full ("Lightness (CIE L*), keep colour"). A target whose
// curve is not the default, the straight line, is underlined. The plot draws the changed curves
// of the other targets pale behind the one being edited (in their channel's colour for R, G and
// B), so that all of them stay in sight; each keeps its points when another is chosen. The
// histogram behind the curve shows the input of the target being edited as the curves of earlier
// targets in the process's order leave the image (the image itself where none of them is
// changed): what the curve will act on. For a large image that chain is computed on every k-th
// pixel in each direction, at most about four million pixels, which the process, being
// pointwise, gives exactly at those pixels; the pointer's marker goes through the same curves.
// "Reset Curve" sets the curve being edited back to the straight line, "Reset All Curves" every
// curve. The row wraps where the window is narrow, a group at a time, rather than widening it.
// On an image without the channels a target needs (single channels: three or more; colour:
// three), its button is disabled with the reason in its tooltip; its curve is kept and shown,
// but not applied (applied_value gives the straight line), and a line below the buttons says so
// while such a curve is changed.
//
// Where the process limits its curves to a range of values (PointListParameter::range, the Range
// of Curves), the range is shown on the horizontal axis: two small handles in a band below the
// plot, at the lower and the upper limit, and while the range limits anything the plot dimmed
// where the weight of the range (starbench/tone_range.h, computed by the engine) is below 1,
// fading along the soft edges, with the limits marked and the value the range reads named in the
// lower left corner. A drag of a handle moves its limit (never past the other one), with Shift
// it sets the softness instead (the distance from the limit to the pointer, beyond the limit);
// Escape during the drag puts the range back. The editor reports the new range (range_edited)
// as it reports points while they are dragged; the parameter form puts it into its rows, which
// hold the number fields of the range and give the keyboard access. "Reset Range" (back to the
// whole range, the softness and the value kept) and "Show Range" (asks the window to show where
// the range acts, range_view_changed) form a row of their own (range_row), which the form puts
// in the section of the range, below its rows; they can be used while the range limits.

#pragma once

#include "histogram_plot.h"

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>
#include <starbench/tone_range.h>

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QButtonGroup;
class QDoubleSpinBox;
class QLabel;
class QToolButton;

namespace starbench::app {

class ClippingBar;
class ImageSession;

/// The points of a point list parameter while they are edited, kept within the rules of the
/// declaration: x strictly increasing, every coordinate within its range, the number of points
/// within its limits.
class PointListEditing {
  public:
    explicit PointListEditing(const PointListParameter& kind);

    [[nodiscard]] const PointListParameter& kind() const noexcept { return kind_; }
    /// Joins the points with this curve instead of the declaration's (kind().curve is then it).
    void set_curve(PointCurve curve) noexcept { kind_.curve = curve; }
    /// Edits the points of another list of the same ranges and decimals: its declaration, with
    /// the curve kept, and its points; no point is selected.
    void set_kind(const PointListParameter& kind, const PointList& points);
    [[nodiscard]] const std::vector<Point>& points() const noexcept { return points_; }
    [[nodiscard]] PointList value() const { return PointList(points_); }
    /// Sets the points exactly as given (a valid value of the parameter); no point is selected.
    void set(const PointList& points);

    [[nodiscard]] std::optional<std::size_t> selected() const noexcept { return selected_; }
    void select(std::optional<std::size_t> index);

    /// The smallest step of a coordinate: one unit of the last decimal shown.
    [[nodiscard]] double resolution() const noexcept { return resolution_; }
    /// A coordinate rounded to the decimals shown.
    [[nodiscard]] double rounded(double value) const;

    [[nodiscard]] bool can_add() const noexcept { return points_.size() < kind_.maximum_count; }
    [[nodiscard]] bool can_remove() const noexcept { return points_.size() > kind_.minimum_count; }

    /// The range x of the point may take: within the range of x and at least one resolution
    /// from its neighbours, rounded inwards to the decimals; empty if the neighbours are too
    /// close for that.
    [[nodiscard]] std::optional<std::pair<double, double>> x_range(std::size_t index) const;

    /// Adds a point at the position, rounded to the decimals and kept within the ranges, and
    /// selects it. Refused (nothing) with the most points already, or where no x is left between
    /// the neighbours.
    std::optional<std::size_t> add(Point point);
    /// Moves the point towards the position: x within x_range (unchanged if that is empty), y
    /// within its range. With round, both are rounded to the decimals first. Returns whether the
    /// point changed.
    bool move(std::size_t index, Point to, bool round = true);
    /// Removes the point; refused (false) at the fewest points. The selection moves to the point
    /// before it.
    bool remove(std::size_t index);

  private:
    /// The x a point between the two may take (either may be null: no neighbour on that side).
    [[nodiscard]] std::optional<std::pair<double, double>> range_between(const Point* before,
                                                                         const Point* after) const;

    PointListParameter kind_;
    std::vector<Point> points_;
    std::optional<std::size_t> selected_;
    double resolution_;
    double scale_;
};

/// The plot of the curve editor: points, curve, histogram and pointer marker.
class CurvePlot : public QWidget {
    Q_OBJECT

  public:
    CurvePlot(PointListEditing& editing, QWidget* parent = nullptr);

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

    /// The rectangle of the plot area, in widget coordinates.
    [[nodiscard]] QRectF plot_rect() const;
    /// A point of the parameter in widget coordinates, and back.
    [[nodiscard]] QPointF to_widget(Point point) const;
    [[nodiscard]] Point from_widget(QPointF position) const;

    /// The curve as it is drawn: the values the engine computes at the x of every column of the
    /// plot area (and at the edges), as pairs (x, curve(x)).
    [[nodiscard]] std::vector<Point> curve_samples() const;

    void set_output(const SampleHistogram* histogram, std::optional<std::size_t> channel);
    [[nodiscard]] bool has_output() const { return !output_.empty(); }

    /// The histogram behind the curve. A histogram of one channel that stands for one channel of
    /// a colour image (channel) is drawn in that channel's colour.
    void set_histogram(std::shared_ptr<const SampleHistogram> histogram,
                       std::optional<std::size_t> channel = std::nullopt);
    /// The name of what x stands for, drawn on the axis and used in the tooltip of a point;
    /// empty for the samples of every channel, which need none.
    void set_axis_name(const QString& name);
    [[nodiscard]] const QString& axis_name() const noexcept { return axis_name_; }
    /// The strip of colours drawn along both axes for what x stands for (the hues, a* from green
    /// to red, b* from blue to yellow), and for a* and b* the marked middle, their grey; nothing
    /// for the other inputs. The colours are the engine's (point_input_colours).
    void set_axis_strip(PointInput input);
    [[nodiscard]] const std::vector<QColor>& axis_strip() const noexcept { return strip_; }
    [[nodiscard]] bool neutral_middle() const noexcept { return neutral_middle_; }
    /// Colours of the strip along an axis, and its thickness in pixels.
    static constexpr std::size_t strip_steps = 96;
    static constexpr double strip_thickness = 5.0;
    /// The tooltip of the point at the position, or an empty text where there is none.
    [[nodiscard]] QString point_tooltip(QPointF position) const;
    /// The number of columns the histogram is drawn in.
    static constexpr std::size_t histogram_columns = 256;
    /// The counts of the columns drawn, per channel; empty without a histogram.
    [[nodiscard]] const std::vector<std::vector<double>>& columns() const noexcept {
        return columns_;
    }
    /// Whether the counts of the histogram are drawn on a logarithmic scale; linear at first.
    void set_logarithmic(bool logarithmic);
    [[nodiscard]] bool logarithmic() const noexcept { return logarithmic_; }
    [[nodiscard]] const std::shared_ptr<const SampleHistogram>& histogram() const noexcept {
        return histogram_;
    }
    /// The samples (one per channel) to mark, or nothing.
    void set_marker(std::optional<std::vector<float>> samples);
    [[nodiscard]] const std::optional<std::vector<float>>& marker() const noexcept {
        return marker_;
    }

    /// Whether a point is being dragged.
    [[nodiscard]] bool dragging() const noexcept { return drag_.has_value(); }

    /// A curve of another target drawn pale behind the one being edited: its points, and the
    /// channel whose colour it takes, if it is one.
    struct OtherCurve {
        PointList points;
        std::optional<std::size_t> channel;
    };
    void set_other_curves(std::vector<OtherCurve> curves);
    [[nodiscard]] const std::vector<OtherCurve>& other_curves() const noexcept { return others_; }
    /// The colour a pale curve is drawn in.
    [[nodiscard]] static QColor other_curve_colour(std::optional<std::size_t> channel);

    /// The range shown on the horizontal axis, with its handles; nothing for none. decimals is
    /// the number of decimals a handle rounds a limit to.
    void set_range(std::optional<ToneRange> range, int decimals = 3);
    [[nodiscard]] const std::optional<ToneRange>& range() const noexcept { return range_; }
    /// The name of the value the range reads, drawn while the range limits.
    void set_range_source(const QString& name);
    [[nodiscard]] const QString& range_source() const noexcept { return range_source_; }
    /// The height of the band below the plot area that holds the handles of a range.
    static constexpr double handle_band = 9.0;
    /// A handle of the range.
    enum class RangeHandle { lower, upper };
    /// The handle at the position, or nothing.
    [[nodiscard]] std::optional<RangeHandle> handle_at(QPointF position) const;
    /// The position of the tip of a handle, in widget coordinates.
    [[nodiscard]] QPointF handle_tip(RangeHandle handle) const;
    /// The tooltip of the handle at the position, or an empty text.
    [[nodiscard]] QString handle_tooltip(QPointF position) const;
    /// The weights of the range at the columns of the plot area, as the dimming draws them;
    /// empty without a range or while it limits nothing.
    [[nodiscard]] std::vector<double> range_weights() const;
    /// Whether a handle is being dragged.
    [[nodiscard]] bool dragging_range() const noexcept { return range_drag_.has_value(); }

  signals:
    /// The points changed.
    void points_changed();
    /// A handle changed the range.
    void range_moved();
    /// A drag of a handle ended.
    void range_drag_finished();
    /// A drag of a point ended.
    void drag_finished();
    /// The selection changed.
    void selection_changed();
    /// Something the user tried was refused; the text says why.
    void refused(const QString& reason);

  protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

  private:
    struct Drag {
        std::size_t index;
        Point start;
        bool moved = false;
    };
    struct RangeDrag {
        RangeHandle handle;
        ToneRange start;
        bool softness;
    };

    /// The point within reach of the position, the nearest one, or nothing.
    [[nodiscard]] std::optional<std::size_t> point_at(QPointF position) const;
    void refuse_removal();
    void refuse_addition();
    void draw_histogram(QPainter& painter, const QRectF& area) const;
    void draw_marker(QPainter& painter, const QRectF& area) const;
    void draw_strips(QPainter& painter, const QRectF& area) const;
    void draw_other_curves(QPainter& painter, const QRectF& area) const;
    void draw_range(QPainter& painter, const QRectF& area) const;
    void draw_handles(QPainter& painter, const QRectF& area) const;
    /// Moves the dragged handle to the position.
    void drag_range(QPointF position, bool softness);

    PointListEditing& editing_;
    std::vector<OtherCurve> others_;
    std::shared_ptr<const SampleHistogram> histogram_;
    std::vector<std::vector<double>> columns_;
    std::vector<std::vector<double>> output_;
    QString axis_name_;
    std::vector<QColor> strip_;
    bool neutral_middle_ = false;
    bool logarithmic_ = false;
    std::optional<std::vector<float>> marker_;
    std::optional<Drag> drag_;
    std::optional<ToneRange> range_;
    double range_scale_ = 1000.0;
    QString range_source_;
    std::optional<RangeDrag> range_drag_;
};

class MaskBrushTool;

class CurveEditor : public QWidget {
    Q_OBJECT

  public:
    /// The longest time between two reports of changes while a point is dragged.
    static constexpr std::chrono::milliseconds drag_report_interval{60};
    /// Bins of the histogram.
    static constexpr std::size_t histogram_bins = 256;

    /// An editor of the parameter; its object name is the parameter's identifier.
    CurveEditor(const ParameterDeclaration& parameter, QWidget* parent = nullptr);
    /// An editor of the curves of several targets, point lists of the process that follow each
    /// other with a stage (PointListParameter::stage), from the first; its object name is that
    /// of the first, its parts are named after it, and its buttons "<identifier>_target" after
    /// each list.
    CurveEditor(const ProcessDeclaration& process, std::vector<const ParameterDeclaration*> lists,
                QWidget* parent = nullptr);
    ~CurveEditor() override;

    CurveEditor(const CurveEditor&) = delete;
    CurveEditor& operator=(const CurveEditor&) = delete;
    CurveEditor(CurveEditor&&) = delete;
    CurveEditor& operator=(CurveEditor&&) = delete;

    /// Follow the preview of the process window that owns this editor.
    void follow_preview(ImageSession* session, QObject* owner);

    /// The points of the curve being edited.
    [[nodiscard]] PointList value() const { return editing_.value(); }
    /// Sets the points of the curve being edited exactly; reports no change.
    void set_value(const PointList& points);

    /// The targets: one for an editor of one list.
    [[nodiscard]] std::size_t target_count() const noexcept { return lists_.size(); }
    [[nodiscard]] const ParameterDeclaration& target_parameter(std::size_t target) const {
        return *lists_[target];
    }
    /// The target being edited.
    [[nodiscard]] std::size_t target() const noexcept { return current_; }
    /// Edits another target, as its button does; reports no change.
    void set_target(std::size_t target);
    /// The points of a target as the editor keeps them, also those of a disabled target.
    [[nodiscard]] PointList target_value(std::size_t target) const;
    /// The points of a target as the process gets them: the straight line, the default, for a
    /// target the image cannot take (target_enabled), else target_value.
    [[nodiscard]] PointList applied_value(std::size_t target) const;
    /// Sets the points of a target exactly; reports no change.
    void set_target_value(std::size_t target, const PointList& points);
    /// Whether the curve of the target differs from its default.
    [[nodiscard]] bool target_changed(std::size_t target) const;
    /// Whether the image takes the target: false for a single channel on an image of fewer than
    /// three channels and for a target of colour on one of other than three; true without an
    /// image.
    [[nodiscard]] bool target_enabled(std::size_t target) const;
    /// For settings that give the curve of another target in the first list (the option of the
    /// choice that says what its x stands for, PointListParameter::input_choice, acts_on of
    /// Curves): moves the first list's points to the target whose input is that of the option,
    /// gives the first list its default and edits that target. Reports no change.
    void move_first_to(const std::string& option);

    /// How the points are joined: the declaration's curve until set_curve.
    [[nodiscard]] PointCurve curve() const noexcept { return editing_.kind().curve; }
    /// Joins the points with this curve, as a choice of the process says, and draws the curve
    /// and the pictures of the examples again; reports no change, since the points stay.
    void set_curve(PointCurve curve);

    /// What x stands for: the declaration's input until set_input.
    [[nodiscard]] PointInput input() const noexcept { return input_; }
    /// Shows the histogram, the marker, the axis name and the tooltips of this input, as a
    /// choice of the process says; the histogram is computed again on a worker thread.
    void set_input(PointInput input);

    /// The image whose histogram is drawn behind the curve, or null for none. The histogram is
    /// computed on a worker thread when the image differs from the last one.
    void set_image(std::shared_ptr<const Image> image);
    /// The samples of the pixel under the pointer in the image window, one per channel, or
    /// nothing; marked in the plot while "Pointer" is on.
    void set_pointer_samples(std::optional<std::vector<float>> samples);
    /// Whether the marker is asked for ("Pointer").
    [[nodiscard]] bool marker_on() const;
    void set_marker_on(bool on);

    /// Shows the range the values of the process give (PointListParameter::range of the first
    /// list): its handles, the dimming and the buttons of the range; nothing for a list without
    /// a range.
    void show_range(const ParameterSet& values);
    /// Whether the editor shows a range (its list has one).
    [[nodiscard]] bool has_range() const noexcept { return range_names_.has_value(); }
    /// Whether "Show Range" is on for a range or a painted mask.
    [[nodiscard]] bool range_shown() const;
    /// Whether "Show Range" is offered: not where the window cannot show the range (the window
    /// of an adjustment layer). Offered at first.
    void set_range_view_available(bool available);

    /// Whether a histogram computation is running.
    [[nodiscard]] bool histogram_pending() const noexcept {
        return deriving_ || histogram_->pending();
    }

    // The parts, for tests and for their explanations.
    [[nodiscard]] PointListEditing& editing() noexcept { return editing_; }
    [[nodiscard]] CurvePlot* plot() const noexcept { return plot_; }
    [[nodiscard]] QDoubleSpinBox* x_box() const noexcept { return x_box_; }
    [[nodiscard]] QDoubleSpinBox* y_box() const noexcept { return y_box_; }
    [[nodiscard]] QToolButton* examples_button() const noexcept { return examples_; }
    [[nodiscard]] QToolButton* reset_button() const noexcept { return reset_; }
    /// "Reset All Curves", or null for an editor of one list.
    [[nodiscard]] QToolButton* reset_all_button() const noexcept { return reset_all_; }
    /// The button of a target, or null for an editor of one list.
    [[nodiscard]] QToolButton* target_button(std::size_t target) const;
    /// The headings of the groups of buttons, in their order; empty for an editor of one list.
    [[nodiscard]] const std::vector<QLabel*>& group_headings() const noexcept { return headings_; }
    /// The widget of the row of buttons, or null.
    [[nodiscard]] QWidget* target_row() const noexcept { return target_row_; }
    /// The line that says which curves are kept but not applied, or null.
    [[nodiscard]] QLabel* note() const noexcept { return note_; }
    [[nodiscard]] QToolButton* marker_button() const noexcept { return marker_button_; }
    [[nodiscard]] QToolButton* logarithmic_button() const noexcept { return logarithmic_; }
    /// "Reset Range" and "Show Range", or null without a range.
    [[nodiscard]] QToolButton* reset_range_button() const noexcept { return reset_range_; }
    [[nodiscard]] QToolButton* show_range_button() const noexcept { return show_range_; }
    /// Present for a process that declares manual corrections to the range.
    [[nodiscard]] MaskBrushTool* mask_brush() const noexcept { return mask_brush_; }
    /// Range controls, hidden until placed by the form. Null without a range.
    [[nodiscard]] QWidget* range_row() const noexcept { return range_row_; }

  signals:
    /// The points changed by the user.
    void changed();
    /// The user set this range with a handle or Reset Range.
    void range_edited(const starbench::ToneRange& range);
    /// "Show Range" was switched, or stopped showing since the range limits nothing.
    void range_view_changed();
    /// Something the user tried was refused; the text says why.
    void refused(const QString& reason);

  private:
    /// The parts both editors have.
    void build(const QString& identifier);
    /// The row of buttons of the targets, below the plot.
    void build_target_row(const QString& identifier);
    /// Shows the targets' state: the checked button, underlines, enabled buttons, their tooltips,
    /// the pale curves and the note.
    void update_targets();
    /// Rebuilds the menu of examples for the list being edited.
    void update_examples();
    /// The image the histogram and the marker see for the target being edited, and the samples
    /// of the pointer: as the curves of the targets before it leave them.
    [[nodiscard]] std::optional<ParameterSet> earlier_curves() const;
    void points_changed();
    /// Reports a change that was not reported yet.
    void flush_report();
    void update_fields();
    void field_edited(bool x);
    void apply_example(const PointList& points);
    void update_marker();
    /// Computes the histogram of the input of the image (request it again after a change of
    /// either).
    void request_histogram();
    void update_output();
    /// Requests it again where the curves before the one being edited changed.
    void refresh_chain();
    /// The texts that name the input: the axis name and the tooltips of the fields.
    void update_input_texts();
    /// The channel of a colour image the input stands for, if it is one, for its colour.
    [[nodiscard]] std::optional<std::size_t> input_channel(std::size_t channels) const;
    /// Draws the pictures of the examples in their menu with the present curve.
    void update_example_pictures();
    /// Makes the buttons of the range, in the row.
    void build_range_buttons(const QString& identifier);
    /// Shows the buttons of the range while it limits.
    void update_range_buttons();

    const ProcessDeclaration* process_ = nullptr;
    /// The lists of the targets, one for an editor of one list, and their points; the points of
    /// the target being edited are those of editing_.
    std::vector<const ParameterDeclaration*> lists_;
    std::vector<PointList> values_;
    std::size_t current_ = 0;
    PointListEditing editing_;
    CurvePlot* plot_;
    ClippingBar* warnings_ = nullptr;
    QLabel* clipping_ = nullptr;
    QObject* preview_owner_ = nullptr;
    std::uint64_t output_generation_ = 0;
    QDoubleSpinBox* x_box_;
    QDoubleSpinBox* y_box_;
    QToolButton* examples_;
    QToolButton* reset_;
    QToolButton* marker_button_;
    QToolButton* logarithmic_;
    QToolButton* reset_all_ = nullptr;
    QWidget* target_row_ = nullptr;
    QButtonGroup* target_group_ = nullptr;
    std::vector<QToolButton*> target_buttons_;
    std::vector<QLabel*> headings_;
    QLabel* note_ = nullptr;
    /// The channels of the image, or nothing without one.
    std::optional<std::size_t> image_channels_;
    /// The curves before the target being edited that the histogram was computed with.
    std::optional<ParameterSet> histogram_chain_;
    QTimer report_timer_;
    bool report_pending_ = false;
    HistogramWorker* histogram_;
    std::optional<std::vector<float>> pointer_samples_;
    PointInput input_;
    std::shared_ptr<const Image> image_;
    /// The channel the image given to the histogram worker stands for (input_channel).
    std::optional<std::size_t> histogram_channel_;
    std::uint64_t input_generation_ = 0;
    bool deriving_ = false;
    /// The parameters of the range, if the lists have one.
    std::optional<PointRange> range_names_;
    QWidget* range_row_ = nullptr;
    MaskBrushTool* mask_brush_ = nullptr;
    QToolButton* reset_range_ = nullptr;
    QToolButton* show_range_ = nullptr;
    bool range_view_available_ = true;
    bool range_pending_ = false;
};

/// A small picture of the curve through the points, for menus: size × size pixels.
[[nodiscard]] QPixmap curve_picture(const PointListParameter& kind, const PointList& points,
                                    int size, const QColor& colour);

} // namespace starbench::app
