// SPDX-License-Identifier: GPL-3.0-or-later

// The main window: the workspace in which image windows float, with the process icons on its
// background and the minimised process windows, and around it the panels: by default the console
// below it, the tool panel at the left, the history panel and the layers panel below it at the
// right. The panels dock at any edge, stack as tabs, float, fold and hide, and each tool bar moves
// to any edge or floats (panel_dock.h). The menus are File, Edit (undo and redo on the active
// image, and the settings), View, Process (generated from the process list, in the groups of the
// tool panel), Selection (selection_menu.h), Layer (layer_actions.h), Device and Help
// (about_dialog.h). The tool bars are at the top by default; the status line at the bottom
// (status_line.h) holds the messages, the explanations of menus, panels and controls, and the hint
// of the active tool, with the device at its right. The console also tells, once each, when the
// history starts writing to its folder and when it cannot use it.
//
// Process windows, and the other tool windows opened like them (Plate Solve, Combine and Split
// Channels, Preprocessing, Calibration), have a frame of their own (floating_process_window.h):
// over the workspace the workspace holds it, and it stacks with the image windows by activation;
// beside the main window or on another screen it floats above the main window as a window of its
// own. Minimised, a tool window's widget moves into a minimised window of the workspace
// (minimised_windows.h); restored from there in any way the workspace offers (a double click, the
// restore button, the window's menu, View › Minimise Process Window), it comes back at the frame
// it had, in the state that frame means. While a tool window is active, held or floating, the
// active image stays the image window activated last: the menus and their shortcuts act on it,
// and the process windows that follow the active image follow it.
//
// Names of images. Every open image has a name of its own (ImageSession::name), unique among the
// open images without regard to case. An image opened from a file is named after the file,
// without its extension (ImageSession::default_name: "M31" for M31.fits); when another open image
// has that name, as for M31.xisf beside M31.fits, it gets the first free number in brackets from
// 2 on ("M31 [2]"), and so does a copy ("M31 copy", then "M31 copy [2]"). Saving under another
// file name names the image after that file, by the same rule, unless the user chose its name.
// Renaming (File > Rename..., the name tab of the window) refuses an empty name and one that
// another open image has.

#pragma once

#include "about_dialog.h"
#include "compute_devices.h"
#include "export_dialog.h"
#include "file_io.h"
#include "image_window_strip.h"
#include "layer_id_stream.h"
#include "parameter_memory.h"
#include "process_icons.h"
#include "process_window_places.h"
#include "section_memory.h"
#include "window_arrangement.h"

#include <starbench/gpu.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <QMainWindow>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QSize>
#include <QStringList>

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QAction;
class QActionGroup;
class QCheckBox;
class QDockWidget;
class QMdiArea;
class QMdiSubWindow;
class QMimeData;
class QProgressBar;
class QThreadPool;
class QTimer;

namespace starbench::app {

class CatalogueDownloader;
class CatalogueDownloadWindow;
class CatalogueEntry;
struct CatalogueCommand;
class CatalogueSettingsPanel;
class ChannelCommands;
class ColourProfileOffer;
class ComputeDevices;
class ConsolePanel;
class DirectProcesses;
class FileBrowserWindow;
class FrameReviewWindow;
struct FrameReviewRequest;
class FloatingProcessWindow;
class HistogramPanel;
class HistoryPanel;
class ImageSession;
struct ImageOrigin;
class ImageComparison;
class ImageDrops;
class ImageWindow;
class LayersPanel;
class LearningPanel;
class CalibrationWindow;
class Log;
class McpServer;
class MinimisedWindows;
class PanelArrangement;
class PlateSolveCommand;
class ProcessIconPanel;
class ProcessIconWorkspace;
class PipelineWindow;
class RecentImages;
class StatisticsWindow;
class DisplayStretchWindow;
class StarMeasurementWindow;
class AberrationInspectorWindow;
class FieldIlluminationWindow;
class LineProfileWindow;
class IntegrationWindow;
class LocalNormalisationWindow;
struct IntegratedDocuments;
class FrameBatchWindow;
class StarAlignmentWindow;
class DrizzleWindow;
class ProcessWindow;
class ProgramLogWindow;
class RenderCacheBudget;
class ScriptLibrary;
class SelectionMenu;
struct RenderedDocument;
class Settings;
class SettingsDialog;
class StatusLine;
class StepActivity;
class ToolPanel;
class UpdateChecker;
class WorkspacePreview;

class MainWindow : public QMainWindow {
    Q_OBJECT

  public:
    /// pool runs the work of all images; settings are the program's settings, which must
    /// outlive the window; GPU devices are opened with device_options. The window starts on the
    /// CPU, or with device_at_start on what the settings store or the machine suggests
    /// (compute_devices.h), as the program does.
    MainWindow(QThreadPool& pool, Settings& settings, GpuDeviceOptions device_options = {},
               DeviceAtStart device_at_start = DeviceAtStart::cpu, QWidget* parent = nullptr);
    ~MainWindow() override;

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;
    MainWindow(MainWindow&&) = delete;
    MainWindow& operator=(MainWindow&&) = delete;

