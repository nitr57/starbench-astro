// SPDX-License-Identifier: GPL-3.0-or-later

// A process window, generated from the process's declaration: the credit line of a process that
// takes up another free program's method or code (process_help.h), the parameter controls, the
// help view (hidden until asked for), the problems the engine finds with them, the target line
// with the pin that fixes the target, and the command row: Keep as Icon, the preview switch, the
// help button "?", Reset and the apply button. The part under the pointer explains itself in its
// tooltip (help_tip.h), after what its own tooltip says; the help button's tooltip says what the
// process does.
// "Keep as Icon" keeps the process with the current parameters as a process icon (a click asks
// the main window to keep it; a drag carries it, see process_icon_handle.h). The help button, or
// F1 anywhere in the window, opens the help view below the settings with the whole description
// of the process and the help of every setting; the button or Escape in the view closes it.
//
// The target is the image of the active image window ("follows"), or, when pinned, the image
// that was the target when the pin was set ("fixed"); the target line says which, the apply button
// says only "Apply" ("Select" for a process that makes a selection). A pinned window acts on the
// layer that the pinned image's layers panel chooses, as any window acts on the layer chosen in
// its image: the layer is the image's own choice, kept with it, and a window that kept a layer of
// its own would lose it to an undo that takes the layer away. The pin belongs to the window and is
// not kept for the next start, when no image is open. Closing the pinned image releases the pin:
// the message line says so and the window follows the active image again. The window does not
// compute anything
// itself: it asks the target's session for previews and steps. Parameters are checked against
// the size of the target too (Process::check_for); while they do not fit it, the problem line
// says why, Apply is disabled and the preview shows that it cannot be computed. A preview that
// failed says why in the message line until the parameters change or the preview is switched
// off.
//
// The form shows the target's image to the editors that use it (the histogram behind a curve),
// the samples under the pointer in the target's image window (show_pointer), and the place in a
// text where the engine's check finds a mistake.
//
// A running step. Its bar and its share done take the place of the apply button, with Cancel;
// below the bar the time it has run and, once that can be told, about how long is left
// (step_feedback.h); the title bar shows the progress ring in the place of the process's symbol,
// floating and minimised (title_progress_property). After the first successful application
// the button keeps its check and "Applied" for the lifetime of the window. The message line
// reports each outcome separately, keeping warnings visible even when the step was applied.
//
// Selections. The window of a process that makes a selection (ProcessDeclaration::makes_selection)
// has a Result choice above its settings: "Make a mask image" (the default), which leaves the
// target as it is and asks the main window for a new grey image of what the selection would be
// (new_image_requested; MaskImages makes it), or "Select in the target image", which makes the
// selection, combined with the target's selection as the choice New selection says (replace,
// add, subtract, intersect), and its button then says "Select" ("Apply" for a mask image). The
// preview shows the new selection either way; a mask image holds it as Replace gives it, so the
// combination is disabled then. The target line of any other process says when it acts through
// the target's selection.
//
// The star catalogue. A process that asks it (ProcessDeclaration::uses_catalogue, the colour
// calibration with the spectra of the stars) has no preview switch: Apply runs it as a step that
// opens the catalogue and settles the parameters (ImageSession::apply), with progress and
// Cancel as any step. Spectrophotometric Colour Calibration has a panel below its settings that
// imports curves and shows what the latest run found (colour_calibration_panel.h).
//
// Geometry. Crop, Rotate and Resample have a line below their settings with the size of the
// result; Crop also draws its frame on the target's image to be dragged (geometry_panel.h).
//
// Halo Removal picks its star on the target's image, draws the circles of its measurement on it
// and shows the profile of the latest measurement of its preview or its step below its settings
// (halo_panel.h).
//
// Colour Ranges shows the hue strip and the choice of the range edited above its settings, which
// show the section of that range only, with Pick on Image and the resets (colour_ranges_panel.h).
//
// Statistical Stretch has a row below Shadow clipping that says what its black points clip on
// the target, measured in the background before Apply (black_point_line.h).
//
// Other images. A process that reads other images besides its target
// (ProcessDeclaration::uses_images, the linear fit to a reference, the channels of LRGB
// Combination) chooses them among the open images in its form (ParameterForm::set_image_names);
// the main window gives both the names and the images (set_image_source). The problem line says
// when an open image that the settings name does not fit the target (Process::check_images). A
// process that settles the images has no preview switch either: Apply reads them as they are
// then and settles the parameters (ImageSession::apply). LRGB Combination, which does not settle
// them, previews with them, and has a Result choice above its settings: with "Make a new image"
// the window needs no target, Apply asks the main window to make the image
// (new_image_requested), and the message line says how that ended (show_new_image_outcome).
// Dual-Band Separation has the same choice, whose "Open the lines as new images" makes two
// images of its target's lines the same way (with a target), and a panel below its settings
// that takes the curves of the target's colour calibration (dual_band_panel.h).
//
// Pixel Math names other images in its expression (image("name")). The list of its expression
// editor holds the open images of the target's width and height, which a double click writes
// into the expression, correctly quoted; the problem line says when a name is not open or an
// open image does not fit, and notes when the expression names the target itself. The main window
// tells the window when images open, close, are renamed or change (open_images_changed), and a
// preview that reads them is computed again. It has the Result choice too: "Make a new image"
// leaves the target as it is and opens the result as a new image, whose channels the expression
// says (starbench/pixel_math_images.h).
//
// The header. A process that changes only the header (ProcessDeclaration::header_only, Image
// Header) shows the header of the target as a table in the place of its settings
// (header_editor.h): what the user does in it becomes the list of edits that is the process's
// setting, so that Keep as Icon keeps the edits, Reset clears them, and an icon opened in the
// window shows them on the target's header. The table follows the target and its history (a
// step, undo, Plate Solve); the pending edits stay and are shown on the new header, and the
// problem line says when they cannot be applied to it. The process has no preview and acts on
// the image, not on a layer or through the selection. Apply is one step of the history; after it
// the pending edits are cleared.
//
// Layers. In an image with more than one layer the target line names the layer the process acts
// on by the document's target rule ("Target: M31 › Stars", "... › Stars › mask"), and for a
// process that changes the size or always acts on every layer it says that it acts on all layers.
// When the rule finds no target (an adjustment layer without a pixel layer below it), or a process
// that acts on every layer meets Edit Mask, the problem line says so and Apply is off.
// The apply button's tooltip says all of it as one sentence ("Apply to M31 › Stars through the
// selection"), with the image's file.
//
// All layers. In an image with more than one pixel layer the layer part of the target line is a
// small chooser (TargetLine::chooser): the active layer's name, or "All layers (3)", which
// applies the process to the pixels of every pixel layer as one step
// (Document::apply_to_all_layers; ImageSession::apply with all_layers). The apply button's
// tooltip says it whole ("Apply to M31 › all 3 layers"), and the preview shows the composite
// with every layer processed, computed as the step is, after a quick pass. The choice belongs
// to the window: it starts at the active layer, falls back to it when the target changes to
// another image, when the chooser no longer offers all layers (one pixel layer left, Edit Mask,
// a Result that makes new images) and when a process icon's settings are loaded, and is
// not kept for the next start, as the pin is not; Keep as Icon does not carry it. Where all
// layers make no sense the chooser is disabled and its tip says why (all_layers_reason): a
// process that makes a selection (the chooser names the composite it reads), changes only the
// header (it names the header), changes the size or always acts on every layer
// (ProcessDeclaration::every_layer, Convert to sRGB; it names all layers, which it acts on
// already) or a window bound to an adjustment layer (it names the layer). While a step of the
// window runs the choice stays as it is.
//
// Methods. The window of a process that shares its window with another (process_catalogue.h,
// WindowMethod: Gradient Removal and Gradient Removal by Reference) has the choice Method at the
// top, above its settings, and bears the name of the shared window. A method of the window's own
// process sets the choice of the process it stands for (Polynomial and Flexible surface set
// Gradient Removal's Model, whose own row is hidden then); a method of the other process asks for
// that process's window in this one's place (method_requested; MainWindow::switch_method), which
// takes over what both mean alike (take_over_from). Reset keeps the method. While a step runs,
// and in a window bound to an adjustment layer, the methods of the other process cannot be chosen.
//
// Adjustment layers. A window bound to an adjustment layer (bind_to_adjustment_layer) edits the
// parameters of that layer of one image, and acts continuously, as the layer does: it has no
// apply button, no preview switch and no pin, and the target line says which image and layer it
// is bound to.
// A change of the settings shows at once as a preview of the image with them in the layer, and
// is stored in the layer by itself once it has settled: when no setting changed for
// settle_delay and no mouse button is held (a slider or a curve point being dragged). The stores
// of one editing run are one step of the history ("Change the parameters of the layer
// 'Curves'"): the first store of the run adds the step, and each following one continues it
// (ParameterEdit::continue_step) as long as the image's history is as the window's last store
// left it. Any other step, an undo or redo, closing the window or another window's change of the
// layer ends the run, and undo then goes back to the settings before it. Settings that the form
// or the engine finds a problem with are not stored; the problem line says why and the image
// shows the layer as stored. A store whose computation fails is reported in the message line
// and leaves the stored settings as they were. When the stored settings change otherwise (undo,
// redo, an assistant) while no change of the window waits, the window shows them. Closing the
// window stores a change that waits, if the image is free, and otherwise leaves the layer as it
// is. "Flatten into <layer>" puts the layer into the pixels
// (ImageSession::flatten_adjustment_layer), after storing a change that waits, and closes the
// window once that has succeeded. While the image does not have the layer (it was removed, or
// undone), nothing is stored or flattened and the problem line says so. What the window measures
// for its settings (the histogram and finding from the sky of the stretch editors and curves, the
// row of Statistical Stretch, the sampling grid of Gradient Removal) is what the layer's process
// receives, not the image, which holds the layer's own effect (layer_input.h).

