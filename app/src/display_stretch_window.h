// SPDX-License-Identifier: GPL-3.0-or-later

// The window Display Stretch: the display stretch of the active image window (display_stretch.h)
// to look at and to adjust, floating above the main window as a process window does
// (floating_process_window.h). It is a way of looking, not a step: nothing it does changes a
// sample or adds to the history, except Apply to the Image.
//
// Where it is listed. The tool panel and the Process menu list it as a command in the group
// Stretch (process_catalogue.cpp), View › Adjust Display Stretch opens it, and so does the right
// button on the cell of the display stretch in an image window's bar. It is a command, not a
// process of the engine (docs/developer/ui-principles.md, "Commands among the processes"): its
// settings are described by a declaration of its own (display_stretch_declaration) that only this
// window and its process icons use, never registered among the processes, so that it is not offered
// where processes are applied (the command line's apply, adjustment layers, sequences, the MCP
// tools and Python), and the tests that run over every process do not see it.
//
// What it shows. The window follows the active image window, as a process window follows its
// target, and shows its display stretch as it is: whether it is on, automatic or set by hand,
// the histogram of what the window shows (the plot of the histogram panel, histogram_plot.h,
// counted on a worker thread) with the transfer curve of the channel edited over it, and handles
// for black point, midtone and white point on its lower edge, which follow the number fields
// below it. For a colour image whose channels are apart, Channel chooses red, green or blue for
// the handles, the curve and the fields; with Channels together they edit the one transfer of
// all. A grey image has one.
//
// Automatic. Background target and Shadow clipping are the settings of the rule (in the ranges
// of Auto Stretch, so that every automatic stretch is one Auto Stretch can apply), Channels
// together its linking; Stronger sets the stronger settings (strong_display_stretch) for looking
// for faint structure and gradients, and says its numbers in its tooltip. While the stretch is
// automatic the handles and the fields show the transfers the rule gives the image now; moving
// one of them sets the stretch by hand, starting from those values, so that only the value moved
// changes. Every change shows at once: the view converts what it shows with the new transfers
// (render_display), and nothing of the image is computed again.
//
// Copy To copies the display stretch (the switch, automatic with its settings or set by hand
// with its transfers) to every other image window, or to one chosen among them. Reset sets it to
// automatic with the defaults and switches it on. Keep as Icon keeps it as a process icon of the
// command (command_icons.h); dropped on an image window, the icon sets that window's display
// stretch, on, and makes no step.
//
// Apply to the Image makes the step whose result, shown without display stretch, is the picture
// shown now, and then switches the display stretch of the window off, so that the picture does
// not jump. Automatic stretches become Auto Stretch with the same settings, which a history
// replayed on another image applies as the rule would show that image; stretches set by hand, and
// the display function of a file, become Histogram Stretch with their transfers, each channel by
// itself where they differ (display_stretch_step). The step runs on the CPU, which gives the
// shown picture exactly. It is refused, with the reason in the message line, where the step would
// not give that picture: while a selection is on, while a layer's mask is what processes act on,
// for an image of several layers (a step acts on one layer, the picture shows them all), for the
// range expansion of a file's display function and for transfers beyond the ranges of Histogram
// Stretch; while the stretch shows the samples as they are there is nothing to apply. The step
// is a stretch, so it switches the display stretch off, and the picture stays; undo takes the
// step back and switches the display stretch on again as it was (display_stretch.h, "Stretches").

#pragma once

#include "command_icons.h"
#include "display_stretch.h"
#include "steady_text.h"

#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <QPointer>
#include <QString>
#include <QWidget>

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QToolButton;