    /// Reads the files on worker threads; each opens in an image window when it is read, and
    /// each error is shown.
    void open_files(const QStringList& file_paths);
    /// Reads the image of a file at the index (counted from 0, LoadOptions::image) as open_files
    /// reads a file, and that image alone, also from a file of several. For the assistant: it
    /// asks nothing about the colour profile of the image (colour_profiles.h).
    void open_file_image(const QString& file_path, std::size_t image);
    /// Opens an image of the list of recent images as open_files does; a file that is gone says
    /// so and leaves the list.
    void open_recent(const QString& file_path);
    /// The images opened last (File › Open Recent, the empty workspace).
    [[nodiscard]] RecentImages& recent_images() const noexcept { return *recent_; }
    /// Number of files being read.
    [[nodiscard]] int files_opening() const noexcept { return opening_; }

    /// Named workspaces hold file references, views, settings and small previews. Empty on
    /// success. Replacing a workspace requires confirmation from the caller.
    [[nodiscard]] QString save_workspace(const QString& path);
    [[nodiscard]] QString open_workspace(const QString& path, bool replace = false);
    [[nodiscard]] bool workspace_empty() const;
    [[nodiscard]] bool close_workspace();
    [[nodiscard]] QString workspace_path() const { return workspace_path_; }

    /// The image files among the local files of dragged data, by their extensions (FITS, XISF,
    /// TIFF), in the order given; folders and other files are left out.
    [[nodiscard]] static QStringList dropped_image_files(const QMimeData& data);

    /// Opens the File Browser (File › Browse Files), or activates the open one; with a target
    /// (file_targets.h), that window is chosen as its target, and with a folder it shows that
    /// folder.
    FileBrowserWindow* open_file_browser(const QString& target = {}, const QString& folder = {});
    /// The File Browser, if it is open.
    [[nodiscard]] FileBrowserWindow* file_browser() const;
    /// Opens the preprocessing window (File › Preprocessing), or activates the open one.
    PipelineWindow* open_preprocessing_window();
    /// The preprocessing window, if it is open.
    [[nodiscard]] PipelineWindow* preprocessing_window() const;
    /// Opens the calibration window (Process › Preprocessing › Calibration), or activates the
    /// open one.
    CalibrationWindow* open_calibration_window();
    /// The calibration window, if it is open.
    [[nodiscard]] CalibrationWindow* calibration_window() const;
    /// Opens the Star Alignment window (Process › Preprocessing › Star Alignment), or activates
    /// the open one.
    StarAlignmentWindow* open_star_alignment_window();
    /// The Star Alignment window, if it is open.
    [[nodiscard]] StarAlignmentWindow* star_alignment_window() const;
    /// Opens the Statistics window (Process › Information › Statistics), or activates the open
    /// one; it follows the active image.
    StatisticsWindow* open_statistics_window();
    /// The Statistics window, if it is open.
    [[nodiscard]] StatisticsWindow* statistics_window() const;
    /// Opens the Line Profile window (Process › Information › Line Profile), or activates the
    /// open one; its line is drawn on the active image or the one pinned in it.
    LineProfileWindow* open_line_profile_window();
    /// The Line Profile window, if it is open.
    [[nodiscard]] LineProfileWindow* line_profile_window() const;
    /// Opens the Display Stretch window (View › Adjust Display Stretch, the tool panel's group
    /// Stretch, the right button on an image window's cell of the display stretch), or activates
    /// the open one; it follows the active image.
    DisplayStretchWindow* open_display_stretch_window();
    /// The Display Stretch window, if it is open.
    [[nodiscard]] DisplayStretchWindow* display_stretch_window() const;
    /// Opens the Star Measurement window (Process › Information › Star Measurement), or
    /// activates the open one; it follows the active image. A star picked in it is shown at the
    /// centre of its image's window.
    StarMeasurementWindow* open_star_measurement_window();
    [[nodiscard]] StarMeasurementWindow* star_measurement_window() const;
    /// Opens the Aberration Inspector window (Process › Information › Aberration Inspector), or
    /// activates the open one; it follows the active image and shows it with its window's
    /// display stretch.
    AberrationInspectorWindow* open_aberration_inspector_window();
    [[nodiscard]] AberrationInspectorWindow* aberration_inspector_window() const;
    FieldIlluminationWindow* open_field_illumination_window();
    [[nodiscard]] FieldIlluminationWindow* field_illumination_window() const;
    /// Opens the integration window (Process › Preprocessing › Integration), or activates the
    /// open one.
    IntegrationWindow* open_integration_window();
    /// The integration window, if it is open.
    [[nodiscard]] IntegrationWindow* integration_window() const;
    /// Opens Frame Review on the frames asked for (Review... of the File Browser or of a window
    /// of frames), in its one window, by the rule between its two kinds of list
    /// (FrameReviewWindow::request).
    FrameReviewWindow* open_frame_review(const FrameReviewRequest& request);
    /// Opens the one Frame Review window as its entry of the Processes panel and the Process menu
    /// does: empty with a list of its own the first time, as it was left afterwards.
    FrameReviewWindow* open_frame_review_window();
    [[nodiscard]] FrameReviewWindow* frame_review_window() const;
    /// Opens the local normalisation window (Process › Preprocessing › Local Normalisation), or
    /// activates the open one.
    LocalNormalisationWindow* open_local_normalisation_window();
    /// The local normalisation window, if it is open.
    [[nodiscard]] LocalNormalisationWindow* local_normalisation_window() const;
    /// Opens the Drizzle Integration window (Process › Preprocessing › Drizzle Integration), or
    /// activates the open one.
    DrizzleWindow* open_drizzle_window();
    /// The Drizzle Integration window, if it is open.
    [[nodiscard]] DrizzleWindow* drizzle_window() const;
    /// Opens the window of Cosmetic Correction or Debayer (Process › Preprocessing, by the
    /// identifier cosmetic_correction or debayer; frame_batch_window.h), or activates the open
    /// one; null for another identifier. Its Apply to Active Image works on the active image and
    /// opens what it makes as a new unsaved image.
    FrameBatchWindow* open_frame_batch_window(std::string_view identifier);
    /// That window, if it is open.
    [[nodiscard]] FrameBatchWindow* frame_batch_window(std::string_view identifier) const;
    /// Opens the window of a command whose settings process icons keep (command_icons.h:
    /// calibration, cosmetic_correction, debayer, star_alignment, local_normalisation,
    /// integration, drizzle_integration, plate_solve), as its entry in the Process menu does, or
    /// activates the open one; null for another identifier, and for Plate Solve without an image.
    QWidget* open_command_window(std::string_view identifier);
    /// That window, if it is open.
    [[nodiscard]] QWidget* command_window(std::string_view identifier) const;
    /// Opens what an integration made (integration_run.h) as new unsaved images: the integrated
    /// image, named "Integration" (made unique), and its rejection maps, if it has them, named
    /// "Integration low rejection" and "Integration high rejection"; the integrated image is
    /// the active one. Returns their windows in that order. The documents are moved out.
    std::vector<ImageWindow*> open_integration(IntegratedDocuments& result);