#pragma once

#include "layer_id_stream.h"
#include "steady_text.h"

#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/sample_range.h>
#include <starbench/sky_mosaic.h>

#include <QKeySequence>
#include <QMetaObject>
#include <QPoint>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;
class QToolButton;
class QVBoxLayout;

namespace starbench {
class Document;
} // namespace starbench

namespace starbench::app {

class BlackPointLine;
class BusyIndicator;
class ColourCalibrationPanel;
class ColourRangesPanel;
class ContinuumPanel;
class MatchPanel;
class DualBandPanel;
class FaintStarPanel;
class GeometryPanel;
class PosterPanel;
class GradientGrid;
class HaloPanel;
class ComputeDevices;
class HeaderEditor;
class HelpTip;
class ImageSession;
class LayerInput;
class MaskBrushTool;
class ParameterForm;
class ProcessHelpView;
class ProcessIconHandle;
class TargetLine;
enum class RemovedPart;
struct Failure;
struct ProcessIcon;
struct StepResult;

/// The key of View > Preview On or Off, which switches the Preview of the process window in
/// front (MainWindow::preview_switch): Ctrl+P. The tips of the Preview switches name it.
[[nodiscard]] QKeySequence preview_shortcut();

class ProcessWindow : public QWidget {
    Q_OBJECT