namespace starbench::app {

class DecimalSpinBox;
class HelpTip;
class HistogramPlot;
class HistogramWorker;
class ImageSession;
class ImageWindow;
class ProcessIconHandle;
struct StepResult;

/// The settings an icon of Display Stretch keeps (command_icons.h): Mode (automatic or by hand),
/// Background target, Shadow clipping, Channels together, and black point, midtone and white
/// point for all channels or red, and for green and blue (as in Histogram Stretch).
[[nodiscard]] const ProcessDeclaration& display_stretch_declaration();
/// The choice the settings describe, switched on.
[[nodiscard]] DisplayStretchChoice display_stretch_choice_of(const ParameterSet& parameters);
/// The settings of a choice; transfers beyond the ranges of the settings are kept at their ends.
[[nodiscard]] ParameterSet display_stretch_parameters(const DisplayStretchChoice& choice);
/// What an icon of Display Stretch takes from the image it is set on, for its tooltip.
[[nodiscard]] QString display_stretch_image_note(const ProcessIcon& icon);

/// The step of Apply to the Image for a display stretch: the parameters of Auto Stretch (an
/// automatic stretch, not the display function of the file) or of Histogram Stretch (transfers
/// set by hand or of the file; channels_apart where they differ), whose process is the one of
/// the set's declaration; or nothing, with problem saying why there is no such step.
[[nodiscard]] std::optional<ParameterSet> display_stretch_step(const DisplayStretch& stretch,
                                                               QString* problem = nullptr);

/// Sets the display stretch of the image window to the icon's settings, on; no step.
void set_display_stretch_from_icon(ImageWindow& window, const ProcessIcon& icon);

class DisplayStretchWindow : public QWidget, public CommandIconWindow {
    Q_OBJECT

  public:
    /// The point of a transfer that a field or a handle stands for.
    enum class Point { black, midtone, white };

    explicit DisplayStretchWindow(QWidget* parent = nullptr);
    ~DisplayStretchWindow() override;

    DisplayStretchWindow(const DisplayStretchWindow&) = delete;
    DisplayStretchWindow& operator=(const DisplayStretchWindow&) = delete;
    DisplayStretchWindow(DisplayStretchWindow&&) = delete;
    DisplayStretchWindow& operator=(DisplayStretchWindow&&) = delete;

    /// The image window whose display stretch is shown and adjusted (the active one), or null.
    void set_target(ImageWindow* window);
    [[nodiscard]] ImageWindow* target() const noexcept;
    /// The open image windows, for Copy To.
    using Windows = std::function<std::vector<ImageWindow*>()>;
    void set_windows(Windows windows) { windows_ = std::move(windows); }

    // --- What the user does ----------------------------------------------------------------------

    /// Moves a point of the channel edited (0 for all together or red, 1 green, 2 blue) to the
    /// value, as a handle or a field does: sets the stretch by hand, from the automatic values if
    /// it was automatic, and switches it on. A black or white point is kept below or above the
    /// other; the midtone is given as its place between them (0..1, exclusive).
    void set_point(std::size_t channel, Point point, double value);
    /// The automatic stretch with the settings (in the ranges of Auto Stretch), on.
    void set_automatic(double background_target, double shadow_clipping);
    /// The stronger settings (strong_display_stretch), automatic, on.
    void use_stronger();
    /// Automatic with the defaults, on.
    void reset();
    /// Copies the target's display stretch to the window, or to every other open image window.
    void copy_to(ImageWindow& window);
    void copy_to_all();
    /// Applies the display stretch to the image as a step (see the top of this file). Returns
    /// false, with the reason in the message line, where it is refused.
    bool apply_to_image();
    /// Why Apply to the Image cannot run now; empty if it can.
    [[nodiscard]] QString apply_problem() const;

    // --- Its parts, for tests --------------------------------------------------------------------