    /// Opens a window for the process; several may be open, also for the same process. Its frame
    /// (floating_process_window.h) lies where the window of the process was last
    /// (process_window_places()), or at the top right of the workspace, held by the workspace
    /// where it lies within it and floating above the main window elsewhere, and becomes the
    /// active window. The window of a process that shares its window with another
    /// (process_catalogue.h, WindowMethod) shows its method and keeps its place under the shared
    /// window's name. It opens with the defaults of its process, whatever a window of the
    /// process was set to before; a caller that opens it for a process icon, a step of the
    /// history or an adjustment layer sets their settings afterwards. Its preview is off; what
    /// opens it for the user to set and apply ends with start_preview.
    ProcessWindow* open_process_window(const Process& process);
    /// Switches the preview of a window on that was just opened for the user, once it has its
    /// settings and its target, unless Settings::preview_on_opening is off
    /// (ProcessWindow::start_preview says which windows start without one). Not for a window
    /// opened to read its help, to run a process icon, for a step of the history, whose effect the
    /// image shows already, for an adjustment layer, which shows itself, or with a workspace, whose
    /// windows would take the preview from each other.
    void start_preview(ProcessWindow& window) const;
    /// Changes the method of the process window (ProcessWindow::method_box): a method of its own
    /// process is set in it; for one of the other process of its shared window, a window of that
    /// process takes its place in the same frame, minimised ones restored first, and takes over
    /// from it (ProcessWindow::take_over_from), and the window goes. Returns the window that
    /// shows the method, or null where it cannot change: an unknown method, a running step, a
    /// window bound to an adjustment layer.
    ProcessWindow* switch_method(ProcessWindow& window, std::size_t method);
    /// Opens a tool window other than a process window as a process window opens: where the
    /// window kept under place_key was last, resizable by hand or of the size of its contents;
    /// the contents of a resizable window start at size (bounded by the screen), or at their own
    /// size without one. The window takes contents. Returns its frame.
    FloatingProcessWindow* open_tool_window(QWidget* contents, const QString& place_key,
                                            bool resizable, QSize size = {});
    /// Brings a tool window to the front: a minimised one comes back where it was, a held or
    /// floating one comes in front and becomes the active window.
    void show_tool_window(QWidget* contents);
    /// Minimises a tool window, held or floating, onto the workspace: its frame goes, and a
    /// minimised window of the workspace holds its widget, at the place where the user left it
    /// minimised last. Returns that window (also for one minimised already); null for a widget
    /// that is no tool window of this main window.
    QMdiSubWindow* minimise_process_window(QWidget* contents);
    /// Gives a minimised tool window a frame again at the frame it had, held or floating as that
    /// frame means, as the active window, or, held and not in front, behind the workspace's
    /// active window (restored together with others); returns the frame (also for one not
    /// minimised), or null.
    FloatingProcessWindow* restore_process_window(QWidget* contents, bool in_front = true);
    /// The frame of the tool window, held by the workspace or floating
    /// (FloatingProcessWindow::held), or null while it is minimised.
    [[nodiscard]] FloatingProcessWindow* floating_window_of(const QWidget* contents) const;
    /// The window of the workspace whose widget this is (an image window, or a minimised tool
    /// window), or null; also null for a held tool window, whose window of the workspace is its
    /// frame's FloatingProcessWindow::holder.
    [[nodiscard]] QMdiSubWindow* sub_window_of(const QWidget* widget) const;
    /// The tool window in front: the one whose frame is active (held or floating), or the active
    /// window of the workspace if that is a minimised tool window; null otherwise.
    [[nodiscard]] QWidget* current_tool_window() const;
    /// The same if it is a process window, else null.
    [[nodiscard]] ProcessWindow* current_process_window() const;
    /// The Preview switch that View › Preview On or Off acts on, or null: that of the tool window
    /// in front if it offers a preview now; otherwise, among the tool windows shown, that of the
    /// one opened last whose preview is on, or else of the one opened last that offers one. So
    /// the key also works while an image window is in front.
    [[nodiscard]] QCheckBox* preview_switch() const;
    /// View › Minimise Process Window: minimises the tool window in front, or restores it.
    [[nodiscard]] QAction* minimise_action() const noexcept { return minimise_action_; }
    /// Where the windows of each process float, kept for the next start.
    [[nodiscard]] ProcessWindowPlaces& process_window_places() noexcept { return places_; }
    /// The minimised windows of the workspace.
    [[nodiscard]] MinimisedWindows& minimised_windows() const noexcept { return *minimised_; }
    /// Opens an entry of the tool panel or the Process menu: a window for a process; for a
    /// process without parameters, applies it to the active image at once (direct_processes.h);
    /// for a command on channels what its entry in File › Channels does (ChannelCommands::run).
    void open_entry(const CatalogueEntry& entry);
    /// What a command that acts on the active image does when its row is dropped on an image:
    /// the image becomes the active one and the command is opened as open_entry opens it; a
    /// measuring window that is pinned to another image is pinned to this one.
    void open_command_for(const CatalogueCommand& command, ImageWindow& image);
    /// The actions of the processes applied at once, such as Invert (Ctrl+I).
    [[nodiscard]] DirectProcesses& direct_processes() const noexcept { return *direct_; }
    /// The process window of the adjustment layer of the session, bound to it
    /// (ProcessWindow::bind_to_adjustment_layer) with the parameters stored in the layer: an open
    /// one is activated, otherwise one is opened. Null for a layer that is not an adjustment
    /// layer of the session.
    ProcessWindow* open_adjustment_window(ImageSession& session, LayerId layer);