  public:
    ProcessWindow(const Process& process, ComputeDevices& devices, QWidget* parent = nullptr);
    ~ProcessWindow() override;

    ProcessWindow(const ProcessWindow&) = delete;
    ProcessWindow& operator=(const ProcessWindow&) = delete;
    ProcessWindow(ProcessWindow&&) = delete;
    ProcessWindow& operator=(ProcessWindow&&) = delete;

    [[nodiscard]] const Process& process() const noexcept { return process_; }
    [[nodiscard]] ParameterForm& form() const noexcept { return *form_; }

    /// Whether the window gains from more room than it needs, because its form has a part that
    /// grows with it (a plot, a curve, a text field): such a window can be resized by the user.
    /// Every other window has the size its contents need.
    [[nodiscard]] bool resizable() const noexcept { return resizable_; }
    /// Curves and stretch windows fit their contents until resized by hand or given a saved size.
    [[nodiscard]] bool can_keep_size() const noexcept;
    void use_chosen_size() noexcept { size_chosen_ = true; }
    [[nodiscard]] bool keeps_size() const noexcept {
        return header_editor_ != nullptr || (size_chosen_ && can_keep_size());
    }

    /// The session of the active image window, or null; the target while not pinned.
    void set_active_session(ImageSession* session);
    /// The image the window acts on, or null if there is none.
    [[nodiscard]] ImageSession* target() const;

    [[nodiscard]] bool pinned() const;
    /// Fixes the target to the current one, or lets it follow the active image again. Pinning
    /// without a target does nothing.
    void set_pinned(bool pinned);
    /// A guided step with a named target must never follow an unrelated layer or mask.
    void require_workflow_target(ImageSession& source, Target target);

    [[nodiscard]] bool preview_on() const;
    void set_preview(bool on);
    /// Switches the preview on for a window that has just opened (MainWindow::start_preview), if
    /// there is an image and the process offers a preview now. Not for a process whose frame is
    /// dragged on the image while the preview is off (GeometryPanel::has_frame), nor for a script
    /// of the user, which runs only when asked. While there is nothing to show yet the preview
    /// waits: the switch is on, and the image stays as it is, without the mark of a failed
    /// preview. So it is while settings are missing (the star of Halo Removal), which the problem
    /// line says, while a step runs on the image, and while a stretch still has the defaults that
    /// change nothing (Histogram Stretch): its preview shows a linear image without the display
    /// stretch, which would turn nearly black before anything is set. In each case the window
    /// takes the preview over from the one that had it.
    void start_preview();

    /// Applies the process to the target, as the apply button does; for a window bound to an
    /// adjustment layer, stores a change that waits at once (settle). Returns whether a step was
    /// asked of the target's session and not refused at once; otherwise the message line says
    /// why.
    bool apply();
    /// Whether a step of this window runs.
    [[nodiscard]] bool step_running() const noexcept { return step_running_; }

    /// How long the settings of a window bound to an adjustment layer must stay unchanged before
    /// they are stored: 400 ms unless set otherwise (for tests).
    [[nodiscard]] int settle_delay() const;
    void set_settle_delay(int milliseconds);
    /// Whether a change of the settings waits to be stored in the bound adjustment layer.
    [[nodiscard]] bool change_pending() const noexcept { return change_pending_; }
    /// Stores a change that waits in the bound adjustment layer now (when the image is free and
    /// the settings have no problem).
    void settle();
    /// Flattens the bound adjustment layer into the pixels, as the flatten button does.
    void flatten();

