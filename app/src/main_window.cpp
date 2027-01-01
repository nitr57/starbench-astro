// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.h"

#include "aberration_inspector_window.h"
#include "calibration_window.h"
#include "catalogue_download.h"
#include "catalogue_settings.h"
#include "catalogue_settings_panel.h"
#include "channel_commands.h"
#include "colour_calibration_panel.h"
#include "colour_profiles.h"
#include "command_icons.h"
#include "compute_devices.h"
#include "cosmetic_correction_window.h"
#include "debayer_window.h"
#include "direct_processes.h"
#include "display_stretch.h"
#include "display_stretch_window.h"
#include "drizzle_window.h"
#include "external_tool_settings.h"
#include "external_tools_panel.h"
#include "field_illumination_window.h"
#include "file_browser_files.h"
#include "file_browser_window.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "file_targets.h"
#include "file_writes.h"
#include "floating_process_window.h"
#include "frame_review_link.h"
#include "frame_review_window.h"
#include "frame_workspace.h"
#include "gradient_tool.h"
#include "histogram_panel.h"
#include "history_panel.h"
#include "icons.h"
#include "image_comparison.h"
#include "image_drops.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "integration_window.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "learning_panel.h"
#include "line_profile_window.h"
#include "local_normalisation_window.h"
#include "log.h"
#include "main_tool_bar.h"
#include "mask_images.h"
#include "mcp_server.h"
#include "minimised_windows.h"
#include "move_tool.h"
#include "paint_tools.h"
#include "panel_dock.h"
#include "parameter_form.h"
#include "pipeline_window.h"
#include "plate_solve.h"
#include "plate_solve_window.h"
#include "preview_resolution.h"
#include "process_catalogue.h"
#include "process_icon_handle.h"
#include "process_icon_layer.h"
#include "process_icon_panel.h"
#include "process_icon_workspace.h"
#include "process_symbols.h"
#include "process_window.h"
#include "program_log.h"
#include "program_log_window.h"
#include "recent_images.h"
#include "render_cache_budget.h"
#include "running_work.h"
#include "save_losses.h"
#include "script_processes.h"
#include "selection_menu.h"
#include "selection_tools.h"
#include "settings.h"
#include "settings_dialog.h"
#include "small_widgets.h"
#include "source_texts.h"
#include "spacing.h"
#include "star_alignment_window.h"
#include "star_measurement_window.h"
#include "start_picture.h"
#include "statistics_window.h"
#include "status_line.h"
#include "steady_text.h"
#include "step_activity.h"
#include "step_feedback.h"
#include "style.h"
#include "title_bar_contents.h"
#include "tool_panel.h"
#include "transform_window.h"
#include "update_checker.h"
#include "window_edge_grip.h"
#include "window_snap.h"
#include "workflow_panel.h"
#include "workspace_background.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/preprocessing_journal.h>
#include <starbench/version.h>

#include <QAbstractButton>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDir>
#include <QDropEvent>
#include <QFileInfo>
#include <QLabel>
#include <QLocale>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QMetaObject>
#include <QMimeData>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QWindow>
#include <QWindowStateChangeEvent>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

/// Offset between windows placed one after the other.
constexpr int cascade_step = 24;
/// The property of a process window with the number of its opening, for the order of the windows.
constexpr const char* opened_property = "starbench_opened";
/// The properties of a tool window (a process window or another one opened like it): the key its
/// place is kept under, which marks it as one; whether it is resized by hand; the frame it had
/// floating, while it is minimised; and its place among the minimised windows of the workspace.
constexpr const char* place_key_property = "starbench_place_key";
constexpr const char* resizable_property = "starbench_resizable";
constexpr const char* floating_frame_property = "starbench_floating_frame";
constexpr const char* minimised_place_property = "starbench_minimised_place";

/// Where a newly opened image window goes: the first corner of a cascade from the top left of
/// the workspace (8, 8), (32, 32) ... (128, 128) that no shown window has as its own, so that
/// windows opened one after the other, also several files opened at once, never lie exactly on
/// top of each other and each keeps its title bar and name tab in view; when all are taken, the
/// corners in turn by the number of images opened.
QPoint new_window_corner(const QMdiArea& workspace, int opened) {
    constexpr int corners = 6;
    const auto corner = [](int step) {
        return QPoint(8 + cascade_step * step, 8 + cascade_step * step);
    };
    const QList<QMdiSubWindow*> windows = workspace.subWindowList();
    for (int step = 0; step < corners; ++step) {
        const QPoint at = corner(step);
        const bool taken = std::any_of(windows.begin(), windows.end(), [at](QMdiSubWindow* sub) {
            return sub->isVisible() && !sub->isMinimized() && sub->pos() == at;
        });
        if (!taken) {
            return at;
        }
    }
    return corner(opened % corners);
}

QString channels_text(std::size_t channels) {
    return QCoreApplication::translate("starbench::app::MainWindow", "%n channel(s)", nullptr,
                                       static_cast<int>(channels));
}

} // namespace

MainWindow::MainWindow(QThreadPool& pool, Settings& settings, GpuDeviceOptions device_options,
                       DeviceAtStart device_at_start, QWidget* parent)
    : QMainWindow(parent), pool_(pool), settings_(settings), section_memory_(&settings.store()),
      parameter_memory_(settings.store()), places_(&settings.store()) {
    setWindowTitle(tr("Starbench"));
    // Where the program asks for files, the File Browser's favourites and the choice of the
    // system's dialog come from these settings.
    file_dialogs::set_store(&settings.store());
    setAcceptDrops(true);
    // Tooltips show while a floating tool window is the active one, as those of the floating
    // windows do while the main window is: also in the tool windows the workspace holds.
    setAttribute(Qt::WA_AlwaysShowToolTips);
    log_ = new Log(this);
    // A save that fails after its image was closed: there is no window left that shows it.
    connect(&FileWrites::of(*log_), &FileWrites::failed_after_closing, this,
            [this](const QString& problem) {
                if (waiting_for_writes_) {
                    return;
                }
                auto* box = new QMessageBox(QMessageBox::Warning, tr("File Not Written"), problem,
                                            QMessageBox::Close, this);
                box->setObjectName(QStringLiteral("write_failed"));
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->open();
            });
    // The render caches of all open images share one budget, which follows the settings.
    render_cache_budget_ = new RenderCacheBudget(settings_.render_cache_budget(), this);
    connect(&settings_, &Settings::render_cache_changed, render_cache_budget_,
            [this] { render_cache_budget_->set_budget(settings_.render_cache_budget()); });
    report_start_step(tr("Looking for graphics devices"));
    // What a device notes for the log, such as a failed self-test of its 64-bit arithmetic, from
    // whichever thread it runs on.
    device_options.note_handler =
        [log = QPointer<Log>(log_),
         earlier = std::move(device_options.note_handler)](const std::string& note) {
            if (earlier) {
                earlier(note);
            }
            QMetaObject::invokeMethod(
                qApp,
                [log, text = QString::fromStdString(note)] {
                    if (log) {
                        log->warning(text);
                    }
                },
                Qt::QueuedConnection);
        };
    devices_ = new ComputeDevices(std::move(device_options), this);
    report_start_step(tr("Building the workspace and its panels"));
    // A stored device that the menu no longer offers (a software driver) gives way to the
    // default of the machine, which the log says after the line of the start.
    QString device_note;
    if (device_at_start == DeviceAtStart::stored) {
        device_note = devices_->choose_stored(settings_.store());
    }
    status_line_ = new StatusLine(*this);

    workspace_ = new QMdiArea(this);
    workspace_->setObjectName(QStringLiteral("workspace"));
    workspace_->setBackground(workspace_colour());
    // The logo on the empty workspace, gone while an image is open, and the images opened last
    // below it.
    recent_ = new RecentImages(settings_.store(), this);
    auto* background = new WorkspaceBackgroundPainter(
        *workspace_, [this] { return !image_windows().empty() || !workspace_previews().empty(); },
        this);
    background->show_recent_images(*recent_);
    connect(background, &WorkspaceBackgroundPainter::tutorial_requested, this,
            &MainWindow::open_tutorial);
    connect(background, &WorkspaceBackgroundPainter::recent_image_chosen, this,
            &MainWindow::open_recent);
    workspace_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    workspace_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    workspace_->setActivationOrder(QMdiArea::ActivationHistoryOrder);
    // The workspace would maximise every window activated while the active one is maximised,
    // tool windows too (held or minimised), which are never maximised; sub_window_activated does
    // so for images.
    workspace_->setOption(QMdiArea::DontMaximizeSubWindowOnActivation);
    connect(workspace_, &QMdiArea::subWindowActivated, this, &MainWindow::sub_window_activated);
    // The frames of the floating windows are a line; they are resized from a band along it, and
    // snap to each other while they are moved or resized.
    new WindowEdgeGrip(*workspace_, this);
    new WindowSnap(*workspace_, this);
    minimised_ = new MinimisedWindows(*workspace_, &settings_.store(), this);
    icons_ = new ProcessIconWorkspace(*this, *workspace_);
    connect_minimised_selection();
    image_drops_ = new ImageDrops(*this);
    comparison_ = new ImageComparison(*this);
    // The layer of the icons covers the empty workspace: a name tab dropped there makes a copy,
    // and a click on a recent image where no icon lies opens it.
    icons_->layer().installEventFilter(this);
    background->take_clicks_from(icons_->layer(),
                                 [this](QPoint point) { return !icons_->layer().icon_at(point); });
    // The user's scripts, loaded before the lists of processes are made.
    scripts_ = new ScriptLibrary(*log_, default_script_folder(), this);
    tool_panel_ = new ToolPanel(settings_.store(), this);
    connect(scripts_, &ScriptLibrary::reloaded, tool_panel_, &ToolPanel::reload_processes);
    // Open Script Folder: the File Browser at the folder, its scripts listed.
    connect(scripts_, &ScriptLibrary::show_folder_requested, this, [this](const QString& folder) {
        open_file_browser({}, folder)->set_browse_kind(browser::BrowseKind::scripts);
    });
    connect(scripts_, &ScriptLibrary::open_requested, this,
            [this](const CatalogueEntry& entry) { open_entry(entry); });
    connect(tool_panel_, &ToolPanel::open_requested, this,
            [this](const CatalogueEntry& entry) { open_entry(entry); });
    connect(tool_panel_, &ToolPanel::help_requested, this, [this](const CatalogueEntry& entry) {
        if (entry.process() != nullptr) {
            open_process_window(*entry.process())->show_help();
        }
    });
    // What letting go of a dragged entry does: no tooltip shows during a drag.
    connect(tool_panel_, &ToolPanel::explanation_changed, this,
            [this](const QString& text) { status_line_->set_explanation(tool_panel_, text); });
    connect(tool_panel_, &ToolPanel::keep_as_icon_requested, icons_,
            [this](const CatalogueEntry& entry) {
                if (entry.process() != nullptr) {
                    icons_->keep(ProcessIcon::with_defaults(*entry.process()));
                }
            });

    console_ = new ConsolePanel(*log_, this);
    // The workspace keeps all the room the panels around it do not take.
    setCentralWidget(workspace_);
    add_panels();

    // The running steps, left of the device.
    step_activity_ = new StepActivity(*this, *status_line_, settings_);
    connect(this, &MainWindow::active_image_changed, step_activity_, [this](ImageWindow* window) {
        step_activity_->set_active(window != nullptr ? &window->session() : nullptr);
    });

    auto* device_label = new QLabel(this);
    device_label->setObjectName(QStringLiteral("device_status"));
    status_line_->addPermanentWidget(device_label);
    const auto show_device = [this, device_label] {
        device_label->setText(tr("Device: %1").arg(devices_->current().name));
    };
    show_device();
    connect(devices_, &ComputeDevices::choice_changed, this, [this, show_device] {
        show_device();
        const ComputeChoice choice = devices_->current();
        const auto preview = devices_->preview_device();
        if (!choice.gpu_index && preview) {
            log_->info(
                tr("Steps and previews run on the CPU from now on, except previews of blurs, "
                   "sharpening and noise reduction, which run on %1.")
                    .arg(devices_->name(*preview)));
        } else {
            log_->info(tr("Steps and previews run on %1 from now on.").arg(choice.name));
        }
        // Each open image whose layers render differently with the new choice renders them
        // again, so that it shows what saving writes.
        for (ImageWindow* window : image_windows()) {
            window->session().device_choice_changed();
        }
    });

    build_menus();
    arrangement_->restore_default();
    update_actions();
    // At rest the status line says what the active tool does.
    const SelectionTools& tools = selection_menu_->tools();
    connect(&tools, &SelectionTools::hint_changed, status_line_, &StatusLine::set_hint);
    status_line_->set_hint(tools.hint());

    if (const ComputeChoice choice = devices_->current(); choice.gpu_index) {
        log_->info(tr("Starbench %1. Steps and previews run on %2; the Device menu chooses the CPU "
                      "or another device.")
                       .arg(to_qstring(version()), choice.name));
    } else if (const auto preview = devices_->preview_device()) {
        log_->info(tr("Starbench %1. Steps and previews run on the CPU, except previews of blurs, "
                      "sharpening and noise reduction, which run on %2; the Device menu chooses a "
                      "GPU device.")
                       .arg(to_qstring(version()), devices_->name(*preview)));
    } else {
        log_->info(tr("Starbench %1. Steps and previews run on the CPU; the Device menu chooses a "
                      "GPU device.")
                       .arg(to_qstring(version())));
    }
    if (devices_->devices().devices.empty()) {
        log_->info(
            tr("No GPU device can be used: %1").arg(to_qstring(devices_->devices().problem)));
    }
    if (!device_note.isEmpty()) {
        log_->info(device_note);
    }

    // The history storage reports from its own thread; asking it is cheap.
    history_events_ = new QTimer(this);
    history_events_->setInterval(500);
    connect(history_events_, &QTimer::timeout, this, &MainWindow::log_history_events);
    history_events_->start();

    // Runs only when the user has switched it on.
    mcp_server_ = new McpServer(*this, settings_, pool_, this);

    // A floating tool window being activated changes what the window menus act on.
    connect(qApp, &QGuiApplication::focusWindowChanged, this, &MainWindow::update_actions);

    // The programs of external tools and their time limit, as the user set them.
    apply_external_tools(stored_external_tools(settings_.store()));
}

void MainWindow::log_history_events() {
    for (const HistoryEvent& event : settings_.storage().take_events()) {
        if (event.kind == HistoryEvent::Kind::disk_in_use) {
            log_->info(to_qstring(event.message));
        } else {
            log_->warning(to_qstring(event.message));
        }
    }
}

SettingsDialog* MainWindow::open_settings() {
    if (settings_dialog_ == nullptr) {
        settings_dialog_ = new SettingsDialog(settings_, this);
        settings_dialog_->setAttribute(Qt::WA_DeleteOnClose);
        updates_->extend(*settings_dialog_);
        mcp_server_->extend(*settings_dialog_);
        auto* catalogue = new CatalogueSettingsPanel(settings_.store(), catalogue_cache_folder(),
                                                     settings_dialog_);
        catalogue_panel_ = catalogue;
        settings_dialog_->add_part(tr("Star Catalogue"), catalogue);
        connect(settings_dialog_, &QDialog::accepted, catalogue, &CatalogueSettingsPanel::store);
        connect(catalogue, &CatalogueSettingsPanel::download_requested, this,
                &MainWindow::open_catalogue_download);
        connect(catalogue, &CatalogueSettingsPanel::choice_changed, this, [this] {
            if (catalogue_download_ != nullptr) {
                catalogue_download_->refresh();
            }
        });
        // The download window opened from the settings dialog is its child, so that the
        // dialog's modality leaves it usable; when the dialog closes, it moves to this window.
        connect(settings_dialog_, &QDialog::finished, this, [this] {
            if (catalogue_download_ != nullptr &&
                catalogue_download_->parentWidget() == settings_dialog_.data()) {
                const bool shown = catalogue_download_->isVisible();
                const QPoint place = catalogue_download_->pos();
                catalogue_download_->setParent(this, catalogue_download_->windowFlags());
                catalogue_download_->move(place);
                if (shown) {
                    catalogue_download_->show();
                }
            }
            if (catalogue_download_ != nullptr) {
                // The choice is stored now, or dropped.
                QTimer::singleShot(0, catalogue_download_, [this] {
                    if (catalogue_download_ != nullptr) {
                        catalogue_download_->refresh();
                    }
                });
            }
        });
        auto* external_tools = new ExternalToolsPanel(settings_.store(), pool_, settings_dialog_);
        settings_dialog_->add_part(tr("External Tools"), external_tools);
        connect(settings_dialog_, &QDialog::accepted, external_tools, &ExternalToolsPanel::store);
        connect(settings_dialog_, &QDialog::rejected, external_tools, &ExternalToolsPanel::restore);
        // The tool panel says which bridges' programs are not found, and leaves out the processes
        // hidden now.
        connect(settings_dialog_, &QDialog::finished, tool_panel_,
                &ToolPanel::refresh_availability);
        settings_dialog_->open();
    } else {
        settings_dialog_->raise();
        settings_dialog_->activateWindow();
    }
    return settings_dialog_;
}

CatalogueDownloadWindow* MainWindow::open_catalogue_download() {
    if (catalogue_download_ == nullptr) {
        CatalogueDownloadWindow::Context context;
        context.choice = [this] {
            // The open settings dialog's choice, before it is stored.
            if (catalogue_panel_ != nullptr && settings_dialog_ != nullptr &&
                settings_dialog_->isVisible()) {
                return catalogue_panel_->choice();
            }
            return stored_catalogue_choice(settings_.store());
        };
        context.image_region = [this]() -> std::optional<ImageRegion> {
            const ImageWindow* active = active_image_window();
            if (active == nullptr) {
                return std::nullopt;
            }
            const Document& document = active->session().document();
            return image_region(document.metadata(), document.width(), document.height(),
                                active->session().name());
        };
        QWidget* parent = this;
        if (settings_dialog_ != nullptr && settings_dialog_->isVisible()) {
            parent = settings_dialog_;
        }
        catalogue_download_ = new CatalogueDownloadWindow(*catalogue_downloader_, settings_.store(),
                                                          pool_, std::move(context), parent);
        catalogue_download_->setAttribute(Qt::WA_DeleteOnClose);
        catalogue_download_->setModal(false);
        connect(this, &MainWindow::active_image_changed, catalogue_download_,
                &CatalogueDownloadWindow::refresh);
        catalogue_download_->refresh();
        catalogue_download_->show();
    } else {
        catalogue_download_->refresh();
        catalogue_download_->show();
        catalogue_download_->raise();
        catalogue_download_->activateWindow();
    }
    return catalogue_download_;
}

RunInformation MainWindow::run_information() const {
    RunInformation run;
    run.devices = devices_;
    run.pool_threads = pool_.maxThreadCount();
    run.settings_file = QDir::toNativeSeparators(settings_.store().fileName());
    if (const HistoryChoice history = settings_.effective_history(); history.use_folder) {
        run.history_folder = QDir::toNativeSeparators(history.folder);
    }
    run.catalogue_cache = QDir::toNativeSeparators(catalogue_cache_folder());
    run.local_catalogue = QDir::toNativeSeparators(
        effective_local_folder(stored_catalogue_choice(settings_.store())));
    run.process_icons_file = QDir::toNativeSeparators(icons_->icons().store_file());
    return run;
}

AboutDialog* MainWindow::open_about(AboutDialog::Page page) {
    if (about_dialog_ == nullptr) {
        about_dialog_ = new AboutDialog(run_information(), this);
        about_dialog_->setAttribute(Qt::WA_DeleteOnClose);
        about_dialog_->show_page(page);
        about_dialog_->open();
    } else {
        about_dialog_->show_page(page);
        about_dialog_->raise();
        about_dialog_->activateWindow();
    }
    return about_dialog_;
}

ProgramLogWindow* MainWindow::open_program_log() {
    if (program_log_ != nullptr) {
        show_tool_window(program_log_);
        return program_log_;
    }
    auto* window = new ProgramLogWindow(*log_, ProgramLogFile::current_folder());
    program_log_ = window;
    // Open Log Folder: the File Browser at the folder, its texts and logs listed.
    connect(window, &ProgramLogWindow::show_folder_requested, this, [this](const QString& folder) {
        open_file_browser({}, folder)->set_browse_kind(browser::BrowseKind::texts);
    });
    open_tool_window(window, QStringLiteral("program_log"), true, window->sizeHint());
    return window;
}

MainWindow::~MainWindow() {
    if (file_dialogs::store() == &settings_.store()) {
        file_dialogs::set_store(nullptr);
    }
    // The parts of the window are destroyed after its members; what they signal on the way must
    // not reach the window any more.
    disconnect(qApp, nullptr, this, nullptr);
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
    // The frames of the tool windows go before the members their forms remember sections in.
    for (const QPointer<FloatingProcessWindow>& floating : std::vector(floating_)) {
        delete floating.data();
    }
}

void MainWindow::open_entry(const CatalogueEntry& entry) {
    if (const Process* process = entry.process()) {
        // A process without parameters has nothing to set in a window: it is applied at once.
        if (applies_at_once(process->declaration())) {
            direct_->apply_to_active(*process);
            return;
        }
        start_preview(*open_process_window(*process));
    } else if (const CatalogueCommand* command = entry.command()) {
        if (command->identifier == "statistics") {
            open_statistics_window();
            tool_panel_->note_used(entry);
        } else if (command->identifier == "line_profile") {
            open_line_profile_window();
            tool_panel_->note_used(entry);
        } else if (command->identifier == "star_measurement") {
            open_star_measurement_window();
            tool_panel_->note_used(entry);
        } else if (command->identifier == "aberration_inspector") {
            open_aberration_inspector_window();
            tool_panel_->note_used(entry);
        } else if (command->identifier == "field_illumination") {
            open_field_illumination_window();
            tool_panel_->note_used(entry);
        } else if (command->identifier == "frame_review") {
            open_frame_review_window();
            tool_panel_->note_used(entry);
        } else if (find_icon_command(command->identifier) != nullptr) {
            open_command_window(command->identifier);
        } else {
            channel_commands_->run(command->identifier);
        }
    }
}