    /// Keeps the process with the parameters as a process icon on the workspace, named name (the
    /// process's label if it is empty), selected; returns its identifier.
    ProcessIcons::Id add_process_icon(const Process& process, const ParameterSet& parameters,
                                      const QString& name = {});
    /// The process icons of the workspace.
    [[nodiscard]] ProcessIconWorkspace& process_icons() const noexcept { return *icons_; }
    /// The tool panel at the left.
    [[nodiscard]] ToolPanel& tool_panel() const noexcept { return *tool_panel_; }
    /// The panels in their dock widgets and the tool bars: where they are, and the stored
    /// arrangement.
    [[nodiscard]] PanelArrangement& arrangement() const noexcept { return *arrangement_; }
    /// Restores the place, size and state of the window and the arrangement of its panels as
    /// they were when it was closed last, from the settings; the program calls it before it
    /// shows the window. Without stored state, or with state that cannot be used, the window
    /// keeps its size and the panels their default arrangement, and false is returned. The
    /// window stores them when it closes.
    bool restore_arrangement();

    /// Saves the image of the active image window in the given format, on a worker thread.
    void save_active_image(const QString& file_path, const SaveFormat& format);
    /// Exports the active image as File › Export does once the file and the choices are known
    /// (export_dialog.h), on a worker thread; the image is not changed.
    void export_active_image(const QString& file_path, ExportFormat format,
                             const ExportChoices& choices);

    /// The image window that was activated last, or null; process windows that follow the
    /// active image act on it.
    [[nodiscard]] ImageWindow* active_image_window() const;
    [[nodiscard]] std::vector<ImageWindow*> image_windows() const;
    /// The process windows, held, floating and minimised, in the order they were opened.
    [[nodiscard]] std::vector<ProcessWindow*> process_windows() const;
    /// Activates the image window.
    void activate(ImageWindow* window);
    /// View › Next Image and Previous Image: activates the image step places after the active
    /// one in the order the images were opened, around the ends; minimised images are passed
    /// over. A maximised image hands its state on. While the active image is compared with
    /// others (image_comparison.h), only the compared images take turns.
    void step_image(int step);
    /// View › Arrange Windows: arranges the shown image windows that are not minimised, in the
    /// order they were opened (window_arrangement.h), and fits each image into its window.
    void arrange_image_windows(WindowArrangement arrangement);
    /// Closes the image window, after asking about unsaved changes if confirmation is on.
    void close_image_window(ImageWindow* window);
    /// Closes every image window, after asking once about the unsaved changes of all of them if
    /// confirmation is on; nothing closes if the question is cancelled. File › Close All Images.
    void close_all_images();
    /// Closes every process and tool window: floating, held by the workspace or minimised, after
    /// asking once about the runs that this cancels. The images and the panels stay. File › Close
    /// All Process Windows.
    void close_all_process_windows();