    /// Binds the window to the adjustment layer of the session: from now on it edits that layer's
    /// parameters (see the top of this file) and shows its stored parameters now. The layer must
    /// be an adjustment layer of this window's process.
    void bind_to_adjustment_layer(ImageSession& session, LayerId layer);
    /// The adjustment layer the window is bound to, if any.
    [[nodiscard]] std::optional<LayerId> adjustment_layer() const noexcept { return bound_layer_; }
    /// For a bound window, what the process of its layer receives; null before it is followed.
    [[nodiscard]] const LayerInput* layer_input() const noexcept { return layer_input_; }

    /// The pointer moved over the pixel of the image window of session, or left it (nothing):
    /// for the target, the form gets the samples of its image there.
    void show_pointer(const ImageSession* session, std::optional<QPoint> pixel);
    /// How the selection a process makes combines with the target's (replace without a choice),
    /// as the box shows it.
    [[nodiscard]] SelectionCombination combination() const;
    /// The combination a step or preview uses: replace while the Result box makes a mask image.
    [[nodiscard]] SelectionCombination applied_combination() const;
    void set_combination(SelectionCombination combination);

    // The parts of the window, for tests and for driving the window from outside.
    [[nodiscard]] QPushButton* apply_button() const noexcept { return apply_button_; }
    /// The chooser of the layer part in the target line (see "All layers" at the top of this
    /// file): the active layer (index 0) or all layers (index 1); shown for a target with more
    /// than one pixel layer.
    [[nodiscard]] QComboBox* layer_chooser() const;
    /// Whether the window acts on all layers of its target: chosen in the chooser, which offers
    /// it now.
    [[nodiscard]] bool all_layers() const;
    /// Chooses all layers (true) or the active layer, as the chooser does. Returns whether the
    /// window acts on all layers afterwards: false where the chooser does not offer them.
    bool set_all_layers(bool all);
    /// Why the chooser does not offer all layers for the target now, for its tip; empty where
    /// it offers them, and where the target has one pixel layer or there is none.
    [[nodiscard]] QString all_layers_reason() const;
    /// What the window acts on (or, bound to an adjustment layer, is bound to), with the pin.
    [[nodiscard]] TargetLine* target_line() const noexcept { return target_line_; }
    /// For a window bound to an adjustment layer: the flatten button.
    [[nodiscard]] QPushButton* flatten_button() const noexcept { return flatten_button_; }
    [[nodiscard]] QToolButton* pin_button() const noexcept { return pin_button_; }
    [[nodiscard]] QCheckBox* preview_box() const noexcept { return preview_box_; }
    /// Full Preview: shown while the exact preview waits to be asked for; null for a process
    /// that is always previewed at full size (ProcessDeclaration::reduced_preview).
    [[nodiscard]] QPushButton* full_preview_button() const noexcept { return full_preview_button_; }
    /// What the preview shows (the whole image at full resolution, the part in view, or a
    /// reduced copy, and whether the full preview follows), which the message line shows while
    /// it has no message. Empty for a process that is always previewed at full size.
    [[nodiscard]] const QString& preview_note() const noexcept { return preview_note_; }
    [[nodiscard]] QPushButton* reset_button() const noexcept { return reset_button_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_button_; }
    [[nodiscard]] QProgressBar* progress_bar() const noexcept { return progress_; }
    [[nodiscard]] QLabel* percent_label() const noexcept { return percent_; }
    /// The time of the running step below its bar.
    [[nodiscard]] QLabel* time_label() const noexcept { return time_; }
    /// Whether this window has applied a step or made a result image.
    [[nodiscard]] bool shows_done() const noexcept { return applied_; }
    /// The problem line and the message line, which share one place of fixed height.
    [[nodiscard]] SteadyText* problem_label() const noexcept { return problem_label_; }
    [[nodiscard]] SteadyText* message_label() const noexcept { return message_label_; }
    [[nodiscard]] SteadyTextPlace* message_place() const noexcept { return message_place_; }
    /// The explanation of the part under the pointer, shown in its tooltip.
    [[nodiscard]] HelpTip* explanation() const noexcept { return explanation_; }
    /// What a click on the image does while the window picks on it (Halo Removal, Colour
    /// Ranges), what the frame of Crop under the pointer does, or what keeps picking from
    /// working; empty for nothing. The pointer is over the image then, so the main window shows
    /// it in its status line (image_hint_changed).
    [[nodiscard]] const QString& image_hint() const noexcept { return image_hint_; }
    /// The credit line above the settings, in their scroll area (process_help.h); null for a
    /// process without credits.
    [[nodiscard]] SteadyText* credit_line() const noexcept { return credit_line_; }
    /// The help button "?" of the command row, checked while the help view is open.
    [[nodiscard]] QToolButton* help_button() const noexcept { return help_button_; }
    /// The help view below the settings, hidden while closed.
    [[nodiscard]] ProcessHelpView* help_view() const noexcept { return help_view_; }
    /// Whether the help view is open.
    [[nodiscard]] bool help_shown() const;
    /// Opens or closes the help view; the window's height follows (size_hint_changed).
    void set_help_shown(bool shown);
    /// Opens the help view at its top and gives it the keyboard focus, as F1 does.
    void show_help();
    [[nodiscard]] BusyIndicator* busy_indicator() const noexcept { return busy_; }
    [[nodiscard]] ProcessIconHandle* keep_button() const noexcept { return keep_button_; }
    /// For Spectrophotometric Colour Calibration: the import of curves and what the latest run
    /// found (colour_calibration_panel.h); null for every other process.
    [[nodiscard]] ColourCalibrationPanel* colour_panel() const noexcept { return colour_panel_; }
    /// For Crop, Rotate and Resample: the size of the result, and for Crop the frame on the
    /// image (geometry_panel.h); null for every other process.
    [[nodiscard]] GeometryPanel* geometry_panel() const noexcept { return geometry_panel_; }
    /// For a process that changes only the header: the table of the header; null otherwise.
    [[nodiscard]] HeaderEditor* header_editor() const noexcept { return header_editor_; }
    /// For a process that can also make new images, LRGB Combination (a colour image from its
    /// chosen images), Dual-Band Separation (the target's two lines as images of their own) and
    /// the processes that make a selection (a mask image): whether Apply changes the target or
    /// makes the new images, each item's data saying whether it makes them; null for every other
    /// process.
    [[nodiscard]] QComboBox* result_box() const noexcept { return result_box_; }
    /// Whether Apply makes new images (result_box) rather than change the target.
    [[nodiscard]] bool makes_new_image() const;
    /// Chooses in result_box whether Apply makes new images, as a process icon does; nothing
    /// without the box.
    void set_new_image(bool new_image);
    /// Where the window finds the open images that its settings name, by name, to check that
    /// they fit the target: the main window's (MainWindow::open_image_named). None by default.
    using ImageSource = std::function<std::shared_ptr<const Image>(const QString& name)>;
    void set_image_source(ImageSource source);
    /// Where the window finds the headers and sizes of those images, for a process that reads
    /// their astrometric solutions (ProcessDeclaration::needs_solution): the main window's
    /// (MainWindow::open_header_named). None by default.
    using HeaderSource =
        std::function<std::shared_ptr<const OtherImageHeader>(const QString& name)>;
    void set_header_source(HeaderSource source);
    /// Where the window finds the open images by name to apply the process to each image its
    /// settings name (ProcessDeclaration::applies_to_named_images, the button "Apply to All"):
    /// the main window's (MainWindow::open_session_named). None by default.
    using SessionSource = std::function<ImageSession*(const QString& name)>;
    void set_session_source(SessionSource source);
    /// For a process that applies to the images its settings name: the button that applies it
    /// to each of them, each in its own history; null for every other process.
    [[nodiscard]] QPushButton* apply_to_named_button() const noexcept { return apply_to_named_; }
    /// Applies the process to each image the settings name, as the button does: every step
    /// starts at once, so that each reads the images as they all were before any of them. False,
    /// with the reason in the message line, if none started.
    bool apply_to_named_images();
    /// Says in the message line how making new images ended, and announces it (new_image_ended).
    void show_new_image_outcome(const QString& text, bool failed, bool warned = false);
    /// What a step says about samples outside 0 to 1 (starbench/sample_range.h), in the words of
    /// the window, shorter than the engine's cautions: what a bridge limited before its tool saw
    /// the image, or what Pixel Math's result holds, with the counts, extremes and what to do.
    /// Empty where the findings hold nothing to say.
    [[nodiscard]] static QString sample_range_message(const SampleRangeFindings& findings);
    /// The open images changed: one was opened, closed or renamed, or its history moved. For a
    /// process that reads other images the list of images, the problem line and a preview that
    /// reads them follow.
    void open_images_changed();
    /// For Dual-Band Separation: the curves of the image's colour calibration
    /// (dual_band_panel.h); null for every other process.
    [[nodiscard]] DualBandPanel* dual_band_panel() const noexcept { return dual_band_panel_; }
    /// For Statistical Stretch: the row below Shadow clipping that shows what its black points
    /// clip (black_point_line.h); null for every other process.
    [[nodiscard]] BlackPointLine* black_point_line() const noexcept { return black_point_line_; }
    /// For Continuum Subtraction: what the latest run measured from the stars
    /// (continuum_panel.h); null for every other process.
    [[nodiscard]] ContinuumPanel* continuum_panel() const noexcept { return continuum_panel_; }
    /// For Match Fields: what the latest run found (match_panel.h); null for every other process.
    [[nodiscard]] MatchPanel* match_panel() const noexcept { return match_panel_; }
    /// For Halo Removal: the star picked on the image, the circles on it and the profile of the
    /// latest measurement (halo_panel.h); null for every other process.
    [[nodiscard]] HaloPanel* halo_panel() const noexcept { return halo_panel_; }
    /// For Colour Ranges: the hue strip, the choice of the range edited, Pick on Image and the
    /// resets (colour_ranges_panel.h); null for every other process.
    [[nodiscard]] ColourRangesPanel* colour_ranges_panel() const noexcept {
        return colour_ranges_panel_;
    }
    /// The choice of combination; null unless the process makes a selection.
    [[nodiscard]] QComboBox* combination_box() const noexcept { return combination_; }
    /// The choice of what becomes of the part the process takes out of the image (the stars of
    /// a star removal): not kept, or a layer above to add or to screen; null unless the process
    /// takes a part out with its default parameters (Process::takes_out).
    [[nodiscard]] QComboBox* removed_part_box() const noexcept { return removed_; }
    /// The choice of the box as apply uses it: discarded without a box, and while the box is
    /// disabled.
    [[nodiscard]] RemovedPart removed_choice() const;
    /// The choice of what becomes of the model the process fits (the background of Gradient
    /// Removal): not kept, as a separate image, or as a layer that corrects; null unless the
    /// process fits a model with its default parameters (Process::fitted_model).
    [[nodiscard]] QComboBox* kept_model_box() const noexcept { return kept_model_; }
    /// The choice of that box as apply uses it: ModelKept::none without a box, and while the
    /// box is disabled.
    [[nodiscard]] ModelKept kept_model_choice() const;
    /// Sets the box's choice, where the window has the box.
    void set_kept_model(ModelKept kept);