void MainWindow::open_command_for(const CatalogueCommand& command, ImageWindow& image) {
    activate(&image);
    open_entry(command);
    // A window that follows the active image shows this one now; a pinned one would not.
    ImageSession* session = &image.session();
    if (command.identifier == "statistics" && statistics_ != nullptr &&
        statistics_->pinned() != nullptr) {
        statistics_->pin(session);
    }
    if (command.identifier == "line_profile" && line_profile_ != nullptr &&
        line_profile_->pinned() != nullptr) {
        line_profile_->pin(session);
    }
    for (StarFieldWindow* window : std::initializer_list<StarFieldWindow*>{
             command.identifier == "star_measurement" ? star_measurement_window() : nullptr,
             command.identifier == "aberration_inspector" ? aberration_inspector_window()
                                                          : nullptr}) {
        if (window != nullptr && window->pinned() != nullptr) {
            window->pin(session);
        }
    }
    if (command.identifier == "field_illumination" && field_illumination_ != nullptr &&
        field_illumination_->pinned() != nullptr) {
        field_illumination_->pin(session);
    }
}

void MainWindow::build_menus() {
    QMenu* file = menuBar()->addMenu(tr("&File"));
    QAction* open = file->addAction(tr("&Open..."), this, &MainWindow::choose_files);
    open->setObjectName(QStringLiteral("open_action"));
    open->setShortcut(QKeySequence::Open);
    open->setStatusTip(tr("Opens images. A double-click on the empty workspace does the same."));
    // A double-click on the empty workspace opens images, as the menu does.
    connect(icons_, &ProcessIconWorkspace::background_double_clicked, open, &QAction::trigger);
    QMenu* open_recent_menu = file->addMenu(tr("Open &Recent"));
    open_recent_menu->setObjectName(QStringLiteral("open_recent_menu"));
    fill_open_recent_menu(*open_recent_menu, *recent_,
                          [this](const QString& path) { open_recent(path); });
    QAction* browse =
        file->addAction(tr("&Browse Files..."), this, [this] { open_file_browser(); });
    browse->setObjectName(QStringLiteral("browse_files_action"));
    browse->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    browse->setStatusTip(tr("Lists the image files of a folder with what their headers say, to "
                            "open them or add them to a window of frames."));
    // The Browse... buttons of the windows of frames.
    connect(&FileTargets::instance(), &FileTargets::browse_requested, this,
            [this](const QString& target, const QString& folder) {
                open_file_browser(target, folder);
            });
    // Review... of the File Browser and of the windows of frames.
    FrameReviews::instance().set_handler(
        [window = QPointer<MainWindow>(this)](const FrameReviewRequest& request) {
            if (window != nullptr) {
                window->open_frame_review(request);
            }
        });
    // Works on files rather than on open images, as Open does: makes masters and calibrated
    // lights in a folder.
    QAction* preprocessing =
        file->addAction(tr("&Preprocessing..."), this, [this] { open_preprocessing_window(); });
    preprocessing->setObjectName(QStringLiteral("preprocessing_action"));
    preprocessing->setStatusTip(tr("Makes masters from bias, dark and flat frames and calibrates "
                                   "light frames with them, in a window of its own."));
    save_action_ = file->addAction(tr("&Save"), this,
                                   [this] { save_image_file(active_image_window(), false); });
    save_action_->setObjectName(QStringLiteral("save_image"));
    save_action_->setShortcut(QKeySequence::Save);
    save_as_action_ = file->addAction(tr("Save &As..."), this,
                                      [this] { save_image_file(active_image_window(), true); });
    save_as_action_->setShortcut(QKeySequence::SaveAs);
    export_action_ = file->addAction(tr("&Export..."), this, &MainWindow::choose_export_file);
    export_action_->setObjectName(QStringLiteral("export_image"));
    export_action_->setStatusTip(tr("Writes the active image, its layers flattened, to a PNG or "
                                    "JPEG file for sharing; the image keeps its own file."));
    add_workspace_actions(*file);
    close_action_ = file->addAction(tr("&Close"), this, [this] {
        // The active window: a tool window, held or floating, or the active one of the workspace.
        if (FloatingProcessWindow* floating = active_floating_window()) {
            floating->close();
        } else if (QMdiSubWindow* sub = workspace_->activeSubWindow()) {
            sub->close();
        }
    });
    close_action_->setObjectName(QStringLiteral("close_window"));
    close_action_->setShortcut(QKeySequence::Close);
    QAction* close_images =
        file->addAction(tr("Close All &Images"), this, &MainWindow::close_all_images);
    close_images->setObjectName(QStringLiteral("close_all_images"));
    close_images->setStatusTip(
        tr("Closes every open image, asking once about unsaved changes; the process windows "
           "stay."));
    QAction* close_processes = file->addAction(tr("Close All Process &Windows"), this,
                                               &MainWindow::close_all_process_windows);
    close_processes->setObjectName(QStringLiteral("close_all_process_windows"));
    close_processes->setStatusTip(
        tr("Closes every process and tool window, floating, held or minimised; the images and "
           "the panels stay."));
    // Offered where there is something to close; triggered without, they do nothing.
    connect(file, &QMenu::aboutToShow, this, [this, close_images, close_processes] {
        close_images->setEnabled(!image_windows().empty() || !workspace_previews().empty());
        close_processes->setEnabled(
            !tool_sub_windows().empty() ||
            std::any_of(floating_.begin(), floating_.end(),
                        [](const auto& floating) { return floating != nullptr; }));
    });
    file->addSeparator();
    duplicate_action_ = file->addAction(tr("&Duplicate"), this, [this] {
        if (ImageWindow* window = active_image_window()) {
            duplicate_image(window);
        }
    });
    duplicate_action_->setObjectName(QStringLiteral("duplicate_image"));
    duplicate_action_->setStatusTip(
        tr("Opens a copy of the active image with its layers and selection, without a file."));
    duplicate_history_action_ = file->addAction(tr("Duplicate with Hi&story"), this, [this] {
        if (ImageWindow* window = active_image_window()) {
            duplicate_image(window, std::nullopt, true);
        }
    });
    duplicate_history_action_->setObjectName(QStringLiteral("duplicate_image_with_history"));
    duplicate_history_action_->setStatusTip(
        tr("Opens a copy of the active image with its layers, selection and history: the same "
           "steps with undo and redo, without a file."));
    rename_action_ = file->addAction(tr("&Rename..."), this, [this] {
        if (ImageWindow* window = active_image_window()) {
            window->start_rename();
        }
    });
    rename_action_->setObjectName(QStringLiteral("rename_image"));
    rename_action_->setStatusTip(
        tr("Gives the active image a name of its own; its file keeps the name it has."));
    // File › Channels: combine, split, extract
    channel_commands_ = new ChannelCommands(*this, *file);
    plate_solve_ = new PlateSolveCommand(*this, pool_, settings_.store());
    catalogue_downloader_ = new CatalogueDownloader(catalogue_cache_folder(), {}, this);
    file->addSeparator();
    file->addAction(icons_->load_action());
    file->addAction(icons_->save_action());
    file->addSeparator();
    QAction* quit = file->addAction(tr("&Quit"), this, &QWidget::close);
    quit->setShortcut(QKeySequence::Quit);
    quit->setMenuRole(QAction::QuitRole);

    QMenu* edit = menuBar()->addMenu(tr("&Edit"));
    edit->setObjectName(QStringLiteral("edit_menu"));
    edit_menu_ = edit;
    undo_action_ = edit->addAction(tr("&Undo"), this, [this] {
        if (ImageWindow* window = active_image_window()) {
            window->session().undo(this);
        }
    });
    undo_action_->setObjectName(QStringLiteral("undo"));
    undo_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Z));
    redo_action_ = edit->addAction(tr("&Redo"), this, [this] {
        if (ImageWindow* window = active_image_window()) {
            window->session().redo(this);
        }
    });
    redo_action_->setObjectName(QStringLiteral("redo"));
    redo_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z));
    edit->addSeparator();
    settings_action_ = edit->addAction(tr("Se&ttings..."), this, [this] { open_settings(); });
    settings_action_->setObjectName(QStringLiteral("settings"));
    settings_action_->setShortcut(QKeySequence::Preferences);
    settings_action_->setMenuRole(QAction::PreferencesRole);
    settings_action_->setStatusTip(
        tr("Chooses where and how much the history keeps of earlier states."));

    QMenu* view = menuBar()->addMenu(tr("&View"));
    const auto on_view = [this](void (ImageView::*action)()) {
        return [this, action] {
            if (ImageWindow* window = active_image_window()) {
                (window->view().*action)();
            }
        };
    };
    // The commands of the strip of the image windows, on the active one.
    for (std::size_t i = 0; i < view_commands.size(); ++i) {
        const ViewCommand command = view_commands[i];
        QAction* action = view->addAction(view_command_text(command), this, [this, command] {
            if (ImageWindow* window = active_image_window()) {
                window->run(command);
            }
        });
        action->setObjectName(view_command_object_name(command));
        action->setShortcut(view_command_shortcut(command));
        action->setStatusTip(view_command_tip(command));
        view_actions_[i] = action;
    }
    zoom_in_action_ = view->addAction(tr("Zoom &In"), this, on_view(&ImageView::zoom_in));
    zoom_in_action_->setShortcut(QKeySequence::ZoomIn);
    zoom_out_action_ = view->addAction(tr("Zoom &Out"), this, on_view(&ImageView::zoom_out));
    zoom_out_action_->setShortcut(QKeySequence::ZoomOut);
    view->addMenu(image_drops_->match_view_menu());
    view->addMenu(comparison_->menu());
    view->addSeparator();
    stretch_action_ = view->addAction(tr("Display &Stretch"));
    stretch_action_->setObjectName(QStringLiteral("toggle_display_stretch"));
    stretch_action_->setCheckable(true);
    // Ctrl+A switches it on and off. Lists that select several rows keep the key, as text
    // fields do.
    stretch_action_->setShortcut(display_stretch_shortcut());
    QCoreApplication::instance()->installEventFilter(new SelectAllInLists(this));
    stretch_action_->setStatusTip(
        tr("Switches the display stretch of the image window: on, the image is brightened for "
           "the screen without changing its data; off, it is shown as it is."));
    connect(stretch_action_, &QAction::toggled, this, [this](bool on) {
        if (ImageWindow* window = active_image_window()) {
            window->view().set_display_stretch(on);
        }
    });
    // How the display stretch takes the channels of a colour image: a switch of each window
    // beside the display stretch's own; its tips are set by update_actions.
    link_channels_action_ = view->addAction(tr("Str&etch Channels Together"));
    link_channels_action_->setObjectName(QStringLiteral("display_stretch_linked"));
    link_channels_action_->setCheckable(true);
    link_channels_action_->setChecked(true);
    connect(link_channels_action_, &QAction::toggled, this, [this](bool linked) {
        if (ImageWindow* window = active_image_window()) {
            window->view().set_link_channels(linked);
        }
    });
    QAction* adjust_stretch = view->addAction(tr("&Adjust Display Stretch..."), this,
                                              [this] { open_display_stretch_window(); });
    adjust_stretch->setObjectName(QStringLiteral("display_stretch_window"));
    adjust_stretch->setStatusTip(
        tr("Opens the window Display Stretch: the histogram of what the active image window "
           "shows, with the points of its display stretch to set by hand or automatically."));
    // The Preview of the process window, from the keyboard: before and after without reaching
    // for the switch, also while the image window is the one in front.
    QAction* preview = view->addAction(tr("Previe&w On or Off"), this, [this] {
        if (QCheckBox* box = preview_switch()) {
            box->setChecked(!box->isChecked());
        }
    });
    preview->setObjectName(QStringLiteral("switch_preview"));
    preview->setShortcut(preview_shortcut());
    preview->setStatusTip(tr("Switches the Preview of the process window in front on or off; "
                             "while an image window is in front, that of the process window "
                             "that previews, or of the one opened last."));
    // How finely a preview first follows a change: one choice for all images, kept in the
    // settings (preview_resolution.h).
    QMenu* resolution_menu = view->addMenu(tr("&Preview Resolution"));
    resolution_menu->setObjectName(QStringLiteral("preview_resolution_menu"));
    auto* resolutions = new QActionGroup(resolution_menu);
    for (const PreviewResolution resolution : all_preview_resolutions) {
        QAction* action = resolution_menu->addAction(resolution_name(resolution));
        action->setObjectName(QStringLiteral("preview_resolution_") +
                              QString::number(static_cast<int>(resolution)));
        action->setCheckable(true);
        action->setData(static_cast<int>(resolution));
        action->setChecked(resolution == settings_.preview_resolution());
        action->setStatusTip(resolution_tip(resolution));
        resolutions->addAction(action);
        connect(action, &QAction::triggered, this,
                [this, resolution] { settings_.set_preview_resolution(resolution); });
    }
    connect(&settings_, &Settings::preview_resolution_changed, resolutions,
            [resolutions](PreviewResolution chosen) {
                for (QAction* action : resolutions->actions()) {
                    action->setChecked(action->data().toInt() == static_cast<int>(chosen));
                }
            });
    view->addSeparator();
    // The panels: shown unfolded, or hidden.
    PanelArrangement& panels = *arrangement_;
    view->addAction(panels.view_action(*panels.dock(QStringLiteral("console_dock")), tr("&Console"),
                                       QStringLiteral("show_console"), QKeySequence(),
                                       tr("Shows the messages of the program, or hides them.")));
    view->addAction(panels.view_action(*panels.dock(QStringLiteral("history_dock")), tr("&History"),
                                       QStringLiteral("show_history"),
                                       QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H),
                                       tr("Shows the history of the active image, or hides it.")));
    auto* variants = view->addAction(tr("Variants…"), history_, &HistoryPanel::show_variants);
    variants->setObjectName(QStringLiteral("show_variants"));
    variants->setEnabled(active_image_window() != nullptr);
    connect(this, &MainWindow::active_image_changed, variants,
            [variants](ImageWindow* window) { variants->setEnabled(window != nullptr); });
    view->addAction(panels.view_action(*panels.dock(QStringLiteral("layers_dock")), tr("&Layers"),
                                       QStringLiteral("show_layers"),
                                       QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L),
                                       tr("Shows the layers of the active image, or hides them.")));
    view->addAction(panels.view_action(
        *panels.dock(QStringLiteral("histogram_dock")), tr("Histo&gram"),
        QStringLiteral("show_histogram"), QKeySequence(),
        tr("Shows the histogram of the active image as its view shows it, or hides it.")));
    view->addAction(panels.view_action(*panels.dock(QStringLiteral("tool_panel_dock")),
                                       tr("&Tool Panel"), QStringLiteral("show_tool_panel"),
                                       QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T),
                                       tr("Shows the list of processes, or hides it.")));
    view->addAction(panels.view_action(
        *panels.dock(QStringLiteral("process_icon_dock")), tr("P&rocess Icons"),
        QStringLiteral("show_process_icon_panel"), QKeySequence(),
        tr("Shows the process icons of the workspace as a list, or hides it. The list can float "
           "on a second screen.")));
    const auto workflows = [this] {
        auto* panel = findChild<WorkflowPanel*>();
        if (!panel)
            panel = new WorkflowPanel(*this);
        return panel;
    };
    auto* guide = view->addAction(tr("Workflows"), this, [this, workflows] {
        auto* dock = arrangement_->dock(QStringLiteral("workflow_dock"));
        if (dock && dock->isVisible() && !dock->folded())
            dock->hide();
        else
            workflows()->show_guide();
    });
    guide->setObjectName(QStringLiteral("show_workflows"));
    connect(history_, &HistoryPanel::workflow_requested, this, [workflows] {
        workflows()->show_guide();
        workflows()->from_history();
    });
    connect(this, &MainWindow::image_opened, this, [workflows](ImageWindow* window) {
        if (!window->session().document().archive().workflow.empty())
            workflows()->show_guide();
    });
    view->addAction(panels.default_action());
    view->addAction(panels.lock_action());
    // What is disabled says why in its tip: Default Arrangement while the arrangement is locked,
    // Match View of and Compare Images with too few images open.
    view->setToolTipsVisible(true);
    QAction* find = view->addAction(tr("&Find Process..."), this, [this] {
        // A hidden tool panel is shown first.
        arrangement_->show_panel(*arrangement_->dock(QStringLiteral("tool_panel_dock")), true);
        tool_panel_->focus_search();
    });
    find->setObjectName(QStringLiteral("find_process"));
    find->setShortcut(QKeySequence::Find);
    find->setStatusTip(tr("Searches the processes in the tool panel by name and summary."));
    // The process window in front onto the workspace, or back onto the screen: as its bar's
    // button and menu do, from the keyboard, also while a floating window is the active one.
    minimise_action_ = view->addAction(tr("Mi&nimise Process Window"), this, [this] {
        QWidget* window = current_tool_window();
        if (window == nullptr) {
            return;
        }
        if (floating_window_of(window) != nullptr) {
            minimise_process_window(window);
        } else {
            restore_process_window(window);
        }
    });
    minimise_action_->setObjectName(QStringLiteral("minimise_process_window"));
    minimise_action_->setShortcut(FloatingProcessWindow::minimise_shortcut());
    minimise_action_->setEnabled(false);
    minimise_action_->setStatusTip(tr("Minimises the process window in front onto the "
                                      "workspace, or lets the minimised one in front float "
                                      "again where it was."));
    // From one image to the next, in the order they were opened, so that the same keys always
    // lead to the same image: for comparing images in place.
    view->addSeparator();
    QAction* next_image = view->addAction(tr("Ne&xt Image"), this, [this] { step_image(1); });
    next_image->setObjectName(QStringLiteral("next_image"));
    next_image->setShortcuts(
        {QKeySequence(Qt::CTRL | Qt::Key_PageDown), QKeySequence(Qt::CTRL | Qt::Key_Tab)});
    next_image->setStatusTip(tr("Activates the image opened after the active one, the first "
                                "after the last. Minimised images are passed over. While the "
                                "active image is compared, only the compared images."));
    QAction* previous_image =
        view->addAction(tr("Pre&vious Image"), this, [this] { step_image(-1); });
    previous_image->setObjectName(QStringLiteral("previous_image"));
    previous_image->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_PageUp),
                                  QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab)});
    previous_image->setStatusTip(tr("Activates the image opened before the active one, the "
                                    "last before the first. Minimised images are passed over. "
                                    "While the active image is compared, only the compared "
                                    "images."));
    // Several images at once without placing each window by hand.
    QMenu* arrange = view->addMenu(tr("Arran&ge Windows"));
    arrange->setObjectName(QStringLiteral("arrange_windows"));
    const auto add_arrangement = [this, arrange](const QString& text, const char* name,
                                                 const QString& tip,
                                                 WindowArrangement arrangement) {
        QAction* action = arrange->addAction(
            text, this, [this, arrangement] { arrange_image_windows(arrangement); });
        action->setObjectName(QLatin1String(name));
        action->setStatusTip(tip);
    };
    add_arrangement(tr("&Side by Side"), "arrange_side_by_side",
                    tr("Puts the image windows that are not minimised side by side across the "
                       "workspace, one column each, and fits each image into its window."),
                    WindowArrangement::side_by_side);
    add_arrangement(tr("&Grid"), "arrange_grid",
                    tr("Puts the image windows that are not minimised in a grid that fills the "
                       "workspace, and fits each image into its window."),
                    WindowArrangement::grid);
    add_arrangement(tr("&Cascade"), "arrange_cascade",
                    tr("Stacks the image windows that are not minimised at the same size, each "
                       "a little to the right and down of the one before, so that every title "
                       "shows."),
                    WindowArrangement::cascade);
    view->addSeparator();
    view->addAction(icons_->in_front_action());
    view->addAction(icons_->arrange_action());

    // The processes and commands in the groups of the tool panel, from the same table, one
    // submenu each, also for a group of one process, so that every entry is found where the
    // panel lists it.
    build_astronomy_menu(*view);
    process_menu_ = menuBar()->addMenu(tr("&Process"));
    // The search of the tool panel first: the menu is where a process is looked for by name.
    process_menu_->addAction(find);
    // An entry of the menu: prefix keeps the object names of the entries in the two lists apart
    // from those in the groups, which are the identifiers alone. A process applied at once is
    // the one action of direct_processes.h in every list, with its shortcut.
    direct_ = new DirectProcesses(*this);
    colour_profile_offer_ = new ColourProfileOffer(*this);
    const auto add_entry = [this](QMenu& menu, const CatalogueEntry& entry, const char* prefix) {
        if (QAction* direct =
                entry.process() != nullptr ? direct_->action(*entry.process()) : nullptr) {
            menu.addAction(direct);
            // Its tip says why it is disabled.
            menu.setToolTipsVisible(true);
            return;
        }
        QAction* action = menu.addAction(process_symbol_icon(entry.identifier()), entry.label());
        action->setObjectName(QLatin1String(prefix) + to_qstring(entry.identifier()));
        action->setStatusTip(entry.summary());
        connect(action, &QAction::triggered, this, [this, entry] { open_entry(entry); });
    };
    const std::vector<CatalogueGroup> groups =
        catalogue_groups(all_processes(), catalogue_commands());
    // Those used last, as at the top of the tool panel; filled when the menu opens.
    QMenu* recent = process_menu_->addMenu(tr("&Recently Used"));
    recent->setObjectName(QStringLiteral("recent_processes"));
    connect(recent, &QMenu::aboutToShow, this, [this, recent, add_entry] {
        recent->clear();
        for (const CatalogueEntry& entry : tool_panel_->recent()) {
            add_entry(*recent, entry, "recent_");
        }
        if (recent->isEmpty()) {
            recent->addAction(tr("No process was used yet"))->setEnabled(false);
        }
    });
    // All of them in one list by name, for who knows the name but not the group.
    QMenu* all = process_menu_->addMenu(tr("&All Processes"));
    all->setObjectName(QStringLiteral("all_processes"));
    std::vector<CatalogueEntry> by_name;
    for (const CatalogueGroup& group : groups) {
        by_name.insert(by_name.end(), group.entries.begin(), group.entries.end());
    }
    std::stable_sort(by_name.begin(), by_name.end(),
                     [](const CatalogueEntry& a, const CatalogueEntry& b) {
                         return a.label().compare(b.label(), Qt::CaseInsensitive) < 0;
                     });
    for (const CatalogueEntry& entry : by_name) {
        add_entry(*all, entry, "all_");
    }
    process_menu_->addSeparator();
    for (const CatalogueGroup& group : groups) {
        QString title = group.title;
        QMenu* submenu =
            process_menu_->addMenu(title.replace(QLatin1Char('&'), QStringLiteral("&&")));
        for (const CatalogueEntry& entry : group.entries) {
            add_entry(*submenu, entry, "");
        }
    }

    // The user's scripts in a menu of their own, listed afresh each time it opens
    // (script_processes.h).
    scripts_->attach_menu(*menuBar()->addMenu(tr("S&cripts")));

    selection_menu_ = new SelectionMenu(*this, menuBar()->addMenu(tr("&Selection")));
    QSlider* tint = layers_->tint_slider();
    tint->setValue(selection_menu_->tint_opacity());
    connect(tint, &QSlider::valueChanged, selection_menu_, &SelectionMenu::set_tint_opacity);
    connect(selection_menu_, &SelectionMenu::tint_opacity_changed, tint, &QSlider::setValue);

    // Undo and redo are also the buttons of the first tool bar.
    undo_action_->setIcon(line_icon(Icon::undo));
    redo_action_->setIcon(line_icon(Icon::redo));
    selection_menu_->tools().put_commands_first({undo_action_, redo_action_});
    // The tool bars and the options of the active tool, at the top by default; the View menu
    // shows and hides each bar.
    arrangement_->add_tool_bars(selection_menu_->tools().tool_bars(),
                                *selection_menu_->tools().options_bar());
    view->insertMenu(panels.default_action(), arrangement_->tool_bars_menu());
    // Open, Save As and Show Selection Only with their names in the first bar, an option of the
    // View menu (main_tool_bar.h).
    auto* main_bar =
        new MainToolBar(*this, *arrangement_, *selection_menu_->tools().options_bar(),
                        {open, save_as_action_, undo_action_,
                         selection_menu_->action(QStringLiteral("overlay_selection_only"))},
                        settings_.store());
    view->insertAction(arrangement_->tool_bars_menu()->menuAction(), main_bar->switch_action());

    layer_menu_ = menuBar()->addMenu(tr("&Layer"));
    layer_menu_->setObjectName(QStringLiteral("layer_menu"));
    layers_->actions().fill_menu(layer_menu_);
    {
        // The painting tools work on layers.
        const SelectionTools& painting = selection_menu_->tools();
        layer_menu_->addSeparator();
        layer_menu_->addAction(painting.action(SelectionTool::brush));
        layer_menu_->addAction(painting.action(SelectionTool::eraser));
        layer_menu_->addAction(painting.action(SelectionTool::clone_stamp));
        layer_menu_->addAction(painting.action(SelectionTool::healing_brush));
        layer_menu_->addAction(painting.action(SelectionTool::spot_healing_brush));
        layer_menu_->addAction(painting.paint_tools().smaller_action());
        layer_menu_->addAction(painting.paint_tools().larger_action());
        layer_menu_->addAction(painting.paint_tools().softer_action());
        layer_menu_->addAction(painting.paint_tools().harder_action());
        layer_menu_->addAction(painting.action(SelectionTool::gradient));
        layer_menu_->addAction(painting.gradient_tools().fill_action());
        layer_menu_->addSeparator();
        layer_menu_->addAction(painting.action(SelectionTool::move));
        layer_menu_->addMenu(painting.move_tools().transform_menu());
    }

    device_menu_ = menuBar()->addMenu(tr("&Device"));
    build_device_menu();

    // Last, as on every system; on macOS the About entry moves into the application menu.
    help_menu_ = menuBar()->addMenu(tr("&Help"));
    help_menu_->setObjectName(QStringLiteral("help_menu"));
    QAction* about = help_menu_->addAction(tr("&About Starbench"), this, [this] { open_about(); });
    about->setObjectName(QStringLiteral("about_starbench"));
    about->setMenuRole(QAction::AboutRole);
    about->setStatusTip(tr("Shows the version, the licence and the system information for a "
                           "bug report."));
    QAction* whats_new = help_menu_->addAction(
        tr("&What's New"), this, [this] { open_about(AboutDialog::Page::whats_new); });
    whats_new->setObjectName(QStringLiteral("whats_new_action"));
    whats_new->setMenuRole(QAction::NoRole);
    whats_new->setStatusTip(tr("Lists what each version of Starbench added, changed and fixed, "
                               "the changes of this build first."));
    QAction* licences = help_menu_->addAction(tr("&Licences"), this,
                                              [this] { open_about(AboutDialog::Page::licences); });
    licences->setObjectName(QStringLiteral("licences_action"));
    licences->setMenuRole(QAction::NoRole);
    licences->setStatusTip(tr("Lists the software and data of other authors in Starbench with "
                              "their licences, and shows each licence text."));
    QAction* acknowledgements = help_menu_->addAction(
        tr("A&cknowledgements"), this, [this] { open_about(AboutDialog::Page::acknowledgements); });
    acknowledgements->setObjectName(QStringLiteral("acknowledgements_action"));
    acknowledgements->setMenuRole(QAction::NoRole);
    acknowledgements->setStatusTip(
        tr("Shows the data sources of Starbench with the credit their terms ask for."));
    help_menu_->addSeparator();
    updates_ = new UpdateChecker(*this, *help_menu_, settings_.store());
    auto* tutorials = help_menu_->addAction(tr("&Tutorials"), this, &MainWindow::open_tutorial);
    tutorials->setObjectName(QStringLiteral("tutorials"));
    tutorials->setMenuRole(QAction::NoRole);
    tutorials->setStatusTip(tr("Choose a tutorial and see which ones you have completed."));
    QAction* program_log =
        help_menu_->addAction(tr("Show &Program Log"), this, [this] { open_program_log(); });
    program_log->setObjectName(QStringLiteral("show_program_log"));
    program_log->setMenuRole(QAction::NoRole);
    program_log->setStatusTip(tr("Shows the messages of this run with the details the console "
                                 "leaves out, to read and to pass on with a problem report."));
}