    /// Renames the image of the window (ImageWindow::rename): returns why the name was refused,
    /// or nothing.
    QString rename_image(ImageWindow* window, const QString& name);
    /// Opens a copy of the image of the window (ImageSession::make_copy) in a new window, named
    /// as described at the top of this file, with the size of the source's window and its zoom,
    /// position, display stretch and selection overlay: with its frame's top left corner at the
    /// point of the workspace's viewport, or below and to the right of the source. The copy
    /// becomes the active image. With with_history, the copy takes the image's history along
    /// (File › Duplicate with History).
    ImageWindow* duplicate_image(ImageWindow* window, std::optional<QPoint> at = std::nullopt,
                                 bool with_history = false);
    /// What New Image from Layer reports when it has ended: the new image's window, or null and
    /// why there is none.
    using MadeImage = std::function<void(ImageWindow* made, const QString& problem)>;
    /// Opens a new image whose only layer holds the pixels of the layer of the window's image
    /// (layer_image), computed on a worker thread from a copy of its current state, named
    /// "<image> - <layer>" (made unique), unsaved, with the image's metadata (copied_metadata).
    /// The image itself is not changed. Refused, said in the status line and the console, for a
    /// layer with layer_image_problem; false then. done, if given, is called when it has ended.
    bool new_image_from_layer(ImageWindow* window, LayerId layer, MadeImage done = {});
    /// The name for an image based on base: base itself, or base followed by the first number
    /// in brackets from 2 on that no open image other than except has as its name (compared
    /// without regard to case).
    [[nodiscard]] QString unique_image_name(const QString& base,
                                            const ImageWindow* except = nullptr) const;
    /// The four view commands in the View menu, which act on the active image window.
    [[nodiscard]] QAction* view_action(ViewCommand command) const;
    [[nodiscard]] QAction* duplicate_action() const noexcept { return duplicate_action_; }
    [[nodiscard]] QAction* duplicate_history_action() const noexcept {
        return duplicate_history_action_;
    }
    [[nodiscard]] QAction* rename_action() const noexcept { return rename_action_; }

    [[nodiscard]] Log& log() const noexcept { return *log_; }
    [[nodiscard]] ComputeDevices& devices() const noexcept { return *devices_; }
    [[nodiscard]] QMdiArea& workspace() const noexcept { return *workspace_; }
    [[nodiscard]] ConsolePanel& console() const noexcept { return *console_; }
    /// The line at the bottom: messages, explanations and the hint of the active tool. It is
    /// also the window's statusBar().
    [[nodiscard]] StatusLine& status_line() const noexcept { return *status_line_; }
    /// The history panel at the right, which follows the active image.
    [[nodiscard]] HistoryPanel& history_panel() const noexcept { return *history_; }
    /// The layers panel below the history panel, which follows the active image.
    [[nodiscard]] LayersPanel& layers_panel() const noexcept { return *layers_; }
    /// The histogram panel below the history panel, which follows the active image.
    [[nodiscard]] HistogramPanel& histogram_panel() const noexcept { return *histogram_; }
    /// The list of the process icons, hidden at first.
    [[nodiscard]] ProcessIconPanel& process_icon_panel() const noexcept { return *icon_panel_; }
    /// The drops of an image's name tab on other image windows, and View > Match View of.
    [[nodiscard]] ImageDrops& image_drops() const noexcept { return *image_drops_; }
    /// The images compared with each other, and View › Compare Images.
    [[nodiscard]] ImageComparison& image_comparison() const noexcept { return *comparison_; }
    [[nodiscard]] QMenu* layer_menu() const noexcept { return layer_menu_; }
    [[nodiscard]] QMenu* edit_menu() const noexcept { return edit_menu_; }
    [[nodiscard]] QAction* undo_action() const noexcept { return undo_action_; }
    [[nodiscard]] QAction* redo_action() const noexcept { return redo_action_; }
    [[nodiscard]] QAction* settings_action() const noexcept { return settings_action_; }
    [[nodiscard]] Settings& settings() const noexcept { return settings_; }
    [[nodiscard]] UpdateChecker& update_checker() const noexcept { return *updates_; }
    /// The memory budget of the render caches of all open images (Edit › Settings › History).
    [[nodiscard]] RenderCacheBudget& render_cache_budget() const noexcept {
        return *render_cache_budget_;
    }

    /// Opens the settings dialog (Edit › Settings), without waiting for it to close, and
    /// returns it; an open one is raised instead.
    SettingsDialog* open_settings();
    /// Opens the window of the Help menu (about_dialog.h) on the given tab, without waiting for
    /// it to close, and returns it; an open one shows that tab and is raised instead.
    AboutDialog* open_about(AboutDialog::Page page = AboutDialog::Page::about);
    /// Opens the program log (Help › Show Program Log, program_log_window.h) as a tool window,
    /// or shows the open one, and returns it.
    ProgramLogWindow* open_program_log();
    /// What the About window says about this run: the devices, the threads and where the
    /// settings, the history, the star catalogue and the process icons are kept.
    [[nodiscard]] RunInformation run_information() const;

    /// Writes what the history storage has to say into the console; the window does so twice a
    /// second by itself.
    void log_history_events();
    [[nodiscard]] QMenu* device_menu() const noexcept { return device_menu_; }
    [[nodiscard]] QMenu* help_menu() const noexcept { return help_menu_; }
    [[nodiscard]] QMenu* process_menu() const noexcept { return process_menu_; }
    [[nodiscard]] SelectionMenu& selection_menu() const noexcept { return *selection_menu_; }
    /// The commands that make new images from others (File › Channels, Join Fields).
    [[nodiscard]] ChannelCommands& channel_commands() const noexcept { return *channel_commands_; }