    /// For a window that serves more than one process (see the top of this file): the choice of
    /// the method at the top; null for every other window.
    [[nodiscard]] QComboBox* method_box() const noexcept { return method_box_; }
    /// The method the window shows, an index into window_methods of its process (0 without).
    [[nodiscard]] std::size_t method() const;
    /// Chooses a method of the window's own process, setting the choice it stands for; false,
    /// changing nothing, for a method of another process or none.
    bool set_method(std::size_t method);
    /// Takes over from the window of another process of the same shared window, whose place it
    /// takes: the parameters both share (shared_window_parameters), what becomes of the
    /// background, pin and workflow target, the preview where available, and the help view.
    void take_over_from(const ProcessWindow& other);

  signals:
    void target_changed(starbench::app::ImageSession* target);
    /// The window wants a different height (a section was folded or unfolded, or the problem or
    /// message line changed).
    void size_hint_changed();
    /// The image hint changed (image_hint).
    void image_hint_changed(const QString& text);
    /// "Keep as Icon" was clicked: the process with the current parameters is to be kept as a
    /// process icon.
    void keep_as_icon_requested();
    /// Apply was clicked with the result_box's choice that makes new images: they are to be
    /// made, from the images the settings name (LRGB Combination) or from the target (Dual-Band
    /// Separation; a mask image); ChannelCommands::make_new_images or MaskImages::make_from
    /// makes them.
    void new_image_requested();
    /// Making the new images that new_image_requested asked for has ended: made, or not, with
    /// the words of the message line.
    void new_image_ended(bool made, const QString& text);
    /// The user chose in method_box a method of another process: that process's window is to
    /// take this one's place. The box shows this window's method again.
    void method_requested(std::size_t method);
    /// A different method now occupies this window's place in a guided step.
    void method_replaced(ProcessWindow* replacement);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool event(QEvent* event) override;