void MainWindow::build_device_menu() {
    auto* group = new QActionGroup(device_menu_);
    group->setExclusive(true);
    const unsigned threads = std::max(1U, std::thread::hardware_concurrency());
    QAction* cpu =
        device_menu_->addAction(tr("CPU (%n thread(s))", nullptr, static_cast<int>(threads)));
    cpu->setObjectName(QStringLiteral("device_cpu"));
    cpu->setCheckable(true);
    cpu->setChecked(!devices_->current().gpu_index);
    group->addAction(cpu);
    // What the user chooses here is what the program starts with the next time.
    const auto choose = [this](std::optional<std::size_t> gpu_index) {
        devices_->choose(gpu_index);
        devices_->store_choice(settings_.store());
    };
    connect(cpu, &QAction::triggered, this, [choose] { choose(std::nullopt); });

    const GpuDeviceList& list = devices_->devices();
    bool offered = false;
    for (const GpuDeviceInfo& device : list.devices) {
        // A software driver computes on the processor, slower than the CPU's own code: the menu
        // leaves it out.
        if (!offered_device(device)) {
            continue;
        }
        offered = true;
        QString text = QStringLiteral("%1 (%2)").arg(to_qstring(device.name),
                                                     to_qstring(gpu_device_kind_name(device.kind)));
        if (list.automatic_choice == device.index) {
            text += QStringLiteral(" – ") + tr("automatic choice");
        }
        QAction* action = device_menu_->addAction(text);
        action->setObjectName(QStringLiteral("device_gpu_%1").arg(device.index));
        action->setCheckable(true);
        action->setChecked(devices_->current().gpu_index == device.index);
        action->setStatusTip(tr("Driver %1 %2, Vulkan %3")
                                 .arg(to_qstring(device.driver_name),
                                      to_qstring(device.driver_version),
                                      to_qstring(device.api_version)));
        group->addAction(action);
        const std::size_t index = device.index;
        connect(action, &QAction::triggered, this, [choose, index] { choose(index); });
    }
    if (!offered) {
        // With only a software driver the menu looks as on a machine without a GPU device.
        const QString problem =
            list.devices.empty()
                ? to_qstring(list.problem)
                : tr("Vulkan reports only a software driver, which computes on the processor.");
        QAction* none = device_menu_->addAction(tr("No GPU device: %1").arg(problem));
        none->setObjectName(QStringLiteral("device_none"));
        none->setEnabled(false);
    }
    for (const std::string& unusable : list.unusable) {
        QAction* action = device_menu_->addAction(tr("Not usable: %1").arg(to_qstring(unusable)));
        action->setEnabled(false);
    }
    connect(devices_, &ComputeDevices::choice_changed, group, [this, group] {
        const auto chosen = devices_->current().gpu_index;
        for (QAction* action : group->actions()) {
            const QString name = chosen ? QStringLiteral("device_gpu_%1").arg(*chosen)
                                        : QStringLiteral("device_cpu");
            if (action->objectName() == name) {
                action->setChecked(true);
            }
        }
    });
}

void MainWindow::choose_files() {
    const QStringList files = file_dialogs::open_files(
        this, tr("Open Images"), remembered_file_folder(settings_.store()), image_files_filter());
    if (!files.isEmpty()) {
        remember_file_folder(settings_.store(), files.first());
    }
    open_files(files);
}