    /// Whether closing asks first where something is lost: changes of an image, a step or a run
    /// (on by default).
    void set_confirm_discard(bool confirm) { confirm_discard_ = confirm; }
    [[nodiscard]] bool confirms_discard() const noexcept { return confirm_discard_; }

    /// Plate Solve (plate_solve.h), which the Process menu and the tool panel open.
    [[nodiscard]] PlateSolveCommand& plate_solve() const noexcept { return *plate_solve_; }

    /// The download of the star catalogue (catalogue_download.h), which runs while the program
    /// does; closing the program while it runs asks first and stops it.
    [[nodiscard]] CatalogueDownloader& catalogue_downloader() const noexcept {
        return *catalogue_downloader_;
    }
    /// Opens the download window (Download... in Edit > Settings > Star Catalogue), or raises
    /// the open one, and returns it.
    CatalogueDownloadWindow* open_catalogue_download();

    /// The MCP server, through which assistants drive the program (off unless switched on).
    [[nodiscard]] McpServer& mcp_server() const noexcept { return *mcp_server_; }

  signals:
    void workspace_changed();
    void open_images_changed();
    void image_opened(starbench::app::ImageWindow* window);
    void open_failed(const QString& file_path, const QString& message);
    void active_image_changed(starbench::app::ImageWindow* window);