  private:
    void retarget();
    void connect_target();
    void update_state();
    void request_preview();
    /// Shows what the preview shows in the preview note, and Full Preview while the exact
    /// preview waits to be asked for.
    void update_preview_note();
    /// Shows the message, or without one the preview note, in the message line.
    void update_message_line();
    /// The pointer moved onto a part that explains itself (text) or off it (an empty text).
    void show_explanation(const QString& text);
    /// Gives the help of the part under the pointer to its tooltip.
    void update_explanation();
    void set_image_hint(const QString& text);
    void show_message(const QString& text, bool problem, bool applied = false);
    void step_started(QObject* owner);
    /// Shows the progress and Cancel in the place of the apply or flatten button, or that again.
    void show_running(bool running);
    /// Makes the frame of the window on the workspace as wide as its contents ask, where it is
    /// narrower (the command row of a window bound to a layer says more).
    void widen_to_contents();
    void step_progress(QObject* owner, double fraction);
    /// Updates the elapsed time and the ring in the title bar.
    void update_progress();
    void step_finished(QObject* owner, const StepResult& result);
    void step_refused(QObject* owner, const QString& reason);
    void preview_failed(QObject* owner, const Failure& failure);
    /// The target's history changed: whether the parameters fit its size may have changed.
    void target_changed_state();
    /// Asks for the window's own preview again where the session does not do it by itself: one
    /// that was refused, or that is refused now; with always, any.
    void restart_refused_preview(bool always);
    /// Asks for the preview that waits (preview_waits_), which it does as long as it has to.
    void restart_waiting_preview();
    /// Whether there is nothing to show yet: settings are missing or change nothing, or a step
    /// runs, whose end would end a preview of the state before it.
    [[nodiscard]] bool preview_has_to_wait() const;
    /// Takes the message of a failed preview (or its cautions) away, if it is shown.
    void clear_preview_failure();
    void offer_cpu(const StepResult& result);
    /// Follows the step signals of the session that runs (or refuses) this window's step.
    void watch_step(ImageSession& session);
    void watch_for_help(QWidget* widget, const QString& text);
    [[nodiscard]] QStringList problems() const;
    /// For a bridge whose licence agreement waits for the user's acceptance: that Apply shows it,
    /// or that the user declined it. Empty otherwise.
    [[nodiscard]] QString licence_note() const;
    /// For an expression that names the target itself: how it is read. Empty otherwise.
    [[nodiscard]] QString reference_note() const;
    /// For the processes of mosaics: the sky grid and the box of the target (Reproject to Sky
    /// Grid), the size and memory of the mosaic (Join Fields). Empty otherwise.
    [[nodiscard]] QString mosaic_note() const;
    /// The named images of the parameters with the headers of their documents, for mosaic_note
    /// and the problems of Join Fields' new image.
    [[nodiscard]] std::vector<FieldImage> named_fields(const ParameterSet& parameters) const;
    /// For Pixel Math: gives the expression editor the open images that fit the target.
    void update_image_list();
    /// Fills the chooser of the target line for the document (see "All layers" at the top of
    /// this file), its names cut to width; returns what it chose in the words of a sentence, for
    /// the apply button's tooltip.
    QString update_layer_chooser(const Document& document, int width);
    /// The problem the engine finds with the parameters, for the target's size if there is one.
    [[nodiscard]] std::optional<ParameterProblem> engine_problem() const;
    /// The names and sizes of the open images that the parameters name (image_source).
    [[nodiscard]] std::vector<NamedImageSize>
    open_image_sizes(const ParameterSet& parameters) const;
    /// Whether the process reads other images and settles them, which a preview does not do.
    [[nodiscard]] static bool settles_images(const ProcessDeclaration& declaration);
    /// Updates the process input and the document-wide controls, including the header editor.
    void update_target_image();
    /// The samples for the histograms, pointer markers and black point measurements.
    [[nodiscard]] std::shared_ptr<const Image> input_image() const;
    void update_process_input();
    void show_layer_input();
    /// For the header editor: its edits become the setting of the form, or the setting's edits
    /// the editor's.
    void header_edits_changed();
    void form_edits_changed();
    /// For a bound window: the settings changed in the form.
    void bound_parameters_changed();
    /// For a bound window: stores the form's settings in the layer.
    void store();
    /// For a bound window: shows the settings stored in the layer when no change waits, and
    /// ends the preview when the form shows them.
    void follow_layer();
    /// The form's settings with the files they read settled into them, as a document keeps them
    /// (ProcessDeclaration::settle_files); nothing for a process that settles none, or where
    /// they cannot be settled now.
    [[nodiscard]] std::optional<ParameterSet> settled_form() const;
    /// The bound layer, if the image has it as an adjustment layer.
    [[nodiscard]] const Layer* bound_layer() const;
    /// Makes the method choice at the top of the layout with its help; returns the help.
    QString add_method_box(QVBoxLayout& layout);
    /// Shows the method the form's settings stand for in the method box.
    void show_method();
    /// The user chose the method in the box.
    void method_chosen(int index);
    /// Sets every setting back to its default, keeping the method.
    void reset_settings();