    [[nodiscard]] HistogramPlot* plot() const noexcept { return plot_; }
    [[nodiscard]] QCheckBox* on_box() const noexcept { return on_box_; }
    [[nodiscard]] QComboBox* mode_box() const noexcept { return mode_box_; }
    [[nodiscard]] QCheckBox* together_box() const noexcept { return together_box_; }
    [[nodiscard]] QComboBox* channel_box() const noexcept { return channel_box_; }
    [[nodiscard]] DecimalSpinBox* point_field(Point point) const;
    [[nodiscard]] DecimalSpinBox* target_field() const noexcept { return target_field_; }
    [[nodiscard]] DecimalSpinBox* clipping_field() const noexcept { return clipping_field_; }
    [[nodiscard]] QPushButton* stronger_button() const noexcept { return stronger_button_; }
    [[nodiscard]] QToolButton* copy_button() const noexcept { return copy_button_; }
    [[nodiscard]] QPushButton* reset_button() const noexcept { return reset_button_; }
    [[nodiscard]] QPushButton* apply_button() const noexcept { return apply_button_; }
    [[nodiscard]] SteadyText* target_label() const noexcept { return target_label_; }
    [[nodiscard]] SteadyText* state_label() const noexcept { return state_label_; }
    [[nodiscard]] SteadyText* message_label() const noexcept { return message_; }
    /// What the label under the pointer explains, shown in its tooltip.
    [[nodiscard]] HelpTip* explanation() const noexcept { return explanation_; }
    /// The channel the handles and the fields edit: 0 for all together (or red), 1, 2.
    [[nodiscard]] std::size_t edited_channel() const;
    /// Whether the histogram of the target is being counted.
    [[nodiscard]] bool histogram_pending() const;

    // Process icons (command_icons.h): the display stretch of the target.
    [[nodiscard]] const IconCommand& icon_command() const override;
    [[nodiscard]] ProcessIcon icon() const override;
    bool load_icon(const ProcessIcon& icon, IconMissing& missing) override;
    [[nodiscard]] ProcessIconHandle* keep_button() const override { return keep_button_; }

  signals:
    /// Keep as Icon was clicked.
    void keep_as_icon_requested();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    /// Shows the target's display stretch in every control.
    void refresh();
    /// The display stretch the target shows of its document with the choice (on).
    [[nodiscard]] DisplayStretch stretch_with(const DisplayStretchChoice& choice) const;
    /// The target's choice set by hand from what it shows now, on.
    [[nodiscard]] DisplayStretchChoice by_hand_now() const;
    void set_choice(const DisplayStretchChoice& choice);
    /// The transfer of the channel edited as the target shows it (the identity without one).
    [[nodiscard]] DisplayTransfer edited_transfer() const;
    void update_plot();
    void update_histogram();
    void fill_copy_menu();
    void step_finished(QObject* owner, const StepResult& result);
    void step_refused(QObject* owner, const QString& reason);

    QPointer<ImageWindow> target_;
    Windows windows_;
    std::vector<QMetaObject::Connection> connections_;
    /// The session of a step of Apply to the Image, until it has ended.
    QPointer<ImageSession> applying_;
    /// The image whose histogram is shown, to frame the plot when another comes.
    const void* framed_ = nullptr;
    bool refreshing_ = false;

    HistogramWorker* worker_ = nullptr;
    SteadyText* target_label_ = nullptr;
    QCheckBox* on_box_ = nullptr;
    QComboBox* mode_box_ = nullptr;
    SteadyText* state_label_ = nullptr;
    HistogramPlot* plot_ = nullptr;
    QComboBox* channel_box_ = nullptr;
    QCheckBox* together_box_ = nullptr;
    DecimalSpinBox* black_field_ = nullptr;
    DecimalSpinBox* midtone_field_ = nullptr;
    DecimalSpinBox* white_field_ = nullptr;
    DecimalSpinBox* target_field_ = nullptr;
    DecimalSpinBox* clipping_field_ = nullptr;
    QPushButton* stronger_button_ = nullptr;
    HelpTip* explanation_ = nullptr;
    SteadyText* message_ = nullptr;
    ProcessIconHandle* keep_button_ = nullptr;
    QToolButton* copy_button_ = nullptr;
    QPushButton* reset_button_ = nullptr;
    QPushButton* apply_button_ = nullptr;
};

} // namespace starbench::app