  protected:
    void closeEvent(QCloseEvent* event) override;
    // The floating tool windows and panels are hidden while the window is minimised (the held
    // ones go with the workspace).
    void changeEvent(QEvent* event) override;
    // Image files dragged from a file manager onto the window open as with File > Open, wherever
    // they are dropped, unless what lies there takes files itself (the preprocessing window).
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    /// Shows the floating panels hidden while the window was minimised.
    void show_panels_hidden_with_window();
    friend class ChannelCommands; // File › Channels opens the images it makes (channel_commands.h)
    friend class MaskImages;      // mask images open as new images (mask_images.h)
    void build_menus();
    void add_workspace_actions(QMenu& file);
    void load_workspace_image(WorkspacePreview& preview);
    [[nodiscard]] QList<QMdiSubWindow*> workspace_previews() const;
    [[nodiscard]] bool confirm_workspace_icons();
    void build_astronomy_menu(QMenu& view);
    void build_device_menu();
    /// Puts the panels in their dock widgets in the default arrangement: the tool panel at the
    /// left, the layers panel with the history panel and the histogram panel below it at the
    /// right, the console below the workspace.
    void add_panels();
    void open_tutorial();
    void choose_files();
    /// Saves the image, asking what has to be asked; written, if given, is called from the event
    /// loop once the file is written, and never if the save is given up or fails.
    void save_image_file(QPointer<ImageWindow> window, bool save_as, bool compared = false,
                         std::function<void()> written = {});
    void save_checked_image(ImageWindow* window, const QString& path, const SaveFormat& format,
                            const std::optional<std::string>& expected,
                            std::function<void()> written = {});
    void choose_export_file();
    void sub_window_activated(QMdiSubWindow* window);
    void set_active_image(ImageWindow* window);
    void update_actions();
    /// View > Stretch Channels Together for the active image window (none: no image).
    void update_link_channels_action(ImageWindow* window);
    void loaded(Outcome<LoadedImage>& outcome, const QString& file_path);
    void finish_open();
    /// Reads one image of a file (open_files reads the first of each) as open_files does, with a
    /// bar in the status line that says how far it has come.
    void open_file(const QString& absolute_path, OpenRequest request,
                   std::function<void(Outcome<LoadedImage>&)> complete = {});
    /// A bar of a file's progress at the right of the status line, with format (its %p the
    /// percent) and the file's path as its tooltip. It stays beside messages, also with an image
    /// maximised or another one active; whoever made it removes it.
    QProgressBar* add_file_progress(const QString& name, const QString& format,
                                    const QString& file_path);
    /// Opens an image that was read in a window of its own.
    void open_loaded(LoadedImage loaded, std::function<void(ImageWindow&)> setup = {});
    /// For the first image of a file of several (LoadedImage::images): names the images that
    /// cannot be opened, asks above images_opened_without_asking whether to open all or only
    /// the first, and opens them.
    void open_several(LoadedImage loaded);
    /// For a project whose picture another program changed: asks whether to open its layers as
    /// saved or the changed picture alone.
    void ask_about_changed_picture(LoadedImage loaded);
    /// The answer to the question before a save replaces a file.
    enum class Replacing { yes, no, other_file };
    /// Asks before saving the image replaces the file at file_path: once, whatever the reasons,
    /// with Cancel as the default. chosen: the user chose the file in Save As; changed: the
    /// image's own file changed on disk. A file that loses more than its image with it
    /// (replacing_text) is named with that. Without a reason it asks nothing.
    Replacing confirm_replacing(const ImageSession& session, const QString& title,
                                const QString& file_path, bool chosen, bool changed);
    /// Puts a window for the session (which it takes) into the workspace at the geometry of its
    /// frame, and makes it the active image.
    ImageWindow* add_image_window(ImageSession* session, const QRect& frame);
    /// Opens a document that a command or a step made as a new image named after base (made
    /// unique), unsaved, its history starting from origin ("Copy of <origin>"); returns its
    /// window, which is the active one.
    ImageWindow* open_made_image(RenderedDocument document, const QString& base,
                                 const ImageOrigin& origin);
    /// Whether an open image other than except has the name, without regard to case.
    [[nodiscard]] bool image_name_taken(const QString& name, const ImageWindow* except) const;
    /// The session of the open image with the name (the same, or else the same without regard to
    /// case), or null.
    [[nodiscard]] ImageSession* open_session_named(const QString& name) const;
    /// The render of open_session_named, or null; what a process that reads other images reads
    /// (ImageSession::ImageSource, ProcessWindow::ImageSource).
    [[nodiscard]] std::shared_ptr<const Image> open_image_named(const QString& name) const;
    /// The header and size of open_session_named's document, or null; what a process that reads
    /// the solutions of other images reads (ExecutionContext::headers), since a render has none.
    [[nodiscard]] std::shared_ptr<const OtherImageHeader>
    open_header_named(const QString& name) const;
    /// The names of the open images in alphabetical order (case ignored), for the choosers of
    /// other images in process windows (ParameterForm::set_image_names).
    [[nodiscard]] QStringList open_image_names() const;
    /// The sessions of the open images in the order of open_image_names, for the frame windows
    /// that take an open image in the place of a file (open_image_input.h).
    [[nodiscard]] std::vector<ImageSession*> open_sessions() const;
    void connect_frame_workspace(QWidget* window);
    /// Tells the process windows that the open images changed (ProcessWindow::open_images_changed).
    void notify_open_images_changed();
    /// Takes the drop of a name tab on the empty workspace (the process icons' layer), and of a
    /// row of the layers panel, which makes a new image of its layer.
    bool image_drop_event(QEvent* event);
    /// The window of the image whose layers the layers panel shows, or null.
    [[nodiscard]] ImageWindow* layers_panel_window() const;
    /// Asks once, before the images and the tool windows close, about what is lost with them: the
    /// steps and runs that closing cancels, and what of the images stands in no file. True if they
    /// may close, at once where nothing is lost; the runs of the tool windows are cancelled then,
    /// so that the windows close without a question of their own. Any window may be gone
    /// afterwards. Where the question is about one image and nothing runs, it offers to save the
    /// image: then the windows stay for now, and close_again, which closes them as the caller
    /// was about to, is called once the file is written.
    [[nodiscard]] bool confirm_discard(const std::vector<ImageWindow*>& windows,
                                       const std::vector<QWidget*>& tools,
                                       std::function<void()> close_again);
    /// Closes these minimised windows, asking once about all of them.
    void close_minimised(const std::vector<QPointer<QMdiSubWindow>>& targets);
    /// The process and tool windows, in a frame or minimised, without their frames.
    [[nodiscard]] std::vector<QWidget*> tool_windows() const;
    /// Before quitting: waits until the images being saved and exported are written; false if the
    /// user does not wait or a file could not be written, which it says.
    [[nodiscard]] bool wait_for_writes();
    /// The windows of the workspace that hold no image: process and tool windows, held or
    /// minimised.
    [[nodiscard]] std::vector<QMdiSubWindow*> tool_sub_windows() const;
    /// Connects the selection of minimised windows to the process icons' rubber band, to the
    /// question about unsaved changes and to the status line.
    void connect_minimised_selection();
    /// Puts the tool window into a new frame of the workspace for it to be minimised (never
    /// maximised, never resized), not yet shown.
    QMdiSubWindow* add_minimised_sub(QWidget* contents);
    /// Shows a newly opened tool window where the window of its key was last, or at the top
    /// right of the workspace, brought onto a screen, at size (see open_tool_window): held where
    /// that lies within the workspace, floating otherwise.
    void open_floating(QWidget* contents, QSize size);
    /// A frame for the tool window, connected to the main window, floating and not yet shown.
    FloatingProcessWindow* make_floating(QWidget* contents);
    /// A process window for the process, connected to the main window, without a frame, with
    /// the defaults of the process.
    ProcessWindow* make_process_window(const Process& process);
    /// Keeps where the frame is for the next window of its key.
    void remember_place(const FloatingProcessWindow& floating);
    /// A minimised tool window being restored in any way the workspace offers: it gets a frame
    /// again instead. Returns whether the event was taken.
    bool minimised_sub_event(QMdiSubWindow& sub, QEvent* event);
    /// The frame of a tool window that is the active window, held or floating, or null.
    [[nodiscard]] FloatingProcessWindow* active_floating_window() const;
    /// The part of the workspace that is shown, in coordinates of the desktop.
    [[nodiscard]] QRect workspace_on_desktop() const;