    const Process& process_;
    ComputeDevices& devices_;
    ParameterForm* form_;
    MaskBrushTool* mask_brush_ = nullptr;
    bool resizable_ = false;
    bool size_chosen_ = false;
    SteadyText* problem_label_;
    QCheckBox* preview_box_;
    QPushButton* full_preview_button_ = nullptr;
    QString preview_note_;
    /// The message line's own text (show_message), which goes before the preview note.
    QString message_;
    bool message_problem_ = false;
    BusyIndicator* busy_;
    QPushButton* reset_button_;
    ProcessIconHandle* keep_button_;
    QPushButton* apply_button_;
    TargetLine* target_line_;
    QToolButton* pin_button_;
    QPushButton* flatten_button_;
    QTimer* settle_timer_;
    QProgressBar* progress_;
    /// How far the running step is, as a number beside the bar; empty while that is not known.
    QLabel* percent_;
    /// The bar with the time below it, the time, and what keeps the time up to date.
    QWidget* progress_box_ = nullptr;
    QLabel* time_ = nullptr;
    QTimer* time_timer_ = nullptr;
    std::chrono::steady_clock::time_point step_start_;
    std::optional<double> step_fraction_;
    bool applied_ = false;
    /// Whether the message shown says that the window's step was applied.
    bool message_success_ = false;
    QPushButton* cancel_button_;
    SteadyTextPlace* message_place_;
    SteadyText* message_label_;
    HelpTip* explanation_;
    SteadyText* credit_line_ = nullptr;
    QToolButton* help_button_ = nullptr;
    ProcessHelpView* help_view_ = nullptr;
    /// The help of the part under the pointer.
    QString pointer_help_;
    QString image_hint_;
    QComboBox* combination_ = nullptr;
    QComboBox* removed_ = nullptr;
    QComboBox* kept_model_ = nullptr;
    QComboBox* method_box_ = nullptr;
    ColourCalibrationPanel* colour_panel_ = nullptr;
    GeometryPanel* geometry_panel_ = nullptr;
    PosterPanel* poster_panel_ = nullptr;
    HeaderEditor* header_editor_ = nullptr;
    /// Whether the header editor's edits are being set into the form.
    bool syncing_header_ = false;
    QComboBox* result_box_ = nullptr;
    /// Whether the result_box's new images are made from the target (Dual-Band Separation)
    /// rather than from the images the settings name.
    bool new_image_from_target_ = false;
    /// The apply button's tip while the box makes new images (%1 the target's name), the
    /// message while they are made, and the help of the button then and otherwise.
    QString new_image_tip_;
    QString new_image_making_;
    QString new_image_help_;
    QString apply_help_;
    ImageSource image_source_;
    HeaderSource header_source_;
    SessionSource session_source_;
    QPushButton* apply_to_named_ = nullptr;
    DualBandPanel* dual_band_panel_ = nullptr;
    BlackPointLine* black_point_line_ = nullptr;
    /// What the bound layer's process receives; null while the window is not bound.
    LayerInput* layer_input_ = nullptr;
    ContinuumPanel* continuum_panel_ = nullptr;
    MatchPanel* match_panel_ = nullptr;
    FaintStarPanel* faint_star_panel_ = nullptr;
    GradientGrid* gradient_grid_ = nullptr;
    HaloPanel* halo_panel_ = nullptr;
    ColourRangesPanel* colour_ranges_panel_ = nullptr;