QStringList MainWindow::dropped_image_files(const QMimeData& data) {
    QStringList files;
    for (const QUrl& url : data.urls()) {
        if (!url.isLocalFile()) {
            continue;
        }
        const QFileInfo info(url.toLocalFile());
        if (info.isFile() &&
            format_from_extension(std::filesystem::path(info.fileName().toStdU16String()))) {
            files << info.absoluteFilePath();
        }
    }
    return files;
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (dropped_image_files(*event->mimeData()).isEmpty()) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void MainWindow::dragMoveEvent(QDragMoveEvent* event) {
    if (dropped_image_files(*event->mimeData()).isEmpty()) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void MainWindow::dropEvent(QDropEvent* event) {
    const QStringList files = dropped_image_files(*event->mimeData());
    if (files.isEmpty()) {
        event->ignore();
        return;
    }
    const auto dropped = static_cast<int>(event->mimeData()->urls().size());
    event->setDropAction(Qt::CopyAction);
    event->accept();
    open_files(files);
    if (const int left_out = dropped - static_cast<int>(files.size()); left_out > 0) {
        log_->info(tr("%n dropped item(s) are not image files (FITS, XISF, TIFF, camera raw) "
                      "and were left out.",
                      nullptr, left_out));
    }
}

void MainWindow::open_files(const QStringList& file_paths) {
    for (const QString& path : file_paths) {
        open_file(QFileInfo(path).absoluteFilePath(), {});
    }
}

void MainWindow::open_file_image(const QString& file_path, std::size_t image) {
    const QString absolute_path = QFileInfo(file_path).absoluteFilePath();
    open_file(absolute_path, OpenRequest{.image = image, .as_picture = false, .alone = true},
              [this, absolute_path](Outcome<LoadedImage>& outcome) {
                  if (auto* image_read = std::get_if<LoadedImage>(&outcome)) {
                      image_read->offers_conversion = false;
                  }
                  loaded(outcome, absolute_path);
              });
}

void MainWindow::open_file(const QString& absolute_path, OpenRequest request,
                           std::function<void(Outcome<LoadedImage>&)> complete) {
    // The image comes first in the budget once it is open: its first render keeps what the
    // whole budget holds, not what the engine's default limit holds.
    request.render_cache_limit = render_cache_budget_->budget();
    ++opening_;
    ++opening_total_;
    status_line_->showMessage(tr("Opening %1...").arg(QFileInfo(absolute_path).fileName()));
    if (!open_progress_) {
        open_progress_ =
            add_file_progress(QStringLiteral("open_progress"), tr("Opening %p %"), absolute_path);
    } else {
        // Count completed files, including failures, while several opens overlap.
        open_progress_->setToolTip({});
        open_progress_->setFormat(QStringLiteral("%v / %m"));
        open_progress_->setRange(0, opening_total_);
        open_progress_->setValue(opening_total_ - opening_);
    }
    load_in_background(
        pool_, this, absolute_path,
        [this, absolute_path, complete = std::move(complete)](Outcome<LoadedImage> outcome) {
            finish_open();
            if (complete) {
                complete(outcome);
            } else {
                loaded(outcome, absolute_path);
            }
        },
        settings_.scale_data_numbers(), request,
        [this, progress = QPointer<QProgressBar>(open_progress_)](double fraction) {
            if (progress && progress == open_progress_ && opening_total_ == 1) {
                progress->setValue(static_cast<int>(fraction * 100.0));
            }
        });
}

QProgressBar* MainWindow::add_file_progress(const QString& name, const QString& format,
                                            const QString& file_path) {
    auto* progress = new QProgressBar(status_line_);
    progress->setObjectName(name);
    progress->setToolTip(QDir::toNativeSeparators(file_path));
    progress->setLocale(QLocale::c());
    progress->setFormat(format);
    progress->setRange(0, 100);
    progress->setValue(0);
    const QString widest = progress->format().replace(QStringLiteral("%p"), QStringLiteral("100"));
    progress->setFixedWidth(progress->fontMetrics().horizontalAdvance(widest) +
                            2 * spacing::related);
    progress->setFixedHeight(status_line_->line()->sizeHint().height());
    status_line_->addPermanentWidget(progress);
    return progress;
}

void MainWindow::open_recent(const QString& file_path) {
    if (!QFileInfo::exists(file_path)) {
        const QString where = QDir::toNativeSeparators(file_path);
        log_->warning(tr("%1 is no longer there; it leaves the list of recent images.").arg(where));
        status_line_->showMessage(tr("%1 is no longer there; it leaves the list of recent images.")
                                      .arg(QFileInfo(file_path).fileName()),
                                  10000);
        recent_->forget(file_path);
        return;
    }
    open_files({file_path});
}

void MainWindow::finish_open() {
    --opening_;
    if (opening_ == 0) {
        open_progress_->hide();
        open_progress_->deleteLater();
        open_progress_ = nullptr;
        opening_total_ = 0;
        status_line_->clearMessage();
    } else {
        open_progress_->setValue(opening_total_ - opening_);
    }
}

void MainWindow::loaded(Outcome<LoadedImage>& outcome, const QString& file_path) {
    if (auto* failure = std::get_if<Failure>(&outcome)) {
        const QString message = failure->message;
        log_->error(
            tr("%1 could not be opened: %2").arg(QDir::toNativeSeparators(file_path), message));
        auto* box =
            new QMessageBox(QMessageBox::Warning, tr("Open"),
                            tr("%1 could not be opened.").arg(QFileInfo(file_path).fileName()),
                            QMessageBox::Close, this);
        box->setInformativeText(message);
        box->setObjectName(QStringLiteral("open_failed"));
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
        emit open_failed(file_path, message);
        return;
    }
    LoadedImage& loaded = std::get<LoadedImage>(outcome);
    if (loaded.contents == FileContents::project && loaded.composite_changed) {
        ask_about_changed_picture(std::move(loaded));
    } else if (!loaded.images.empty()) {
        open_several(std::move(loaded));
    } else {
        open_loaded(std::move(loaded));
    }
}

void MainWindow::open_loaded(LoadedImage loaded, std::function<void(ImageWindow&)> setup) {
    const QString& file_path = loaded.file_path;
    const Image& image = *loaded.opened.rendition.image;
    const bool of_several = loaded.image_count > 1;
    const QString file = of_several ? tr("%1, image %2 of %3")
                                          .arg(QDir::toNativeSeparators(file_path))
                                          .arg(loaded.image_index + 1)
                                          .arg(loaded.image_count)
                                    : QDir::toNativeSeparators(file_path);
    // An XISF file says what it holds: a project with its layers or a flat picture.
    const auto layers = static_cast<int>(loaded.opened.document->layer_count());
    const QString kind = loaded.contents == FileContents::project
                             ? tr("Starbench project, XISF with %n layer(s)", nullptr, layers)
                         : loaded.contents == FileContents::unread_project
                             ? tr("Starbench project opened as a flat picture")
                         : loaded.format == FileFormat::xisf ? tr("XISF, flat picture")
                                                             : format_text(loaded.format);
    log_->info(tr("Opened %1 (%2, %3 × %4, %5) in %6 s.")
                   .arg(file, kind)
                   .arg(image.width())
                   .arg(image.height())
                   .arg(channels_text(image.channels()))
                   .arg(loaded.opened.rendition.seconds, 0, 'f', 2));
    if (!loaded.notice.isEmpty()) {
        log_->warning(loaded.notice);
        status_line_->showMessage(loaded.notice, 10000);
    }
    if (!loaded.damage.isEmpty()) {
        log_->warning(loaded.damage);
        status_line_->showMessage(loaded.damage, 10000);
    }
    if (!loaded.solution_note.isEmpty()) {
        log_->warning(tr("The astrometric solution of %1 was read without its distortion: %2.")
                          .arg(QDir::toNativeSeparators(file_path), loaded.solution_note));
    }
    if (const QString unread = unread_project_text(file_path, loaded.unread); !unread.isEmpty()) {
        // Saving it here asks first (confirm_replacing).
        log_->warning(unread);
        status_line_->showMessage(unread, 10000);
        auto* box =
            new QMessageBox(QMessageBox::Information, tr("Open"), unread, QMessageBox::Close, this);
        box->setObjectName(QStringLiteral("project_layers_not_read"));
        box->setTextFormat(Qt::PlainText);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    }

    recent_->note(file_path);
    auto* session =
        new ImageSession(file_path, std::move(loaded.opened), devices_->pool(), pool_, *log_);
    session->set_file_contents(loaded.contents, std::move(loaded.identity),
                               std::move(loaded.digest));
    session->set_opened_compression(loaded.xisf_compressed);
    session->set_opened_checksums(loaded.xisf_checksums);
    session->set_file_image_count(loaded.image_count);
    session->set_file_unread(std::move(loaded.unread));
    session->setProperty("file_image_index", static_cast<qulonglong>(loaded.image_index));
    session->setProperty("file_data_numbers_scaled", loaded.data_numbers_scaled);
    session->setProperty("file_layers_chosen", loaded.composite_changed);
    session->set_file_written(loaded.written);
    if (of_several) {
        FileImage entry;
        entry.index = loaded.image_index;
        entry.id = loaded.image_id.toStdString();
        session->set_name(unique_image_name(file_image_name(file_path, entry)), false);
    } else {
        session->set_name(unique_image_name(session->default_name()), false);
    }
    // The image starts whole, in a window fitted to it (ImageWindow::open_whole); the frame
    // given here is replaced before the window is first drawn.
    const QPoint corner = new_window_corner(*workspace_, opened_count_++);
    ImageWindow* window = add_image_window(session, QRect(corner, QSize(320, 240)));
    if (loaded.contents == FileContents::project) {
        // The view as the project keeps it; the file's display function gives the rest.
        for (const auto& [name, value] : loaded.view) {
            if (name == "stretch") {
                window->view().set_display_stretch(value == "on");
            } else if (name == "together") {
                window->view().set_link_channels(value == "true");
            }
        }
    }
    if (setup) {
        setup(*window);
    } else {
        window->open_whole(corner);
    }
    // With the name the image has now, which a workspace gives it in setup.
    if (const std::optional<ForeignProfile> foreign = foreign_profile(*session)) {
        // What to do about the profile of a project was decided before it was saved, and about
        // that of an image in a workspace when it was opened first: only a note.
        const bool decided = loaded.contents != FileContents::picture || loaded.from_workspace;
        const QString note = foreign_profile_note(session->name(), *foreign);
        if (decided || foreign->kind == ForeignProfile::Case::linear) {
            log_->info(note);
        } else {
            log_->warning(note);
        }
        // A damaged file matters more, and the status line shows one message.
        if (!decided && loaded.damage.isEmpty()) {
            status_line_->showMessage(note, 10000);
        }
        if (!decided && loaded.offers_conversion &&
            foreign->kind == ForeignProfile::Case::stretched) {
            colour_profile_offer_->add(*session, foreign->profile);
        }
    }
    emit image_opened(window);
}

void MainWindow::open_several(LoadedImage loaded) {
    const QString file_path = loaded.file_path;
    const QString file = QFileInfo(file_path).fileName();
    std::vector<FileImage> readable;
    QStringList unreadable;
    for (const FileImage& entry : loaded.images) {
        if (entry.problem.empty()) {
            readable.push_back(entry);
        } else {
            unreadable << tr("%1: %2").arg(file_image_name(file_path, entry),
                                           to_qstring(entry.problem));
        }
    }
    if (!unreadable.isEmpty()) {
        const QString text = tr("%1 holds %n image(s) that cannot be opened:", nullptr,
                                static_cast<int>(unreadable.size()))
                                 .arg(file);
        log_->warning(text + QLatin1Char(' ') + unreadable.join(QStringLiteral("; ")));
        auto* box =
            new QMessageBox(QMessageBox::Warning, tr("Open"), text, QMessageBox::Close, this);
        box->setInformativeText(unreadable.join(QLatin1Char('\n')));
        box->setObjectName(QStringLiteral("open_images_failed"));
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    }
    // The first image was read with the file; the others are read now.
    auto open = [this, file_path, readable,
                 held = std::make_shared<LoadedImage>(std::move(loaded))](bool all) {
        if (held->opened.document) {
            open_loaded(std::move(*held));
        }
        for (const FileImage& entry : readable) {
            if (entry.index != 0 && (all || entry.index == readable.front().index)) {
                open_file(file_path,
                          OpenRequest{.image = entry.index, .as_picture = false, .alone = true});
            }
        }
    };
    if (readable.size() <= images_opened_without_asking) {
        open(true);
        return;
    }
    auto* box = new QMessageBox(
        QMessageBox::Question, tr("Open"),
        tr("%1 holds %n images.", nullptr, static_cast<int>(readable.size())).arg(file),
        QMessageBox::NoButton, this);
    box->setInformativeText(tr("Open each of them in a window of its own, or only the first?"));
    QPushButton* all = box->addButton(tr("Open All"), QMessageBox::AcceptRole);
    QPushButton* first = box->addButton(tr("Only the First"), QMessageBox::ActionRole);
    box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(first);
    box->setObjectName(QStringLiteral("open_several_images"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    connect(box, &QMessageBox::finished, this, [box, all, first, open] {
        if (box->clickedButton() == all) {
            open(true);
        } else if (box->clickedButton() == first) {
            open(false);
        }
    });
    box->open();
}

void MainWindow::ask_about_changed_picture(LoadedImage loaded) {
    const QString file_path = loaded.file_path;
    auto* box = new QMessageBox(
        QMessageBox::Question, tr("Open"),
        tr("The picture of %1 was changed by another program after Starbench saved the project.")
            .arg(QFileInfo(file_path).fileName()),
        QMessageBox::NoButton, this);
    box->setInformativeText(
        tr("Its layers are as Starbench saved them and do not show that change. Open the layers "
           "as saved (saving the project here drops the change), or the changed picture alone, "
           "as a flat picture?"));
    QPushButton* layers = box->addButton(tr("Open the Layers"), QMessageBox::AcceptRole);
    QPushButton* picture = box->addButton(tr("Open the Changed Picture"), QMessageBox::ActionRole);
    box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(layers);
    box->setObjectName(QStringLiteral("project_picture_changed"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    log_->warning(tr("The picture of %1 was changed by another program after Starbench saved the "
                     "project; its layers do not show that change.")
                      .arg(QDir::toNativeSeparators(file_path)));
    connect(box, &QMessageBox::finished, this,
            [this, box, layers, picture, file_path,
             held = std::make_shared<LoadedImage>(std::move(loaded))] {
                if (box->clickedButton() == layers) {
                    open_loaded(std::move(*held));
                } else if (box->clickedButton() == picture) {
                    open_file(file_path,
                              OpenRequest{.image = 0, .as_picture = true, .alone = true});
                }
            });
    box->open();
}

ImageWindow* MainWindow::open_made_image(RenderedDocument document, const QString& base,
                                         const ImageOrigin& origin) {
    // A session without a file, named after what the image was made from, whose copy is the new
    // image: a copy has no file, counts as not saved, and its history starts with "Copy of"
    // that name.
    ImageSession made(QString(), std::move(document), devices_->pool(), pool_, *log_);
    ImageSession* session = made.make_derived(unique_image_name(base), origin);
    const int count = static_cast<int>(image_windows().size());
    const QPoint corner(8 + cascade_step * (count % 6), 8 + cascade_step * (count % 6));
    ImageWindow* image_window = add_image_window(session, QRect(corner, QSize(320, 240)));
    image_window->open_whole(corner);
    image_window->view().step_mark().show_created(tr("Created %1").arg(session->name()));
    emit image_opened(image_window);
    return image_window;
}

ImageWindow* MainWindow::add_image_window(ImageSession* session, const QRect& frame) {
    // Steps that ask the star catalogue (the colour calibration) open it as Plate Solve does.
    session->set_catalogue_source([this] { return plate_solve_->access().open(); });
    // Steps that read other images (the linear fit to a reference) read the open ones by name.
    session->set_image_source([this](const QString& name) { return open_image_named(name); });
    session->set_header_source([this](const QString& name) { return open_header_named(name); });
    // The process windows that read other images follow what they read: its name and size.
    connect(session, &ImageSession::name_changed, this, &MainWindow::notify_open_images_changed);
    connect(session, &ImageSession::history_changed, this, &MainWindow::notify_open_images_changed);
    // Layers are rendered on the device of the Device menu, as chosen when each render starts.
    session->set_device_source([this] { return devices_->current(); });
    // Its render cache takes its share of the budget of all open images.
    render_cache_budget_->add(*session);
    // Its previews follow the preview resolution of the View menu.
    session->set_preview_resolution(settings_.preview_resolution());
    connect(&settings_, &Settings::preview_resolution_changed, session,
            &ImageSession::set_preview_resolution);
    step_activity_->watch(*session);
    // The Edit menu follows the history of the active image and whether a step runs on it.
    connect(session, &ImageSession::history_changed, this, &MainWindow::update_actions);
    connect(session, &ImageSession::busy_changed, this, &MainWindow::update_actions);
    // What saving reported, such as layers flattened into the file.
    connect(session, &ImageSession::step_finished, this,
            [this](QObject* owner, const StepResult& result) {
                if (owner == this) {
                    status_line_->showMessage(result.message, 10000);
                }
            });
    auto* window = new ImageWindow(session);
    window->set_name_check([this, window](const QString& name) {
        return image_name_taken(name, window)
                   ? tr("Another open image is called %1. Choose another name.").arg(name)
                   : QString();
    });
    // The part a process took out, kept as an image of its own (the stars of a star removal):
    // a new image beside this one, which stays the active one, since the work goes on in it.
    connect(
        session, &ImageSession::part_taken_out, this,
        [this, session, window](const std::shared_ptr<RenderedDocument>& image,
                                const QString& part) {
            QMdiSubWindow* active = workspace_->activeSubWindow();
            const QString name = session->name();
            open_made_image(
                std::move(*image),
                QStringLiteral("%1_%2").arg(name_without_extension(name), part.toLower()),
                ImageOrigin::from([&] { return tr("the %1 of %2").arg(part.toLower(), name); }));
            // Back to this image, then to the window that was in front (a process window).
            if (QMdiSubWindow* sub = sub_window_of(window)) {
                workspace_->setActiveSubWindow(sub);
            }
            if (active != nullptr && active != workspace_->activeSubWindow()) {
                workspace_->setActiveSubWindow(active);
            }
        });
    // Saved under another file name, an image the program named takes the new file's default
    // name (ImageSession::save); another open image may already have that name.
    connect(session, &ImageSession::file_path_changed, this, [this, window] {
        ImageSession& saved = window->session();
        if (!saved.name_chosen() && !saved.file_path().isEmpty()) {
            saved.set_name(unique_image_name(saved.default_name(), window), false);
        }
    });
    connect(window, &ImageWindow::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 8000); });
    connect(window, &ImageWindow::duplicate_requested, this,
            [this, window] { duplicate_image(window); });
    connect(window, &ImageWindow::duplicate_with_history_requested, this,
            [this, window] { duplicate_image(window, std::nullopt, true); });
    connect(window, &ImageWindow::compare_requested, this,
            [this, window](bool on) { comparison_->set_compared(*window, on); });
    connect(window, &ImageWindow::step_requested, this, [this, window](int step) {
        activate(window);
        step_image(step);
    });
    connect(window, &ImageWindow::display_stretch_window_requested, this,
            [this] { open_display_stretch_window(); });
    connect(window, &ImageWindow::selection_toggle_requested, this, [this, window] {
        if (active_image_window() == window) {
            selection_menu_->action(QStringLiteral("use_selection"))->trigger();
        }
    });
    connect(window, &ImageWindow::selection_menu_requested, this, [this, window](QPoint position) {
        activate(window);
        selection_menu_->update_actions();
        selection_menu_->menu()->popup(position);
    });
    QMdiSubWindow* sub = workspace_->addSubWindow(window);
    sub->setAttribute(Qt::WA_DeleteOnClose);
    sub->installEventFilter(this);
    sub->setGeometry(frame);
    image_drops_->watch(*window);
    // Once the window is gone, another image becomes the active one. Queued, so that the
    // workspace has forgotten the closed window by then.
    connect(
        sub, &QObject::destroyed, this,
        [this] {
            notify_open_images_changed();
            if (active_image_ != nullptr) {
                update_actions();
                return;
            }
            QMdiSubWindow* current = workspace_->activeSubWindow();
            auto* next =
                current != nullptr ? qobject_cast<ImageWindow*>(current->widget()) : nullptr;
            if (next == nullptr) {
                const auto windows = image_windows();
                next = windows.empty() ? nullptr : windows.back();
            }
            set_active_image(next);
        },
        Qt::QueuedConnection);
    connect(&window->view(), &ImageView::view_changed, this, &MainWindow::update_actions);
    // The samples under the pointer, for the process windows that act on this image.
    connect(&window->view(), &ImageView::pointer_moved, this,
            [this, window](std::optional<QPoint> pixel) {
                for (ProcessWindow* process_window : process_windows()) {
                    process_window->show_pointer(&window->session(), pixel);
                }
            });
    sub->show();
    workspace_->setActiveSubWindow(sub);
    set_active_image(window);
    notify_open_images_changed();
    return window;
}

bool MainWindow::image_name_taken(const QString& name, const ImageWindow* except) const {
    for (const auto* sub : workspace_previews()) {
        if (sub->widget()->windowTitle().compare(name, Qt::CaseInsensitive) == 0)
            return true;
    }
    const auto windows = image_windows();
    return std::any_of(windows.begin(), windows.end(), [&](const ImageWindow* window) {
        return window != except && window->session().name().compare(name, Qt::CaseInsensitive) == 0;
    });
}

ImageSession* MainWindow::open_session_named(const QString& name) const {
    const auto windows = image_windows();
    for (const Qt::CaseSensitivity sensitivity : {Qt::CaseSensitive, Qt::CaseInsensitive}) {
        for (ImageWindow* window : windows) {
            if (window->session().name().compare(name, sensitivity) == 0) {
                return &window->session();
            }
        }
    }
    return nullptr;
}

std::shared_ptr<const Image> MainWindow::open_image_named(const QString& name) const {
    const ImageSession* session = open_session_named(name);
    return session != nullptr ? session->image() : nullptr;
}

std::shared_ptr<const OtherImageHeader> MainWindow::open_header_named(const QString& name) const {
    const ImageSession* session = open_session_named(name);
    if (session == nullptr) {
        return nullptr;
    }
    const Document& document = session->document();
    return std::make_shared<const OtherImageHeader>(OtherImageHeader{
        document.metadata(), document.width(), document.height(), document.channels()});
}

void MainWindow::notify_open_images_changed() {
    emit open_images_changed();
    for (ProcessWindow* window : process_windows()) {
        window->open_images_changed();
    }
    // The frame windows whose masters or reference are open images.
    if (calibration_ != nullptr) {
        calibration_->open_images_changed();
    }
    if (local_normalisation_ != nullptr) {
        local_normalisation_->open_images_changed();
    }
    if (integration_) {
        integration_->open_images_changed();
    }
    if (cosmetic_correction_) {
        cosmetic_correction_->open_images_changed();
    }
    if (debayer_) {
        debayer_->open_images_changed();
    }
    if (star_alignment_ != nullptr) {
        star_alignment_->open_images_changed();
    }
}

void MainWindow::connect_frame_workspace(QWidget* window) {
    auto* workspace = window->findChild<FrameWorkspace*>();
    connect(workspace, &FrameWorkspace::image_made, this,
            [this, window](const std::shared_ptr<Image>& image, const QString& base) {
                const auto name = window->windowTitle();
                open_made_image(make_rendered_document(std::move(*image)), base, {name, name});
            });
}

std::vector<ImageSession*> MainWindow::open_sessions() const {
    std::vector<ImageSession*> sessions;
    for (ImageWindow* window : image_windows()) {
        sessions.push_back(&window->session());
    }
    std::sort(sessions.begin(), sessions.end(), [](const ImageSession* a, const ImageSession* b) {
        return a->name().compare(b->name(), Qt::CaseInsensitive) < 0;
    });
    return sessions;
}

QStringList MainWindow::open_image_names() const {
    QStringList names;
    for (const ImageWindow* window : image_windows()) {
        names.append(window->session().name());
    }
    names.sort(Qt::CaseInsensitive);
    return names;
}

QString MainWindow::unique_image_name(const QString& base, const ImageWindow* except) const {
    if (!image_name_taken(base, except)) {
        return base;
    }
    for (int number = 2;; ++number) {
        // One arg() over both: a name may hold a marker such as "%1" itself.
        const QString name = QStringLiteral("%1 [%2]").arg(base, QString::number(number));
        if (!image_name_taken(name, except)) {
            return name;
        }
    }
}

QAction* MainWindow::view_action(ViewCommand command) const {
    for (std::size_t i = 0; i < view_commands.size(); ++i) {
        if (view_commands[i] == command) {
            return view_actions_[i];
        }
    }
    return nullptr;
}

QString MainWindow::rename_image(ImageWindow* window, const QString& name) {
    return window != nullptr ? window->rename(name) : tr("There is no such image.");
}

ImageWindow* MainWindow::duplicate_image(ImageWindow* source, std::optional<QPoint> at,
                                         bool with_history) {
    if (source == nullptr) {
        return nullptr;
    }
    const auto start = std::chrono::steady_clock::now();
    const QString name = unique_image_name(tr("%1 copy").arg(source->session().name()));
    ImageSession* session = source->session().make_copy(name, with_history);
    const QSize area = workspace_->viewport()->size();
    QMdiSubWindow* from = sub_window_of(source);
    ImageWindow* window = nullptr;
    if (from != nullptr && !from->isMaximized() && !from->isMinimized()) {
        // The size of the source's window, and its zoom.
        QRect frame = from->geometry();
        QPoint corner = at.value_or(frame.topLeft() + QPoint(cascade_step, cascade_step));
        corner.setX(std::clamp(corner.x(), 0, std::max(0, area.width() - 1)));
        corner.setY(std::clamp(corner.y(), 0, std::max(0, area.height() - 1)));
        // The copy lies inside the workspace where it can: it gets smaller, down to a usable
        // size, and then moves as far as needed.
        const QSize usable = frame.size().boundedTo(QSize(320, 240));
        const QSize size =
            frame.size()
                .boundedTo(QSize(area.width() - corner.x(), area.height() - corner.y()))
                .expandedTo(usable);
        corner.setX(std::clamp(corner.x(), 0, std::max(0, area.width() - size.width())));
        corner.setY(std::clamp(corner.y(), 0, std::max(0, area.height() - size.height())));
        frame = QRect(corner, size);
        window = add_image_window(session, frame);
        window->view().set_look(source->view().look());
    } else {
        // A maximised or minimised source has no size of its own: the copy starts as a newly
        // opened image does, whole in a window fitted to it, with the source's display stretch
        // and selection overlay.
        const QPoint corner = at.value_or(new_window_corner(*workspace_, opened_count_++));
        window = add_image_window(session, QRect(corner, QSize(320, 240)));
        window->view().set_look(source->view().look());
        window->open_whole(corner);
    }
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    // One arg() over all: the names may hold markers such as "%1" themselves.
    log_->info((with_history ? tr("Copied %1 as %2 with its history (its layers, selection and "
                                  "steps, sharing their pixels) in %3 s.")
                             : tr("Copied %1 as %2 (its layers and selection, sharing their "
                                  "pixels) in %3 s."))
                   .arg(source->session().name(), name, QString::number(seconds, 'f', 2)));
    if (learning_) {
        learning_->image_duplicated(source, window);
    }
    return window;
}

bool MainWindow::new_image_from_layer(ImageWindow* window, LayerId layer, MadeImage done) {
    // Asked by the MCP server, the refusals and the failure are in English, here too
    // (source_texts.h); the name and history of the new image are not.
    const bool english = SourceTexts::active();
    const SourceTexts texts(english, SourceTexts::Reach::everywhere);
    const auto refuse = [this, &done](const QString& text) {
        status_line_->showMessage(text, 8000);
        log_->warning(text);
        if (done) {
            done(nullptr, text);
        }
        return false;
    };
    if (window == nullptr) {
        return refuse(tr("There is no image to make an image of a layer from."));
    }
    const ImageSession& session = window->session();
    const QString name = session.name();
    if (!session.document().contains(layer)) {
        return refuse(tr("No image was made: %1 has no such layer any more.").arg(name));
    }
    if (const QString problem = layer_image_problem(session.document(), layer);
        !problem.isEmpty()) {
        return refuse(tr("No image was made. %1").arg(problem));
    }
    const QString layer_name = to_qstring(session.document().layer(layer).name());
    const bool group = session.document().layer(layer).kind() == LayerKind::group;
    // A copy of the current state, as File > Duplicate takes it; the work changes the copy only.
    auto copy = std::make_shared<Document>(session.document().copy_of_current_state());
    const auto start = std::chrono::steady_clock::now();
    status_line_->showMessage(tr("Making an image of '%1' of %2...").arg(layer_name, name));
    using Made = std::shared_ptr<RenderedDocument>;
    // A group's adjustment layers are computed where the image renders, with the CPU after a
    // failure of the device; why, if it came to that, is read once the work has ended.
    const ComputeChoice device = session.render_device();
    auto fallback = std::make_shared<std::optional<std::string>>();
    run_in_background<Made>(
        pool_, this,
        [copy, layer, gpu_index = device.gpu_index, accuracy = device.accuracy,
         devices = devices_->pool(), fallback](const std::function<void(double)>& progress) {
            ExecutionContext base;
            base.progress = progress;
            Image pixels;
            *fallback =
                run_on_device(gpu_index, accuracy, *devices, base, [&](const ExecutionContext& on) {
                    Document work = *copy;
                    pixels = layer_image(work, layer, on);
                });
            return std::make_shared<RenderedDocument>(make_rendered_document(std::move(pixels)));
        },
        [this, name, layer_name, group, start, device, fallback, english,
         done = std::move(done)](Outcome<Made> outcome) {
            status_line_->clearMessage();
            if (*fallback) {
                log_->warning(render_fallback_text(name, device.name, **fallback));
            }
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const SourceTexts failure_texts(english, SourceTexts::Reach::everywhere);
                const QString text = tr("No image was made of '%1' of %2: %3")
                                         .arg(layer_name, name, failure->message);
                status_line_->showMessage(text, 8000);
                log_->error(text);
                if (done) {
                    done(nullptr, text);
                }
                return;
            }
            ImageWindow* made =
                open_made_image(std::move(*std::get<Made>(outcome)),
                                tr("%1 - %2").arg(name, layer_name), ImageOrigin::from([&] {
                                    return group ? tr("the group '%1' of %2").arg(layer_name, name)
                                                 : tr("the layer '%1' of %2").arg(layer_name, name);
                                }));
            const double seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            const QString text = tr("Made %1 of the pixels of '%2' of %3 in %4 s.")
                                     .arg(made->session().name(), layer_name, name)
                                     .arg(seconds, 0, 'f', 2);
            status_line_->showMessage(text, 8000);
            log_->info(text);
            if (done) {
                done(made, QString());
            }
        });
    return true;
}

ImageWindow* MainWindow::layers_panel_window() const {
    for (ImageWindow* window : image_windows()) {
        if (&window->session() == layers_->session()) {
            return window;
        }
    }
    return nullptr;
}

bool MainWindow::image_drop_event(QEvent* event) {
    auto* drag = static_cast<QDropEvent*>(event);
    if (drag->mimeData()->hasFormat(QString::fromLatin1(LayerList::mime_type))) {
        // A row of the layers panel: a new image of its layer, if it can have one.
        ImageWindow* window = layers_panel_window();
        bool ok = false;
        const auto layer = static_cast<LayerId>(
            drag->mimeData()->data(QString::fromLatin1(LayerList::mime_type)).toULongLong(&ok));
        if (window == nullptr || !ok || !window->session().document().contains(layer) ||
            !layer_image_problem(window->session().document(), layer).isEmpty()) {
            drag->ignore();
            return true;
        }
        if (event->type() == QEvent::Drop) {
            new_image_from_layer(window, layer);
        }
        drag->setDropAction(Qt::CopyAction);
        drag->accept();
        return true;
    }
    ImageWindow* source = ImageWindow::dragged(*drag->mimeData(), image_windows());
    if (source == nullptr) {
        return false;
    }
    if (event->type() == QEvent::Drop) {
        // The point of the layer is a point of the workspace's viewport, which it covers. The
        // pointer lands on the copy's name tab, as it held the source's.
        QPoint point = drag->position().toPoint() - QPoint(source->strip().width() / 2, 8);
        if (QMdiSubWindow* sub = sub_window_of(source)) {
            point -= source->mapTo(sub, QPoint(0, 0));
        }
        duplicate_image(source, point);
    }
    drag->setDropAction(Qt::CopyAction);
    drag->accept();
    return true;
}

FileBrowserWindow* MainWindow::file_browser() const { return file_browser_.data(); }

FileBrowserWindow* MainWindow::open_file_browser(const QString& target, const QString& folder) {
    FileBrowserWindow* window = file_browser_;
    if (window == nullptr) {
        window = new FileBrowserWindow(&settings_.store());
        file_browser_ = window;
        connect(window, &FileBrowserWindow::open_requested, this, &MainWindow::open_files);
        // Open has handed the files over: the browser closes, as a dialog would. After the
        // signal, since closing may delete the window that sent it.
        connect(window, &FileBrowserWindow::close_requested, this, [this, window] {
            const QPointer<FileBrowserWindow> browser(window);
            QMetaObject::invokeMethod(
                this,
                [this, browser] {
                    if (browser == nullptr) {
                        return;
                    }
                    if (FloatingProcessWindow* floating = floating_window_of(browser)) {
                        floating->close();
                    } else if (QMdiSubWindow* sub = sub_window_of(browser)) {
                        sub->close();
                    }
                },
                Qt::QueuedConnection);
        });
        // Files that are no images go where the program's menus and buttons take them, by
        // the same calls.
        window->set_use_handler(browser::FileUse::process_icons,
                                [this](const QStringList& files, int) {
                                    icons_->load_files(files);
                                    return icons_->last_message();
                                });
        window->set_use_handler(
            browser::FileUse::arrangement, [this](const QStringList& files, int) {
                QString problem;
                if (!open_preprocessing_window()->open_arrangement(files.front(), &problem)) {
                    return problem;
                }
                return tr("Loaded the arrangement “%1” into Preprocessing.")
                    .arg(QFileInfo(files.front()).fileName());
            });
        window->set_use_handler(browser::FileUse::registration_record,
                                [this](const QStringList& files, int) {
                                    DrizzleWindow* drizzle = open_drizzle_window();
                                    if (!drizzle->set_record(files.front())) {
                                        return drizzle->message_label()->text();
                                    }
                                    return tr("Drizzle Integration reads the record “%1”.")
                                        .arg(QFileInfo(files.front()).fileName());
                                });
        window->set_use_handler(
            browser::FileUse::curve, [this](const QStringList& files, int kind) {
                // colour_calibration_identifier, whose header cannot follow Qt's
                // (colour_calibration_panel.h says why).
                const Process* calibration = find_process("spectrophotometric_colour_calibration");
                ProcessWindow* process_window =
                    calibration != nullptr ? open_process_window(*calibration) : nullptr;
                if (process_window == nullptr || process_window->colour_panel() == nullptr) {
                    return tr("Spectrophotometric Colour Calibration, which imports curves, cannot "
                              "be opened.");
                }
                const bool channel = kind == FileBrowserWindow::colour_sensor_kind;
                const CurveKind curve = channel ? CurveKind::filter : static_cast<CurveKind>(kind);
                std::optional<CurveResponse> response;
                if (curve == CurveKind::filter) {
                    response = channel ? CurveResponse::colour_sensor : CurveResponse::filter;
                }
                process_window->colour_panel()->import_curve(files.front(), curve, response);
                return process_window->colour_panel()->note()->text();
            });
        window->set_use_handler(browser::FileUse::script, [this](const QStringList& files, int) {
            return scripts_->open_script(files.front());
        });
        // As large as the screen allows, up to a size where the columns and the details with
        // the preview have room.
        open_tool_window(window, QStringLiteral("file_browser"), true, QSize(1400, 800));
        if (folder.isEmpty()) {
            window->show_folder(window->starting_folder());
        }
    } else {
        show_tool_window(window);
    }
    if (!target.isEmpty()) {
        window->set_target(target);
    }
    if (!folder.isEmpty()) {
        window->show_folder(folder);
    }
    return window;
}

PipelineWindow* MainWindow::preprocessing_window() const { return preprocessing_.data(); }

PipelineWindow* MainWindow::open_preprocessing_window() {
    if (preprocessing_ != nullptr) {
        show_tool_window(preprocessing_);
        return preprocessing_;
    }
    auto* window = new PipelineWindow(pool_, *log_, &settings_.store());
    // The lights are resampled and the masters and stacks combined on the device of the Device
    // menu, as chosen when each run starts; Plate Solve solves with the catalogue the Plate Solve
    // window uses.
    window->set_device_source(
        [this] { return IntegrationDevice{devices_->current(), devices_->pool()}; });
    window->set_catalogue_source([this] { return plate_solve_->access().open(); });
    preprocessing_ = window;
    connect(window, &PipelineWindow::open_requested, this, &MainWindow::open_files);
    connect(window, &PipelineWindow::keep_as_icon_requested, icons_,
            [this](const ProcessIcon& icon) { icons_->keep(icon); });
    // As large as the screen allows, up to a size where the lists have room.
    open_tool_window(window, QStringLiteral("preprocessing"), true, QSize(1280, 820));
    return window;
}

CalibrationWindow* MainWindow::calibration_window() const { return calibration_.data(); }

CalibrationWindow* MainWindow::open_calibration_window() {
    if (calibration_ != nullptr) {
        show_tool_window(calibration_);
        return calibration_;
    }
    // Its options come back from the settings; its sections fold as the user left them, as in
    // a process window.
    auto* window = new CalibrationWindow(pool_, *log_, &settings_.store());
    connect_frame_workspace(window);
    window->form().remember_sections(section_memory_);
    // Make Master combines on the device of the Device menu, as chosen when each run starts.
    window->set_device_source(
        [this] { return IntegrationDevice{devices_->current(), devices_->pool()}; });
    calibration_ = window;
    connect(window, &CalibrationWindow::master_image_made, this,
            [this, window](calibration::Master kind, const std::shared_ptr<Image>& image,
                           const QString& base) {
                auto* created = open_made_image(make_rendered_document(std::move(*image)), base,
                    ImageOrigin::from([&] { return tr("Calibration"); }));
                window->set_master_image(kind, created->session());
            });
    // Its masters may be open images.
    window->set_open_sessions([this] { return open_sessions(); });
    connect(window, &CalibrationWindow::open_requested, this, &MainWindow::open_files);
    connect(window, &CalibrationWindow::keep_as_icon_requested, icons_,
            [this, window] { icons_->keep(window->icon()); });
    // Add Results to: the window of frames opens if it is not open, and takes the results.
    connect(window, &CalibrationWindow::results_requested, this,
            [this](const QString& identifier, const QStringList& files) {
                open_command_window(identifier.toStdString());
                if (const FileTarget* target = FileTargets::instance().target(identifier);
                    target != nullptr && target->add) {
                    target->add(files);
                }
            });
    // Open in Preprocessing: the group's lights and the masters, each as its kind.
    connect(window, &CalibrationWindow::preprocessing_requested, this,
            [this](const QStringList& lights, const std::map<QString, QString>& masters) {
                namespace engine = ::starbench::preprocessing;
                PipelineWindow* preprocessing = open_preprocessing_window();
                preprocessing->add_files(lights, engine::FrameKind::light);
                const std::map<QString, engine::FrameKind> kinds{
                    {QStringLiteral("bias"), engine::FrameKind::bias},
                    {QStringLiteral("dark"), engine::FrameKind::dark},
                    {QStringLiteral("flat"), engine::FrameKind::flat}};
                for (const auto& [kind, path] : masters) {
                    if (const auto found = kinds.find(kind); found != kinds.end()) {
                        preprocessing->add_files({path}, found->second, true);
                    }
                }
            });
    open_tool_window(window, QStringLiteral("calibration"), true, QSize(1240, 760));
    return window;
}

StarAlignmentWindow* MainWindow::star_alignment_window() const { return star_alignment_.data(); }

StarAlignmentWindow* MainWindow::open_star_alignment_window() {
    if (star_alignment_ != nullptr) {
        show_tool_window(star_alignment_);
        return star_alignment_;
    }
    // Its options come back from the settings; its sections fold as the user left them, as in
    // a process window.
    auto* window = new StarAlignmentWindow(pool_, *log_, &settings_.store());
    window->form().remember_sections(section_memory_);
    // The frames are resampled on the device of the Device menu, as chosen when each run starts.
    window->set_device_source(
        [this] { return IntegrationDevice{devices_->current(), devices_->pool()}; });
    star_alignment_ = window;
    window->set_open_sessions([this] { return open_sessions(); });
    connect(window, &StarAlignmentWindow::image_made, this,
            [this](const std::shared_ptr<Image>& image, const QString& base) {
                open_made_image(make_rendered_document(std::move(*image)), base,
                                ImageOrigin::from([&] { return tr("Star Alignment"); }));
            });
    connect(window, &StarAlignmentWindow::keep_as_icon_requested, icons_,
            [this, window] { icons_->keep(window->icon()); });
    open_tool_window(window, QStringLiteral("star_alignment"), true, QSize(1240, 760));
    return window;
}

IntegrationWindow* MainWindow::integration_window() const { return integration_.data(); }

FrameReviewWindow* MainWindow::frame_review_window() const { return frame_review_.data(); }

FrameReviewWindow* MainWindow::open_frame_review(const FrameReviewRequest& request) {
    FrameReviewWindow* window = open_frame_review_window();
    window->request(request);
    return window;
}

FrameReviewWindow* MainWindow::open_frame_review_window() {
    // Half of the memory the settings give the pictures, at least 256 MB.
    const auto budget = [this] {
        return std::max<std::size_t>(settings_.render_cache_budget() / 2, std::size_t{256} << 20U);
    };
    FrameReviewWindow* window = frame_review_;
    if (window == nullptr) {
        window = new FrameReviewWindow(&settings_.store());
        window->set_log(log_);
        frame_review_ = window;
        connect(&settings_, &Settings::render_cache_changed, window,
                [window, budget] { window->set_memory_budget(budget()); });
        open_tool_window(window, QStringLiteral("frame_review"), true, QSize(1400, 900));
    } else {
        show_tool_window(window);
    }
    window->set_memory_budget(budget());
    return window;
}

IntegrationWindow* MainWindow::open_integration_window() {
    if (integration_ != nullptr) {
        show_tool_window(integration_);
        return integration_;
    }
    // Its options come back from the settings; its sections fold as the user left them, as in
    // a process window.
    auto* window = new IntegrationWindow(pool_, *log_, &settings_.store());
    connect_frame_workspace(window);
    window->form().remember_sections(section_memory_);
    // The rejection and combination run on the device of the Device menu, as chosen when each
    // run starts.
    window->set_device_source([this] { return devices_->current(); }, devices_->pool());
    integration_ = window;
    window->set_open_sessions([this] { return open_sessions(); });
    connect(
        window, &IntegrationWindow::integrated, this,
        [this](const std::shared_ptr<IntegratedDocuments>& result) { open_integration(*result); });
    connect(window, &IntegrationWindow::keep_as_icon_requested, icons_,
            [this, window] { icons_->keep(window->icon()); });
    // As large as the screen allows, up to a size where the list and the options have room.
    open_tool_window(window, QStringLiteral("integration"), true, QSize(1180, 760));
    return window;
}

DrizzleWindow* MainWindow::drizzle_window() const { return drizzle_.data(); }

DrizzleWindow* MainWindow::open_drizzle_window() {
    if (drizzle_ != nullptr) {
        show_tool_window(drizzle_);
        return drizzle_;
    }
    // Its options come back from the settings; its sections fold as the user left them, as in
    // a process window.
    auto* window = new DrizzleWindow(pool_, *log_, &settings_.store());
    connect_frame_workspace(window);
    window->form().remember_sections(section_memory_);
    // The first result is combined on the device of the Device menu, as chosen when each run
    // starts.
    window->set_device_source(
        [this] { return IntegrationDevice{devices_->current(), devices_->pool()}; });
    drizzle_ = window;
    window->alignment_source = [this]() -> std::shared_ptr<const AlignmentSource> {
        return star_alignment_ ? star_alignment_->last_alignment() : nullptr;
    };
    connect(window, &DrizzleWindow::open_requested, this, &MainWindow::open_files);
    connect(window, &DrizzleWindow::keep_as_icon_requested, icons_,
            [this, window] { icons_->keep(window->icon()); });
    open_tool_window(window, QStringLiteral("drizzle_integration"), true, QSize(1240, 760));
    return window;
}

StatisticsWindow* MainWindow::statistics_window() const { return statistics_.data(); }

DisplayStretchWindow* MainWindow::display_stretch_window() const { return display_stretch_.data(); }

DisplayStretchWindow* MainWindow::open_display_stretch_window() {
    if (display_stretch_ != nullptr) {
        show_tool_window(display_stretch_);
        return display_stretch_;
    }
    auto* window = new DisplayStretchWindow;
    display_stretch_ = window;
    window->set_windows([this] { return image_windows(); });
    window->set_target(active_image_window());
    connect(this, &MainWindow::active_image_changed, window,
            [window](ImageWindow* image) { window->set_target(image); });
    connect(window, &DisplayStretchWindow::keep_as_icon_requested, this,
            [this, window] { icons_->keep(window->icon()); });
    if (learning_) {
        learning_->watch(*window);
    }
    open_tool_window(window, QStringLiteral("display_stretch"), true);
    return window;
}

StatisticsWindow* MainWindow::open_statistics_window() {
    if (statistics_ != nullptr) {
        show_tool_window(statistics_);
        return statistics_;
    }
    auto* window = new StatisticsWindow(
        [this] {
            std::vector<ImageSession*> sessions;
            for (ImageWindow* image : image_windows()) {
                sessions.push_back(&image->session());
            }
            return sessions;
        },
        settings_.store());
    statistics_ = window;
    window->set_active_session(active_image_ ? &active_image_->session() : nullptr);
    connect(this, &MainWindow::active_image_changed, window, [window](ImageWindow* image) {
        window->set_active_session(image != nullptr ? &image->session() : nullptr);
    });
    connect(this, &MainWindow::image_opened, window, &StatisticsWindow::refresh_images);
    open_tool_window(window, QStringLiteral("statistics"), false);
    return window;
}

LineProfileWindow* MainWindow::line_profile_window() const { return line_profile_.data(); }

LineProfileWindow* MainWindow::open_line_profile_window() {
    if (line_profile_ != nullptr) {
        show_tool_window(line_profile_);
        return line_profile_;
    }
    auto* window = new LineProfileWindow([this] { return open_sessions(); }, settings_.store());
    line_profile_ = window;
    window->set_active_session(active_image_ ? &active_image_->session() : nullptr);
    connect(this, &MainWindow::active_image_changed, window, [window](ImageWindow* image) {
        window->set_active_session(image != nullptr ? &image->session() : nullptr);
    });
    connect(this, &MainWindow::image_opened, window, &LineProfileWindow::refresh_images);
    // What a drag on the image does: the pointer is over the image then, so the status line says
    // it.
    connect(window, &LineProfileWindow::hint_changed, this,
            [this, window](const QString& text) { status_line_->set_explanation(window, text); });
    open_tool_window(window, QStringLiteral("line_profile"), true, QSize(620, 560));
    return window;
}

LocalNormalisationWindow* MainWindow::local_normalisation_window() const {
    return local_normalisation_.data();
}

LocalNormalisationWindow* MainWindow::open_local_normalisation_window() {
    if (local_normalisation_ != nullptr) {
        show_tool_window(local_normalisation_);
        return local_normalisation_;
    }
    // Its options come back from the settings; its sections fold as the user left them, as in
    // a process window.
    auto* window = new LocalNormalisationWindow(pool_, *log_, &settings_.store());
    connect_frame_workspace(window);
    window->form().remember_sections(section_memory_);
    // The reference is combined on the device of the Device menu, as chosen when each run starts.
    window->set_device_source(
        [this] { return IntegrationDevice{devices_->current(), devices_->pool()}; });
    local_normalisation_ = window;
    // Its reference may be an open image.
    window->set_open_sessions([this] { return open_sessions(); });
    connect(window, &LocalNormalisationWindow::keep_as_icon_requested, icons_,
            [this, window] { icons_->keep(window->icon()); });
    // As large as the screen allows, up to a size where the list and the options have room.
    open_tool_window(window, QStringLiteral("local_normalisation"), true, QSize(1240, 760));
    return window;
}

StarMeasurementWindow* MainWindow::star_measurement_window() const {
    return star_measurement_.data();
}

StarMeasurementWindow* MainWindow::open_star_measurement_window() {
    if (star_measurement_ != nullptr) {
        show_tool_window(star_measurement_);
        return star_measurement_;
    }
    auto* window = new StarMeasurementWindow(
        [this] {
            std::vector<ImageSession*> sessions;
            for (ImageWindow* image : image_windows()) {
                sessions.push_back(&image->session());
            }
            return sessions;
        },
        settings_.store());
    star_measurement_ = window;
    window->set_active_session(active_image_ ? &active_image_->session() : nullptr);
    connect(this, &MainWindow::active_image_changed, window, [window](ImageWindow* image) {
        window->set_active_session(image != nullptr ? &image->session() : nullptr);
    });
    connect(this, &MainWindow::image_opened, window, &StarMeasurementWindow::refresh_images);
    connect(window, &StarMeasurementWindow::star_picked, this,
            [this](ImageSession* session, double x, double y) {
                for (ImageWindow* image : image_windows()) {
                    if (&image->session() == session) {
                        image->view().center_on(QPointF(x, y));
                    }
                }
            });
    open_tool_window(window, QStringLiteral("star_measurement"), true, QSize(760, 860));
    return window;
}

AberrationInspectorWindow* MainWindow::aberration_inspector_window() const {
    return aberration_inspector_.data();
}

AberrationInspectorWindow* MainWindow::open_aberration_inspector_window() {
    if (aberration_inspector_ != nullptr) {
        show_tool_window(aberration_inspector_);
        return aberration_inspector_;
    }
    auto* window = new AberrationInspectorWindow(
        [this] {
            std::vector<ImageSession*> sessions;
            for (ImageWindow* image : image_windows()) {
                sessions.push_back(&image->session());
            }
            return sessions;
        },
        settings_.store());
    aberration_inspector_ = window;
    // The mosaic shows the image as its window does.
    window->set_display_transfers([this](ImageSession* session) {
        for (ImageWindow* image : image_windows()) {
            if (&image->session() == session) {
                return image->view().shown_display_stretch().transfers;
            }
        }
        return std::vector<DisplayTransfer>{};
    });
    const auto follow_view = [window](ImageWindow* image) {
        if (image != nullptr) {
            connect(&image->view(), &ImageView::view_changed, window,
                    &AberrationInspectorWindow::display_changed, Qt::UniqueConnection);
        }
    };
    for (ImageWindow* image : image_windows()) {
        follow_view(image);
    }
    window->set_active_session(active_image_ ? &active_image_->session() : nullptr);
    connect(this, &MainWindow::active_image_changed, window, [window](ImageWindow* image) {
        window->set_active_session(image != nullptr ? &image->session() : nullptr);
    });
    connect(this, &MainWindow::image_opened, window, [window, follow_view](ImageWindow* image) {
        follow_view(image);
        window->refresh_images();
    });
    connect(window, &AberrationInspectorWindow::new_image_requested, this,
            [this](const Image& mosaic, const QString& name, const QString& english) {
                open_made_image(make_rendered_document(mosaic), name, {name, english});
            });
    open_tool_window(window, QStringLiteral("aberration_inspector"), true, QSize(1100, 760));
    return window;
}

FieldIlluminationWindow* MainWindow::field_illumination_window() const {
    return field_illumination_.data();
}

FieldIlluminationWindow* MainWindow::open_field_illumination_window() {
    if (field_illumination_ != nullptr) {
        show_tool_window(field_illumination_);
        return field_illumination_;
    }
    auto* window = new FieldIlluminationWindow(
        [this] {
            std::vector<ImageSession*> sessions;
            for (ImageWindow* image : image_windows()) {
                sessions.push_back(&image->session());
            }
            return sessions;
        },
        settings_.store());
    field_illumination_ = window;
    window->set_active_session(active_image_ ? &active_image_->session() : nullptr);
    connect(this, &MainWindow::active_image_changed, window, [window](ImageWindow* image) {
        window->set_active_session(image != nullptr ? &image->session() : nullptr);
    });
    connect(this, &MainWindow::image_opened, window, [window] { window->refresh_images(); });
    connect(window, &FieldIlluminationWindow::caution, log_, &Log::warning);
    connect(window, &FieldIlluminationWindow::new_image_requested, this,
            [this](const Image& made, const QString& name, const QString& english) {
                open_made_image(make_rendered_document(made), name, {name, english});
            });
    open_tool_window(window, QStringLiteral("field_illumination"), true, QSize(1100, 760));
    return window;
}

FrameBatchWindow* MainWindow::frame_batch_window(std::string_view identifier) const {
    if (identifier == "cosmetic_correction") {
        return cosmetic_correction_.data();
    }
    return identifier == "debayer" ? debayer_.data() : nullptr;
}

FrameBatchWindow* MainWindow::open_frame_batch_window(std::string_view identifier) {
    if (FrameBatchWindow* open = frame_batch_window(identifier)) {
        show_tool_window(open);
        return open;
    }
    FrameBatchWindow* window = nullptr;
    if (identifier == "cosmetic_correction") {
        window = new CosmeticCorrectionWindow(pool_, *log_, &settings_.store());
        cosmetic_correction_ = window;
    } else if (identifier == "debayer") {
        window = new DebayerWindow(pool_, *log_, &settings_.store());
        debayer_ = window;
    } else {
        return nullptr;
    }
    // Its options come back from the settings; its sections fold as the user left them, as in
    // a process window.
    window->form().remember_sections(section_memory_);
    connect_frame_workspace(window);
    window->set_open_sessions([this] { return open_sessions(); });
    window->set_active_image_source([this]() -> std::optional<FrameBatchSource> {
        ImageWindow* active = active_image_window();
        if (active == nullptr || !active->session().image()) {
            return std::nullopt;
        }
        return FrameBatchSource{
            active->session().image(),
            std::make_shared<const ImageMetadata>(active->session().document().metadata()),
            active->session().name()};
    });
    connect(window, &FrameBatchWindow::open_requested, this, &MainWindow::open_files);
    connect(window, &FrameBatchWindow::image_made, this,
            [this](const std::shared_ptr<FrameBatchImage>& made) {
                open_made_image(make_rendered_document(std::move(made->image)), made->base,
                                made->origin);
            });
    connect(window, &FrameBatchWindow::keep_as_icon_requested, icons_,
            [this, window] { icons_->keep(window->icon()); });
    // As large as the screen allows, up to a size where the list and the options have room.
    open_tool_window(window, to_qstring(identifier), true, QSize(1180, 720));
    return window;
}

QWidget* MainWindow::open_command_window(std::string_view identifier) {
    QWidget* window = nullptr;
    if (identifier == "calibration") {
        window = open_calibration_window();
    } else if (identifier == "cosmetic_correction" || identifier == "debayer") {
        window = open_frame_batch_window(identifier);
    } else if (identifier == "star_alignment") {
        window = open_star_alignment_window();
    } else if (identifier == "local_normalisation") {
        window = open_local_normalisation_window();
    } else if (identifier == "integration") {
        window = open_integration_window();
    } else if (identifier == "drizzle_integration") {
        window = open_drizzle_window();
    } else if (identifier == "plate_solve") {
        // Null, with a message in the status line, without an image to solve.
        window = plate_solve_->open_window();
    } else if (identifier == "display_stretch") {
        window = open_display_stretch_window();
    }
    const CatalogueCommand* command = find_command(identifier);
    if (window != nullptr && command != nullptr) {
        tool_panel_->note_used(*command);
    }
    return window;
}

QWidget* MainWindow::command_window(std::string_view identifier) const {
    if (identifier == "calibration") {
        return calibration_window();
    }
    if (identifier == "star_alignment") {
        return star_alignment_window();
    }
    if (identifier == "local_normalisation") {
        return local_normalisation_window();
    }
    if (identifier == "integration") {
        return integration_window();
    }
    if (identifier == "drizzle_integration") {
        return drizzle_window();
    }
    if (FrameBatchWindow* window = frame_batch_window(identifier)) {
        return window;
    }
    if (identifier == "plate_solve") {
        return plate_solve_->window();
    }
    if (identifier == "display_stretch") {
        return display_stretch_window();
    }
    return nullptr;
}

std::vector<ImageWindow*> MainWindow::open_integration(IntegratedDocuments& result) {
    const QString base = tr("Integration");
    const auto origin = ImageOrigin::from([&] {
        return tr("the integration of %n frame(s)", nullptr,
                  static_cast<int>(result.report.included));
    });
    std::vector<ImageWindow*> windows;
    ImageWindow* image = open_made_image(std::move(result.image), base, origin);
    windows.push_back(image);
    if (result.low_rejection_map) {
        windows.push_back(open_made_image(std::move(*result.low_rejection_map),
                                          tr("%1 low rejection").arg(image->session().name()),
                                          origin));
        result.low_rejection_map.reset();
    }
    if (result.high_rejection_map) {
        windows.push_back(open_made_image(std::move(*result.high_rejection_map),
                                          tr("%1 high rejection").arg(image->session().name()),
                                          origin));
        result.high_rejection_map.reset();
    }
    activate(image);
    QStringList names;
    for (ImageWindow* window : windows) {
        names << window->session().name();
    }
    status_line_->showMessage(tr("Opened %1.").arg(names.join(QStringLiteral(", "))), 8000);
    return windows;
}

QMdiSubWindow* MainWindow::add_minimised_sub(QWidget* contents) {
    QMdiSubWindow* sub = workspace_->addSubWindow(contents);
    sub->setAttribute(Qt::WA_DeleteOnClose);
    // Minimised it is its bar: never maximised (no button, no entry in its menu), and not resized
    // from its frame or the band around it (window_edge_grip.h).
    sub->setWindowFlags((sub->windowFlags() & ~Qt::WindowMaximizeButtonHint) |
                        Qt::MSWindowsFixedSizeDialogHint);
    sub->setProperty(MinimisedWindows::no_frame_property, true);
    // Restored, it floats again (minimised_sub_event).
    sub->installEventFilter(this);
    return sub;
}

ProcessWindow* MainWindow::open_process_window(const Process& process) {
    ProcessWindow* window = make_process_window(process);
    window->setProperty(opened_property, ++process_windows_opened_);
    open_floating(window, QSize());
    tool_panel_->note_used(process);
    return window;
}

void MainWindow::start_preview(ProcessWindow& window) const {
    if (!settings_.preview_on_opening()) {
        return;
    }
    window.start_preview();
    if (!window.preview_on()) {
        return;
    }
    // Of several windows that wait for the end of the same step, the one opened last has the
    // preview, as it has it where none waits.
    for (ProcessWindow* other : process_windows()) {
        if (other != &window && other->target() == window.target() && !other->adjustment_layer()) {
            other->set_preview(false);
        }
    }
}

ProcessWindow* MainWindow::make_process_window(const Process& process) {
    auto* window = new ProcessWindow(process, *devices_);
    // A window shared by processes keeps its place under the name it bears.
    window->setProperty(place_key_property,
                        to_qstring(window_process(process.declaration().identifier)));
    window->setProperty(resizable_property, window->resizable());
    window->form().remember_sections(section_memory_);
    if (ParameterMemory::keeps(process)) {
        // The settings of the last time. Whoever opens the window for an icon, a step or a layer
        // sets others afterwards.
        window->form().set_parameters(parameter_memory_.settings(process));
        connect(&window->form(), &ParameterForm::changed, this, [this, window] {
            if (window->form().problems().isEmpty()) {
                parameter_memory_.remember(window->process(), window->form().parameters());
            }
        });
    }
    window->form().set_image_names([this] { return open_image_names(); });
    // The target first: the target line takes part in the window's size.
    window->set_active_session(active_image_ ? &active_image_->session() : nullptr);
    // What a click on the image does while the window picks on it, and what is in the way: the
    // pointer is over the image then, so the status line says it.
    connect(window, &ProcessWindow::image_hint_changed, this,
            [this, window](const QString& text) { status_line_->set_explanation(window, text); });
    if (window->method_box() != nullptr) {
        // A method of the other process of the shared window: its window takes this one's place.
        connect(window, &ProcessWindow::method_requested, this,
                [this, window](std::size_t method) { switch_method(*window, method); });
    }
    connect(window, &ProcessWindow::keep_as_icon_requested, icons_,
            [this, window] { icons_->keep(*window); });
    if (process.declaration().uses_images) {
        // The other images it reads, which the window checks against the target.
        window->set_image_source([this](const QString& name) { return open_image_named(name); });
        window->set_header_source([this](const QString& name) { return open_header_named(name); });
        // The images it applies to, one by one (the fields of a mosaic).
        window->set_session_source(
            [this](const QString& name) { return open_session_named(name); });
    }
    if (window->result_box() != nullptr) {
        // New images instead of a change of the target (LRGB Combination, Dual-Band Separation;
        // a mask image of a process that makes a selection).
        connect(window, &ProcessWindow::new_image_requested, channel_commands_, [this, window] {
            if (window->process().declaration().makes_selection) {
                selection_menu_->mask_images().make_from(*window);
            } else {
                channel_commands_->make_new_images(*window);
            }
        });
    }
    return window;
}

ProcessWindow* MainWindow::switch_method(ProcessWindow& window, std::size_t method) {
    const std::span<const WindowMethod> methods =
        window_methods(window.process().declaration().identifier);
    if (method >= methods.size()) {
        return nullptr;
    }
    if (window.set_method(method)) {
        return &window;
    }
    const Process* process = find_process(methods[method].process);
    if (process == nullptr || window.step_running() || window.adjustment_layer()) {
        return nullptr;
    }
    // Minimised, it comes back first: the method is changed in sight.
    FloatingProcessWindow* old_frame = floating_window_of(&window);
    if (old_frame == nullptr) {
        old_frame = restore_process_window(&window);
    }
    if (old_frame == nullptr) {
        return nullptr;
    }
    ProcessWindow* next = make_process_window(*process);
    // In the place of the old one among the windows in the order they were opened.
    next->setProperty(opened_property, window.property(opened_property));
    // What the frame keeps on its contents between minimising and restoring: where the user
    // left it minimised, and the frame it had.
    for (const char* kept : {minimised_place_property, floating_frame_property}) {
        next->setProperty(kept, window.property(kept));
    }
    next->set_method(method);
    next->take_over_from(window);
    emit window.method_replaced(next);
    // The old window previews no more and goes with its frame, which is not closed by the user.
    window.set_preview(false);
    const QRect frame = old_frame->frame();
    old_frame->take_contents();
    old_frame->dismiss();
    std::erase_if(floating_, [old_frame](const QPointer<FloatingProcessWindow>& entry) {
        return entry.isNull() || entry == old_frame;
    });
    std::erase_if(hidden_with_window_, [old_frame](const QPointer<FloatingProcessWindow>& entry) {
        return entry.isNull() || entry == old_frame;
    });
    window.deleteLater();
    // The new frame where the old one was, as wide, its height that of the new contents.
    FloatingProcessWindow* floating = make_floating(next);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    const QSize size(std::max(frame.width(), floating->minimumSizeHint().width()),
                     floating->sizeHint().height());
    floating->show_at(FloatingProcessWindow::onto_screen(QRect(frame.topLeft(), size), screen()));
    if (!floating->keeps_size()) {
        floating->fit_to_contents();
    }
    floating->activate();
    remember_place(*floating);
    tool_panel_->note_used(*process);
    update_actions();
    return next;
}

FloatingProcessWindow* MainWindow::open_tool_window(QWidget* contents, const QString& place_key,
                                                    bool resizable, QSize size) {
    if (contents == nullptr) {
        return nullptr;
    }
    contents->setProperty(place_key_property, place_key);
    contents->setProperty(resizable_property, resizable);
    open_floating(contents, resizable ? size : QSize());
    return floating_window_of(contents);
}

void MainWindow::show_tool_window(QWidget* contents) {
    if (contents == nullptr) {
        return;
    }
    if (FloatingProcessWindow* floating = floating_window_of(contents)) {
        floating->activate();
        return;
    }
    restore_process_window(contents);
}

FloatingProcessWindow* MainWindow::make_floating(QWidget* contents) {
    // A process window's title bar shows its process's symbol before the title, floating and
    // minimised; the place key of a process window or a tool window names its process.
    const QString key = contents->property(place_key_property).toString();
    if (has_process_symbol(key.toStdString())) {
        contents->setProperty(title_symbol_property, key);
    }
    auto* floating = new FloatingProcessWindow(
        *contents, contents->property(resizable_property).toBool(), *this);
    // Over the workspace it is one of the workspace's windows; where the system places the
    // windows itself, the program cannot tell where it lies, and it always floats.
    if (!FloatingProcessWindow::system_places_windows()) {
        floating->set_workspace(workspace_);
    }
    // Held or floating, File › Close and View › Minimise Process Window act on it when it is
    // in front.
    connect(floating, &FloatingProcessWindow::held_changed, this, &MainWindow::update_actions);
    floating_.emplace_back(floating);
    icons_->watch_floating(*floating);
    // The height follows the contents; queued, because the request may come from within a
    // resize.
    if (auto* process_window = qobject_cast<ProcessWindow*>(contents)) {
        connect(process_window, &ProcessWindow::size_hint_changed, floating,
                &FloatingProcessWindow::fit_to_contents, Qt::QueuedConnection);
    } else if (auto* solve_window = qobject_cast<PlateSolveWindow*>(contents)) {
        connect(solve_window, &PlateSolveWindow::size_hint_changed, floating,
                &FloatingProcessWindow::fit_to_contents, Qt::QueuedConnection);
    } else if (auto* statistics = qobject_cast<StatisticsWindow*>(contents)) {
        connect(statistics, &StatisticsWindow::size_hint_changed, floating,
                &FloatingProcessWindow::fit_to_contents, Qt::QueuedConnection);
    } else if (auto* stars = qobject_cast<StarFieldWindow*>(contents)) {
        connect(stars, &StarFieldWindow::size_hint_changed, floating,
                &FloatingProcessWindow::fit_to_contents, Qt::QueuedConnection);
    }
    // Its button, a double click on its bar and its menu minimise it; queued, because the
    // floating window goes away.
    const QPointer<QWidget> target(contents);
    connect(
        floating, &FloatingProcessWindow::minimise_requested, this,
        [this, target] {
            if (target != nullptr) {
                minimise_process_window(target);
            }
        },
        Qt::QueuedConnection);
    // Where it floats is kept for the next window of its kind.
    connect(floating, &FloatingProcessWindow::place_changed, this, [this, floating] {
        if (floating->contents() != nullptr && floating->isVisible()) {
            remember_place(*floating);
        }
    });
    connect(floating, &QObject::destroyed, this, [this] {
        std::erase_if(floating_,
                      [](const QPointer<FloatingProcessWindow>& entry) { return entry.isNull(); });
        update_actions();
    });
    return floating;
}

void MainWindow::remember_place(const FloatingProcessWindow& floating) {
    const QWidget* contents = floating.contents();
    // Where the system places the windows, the program does not know where they are.
    if (contents == nullptr || FloatingProcessWindow::system_places_windows()) {
        return;
    }
    const QString key = contents->property(place_key_property).toString();
    if (key.isEmpty()) {
        return;
    }
    const QRect frame = floating.frame();
    // A window that still fits its plot to the available room has no chosen size to restore.
    const auto* process = qobject_cast<const ProcessWindow*>(contents);
    const bool save_size =
        floating.resizable() &&
        (process == nullptr || !process->can_keep_size() || process->keeps_size());
    places_.remember(key, frame.topLeft(),
                     save_size ? std::optional<QSize>(frame.size()) : std::nullopt);
}

void MainWindow::open_floating(QWidget* contents, QSize size) {
    FloatingProcessWindow* floating = make_floating(contents);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    const QString key = contents->property(place_key_property).toString();
    ProcessWindowPlaces::Place place = FloatingProcessWindow::system_places_windows()
                                           ? ProcessWindowPlaces::Place{}
                                           : places_.place(key);
    if (!FloatingProcessWindow::system_places_windows() && !place.position) {
        // A window shared by processes was the window of each of them before: where one of those
        // was last, until the shared one has a place of its own.
        const std::string name = key.toStdString();
        for (const WindowMethod& method : window_methods(name)) {
            if (method.process != name && !place.position) {
                place = places_.place(to_qstring(method.process));
            }
        }
    }
    // The size of the frame around contents of the given size.
    const QSize frame_extra(2 * FloatingProcessWindow::frame_line,
                            floating->bar_height() + FloatingProcessWindow::frame_line);
    QSize natural = floating->sizeHint();
    if (floating->resizable() && place.size) {
        natural = *place.size;
    } else if (size.isValid()) {
        natural = size + frame_extra;
    }
    natural = natural.expandedTo(floating->minimumSizeHint());
    // Where the window of its kind was last, or at the top right of the workspace; the windows
    // opened one after the other there, or at the same place, cascade.
    const QRect desktop = workspace_on_desktop();
    QPoint corner = place.position.value_or(
        QPoint(desktop.x() + desktop.width() - natural.width() - 8, desktop.top() + 8));
    for (int step = 0; step < 4; ++step) {
        const bool taken = std::any_of(
            floating_.begin(), floating_.end(), [&](const QPointer<FloatingProcessWindow>& other) {
                return other != nullptr && other != floating && other->isVisible() &&
                       other->frame().topLeft() == corner;
            });
        if (!taken) {
            break;
        }
        corner += QPoint(place.position ? cascade_step : -cascade_step, cascade_step);
    }
    const QRect room = FloatingProcessWindow::available_room(QRect(corner, natural), screen());
    natural =
        natural.boundedTo(room.size() - QSize(16, 16)).expandedTo(floating->minimumSizeHint());
    const auto natural_height = [&] {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        const int for_width = floating->heightForWidth(natural.width());
        return for_width > 0 ? for_width : floating->sizeHint().height();
    };
    auto* process_window = qobject_cast<ProcessWindow*>(contents);
    // Sections folded only to save room are shown open where the screen has the room.
    if (process_window != nullptr) {
        if (const QStringList spared = process_window->form().sections_folded_for_room();
            !spared.isEmpty()) {
            const auto fold = [&](bool folded) {
                for (const QString& group : spared) {
                    process_window->form().fold_section(group, folded);
                }
            };
            fold(false);
            if (natural_height() > room.height() - 8) {
                fold(true);
            }
        }
    }
    // A window of the size of its contents follows them, and so does the height of a process
    // window (its sections fold and unfold): it keeps only the width it was given. Another
    // window resized by hand, and a process window whose contents take any height, keep their
    // size.
    if (process_window != nullptr && (place.size || size.isValid())) {
        process_window->use_chosen_size();
    }
    const bool own_size = floating->keeps_size() && (place.size || size.isValid());
    int height = natural.height();
    if (!own_size) {
        // By value, not as std::max(std::min(...), ...): MSVC 19.52 at /O2 /Ob2 took the value of
        // the temporary for its address there, and Starbench crashed as the window opened.
        const int wanted = natural_height();
        const int most = room.height() - 8;
        const int least = floating->minimumSizeHint().height();
        height = wanted < most ? wanted : most;
        if (height < least) {
            height = least;
        }
    }
    // Over the workspace it is held by it, elsewhere it floats.
    floating->show_at(FloatingProcessWindow::onto_screen(
        QRect(corner, QSize(natural.width(), height)), screen()));
    if (!own_size) {
        floating->fit_to_contents();
    }
    floating->activate();
    remember_place(*floating);
    update_actions();
}

QMdiSubWindow* MainWindow::minimise_process_window(QWidget* contents) {
    if (contents == nullptr) {
        return nullptr;
    }
    FloatingProcessWindow* floating = floating_window_of(contents);
    if (floating == nullptr) {
        return sub_window_of(contents);
    }
    // Where it is, to come back there.
    const QRect frame = floating->frame();
    contents->setProperty(floating_frame_property, frame);
    // The top left corner of its bar on the workspace, if it lies over it.
    const QPoint corner = workspace_->viewport()->mapFromGlobal(frame.topLeft());
    const bool over_workspace = workspace_->viewport()->rect().contains(corner);
    remember_place(*floating);
    floating->take_contents();
    // Not closed by the user: it goes without anything else, with the workspace's window that
    // held it.
    floating->dismiss();
    std::erase_if(floating_, [floating](const QPointer<FloatingProcessWindow>& entry) {
        return entry.isNull() || entry == floating;
    });
    std::erase_if(hidden_with_window_, [floating](const QPointer<FloatingProcessWindow>& entry) {
        return entry.isNull() || entry == floating;
    });
    QMdiSubWindow* sub = add_minimised_sub(contents);
    contents->show();
    sub->show();
    sub->showMinimized();
    // Where its bar floated, if that was over the workspace; otherwise at the place where the
    // user left it minimised last. Once the workspace has minimised it.
    const QVariant place = contents->property(minimised_place_property);
    if (over_workspace || place.isValid()) {
        const QPointer<QMdiSubWindow> minimised(sub);
        QMetaObject::invokeMethod(
            this,
            [this, minimised, over_workspace, corner, at = place.toPoint()] {
                if (minimised == nullptr || !minimised->isMinimized()) {
                    return;
                }
                if (over_workspace) {
                    minimised_->move_to_corner(*minimised, corner);
                } else {
                    minimised_->move_to(*minimised, at);
                }
            },
            Qt::QueuedConnection);
    }
    // The image activated last stays the active window of the workspace, and the main window
    // takes the keyboard back.
    if (last_image_sub_ != nullptr) {
        workspace_->setActiveSubWindow(last_image_sub_);
    }
    activateWindow();
    update_actions();
    return sub;
}

FloatingProcessWindow* MainWindow::restore_process_window(QWidget* contents, bool in_front) {
    if (contents == nullptr) {
        return nullptr;
    }
    QMdiSubWindow* sub = sub_window_of(contents);
    if (sub == nullptr) {
        return floating_window_of(contents);
    }
    const QPointer<QMdiSubWindow> active =
        in_front || workspace_->activeSubWindow() == sub ? nullptr : workspace_->activeSubWindow();

    if (const std::optional<QPoint> place = minimised_->place(*sub)) {
        contents->setProperty(minimised_place_property, *place);
    }
    sub->removeEventFilter(this);
    sub->setWidget(nullptr);
    sub->close();
    FloatingProcessWindow* floating = make_floating(contents);
    const QRect frame = contents->property(floating_frame_property).toRect();
    // Restoring a Curves or stretch window must preserve both dimensions, including when a
    // window was moved from the workspace to a taller screen just before minimising.
    if (auto* process = qobject_cast<ProcessWindow*>(contents); frame.isValid() && process) {
        process->use_chosen_size();
    }
    // Held by the workspace again where it lies within it, floating elsewhere.
    floating->show_at(FloatingProcessWindow::onto_screen(
        frame.isValid() ? frame : QRect(workspace_on_desktop().topLeft(), floating->sizeHint()),
        screen()));
    // The contents may have changed while it was minimised.
    if (!floating->keeps_size()) {
        floating->fit_to_contents();
    }
    if (in_front || !floating->held()) {
        floating->activate();
    } else if (active != nullptr) {
        workspace_->setActiveSubWindow(active);
    }
    update_actions();
    return floating;
}

FloatingProcessWindow* MainWindow::floating_window_of(const QWidget* contents) const {
    auto* floating = contents != nullptr
                         ? qobject_cast<FloatingProcessWindow*>(contents->parentWidget())
                         : nullptr;
    return floating != nullptr && &floating->main_window() == this ? floating : nullptr;
}

FloatingProcessWindow* MainWindow::active_floating_window() const {
    for (const QPointer<FloatingProcessWindow>& floating : floating_) {
        if (floating != nullptr && floating->isVisible() && floating->active()) {
            return floating;
        }
    }
    return nullptr;
}

QWidget* MainWindow::current_tool_window() const {
    if (FloatingProcessWindow* floating = active_floating_window()) {
        return floating->contents();
    }
    QMdiSubWindow* sub = workspace_->activeSubWindow();
    QWidget* contents = sub != nullptr ? sub->widget() : nullptr;
    return contents != nullptr && contents->property(place_key_property).isValid() ? contents
                                                                                   : nullptr;
}

ProcessWindow* MainWindow::current_process_window() const {
    return qobject_cast<ProcessWindow*>(current_tool_window());
}

namespace {

/// The Preview switch of a tool window if it can be used now, else null.
QCheckBox* usable_preview_switch(QWidget* tool) {
    QCheckBox* box = nullptr;
    if (auto* process = qobject_cast<ProcessWindow*>(tool)) {
        box = process->preview_box();
    } else if (auto* transform = qobject_cast<TransformWindow*>(tool)) {
        box = transform->preview_box();
    }
    return box != nullptr && box->isEnabled() && box->isVisibleTo(tool) ? box : nullptr;
}

} // namespace

QCheckBox* MainWindow::preview_switch() const {
    if (QCheckBox* box = usable_preview_switch(current_tool_window())) {
        return box;
    }
    QCheckBox* last = nullptr;
    QCheckBox* last_on = nullptr;
    for (const QPointer<FloatingProcessWindow>& floating : floating_) {
        if (floating == nullptr || !floating->isVisible()) {
            continue;
        }
        if (QCheckBox* box = usable_preview_switch(floating->contents())) {
            last = box;
            if (box->isChecked()) {
                last_on = box;
            }
        }
    }
    return last_on != nullptr ? last_on : last;
}

QRect MainWindow::workspace_on_desktop() const {
    const QWidget* viewport = workspace_->viewport();
    return {viewport->mapToGlobal(QPoint(0, 0)), viewport->size()};
}

bool MainWindow::minimised_sub_event(QMdiSubWindow& sub, QEvent* event) {
    if (event->type() != QEvent::WindowStateChange || sub.widget() == nullptr ||
        !sub.widget()->property(place_key_property).isValid()) {
        return false;
    }
    const Qt::WindowStates before = static_cast<QWindowStateChangeEvent*>(event)->oldState();
    if (!before.testFlag(Qt::WindowMinimized) || sub.windowState().testFlag(Qt::WindowMinimized)) {
        return false;
    }
    // Restored by a double click, its button, its menu or the workspace: it floats again
    // instead, after the workspace is done. The window is taken away before it is laid out as a
    // restored window of the workspace.
    if (const std::optional<QPoint> place = minimised_->place(sub)) {
        sub.widget()->setProperty(minimised_place_property, *place);
    }
    const QPointer<QWidget> target(sub.widget());
    const QPointer<QMdiSubWindow> active_then(workspace_->activeSubWindow());
    QMetaObject::invokeMethod(
        this,
        [this, target, active_then] {
            if (target != nullptr) {
                // Restored with others (Restore Selected), the one made active among them since
                // stays the active window.
                const QMdiSubWindow* active = workspace_->activeSubWindow();
                restore_process_window(target, active == nullptr || active == active_then ||
                                                   active->widget() == target);
            }
        },
        Qt::QueuedConnection);
    return true;
}

ProcessWindow* MainWindow::open_adjustment_window(ImageSession& session, LayerId layer) {
    const Document& document = session.document();
    if (!document.contains(layer) || document.layer(layer).kind() != LayerKind::adjustment ||
        document.layer(layer).process() == nullptr) {
        return nullptr;
    }
    for (ProcessWindow* window : process_windows()) {
        if (window->adjustment_layer() == layer && window->target() == &session) {
            show_tool_window(window);
            return window;
        }
    }
    ProcessWindow* window = open_process_window(*document.layer(layer).process());
    window->bind_to_adjustment_layer(session, layer);
    return window;
}

ProcessIcons::Id MainWindow::add_process_icon(const Process& process,
                                              const ParameterSet& parameters, const QString& name) {
    return icons_->add_icon(process, parameters, name);
}

void MainWindow::save_image_file(QPointer<ImageWindow> window, bool save_as, bool compared,
                                 std::function<void()> written) {
    // Keep the initiating window throughout the disk check and any follow-up dialogs.
    // The active image can change while a large file is being read.
    if (window == nullptr) {
        return;
    }
    const std::vector<SaveFormat> formats = save_formats();
    if (formats.empty()) {
        return;
    }
    const ImageSession& session = window->session();
    const bool project = session.file_contents() == FileContents::project;
    QString path = session.file_path();
    auto chosen = formats.end();
    if (!save_as && !path.isEmpty()) {
        // Only a project can be saved in place immediately after opening. For a picture
        // keep the format and sample type the user chose on the first successful save.
        const auto& last = session.last_save();
        chosen = std::find_if(formats.begin(), formats.end(), [&](const SaveFormat& format) {
            if (project) {
                return format.project;
            }
            return last && !format.project && format.format == last->format &&
                   format.samples == last->sample_format;
        });
    }
    bool compress = session.compress_xisf();
    bool checksums = session.checksum_xisf();
    const bool ask_for_file = chosen == formats.end();
    if (ask_for_file) {
        QStringList filters;
        for (const SaveFormat& format : formats) {
            filters << format.filter;
        }
        const bool layers =
            saving_flattens(session.document()) || session.has_project_data() || project;
        const SaveProposal proposal = propose_save_file(path, session.name(), formats, layers);
        QString selected = filters.at(static_cast<qsizetype>(proposal.format));
        path = file_dialogs::save_file(
            this, tr("Save Image As"), in_remembered_folder(settings_.store(), proposal.file_path),
            filters.join(QStringLiteral(";;")), &selected, false, &compress, &checksums);
        if (path.isEmpty() || !window) {
            return;
        }
        remember_file_folder(settings_.store(), path);
        chosen = std::find_if(formats.begin(), formats.end(),
                              [&](const SaveFormat& f) { return f.filter == selected; });
        if (chosen == formats.end()) {
            return;
        }
        path = with_save_extension(path, *chosen);
    }
    const QString title = ask_for_file ? tr("Save Image As") : save_action_->iconText();
    // Confirm only the final path, including any extension supplied after the dialog.
    const auto expected = file_identity(to_path(path));
    const bool changed = expected && !ask_for_file && expected != session.saved_identity();
    if (changed) {
        namespace engine = ::starbench::preprocessing;
        // A permission change alone changes the strict identity. Refresh it only after
        // verifying the full content, and only for the same open image and disk revision.
        if (!compared && session.saved_identity() && session.saved_digest() &&
            engine::same_frame_revision(*expected, *session.saved_identity())) {
            run_in_background<bool>(
                pool_, this,
                [file = to_path(path), digest = session.saved_digest()](const auto&) {
                    return engine::frame_digest(file) == digest;
                },
                [this, window, path, previous = session.saved_identity(), expected,
                 written](Outcome<bool> result) {
                    if (!window)
                        return;
                    auto& current = window->session();
                    if (current.busy() || current.file_path() != path ||
                        current.saved_identity() != previous)
                        return;
                    const auto* equal = std::get_if<bool>(&result);
                    if (equal && *equal && file_identity(to_path(path)) == expected)
                        current.set_file_contents(current.file_contents(), expected,
                                                  current.saved_digest());
                    save_image_file(window, false, true, written);
                });
            return;
        }
    }
    if (expected) {
        const auto answer = confirm_replacing(session, title, path, ask_for_file, changed);
        if (!window) {
            return;
        }
        if (answer == Replacing::other_file) {
            save_image_file(window, true, false, std::move(written));
            return;
        }
        if (answer != Replacing::yes) {
            return;
        }
    }
    if (!window || session.busy())
        return;
    if (!chosen->project && saving_flattens(session.document())) {
        // Image files hold one image: the user is told before the layers are flattened in it.
        const auto layer_count = static_cast<int>(session.document().layer_count());
        QString text =
            tr("%1 has %n layer(s). The file holds one image: the composite, as the image "
               "shows it now, with the layers flattened. The layers stay in the program until "
               "the image is closed, but are not in the file.",
               nullptr, layer_count)
                .arg(session.name());
        if (session.has_project_data()) {
            text += QLatin1Char(' ') + tr("Only a Starbench project keeps the selection, "
                                          "history, snapshots and workflow.");
        }
        if (std::any_of(formats.begin(), formats.end(),
                        [](const SaveFormat& format) { return format.project; })) {
            text += QLatin1Char(' ') +
                    tr("To keep the layers in the file, choose \"XISF with layers (Starbench "
                       "project)\" instead.");
        }
        const auto answer = QMessageBox::question(
            this, title, text + QStringLiteral("\n\n") + tr("Save the flattened image?"),
            QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Save) {
            return;
        }
    } else if (!chosen->project && session.has_project_data() &&
               QMessageBox::question(
                   this, title,
                   tr("Only a Starbench project keeps the selection, history, snapshots and "
                      "workflow. Save just the picture?"),
                   QMessageBox::Save | QMessageBox::Cancel,
                   QMessageBox::Cancel) != QMessageBox::Save) {
        return;
    }
    if (!window || session.busy()) {
        return;
    }
    SaveFormat format = *chosen;
    format.compress_xisf = format.format == FileFormat::xisf && compress;
    format.checksum_xisf = format.format == FileFormat::xisf && checksums;
    save_checked_image(window, path, format, expected, std::move(written));
}

void MainWindow::save_active_image(const QString& file_path, const SaveFormat& format) {
    save_checked_image(active_image_window(), file_path, format, file_identity(to_path(file_path)));
}

void MainWindow::save_checked_image(ImageWindow* window, const QString& file_path,
                                    const SaveFormat& format,
                                    const std::optional<std::string>& expected,
                                    std::function<void()> written) {
    if (window == nullptr) {
        return;
    }
    SaveOptions options;
    options.format = format.format;
    options.sample_format = format.samples;
    options.compress_xisf = format.compress_xisf;
    options.checksum_xisf = format.checksum_xisf;
    options.replace_existing = expected.has_value();
    if (expected) {
        options.before_publish = [expected, message = tr("The destination changed during saving. "
                                                         "The file was left untouched.")
                                                          .toStdString()](const auto&,
                                                                          const auto& destination) {
            if (file_identity(destination) != expected)
                throw std::runtime_error(message);
        };
    }
    ProjectViewSettings view;
    if (format.project) {
        view = window->view().project_view_settings();
    }
    ImageSession& session = window->session();
    if (!session.save_as(this, file_path, options, window->view().display_function_to_save(),
                         format.project, std::move(view))) {
        return;
    }
    // Each save owns its bar until it finishes or the image closes.
    QProgressBar* progress =
        add_file_progress(QStringLiteral("save_progress"), tr("Saving %p %"), file_path);
    connect(&session, &ImageSession::step_progress, progress,
            [progress](QObject*, double fraction) {
                progress->setValue(static_cast<int>(fraction * 100.0));
            });
    connect(&session, &ImageSession::step_finished, progress, [progress] {
        progress->hide();
        progress->deleteLater();
    });
    connect(&session, &QObject::destroyed, progress, &QObject::deleteLater);
    if (written) {
        connect(
            &session, &ImageSession::step_finished, this,
            [this, written = std::move(written)](QObject*, const StepResult& result) {
                if (result.kind == StepResult::Kind::saved) {
                    // Once FileWrites has heard of the end too, which quitting waits for.
                    QMetaObject::invokeMethod(this, written, Qt::QueuedConnection);
                }
            },
            Qt::SingleShotConnection);
    }
}

MainWindow::Replacing MainWindow::confirm_replacing(const ImageSession& session,
                                                    const QString& title, const QString& file_path,
                                                    bool chosen, bool changed) {
    const QString shown = QDir::toNativeSeparators(file_path);
    // A file this image was saved to, and that did not change since, holds nothing else.
    const bool look_inside = chosen || changed || !session.last_save();
    const QString loss = replacing_text(session, file_path, look_inside);
    QStringList texts;
    if (changed) {
        texts << tr("“%1” has changed on disk since you opened or saved it. "
                    "Save replaces the newer file. Save As lets you keep both versions.")
                     .arg(shown);
    }
    if (!loss.isEmpty()) {
        texts << loss;
    }
    if (chosen) {
        texts << tr("Replace the existing file “%1”?").arg(shown);
    } else if (!loss.isEmpty() && !changed) {
        texts << tr("Save anyway?");
    }
    if (texts.isEmpty()) {
        return Replacing::yes;
    }
    const bool warns = changed || !loss.isEmpty();
    QMessageBox box(warns ? QMessageBox::Warning : QMessageBox::Question, title,
                    texts.join(QStringLiteral("\n\n")), QMessageBox::Save | QMessageBox::Cancel,
                    this);
    box.setTextFormat(Qt::PlainText);
    const QAbstractButton* other =
        warns ? box.addButton(save_as_action_->text(), QMessageBox::ActionRole) : nullptr;
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() == box.button(QMessageBox::Save)) {
        return Replacing::yes;
    }
    return other != nullptr && box.clickedButton() == other ? Replacing::other_file : Replacing::no;
}

void MainWindow::choose_export_file() {
    ImageWindow* window = active_image_window();
    if (window == nullptr) {
        return;
    }
    QSettings& store = settings_.store();
    const QStringList filters = export_filters();
    const ExportFormat last = remembered_export_format(store);
    QString selected = filters.at(last == ExportFormat::jpeg ? 1 : 0);
    const QString proposal =
        propose_export_file(store, window->session().file_path(), window->session().name(), last);
    const auto title = tr("Export Image");
    const QPointer<ImageWindow> asked(window);
    const QString chosen =
        file_dialogs::save_file(this, title, in_remembered_folder(store, proposal),
                                filters.join(QStringLiteral(";;")), &selected, false);
    if (chosen.isEmpty()) {
        return;
    }
    const ExportFile file = export_file_of(chosen, export_format_of_filter(selected));
    const auto replace = file_dialogs::confirm_save(this, title, file.path);
    if (!replace || !asked || active_image_window() != asked)
        return;
    const ImageSession::Shown shown = window->session().document_shown();
    const QSize size(static_cast<int>(shown.image->width()),
                     static_cast<int>(shown.image->height()));
    ExportDialog dialog(file.format, remembered_export_choices(store),
                        !window->view().document_display_stretch().transfers.empty(), size, this);
    if (learning_) {
        learning_->watch(dialog);
    }
    // An assistant may close the image while the dialog is open.
    if (dialog.exec() != QDialog::Accepted || asked.isNull() || active_image_window() != asked) {
        return;
    }
    remember_export_choices(store, dialog.choices());
    remember_export_file(store, file.path, file.format);
    auto options = export_options_of(file.format, dialog.choices(),
                                     window->view().document_display_stretch());
    options.replace_existing = *replace;
    window->session().export_image(this, file.path, options);
}

void MainWindow::export_active_image(const QString& file_path, ExportFormat format,
                                     const ExportChoices& choices) {
    ImageWindow* window = active_image_window();
    if (window == nullptr) {
        return;
    }
    window->session().export_image(
        this, file_path,
        export_options_of(format, choices, window->view().document_display_stretch()));
}

ImageWindow* MainWindow::active_image_window() const { return active_image_.data(); }

std::vector<ImageWindow*> MainWindow::image_windows() const {
    std::vector<ImageWindow*> windows;
    for (QMdiSubWindow* sub : workspace_->subWindowList(QMdiArea::CreationOrder)) {
        if (auto* window = qobject_cast<ImageWindow*>(sub->widget())) {
            windows.push_back(window);
        }
    }
    return windows;
}

std::vector<ProcessWindow*> MainWindow::process_windows() const {
    std::vector<ProcessWindow*> windows;
    for (QMdiSubWindow* sub : workspace_->subWindowList(QMdiArea::CreationOrder)) {
        if (auto* window = qobject_cast<ProcessWindow*>(sub->widget())) {
            windows.push_back(window);
        }
    }
    for (const QPointer<FloatingProcessWindow>& floating : floating_) {
        if (floating != nullptr && floating->process_window() != nullptr) {
            windows.push_back(floating->process_window());
        }
    }
    // In the order they were opened, wherever they are now.
    std::stable_sort(
        windows.begin(), windows.end(), [](const ProcessWindow* a, const ProcessWindow* b) {
            return a->property(opened_property).toInt() < b->property(opened_property).toInt();
        });
    return windows;
}

QMdiSubWindow* MainWindow::sub_window_of(const QWidget* widget) const {
    for (QMdiSubWindow* sub : workspace_->subWindowList()) {
        if (sub->widget() == widget) {
            return sub;
        }
    }
    return nullptr;
}

void MainWindow::activate(ImageWindow* window) {
    if (QMdiSubWindow* sub = sub_window_of(window)) {
        workspace_->setActiveSubWindow(sub);
    }
    set_active_image(window);
}

void MainWindow::step_image(int step) {
    // While the active image is compared, the compared images take turns.
    std::vector<ImageWindow*> candidates = comparison_->windows();
    if (candidates.size() < 2 || active_image_ == nullptr ||
        std::find(candidates.begin(), candidates.end(), active_image_.data()) == candidates.end()) {
        candidates = image_windows();
    }
    std::vector<ImageWindow*> windows;
    for (ImageWindow* window : candidates) {
        const QMdiSubWindow* sub = sub_window_of(window);
        if (window == active_image_ || (sub != nullptr && !sub->isMinimized())) {
            windows.push_back(window);
        }
    }
    const auto found = std::find(windows.begin(), windows.end(), active_image_.data());
    if (found == windows.end() || windows.size() < 2) {
        return;
    }
    const auto count = static_cast<std::ptrdiff_t>(windows.size());
    const std::ptrdiff_t next = ((found - windows.begin()) + step % count + count) % count;
    activate(windows[static_cast<std::size_t>(next)]);
}

void MainWindow::arrange_image_windows(WindowArrangement arrangement) {
    std::vector<ImageWindow*> images;
    std::vector<QMdiSubWindow*> windows;
    for (ImageWindow* window : image_windows()) {
        QMdiSubWindow* sub = sub_window_of(window);
        if (sub != nullptr && sub->mdiArea() == workspace_ && sub->isVisible() &&
            !sub->isMinimized()) {
            images.push_back(window);
            windows.push_back(sub);
        }
    }
    if (windows.empty()) {
        status_line_->showMessage(tr("No image window to arrange: every image is minimised or "
                                     "none is open."),
                                  8000);
        return;
    }
    arrange_windows(arrangement, windows);
    for (ImageWindow* window : images) {
        window->view().zoom_to_fit();
    }
}

std::vector<QMdiSubWindow*> MainWindow::tool_sub_windows() const {
    std::vector<QMdiSubWindow*> windows;
    const auto previews = workspace_previews();
    for (QMdiSubWindow* sub : workspace_->subWindowList(QMdiArea::CreationOrder)) {
        if (qobject_cast<ImageWindow*>(sub->widget()) == nullptr && !previews.contains(sub)) {
            windows.push_back(sub);
        }
    }
    return windows;
}

void MainWindow::close_all_images() {
    const std::vector<ImageWindow*> images = image_windows();
    std::vector<QPointer<QMdiSubWindow>> targets;
    for (auto* sub : workspace_previews()) {
        targets.emplace_back(sub);
    }
    for (ImageWindow* image : images) {
        targets.emplace_back(sub_window_of(image));
    }
    if (!confirm_discard(images, {}, [this] { close_all_images(); })) {
        return;
    }
    // Asked once, above, for all of them.
    const bool confirm = std::exchange(confirm_discard_, false);
    for (const QPointer<QMdiSubWindow>& target : targets) {
        if (target != nullptr) {
            target->close();
        }
    }
    confirm_discard_ = confirm;
}

std::vector<QWidget*> MainWindow::tool_windows() const {
    std::vector<QWidget*> windows;
    for (const QPointer<FloatingProcessWindow>& floating : floating_) {
        if (floating != nullptr && floating->contents() != nullptr) {
            windows.push_back(floating->contents());
        }
    }
    for (const QMdiSubWindow* sub : tool_sub_windows()) {
        if (sub->widget() != nullptr &&
            qobject_cast<FloatingProcessWindow*>(sub->widget()) == nullptr) {
            windows.push_back(sub->widget());
        }
    }
    return windows;
}

void MainWindow::close_all_process_windows() {
    // Asked once for all of them; a step on an image goes on without its window.
    if (!confirm_discard({}, tool_windows(), {})) {
        return;
    }
    // The frames first, floating or held by the workspace, then what the workspace still holds
    // of them: the minimised ones.
    for (const QPointer<FloatingProcessWindow>& floating : std::vector(floating_)) {
        if (floating != nullptr) {
            floating->close();
        }
    }
    std::vector<QPointer<QMdiSubWindow>> targets;
    for (QMdiSubWindow* sub : tool_sub_windows()) {
        targets.emplace_back(sub);
    }
    for (const QPointer<QMdiSubWindow>& target : targets) {
        if (target != nullptr) {
            target->close();
        }
    }
}

void MainWindow::close_image_window(ImageWindow* window) {
    if (QMdiSubWindow* sub = sub_window_of(window)) {
        sub->close();
    }
}

void MainWindow::sub_window_activated(QMdiSubWindow* sub) {
    // What File › Close and View › Minimise Process Window act on.
    update_actions();
    // Activating a minimised process window keeps the active image: it is what that window acts
    // on. So does activating a floating one, which deactivates the workspace (sub is null then).
    if (sub != nullptr) {
        if (auto* window = qobject_cast<ImageWindow*>(sub->widget())) {
            // An image activated after a maximised one takes its place, maximised.
            if (last_image_sub_ != nullptr && last_image_sub_ != sub &&
                last_image_sub_->isMaximized() && last_image_sub_->isVisible()) {
                last_image_sub_->showNormal();
                sub->showMaximized();
            }
            last_image_sub_ = sub;
            set_active_image(window);
        }
    }
}

void MainWindow::set_active_image(ImageWindow* window) {
    if (window == active_image_ && window != nullptr) {
        update_actions();
        return;
    }
    active_image_ = window;
    ImageSession* session = window != nullptr ? &window->session() : nullptr;
    if (session != nullptr) {
        // The active image keeps its composites first.
        render_cache_budget_->use(session);
    }
    for (ProcessWindow* process_window : process_windows()) {
        process_window->set_active_session(session);
    }
    update_actions();
    emit active_image_changed(window);
}

void MainWindow::update_link_channels_action(ImageWindow* window) {
    // The window's choice stays visible while it does nothing (a setting the current choices do
    // not use keeps its place and value, disabled): without the display stretch nothing is
    // stretched, and a grey image has one channel.
    if (link_channels_action_ == nullptr) {
        return;
    }
    const QSignalBlocker blocker(link_channels_action_);
    link_channels_action_->setChecked(window == nullptr || window->view().link_channels());
    const bool grey = window != nullptr && display_channel_count(*window->session().image()) != 3;
    link_channels_action_->setEnabled(window != nullptr && window->view().display_stretch() &&
                                      !grey);
    if (window == nullptr) {
        link_channels_action_->setStatusTip(tr("No image is open."));
    } else if (grey) {
        link_channels_action_->setStatusTip(
            tr("The image is grey: the display stretch has one channel to brighten."));
    } else if (!window->view().display_stretch()) {
        link_channels_action_->setStatusTip(
            tr("The display stretch of the image window is off; switch it on to choose how it "
               "brightens the colour channels."));
    } else {
        link_channels_action_->setStatusTip(
            tr("Checked, the display stretch brightens the colour channels together, which "
               "keeps the colour balance of the data; unchecked, each channel by itself, which "
               "shows the background of an image with a colour cast grey."));
    }
}

void MainWindow::update_actions() {
    ImageWindow* window = active_image_window();
    const bool has_image = window != nullptr;
    for (QAction* action : {save_action_, save_as_action_, export_action_, duplicate_action_,
                            duplicate_history_action_, rename_action_, zoom_in_action_,
                            zoom_out_action_, stretch_action_}) {
        action->setEnabled(has_image);
    }
    for (QAction* action : view_actions_) {
        action->setEnabled(has_image);
    }
    close_action_->setEnabled(workspace_->activeSubWindow() != nullptr ||
                              active_floating_window() != nullptr);
    // The tool window in front, floating or minimised.
    // (The View menu is made after the first call.)
    if (minimise_action_ != nullptr) {
        const QWidget* current = current_tool_window();
        minimise_action_->setEnabled(current != nullptr);
        minimise_action_->setText(current != nullptr && floating_window_of(current) == nullptr
                                      ? tr("Restore &Process Window")
                                      : tr("Mi&nimise Process Window"));
    }
    const QSignalBlocker blocker(stretch_action_);
    stretch_action_->setChecked(has_image && window->view().display_stretch());
    update_link_channels_action(window);

    // Undo and redo name the step they act on; without one they are disabled with a plain label.
    const ImageSession* session = has_image ? &window->session() : nullptr;
    const bool free = session != nullptr && !session->busy();
    const auto undo = free ? session->undo_description() : std::nullopt;
    const auto redo = free ? session->redo_description() : std::nullopt;
    // A '&' in a description would mark a shortcut letter.
    const auto quoted = [](QString text) {
        return text.replace(QLatin1Char('&'), QStringLiteral("&&"));
    };
    undo_action_->setText(undo ? tr("&Undo %1").arg(quoted(*undo)) : tr("&Undo"));
    undo_action_->setEnabled(undo.has_value());
    undo_action_->setStatusTip(free && !undo ? session->undo_limit_text() : QString());
    redo_action_->setText(redo ? tr("&Redo %1").arg(quoted(*redo)) : tr("&Redo"));
    redo_action_->setEnabled(redo.has_value());
    // The buttons of the strip say the step and the keys.
    const auto tip = [](const QAction& action) {
        QString text = action.text();
        text.replace(QStringLiteral("&&"), QString(QChar(0xE000)));
        text.remove(QLatin1Char('&'));
        text.replace(QChar(0xE000), QLatin1Char('&'));
        // As rich text with the step escaped: an expression in it may hold '<'.
        return QStringLiteral("<span>%1 (%2)</span>")
            .arg(text.toHtmlEscaped(),
                 action.shortcut().toString(QKeySequence::NativeText).toHtmlEscaped());
    };
    undo_action_->setToolTip(tip(*undo_action_));
    redo_action_->setToolTip(tip(*redo_action_));
    // Whether another open image fits the active one as a layer: any image's step may change
    // that, and so may opening and closing images.
    if (layers_ != nullptr) {
        layers_->actions().update_actions();
    }
    if (image_drops_ != nullptr) {
        image_drops_->update_actions();
    }
    if (comparison_ != nullptr) {
        comparison_->update_actions();
    }
}

void MainWindow::connect_minimised_selection() {
    // The rubber band of the process icons selects minimised windows too, whether the icons lie
    // behind the windows or in front of them; a click on the empty background or Escape there
    // clears their selection.
    const ProcessIconLayer& layer = icons_->layer();
    connect(&layer, &ProcessIconLayer::background_pressed, minimised_,
            [this](Qt::KeyboardModifiers modifiers) {
                minimised_->start_band((modifiers & Qt::ControlModifier) != 0);
            });
    connect(&layer, &ProcessIconLayer::rubber_band_changed, minimised_,
            &MinimisedWindows::select_in_band);
    connect(&layer, &ProcessIconLayer::selection_cleared, minimised_,
            &MinimisedWindows::clear_selection);
    // Closing the selected windows asks once about the unsaved changes of all of them.
    minimised_->set_closer([this](const std::vector<QMdiSubWindow*>& subs) {
        close_minimised({subs.begin(), subs.end()});
    });
    connect(minimised_, &MinimisedWindows::several_selected, this, [this](int count) {
        status_line_->showMessage(
            tr("%1 minimised windows are selected: the menu of any of them restores or closes "
               "them all.")
                .arg(count),
            8000);
    });
}

void MainWindow::close_minimised(const std::vector<QPointer<QMdiSubWindow>>& targets) {
    std::vector<ImageWindow*> images;
    std::vector<QWidget*> tools;
    for (const QPointer<QMdiSubWindow>& sub : targets) {
        if (sub == nullptr) {
            continue;
        }
        if (auto* image = qobject_cast<ImageWindow*>(sub->widget())) {
            images.push_back(image);
        } else if (sub->widget() != nullptr) {
            tools.push_back(sub->widget());
        }
    }
    if (!confirm_discard(images, tools, [this, targets] { close_minimised(targets); })) {
        return;
    }
    const bool confirm = std::exchange(confirm_discard_, false);
    for (const QPointer<QMdiSubWindow>& target : targets) {
        if (target != nullptr) {
            target->close();
        }
    }
    confirm_discard_ = confirm;
}

bool MainWindow::confirm_discard(const std::vector<ImageWindow*>& windows,
                                 const std::vector<QWidget*>& tools,
                                 std::function<void()> close_again) {
    // What runs and ends with the windows, as "Integration" or "m31: Curves".
    QStringList running;
    std::vector<QPointer<QWidget>> working;
    for (QWidget* tool : tools) {
        if (const auto* work = dynamic_cast<RunningWork*>(tool);
            work != nullptr && work->closing_ends_work()) {
            running << tool->windowTitle();
            working.emplace_back(tool);
        }
    }
    if (confirm_discard_) {
        QStringList changed;
        QStringList pictures;
        QPointer<ImageWindow> losing;
        for (ImageWindow* window : windows) {
            const ImageSession& session = window->session();
            if (session.closing_ends_step()) {
                running << tr("%1: %2").arg(session.name(), session.busy_text());
            }
            switch (session.closing_loss()) {
            case ImageSession::ClosingLoss::changes:
                changed << session.name();
                losing = window;
                break;
            case ImageSession::ClosingLoss::more_than_picture:
                if (window != saved_to_close_) {
                    pictures << session.name();
                    losing = window;
                }
                break;
            case ImageSession::ClosingLoss::nothing:
                break;
            }
        }
        QStringList parts;
        const QLatin1Char line('\n');
        if (!running.isEmpty()) {
            parts << tr("Closing cancels what is still running:\n%1").arg(running.join(line));
        }
        if (!changed.isEmpty()) {
            parts
                << tr("These images have changes that are not saved:\n%1").arg(changed.join(line));
        }
        if (!pictures.isEmpty()) {
            parts << tr("Of these images only the picture is saved, not the steps, layers and "
                        "other parts that a Starbench project keeps:\n%1")
                         .arg(pictures.join(line));
        }
        if (parts.isEmpty()) {
            return true;
        }
        parts << tr("Close anyway?");
        QMessageBox box(QMessageBox::Question,
                        running.isEmpty() ? tr("Unsaved Changes") : tr("Still Running"),
                        parts.join(QStringLiteral("\n\n")), QMessageBox::NoButton, this);
        box.setObjectName(QStringLiteral("confirm_closing"));
        // The default and the answer to Escape is the one that loses nothing.
        QAbstractButton* close = nullptr;
        QPushButton* keep = nullptr;
        const QAbstractButton* save = nullptr;
        // Where only the picture is saved, Save would write the picture again.
        const bool save_as = changed.isEmpty();
        if (running.isEmpty()) {
            if (changed.size() + pictures.size() == 1 && !losing->session().busy()) {
                save = save_as ? box.addButton(save_as_action_->text(), QMessageBox::AcceptRole)
                               : box.addButton(QMessageBox::Save);
            }
            close = box.addButton(QMessageBox::Discard);
            keep = box.addButton(QMessageBox::Cancel);
        } else {
            close = box.addButton(tr("Cancel and Close"), QMessageBox::AcceptRole);
            keep = box.addButton(tr("Keep Running"), QMessageBox::RejectRole);
        }
        box.setDefaultButton(keep);
        box.setEscapeButton(keep);
        box.exec();
        if (save != nullptr && box.clickedButton() == save) {
            save_image_file(
                losing, save_as, false, [this, losing, close_again = std::move(close_again)] {
                    // Not under a question or a dialog that was opened meanwhile.
                    if (losing == nullptr || QApplication::activeModalWidget() != nullptr) {
                        return;
                    }
                    saved_to_close_ = losing;
                    close_again();
                    saved_to_close_ = nullptr;
                });
            return false;
        }
        if (box.clickedButton() != close) {
            return false;
        }
    }
    // Now, so that no window asks again; a run may have ended and a window have gone meanwhile.
    for (const QPointer<QWidget>& tool : working) {
        if (tool != nullptr) {
            dynamic_cast<RunningWork&>(*tool).end_work();
        }
    }
    return true;
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == &icons_->layer() &&
        (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove ||
         event->type() == QEvent::Drop) &&
        image_drop_event(event)) {
        return true;
    }
    if (auto* sub = qobject_cast<QMdiSubWindow*>(watched);
        sub != nullptr && minimised_sub_event(*sub, event)) {
        return true;
    }
    if (event->type() == QEvent::Close) {
        if (auto* sub = qobject_cast<QMdiSubWindow*>(watched)) {
            // The window may go while the question is open.
            const QPointer<QMdiSubWindow> alive(sub);
            if (auto* window = qobject_cast<ImageWindow*>(sub->widget());
                window != nullptr && (!confirm_discard({window}, {}, [alive] {
                    if (alive != nullptr) {
                        alive->close();
                    }
                }) || alive == nullptr)) {
                event->ignore();
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

bool MainWindow::wait_for_writes() {
    const FileWrites& writes = FileWrites::of(*log_);
    if (writes.running() == 0) {
        return true;
    }
    QStringList problems;
    bool written = false;
    QMessageBox box(QMessageBox::Information, tr("Saving"),
                    tr("Starbench closes when these files are written:\n%1")
                        .arg(writes.files().join(QLatin1Char('\n'))),
                    QMessageBox::NoButton, this);
    box.setObjectName(QStringLiteral("waiting_for_writes"));
    box.addButton(tr("Keep Open"), QMessageBox::RejectRole);
    connect(&writes, &FileWrites::ended, &box, [&](const QString& problem) {
        if (!problem.isEmpty()) {
            problems << problem;
        }
        if (writes.running() == 0) {
            written = true;
            box.done(0);
        }
    });
    waiting_for_writes_ = true;
    box.exec();
    waiting_for_writes_ = false;
    if (!written) {
        ++kept_open_;
    }
    if (problems.isEmpty() || !confirm_discard_) {
        return written;
    }
    QMessageBox failed(QMessageBox::Warning, tr("File Not Written"),
                       problems.join(QLatin1Char('\n')), QMessageBox::Close, this);
    failed.setObjectName(QStringLiteral("write_failed"));
    failed.setInformativeText(tr("Starbench stays open."));
    failed.exec();
    return false;
}

void MainWindow::closeEvent(QCloseEvent* event) {
    // First, so that what follows knows what is saved.
    if (!wait_for_writes()) {
        event->ignore();
        return;
    }
    if (catalogue_downloader_->running()) {
        // Asked before the images; the download stops only once the program closes.
        QMessageBox box(this);
        box.setObjectName(QStringLiteral("catalogue_download_running"));
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(tr("Stop the Download?"));
        box.setText(tr("The star catalogue is being downloaded. Stop the download and quit? "
                       "What has arrived stays stored, and Resume in Edit > Settings > Star "
                       "Catalogue > Download asks only for the rest."));
        QPushButton* stop = box.addButton(tr("Stop and Quit"), QMessageBox::AcceptRole);
        stop->setObjectName(QStringLiteral("catalogue_download_stop_and_quit"));
        QPushButton* keep = box.addButton(tr("Keep Running"), QMessageBox::RejectRole);
        keep->setObjectName(QStringLiteral("catalogue_download_keep_running"));
        box.setDefaultButton(keep);
        box.exec();
        if (box.clickedButton() != stop) {
            event->ignore();
            return;
        }
    }
    // Once the image is saved, unless the user chose Keep Open meanwhile.
    const auto close_again = [this, kept_open = kept_open_] {
        if (kept_open == kept_open_) {
            close();
        }
    };
    if (!confirm_workspace_icons() ||
        !confirm_discard(image_windows(), tool_windows(), close_again)) {
        event->ignore();
        return;
    }
    // A run may have begun while the question was open.
    for (QWidget* tool : tool_windows()) {
        if (auto* work = dynamic_cast<RunningWork*>(tool)) {
            work->end_work();
        }
    }
    catalogue_downloader_->stop();
    // Closing the windows ends their sessions, which cancels their work. The tool windows, held
    // by the workspace or floating, close with the program, first, and keep where they are.
    confirm_discard_ = false;
    for (const QPointer<FloatingProcessWindow>& floating : std::vector(floating_)) {
        if (floating != nullptr) {
            floating->close();
        }
    }
    workspace_->closeAllSubWindows();
    // Where the panels are, for the next start; those hidden while the window is minimised are
    // shown.
    show_panels_hidden_with_window();
    arrangement_->store();
    event->accept();
}

void MainWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    if (event->type() != QEvent::WindowStateChange) {
        return;
    }
    // The floating tool windows go with the main window while it is minimised, also where the
    // system does not hide the tool windows of a minimised window, and come back with it.
    if (isMinimized()) {
        // Those the workspace holds go with it anyway.
        for (const QPointer<FloatingProcessWindow>& floating : floating_) {
            if (floating != nullptr && floating->isVisible() && !floating->held()) {
                floating->hide();
                hidden_with_window_.push_back(floating);
            }
        }
    } else {
        for (const QPointer<FloatingProcessWindow>& floating : hidden_with_window_) {
            if (floating != nullptr) {
                floating->show();
            }
        }
        hidden_with_window_.clear();
    }
    // So do the floating panels.
    if (isMinimized()) {
        for (QDockWidget* dock : findChildren<QDockWidget*>()) {
            if (dock->isFloating() && dock->isVisible()) {
                dock->hide();
                panels_hidden_with_window_.emplace_back(dock);
            }
        }
    } else {
        show_panels_hidden_with_window();
    }
}

void MainWindow::show_panels_hidden_with_window() {
    for (const QPointer<QDockWidget>& dock : panels_hidden_with_window_) {
        if (dock != nullptr) {
            dock->show();
        }
    }
    panels_hidden_with_window_.clear();
}

bool MainWindow::restore_arrangement() { return arrangement_->restore(); }

void MainWindow::open_tutorial() {
    LearningPanel::choose(*this, learning_, [this](Lesson lesson) {
        if (!learning_) {
            learning_ = new LearningPanel(*this);
            connect(learning_, &LearningPanel::example_requested, this, [this](bool challenge) {
                // The simulation can always be regenerated. Only subsequent edits are unsaved.
                auto* session = new ImageSession(QString(), learning_->practice_image(challenge),
                                                 devices_->pool(), pool_, *log_);
                session->set_name(unique_image_name(tr("Simulated nebula")), false);
                const QPoint corner = new_window_corner(*workspace_, opened_count_++);
                auto* image = add_image_window(session, QRect(corner, QSize(320, 240)));
                image->open_whole(corner);
                // First initialise the normal view, then apply lesson-specific display settings.
                emit image_opened(image);
                learning_->follow(image, challenge);
            });
        }
        learning_->open(lesson);
    });
}

void MainWindow::add_panels() {
    history_ = new HistoryPanel(this);
    layers_ = new LayersPanel(this);
    histogram_ = new HistogramPanel(settings_.store(), this);
    icon_panel_ = new ProcessIconPanel(*icons_, this);
    arrangement_ = new PanelArrangement(*this, settings_.store());
    // Each panel in a dock widget with its header as the title bar; the dock widget shows the
    // panel folded when the panel says it is.
    const auto dock = [this](auto* panel, const QString& title, const QString& name,
                             QSize unfolded) {
        using Panel = std::remove_pointer_t<decltype(panel)>;
        auto* made = new PanelDock(title, name, *panel, *panel->header(),
                                   {[panel] { return panel->expanded(); },
                                    [panel](bool expanded) { panel->set_expanded(expanded); }},
                                   unfolded, *this);
        connect(panel, &Panel::expanded_changed, made, &PanelDock::update_fold);
        return made;
    };
    // The default sizes: the width of the side columns and how the right one is shared, and
    // the height of the console.
    const QSize tools_size(ToolPanelMeasures::default_width, 700);
    const QSize history_size(240, 200);
    const QSize layers_size(240, 380);
    const QSize histogram_size(240, 170);
    const QSize console_size(600, 110);
    const QSize icons_size = icon_panel_->sizeHint();
    PanelDock* tools =
        dock(tool_panel_, tr("Processes"), QStringLiteral("tool_panel_dock"), tools_size);
    PanelDock* history =
        dock(history_, tr("History"), QStringLiteral("history_dock"), history_size);
    PanelDock* layers = dock(layers_, tr("Layers"), QStringLiteral("layers_dock"), layers_size);
    PanelDock* histogram =
        dock(histogram_, tr("Histogram"), QStringLiteral("histogram_dock"), histogram_size);
    PanelDock* console =
        dock(console_, tr("Console"), QStringLiteral("console_dock"), console_size);
    PanelDock* icons =
        dock(icon_panel_, tr("Process Icons"), QStringLiteral("process_icon_dock"), icons_size);
    tools->strip().setToolTip(tr("Shows the tool panel with the list of processes."));
    history->strip().setToolTip(tr("Shows the history of the active image."));
    layers->strip().setToolTip(tr("Shows the layers of the active image."));
    histogram->strip().setToolTip(tr("Shows the histogram of the active image."));
    console->strip().setToolTip(tr("Shows the messages."));
    icons->strip().setToolTip(tr("Shows the process icons of the workspace as a list."));
    arrangement_->add(*tools, Qt::LeftDockWidgetArea, tools_size);
    // The icons are on the workspace already: their list is for those who ask for it.
    arrangement_->add(*icons, Qt::LeftDockWidgetArea, icons_size, tools, true);
    // The layers above the history; an arrangement stored with the history above keeps it, since
    // the stored arrangement says where each panel is.
    arrangement_->add(*layers, Qt::RightDockWidgetArea, layers_size);
    arrangement_->add(*history, Qt::RightDockWidgetArea, history_size, layers);
    // The histogram below the history; an arrangement stored before there was one gets it there.
    arrangement_->add(*histogram, Qt::RightDockWidgetArea, histogram_size, history);
    arrangement_->add(*console, Qt::BottomDockWidgetArea, console_size);
    connect(this, &MainWindow::active_image_changed, history_, [this](ImageWindow* window) {
        history_->set_session(window != nullptr ? &window->session() : nullptr);
        layers_->set_session(window != nullptr ? &window->session() : nullptr);
        histogram_->set_session(window != nullptr ? &window->session() : nullptr);
    });
    connect(icon_panel_, &ProcessIconPanel::explanation_changed, this,
            [this](const QString& text) { status_line_->set_explanation(icon_panel_, text); });
    // New Layer from Another Image lists the other open images; MainWindow::update_actions keeps
    // its state with them as they open, change and close.
    layers_->actions().set_open_images([this] { return image_windows(); });
    layers_->actions().set_first_parameters(
        [this](const Process& process) { return parameter_memory_.settings(process); });
    // What dropping an image's name tab on a layer would do, while it is dragged over the list.
    connect(layers_, &LayersPanel::drop_text_changed, this, [this](const QString& text) {
        if (text.isEmpty()) {
            status_line_->clearMessage();
        } else {
            status_line_->showMessage(text);
        }
    });
    connect(&layers_->actions(), &LayerActions::new_image_requested, this,
            [this](ImageSession* session, LayerId layer) {
                for (ImageWindow* window : image_windows()) {
                    if (&window->session() == session) {
                        new_image_from_layer(window, layer);
                        return;
                    }
                }
            });
    connect(&layers_->actions(), &LayerActions::adjustment_window_requested, this,
            [this](ImageSession* session, LayerId layer) {
                if (session != nullptr) {
                    open_adjustment_window(*session, layer);
                }
            });
    connect(
        &layers_->actions(), &LayerActions::message, this,
        [this](const QString& text, bool /*problem*/) { status_line_->showMessage(text, 8000); });
    // A step opened again: a process window with the step's settings, with the folded sections
    // unfolded that hold a setting other than its default.
    connect(history_, &HistoryPanel::snapshot_requested, this,
            [this](std::size_t index, std::vector<HistoryStep> steps) {
                auto* source = history_->session();
                if (!source || index >= source->document().archive().snapshots.size())
                    return;
                const auto name = to_qstring(source->document().archive().snapshots[index].name);
                source->open_snapshot(
                    index, [this, name, steps = std::move(steps)](ImageSession* session) mutable {
                        session->set_name(unique_image_name(name), false);
                        const QPoint corner = new_window_corner(*workspace_, opened_count_++);
                        auto* image = add_image_window(session, QRect(corner, QSize(320, 240)));
                        image->open_whole(corner);
                        if (!steps.empty())
                            session->recompute_steps(history_, std::move(steps));
                        emit image_opened(image);
                    });
            });
    connect(history_, &HistoryPanel::keep_step_requested, this,
            [this](const Process& process, const ParameterSet& parameters, ModelKept kept) {
                ProcessIcon icon{&process, parameters, QString(), std::nullopt};
                icon.model = kept;
                const ProcessIcons::Id id = icons_->add_icon(std::move(icon));
                status_line_->showMessage(
                    tr("Kept the step as the process icon \"%1\" on the workspace.")
                        .arg(icons_->icons().find(id)->icon.name),
                    5000);
            });
    connect(history_, &HistoryPanel::open_step_requested, this,
            [this](const Process& process, const ParameterSet& parameters, ModelKept kept) {
                ProcessWindow* window = open_process_window(process);
                window->form().set_parameters(parameters);
                window->form().unfold_changed_sections();
                window->set_kept_model(kept);
            });
}

} // namespace starbench::app