    QThreadPool& pool_;
    Settings& settings_;
    RenderCacheBudget* render_cache_budget_ = nullptr;
    QPointer<SettingsDialog> settings_dialog_;
    QPointer<AboutDialog> about_dialog_;
    QPointer<ProgramLogWindow> program_log_;
    QPointer<FileBrowserWindow> file_browser_;
    QPointer<FrameReviewWindow> frame_review_;
    QPointer<PipelineWindow> preprocessing_;
    QPointer<CalibrationWindow> calibration_;
    QPointer<StarAlignmentWindow> star_alignment_;
    QPointer<IntegrationWindow> integration_;
    QPointer<DrizzleWindow> drizzle_;
    QPointer<StatisticsWindow> statistics_;
    QPointer<LineProfileWindow> line_profile_;
    QPointer<DisplayStretchWindow> display_stretch_;
    QPointer<LocalNormalisationWindow> local_normalisation_;
    QPointer<StarMeasurementWindow> star_measurement_;
    QPointer<AberrationInspectorWindow> aberration_inspector_;
    QPointer<FieldIlluminationWindow> field_illumination_;
    QPointer<FrameBatchWindow> cosmetic_correction_;
    QPointer<FrameBatchWindow> debayer_;
    QTimer* history_events_ = nullptr;
    Log* log_;
    ComputeDevices* devices_;
    QMdiArea* workspace_;
    QString workspace_path_;
    std::optional<std::string> workspace_identity_;
    /// The format version of the process icons in the workspace file where it is newer than this
    /// build's: saving over the file asks first.
    QString workspace_newer_icons_;
    ConsolePanel* console_;
    StatusLine* status_line_ = nullptr;
    /// The cell of running steps in the status line, and their end in the background.
    StepActivity* step_activity_ = nullptr;
    HistoryPanel* history_ = nullptr;
    LayersPanel* layers_ = nullptr;
    LearningPanel* learning_ = nullptr;
    HistogramPanel* histogram_ = nullptr;
    ProcessIconPanel* icon_panel_ = nullptr;
    ToolPanel* tool_panel_ = nullptr;
    ScriptLibrary* scripts_ = nullptr;
    ChannelCommands* channel_commands_ = nullptr;
    PlateSolveCommand* plate_solve_ = nullptr;
    CatalogueDownloader* catalogue_downloader_ = nullptr;
    QPointer<CatalogueDownloadWindow> catalogue_download_;
    /// The star catalogue's part of the open settings dialog, whose choice the download window
    /// follows before it is stored.
    QPointer<CatalogueSettingsPanel> catalogue_panel_;
    PanelArrangement* arrangement_ = nullptr;
    ProcessIconWorkspace* icons_ = nullptr;
    RecentImages* recent_ = nullptr;
    ImageDrops* image_drops_ = nullptr;
    ImageComparison* comparison_ = nullptr;
    QPointer<ImageWindow> active_image_;
    /// The frame of the image window activated last, which passes a maximised state on.
    QPointer<QMdiSubWindow> last_image_sub_;
    /// Which sections of process windows the user folded, per process.
    SectionMemory section_memory_;
    /// The settings that the next window or adjustment layer of Annotation starts with.
    ParameterMemory parameter_memory_;
    /// Where the windows of each process float, per process.
    ProcessWindowPlaces places_;
    MinimisedWindows* minimised_ = nullptr;
    /// The frames of the tool windows, held and floating, and the floating ones hidden while the
    /// window is minimised.
    std::vector<QPointer<FloatingProcessWindow>> floating_;
    std::vector<QPointer<FloatingProcessWindow>> hidden_with_window_;
    /// The floating panels hidden while the window is minimised.
    std::vector<QPointer<QDockWidget>> panels_hidden_with_window_;
    /// How many process windows were opened: each is numbered, for their order.
    int process_windows_opened_ = 0;
    McpServer* mcp_server_ = nullptr;
    int opening_ = 0;
    int opening_total_ = 0;
    QProgressBar* open_progress_ = nullptr;
    int opened_count_ = 0;
    bool confirm_discard_ = true;
    /// The image just saved from the question before closing, while close_again runs: the user has
    /// chosen what its file holds, so that nothing is asked if that is the picture only.
    QPointer<ImageWindow> saved_to_close_;
    /// While wait_for_writes shows what failed itself.
    bool waiting_for_writes_ = false;
    /// How often wait_for_writes was left with Keep Open: a quit that waits for a save is then off.
    int kept_open_ = 0;

    QMenu* edit_menu_ = nullptr;
    QMenu* device_menu_ = nullptr;
    UpdateChecker* updates_ = nullptr;
    QMenu* help_menu_ = nullptr;
    QMenu* process_menu_ = nullptr;
    QMenu* layer_menu_ = nullptr;
    SelectionMenu* selection_menu_ = nullptr;
    DirectProcesses* direct_ = nullptr;
    ColourProfileOffer* colour_profile_offer_ = nullptr;
    QAction* save_action_ = nullptr;
    QAction* save_as_action_ = nullptr;
    QAction* export_action_ = nullptr;
    QAction* close_action_ = nullptr;
    QAction* minimise_action_ = nullptr;
    QAction* undo_action_ = nullptr;
    QAction* redo_action_ = nullptr;
    QAction* settings_action_ = nullptr;
    std::array<QAction*, view_commands.size()> view_actions_{};
    QAction* duplicate_action_ = nullptr;
    QAction* duplicate_history_action_ = nullptr;
    QAction* rename_action_ = nullptr;
    QAction* zoom_in_action_ = nullptr;
    QAction* zoom_out_action_ = nullptr;
    QAction* stretch_action_ = nullptr;
    /// View > Stretch Channels Together: the active window's ImageView::link_channels.
    QAction* link_channels_action_ = nullptr;
};

} // namespace starbench::app