    QPointer<ImageSession> active_;
    QPointer<ImageSession> pinned_;
    QPointer<ImageSession> workflow_source_;
    std::optional<Target> workflow_target_;
    /// The image and the adjustment layer the window is bound to, if it is.
    QPointer<ImageSession> bound_;
    std::optional<LayerId> bound_layer_;
    /// The session whose signals are connected; the target as last seen.
    QPointer<ImageSession> connected_;
    std::vector<QMetaObject::Connection> connections_;
    /// The session of this window's latest step, and its connections.
    QPointer<ImageSession> step_session_;
    std::vector<QMetaObject::Connection> step_connections_;
    bool step_running_ = false;
    /// Whether the user chose all layers in the chooser (see "All layers" at the top of this
    /// file).
    bool all_layers_ = false;
    /// The user declined the licence agreement of the window's tool the last time Apply showed it.
    bool licence_declined_ = false;
    /// Whether the message line shows that the preview failed, or the cautions of a previewed
    /// measurement of Halo Removal: a message of the preview, which goes with it.
    bool preview_failure_shown_ = false;
    /// Whether the latest preview request was refused here, because of a problem with the
    /// parameters.
    bool preview_refused_ = false;
    /// Whether the preview that start_preview switched on has shown nothing yet because it has to
    /// wait.
    bool preview_waits_ = false;
    /// For a bound window: whether the form's settings wait to be stored, whether this window's
    /// store or flattening runs, whether a flattening waits for a store, and the history
    /// (position, number of steps) after the window's last store while its editing run lasts.
    bool change_pending_ = false;
    bool storing_ = false;
    /// The settings this window's running store gives the layer, which holds those of before
    /// until the store ends: a change while it runs is one against them.
    std::optional<ParameterSet> storing_parameters_;
    bool flattening_ = false;
    bool flatten_after_store_ = false;
    std::optional<std::pair<std::size_t, std::size_t>> run_;
    /// Whether the message line shows what a stored layer's result holds outside 0 to 1.
    bool range_shown_ = false;

    /// sample_range_message of the findings of an applied step; empty otherwise.
    [[nodiscard]] static QString range_warning(const StepResult& result);
};

} // namespace starbench::app
