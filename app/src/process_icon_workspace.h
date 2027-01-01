// SPDX-License-Identifier: GPL-3.0-or-later

// The process icons of the main window: the icons (ProcessIcons), their layer on the workspace
// (ProcessIconLayer), and what the user does with them: opening an icon as a process window,
// applying icons to an image, loading an icon's parameters into a process window, the context
// menu, and saving and loading files of icons. An icon of a process without parameters
// (applies_at_once, direct_processes.h) has no window to open: a double-click applies it to the
// active image, and its context menu offers Apply only.
//
// Applying icons. Icons are applied to an image through its session (ImageSession::apply), one
// after the other, each as a step of the image's history, on the device of the Device menu;
// nothing here computes anything. A run stops at the first icon that fails, is cancelled or is
// refused (the image is busy, or the parameters fail the process's check), and says which
// icon of how many it was, why, and which icons were applied before it; those steps stay in the
// history, where Edit › Undo takes them back.
//
// Drops. The image windows and the process windows, floating or minimised on the workspace,
// accept drops: icons dropped on
// an image window are applied to its image, in the order in which they were dragged; one icon
// dropped on a process window of the same process loads its parameters into the window, and one
// of the other process of a shared window (process_catalogue.h, WindowMethod) first changes the
// window's method (MainWindow::switch_method), as an icon applied to an image does in an open
// window of the shared window that runs nothing when no window of its own process is open; a
// process dragged from the tool panel onto an image window opens its window fixed on that
// image, or, without parameters, is applied to that image at once.
//
// Icons of commands (command_icons.h: Calibration, Cosmetic Correction, Debayer, Star Alignment,
// Local Normalisation, Integration, Drizzle Integration, Plate Solve, Display Stretch). Opening one
// opens the one window of its command (MainWindow::open_command_window), which takes all of the
// icon's settings; an open window whose settings differ says so in the status line, as a process
// window that takes an icon's settings does, a window that runs refuses, and files the icon names
// that are not there are reported. Dropped on the window of its command, it loads its settings
// there. The commands before Plate Solve in this list work on files: applying their icons to an
// image, in any way, is refused with a message before anything runs. An icon of Plate Solve is
// applied as a process icon is, in every way and among other icons: the image is solved in the
// window of Plate Solve (PlateSolveCommand::apply_icon), whose Cancel stops it, and the run goes on
// when the solution is written or stops with the window's message when there is none.

#pragma once

#include "process_icons.h"

#include <starbench/process.h>

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <vector>

class QAction;
class QMdiArea;
class QMdiSubWindow;
class QMenu;
class QMimeData;

namespace starbench::app {

class FloatingProcessWindow;
class ImageSession;
class MainWindow;
class ProcessIconLayer;
class ProcessWindow;
class Settings;

class ProcessIconWorkspace : public QObject {
    Q_OBJECT

  public:
    /// The icons of the main window, on its workspace.
    ProcessIconWorkspace(MainWindow& window, QMdiArea& workspace);
    ~ProcessIconWorkspace() override;

    ProcessIconWorkspace(const ProcessIconWorkspace&) = delete;
    ProcessIconWorkspace& operator=(const ProcessIconWorkspace&) = delete;
    ProcessIconWorkspace(ProcessIconWorkspace&&) = delete;
    ProcessIconWorkspace& operator=(ProcessIconWorkspace&&) = delete;

    [[nodiscard]] ProcessIcons& icons() const noexcept { return *icons_; }
    [[nodiscard]] ProcessIconLayer& layer() const;

    /// Keeps the icons in the file from now on (ProcessIcons::set_store_file): the icons kept
    /// there are added, and what could not be read is written to the console.
    void use_store_file(const QString& path);

    /// Adds an icon of the process with the parameters, named name (the process's label if it
    /// is empty; a number is added if another icon has that name), in a free place, selected.
    ProcessIcons::Id add_icon(const Process& process, const ParameterSet& parameters,
                              const QString& name = {});
    /// The same for an icon with the choices of a window (its position is not used).
    ProcessIcons::Id add_icon(ProcessIcon icon);
    /// Keeps the parameters of the process window as an icon, and says so in the status bar.
    ProcessIcons::Id keep(const ProcessWindow& window);
    /// Keeps the icon of a window (a process window's or a command's) as add_icon does, and
    /// says so in the status bar.
    ProcessIcons::Id keep(ProcessIcon icon);

    /// What a double-click on the icon does: opens its window (open_window), or applies it to the
    /// active image at once if its process has no parameters to show in one.
    void activate(ProcessIcons::Id id);
    /// Opens the window of the icon: a process window with its process and parameters, or the
    /// window of its command with its settings (open_command). Returns the window, or null.
    QWidget* open_window(ProcessIcons::Id id);
    /// Opens a process window with the icon's process and parameters; null for an icon of a
    /// command, whose window it opens all the same.
    ProcessWindow* open(ProcessIcons::Id id);
    /// Opens the window of the command of the icon and loads the icon's settings into it; says
    /// in the status line when they replaced other settings, and reports a window that runs and
    /// files that are not there. Returns the window, or null.
    QWidget* open_command(const ProcessIcon& icon);
    /// Sets the parameters into the window's form, unfolding the folded sections that hold a
    /// parameter other than its default.
    static void load_into(ProcessWindow& window, const ParameterSet& parameters);
    /// The same with the icon's parameters, and its choices into the window's boxes.
    static void load_into(ProcessWindow& window, const ProcessIcon& icon);
    /// The icon's choices into the window's boxes alone, and the active layer as the target.
    static void load_choices(ProcessWindow& window, const ProcessIcon& icon);

    /// Applies the icons to the session's image, one after the other, each as a step. Returns
    /// false if the first could not start (it then says why, as a failure does). Icons of
    /// commands that work on files are refused, and so the whole run, before anything runs.
    bool apply(ImageSession& session, std::vector<ProcessIcon> icons);
    /// Applies the icons with these identifiers, in reading order, to the active image.
    bool apply_to_active(const std::vector<ProcessIcons::Id>& ids);
    /// Whether a run of icons is going on, on any image.
    [[nodiscard]] bool running() const;

    /// Whether data dragged over a window would be taken by its contents (an image window, a
    /// process window or the window of a command, floating or minimised).
    [[nodiscard]] static bool accepts(const QWidget* contents, const QMimeData& data);
    /// Handles data dropped on a window with these contents; returns whether it was taken.
    bool drop(QWidget* contents, const QMimeData& data);
    /// Takes drops on a process window floating above the main window (floating_process_window.h).
    void watch_floating(FloatingProcessWindow& window);

    /// The context menu for the icons (in this order), or for the background if ids is empty.
    /// rename_icon starts renaming an icon where the menu was opened: on the workspace if it is
    /// not given. The caller owns the menu.
    [[nodiscard]] QMenu* context_menu(const std::vector<ProcessIcons::Id>& ids,
                                      std::function<void(ProcessIcons::Id)> rename_icon = {});

    /// Asks for a file and saves the icons to it: the selected ones, or all if none is selected
    /// or all is set. Before a file of a newer format version is replaced it asks once more,
    /// with another name as a way out.
    void save_with_dialog(bool all);
    /// Asks for files of icons and loads them.
    void load_with_dialog();
    /// Loads the files of icons, adding their icons selected, and reports what could not be
    /// read in the console and in a message.
    void load_files(const QStringList& paths);

    /// The last message about icons for the user (a run, loading or saving), for tests.
    [[nodiscard]] const QString& last_message() const noexcept { return last_message_; }

    // The actions of the menus.
    [[nodiscard]] QAction* load_action() const noexcept { return load_action_; }
    [[nodiscard]] QAction* save_action() const noexcept { return save_action_; }
    [[nodiscard]] QAction* arrange_action() const noexcept { return arrange_action_; }
    [[nodiscard]] QAction* in_front_action() const noexcept { return in_front_action_; }

  signals:
    /// A run of icons ended: success, and the message about it.
    void run_finished(bool success, const QString& message);
    /// The empty background of the workspace was double-clicked.
    void background_double_clicked();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    class Run;

    void watch(QWidget* window);
    /// The process window an icon of a run runs through on the session's image: an open window
    /// of its process that runs nothing (floating again and raised if it was minimised), else a
    /// new one; with the icon's settings, fixed on that image.
    ProcessWindow* window_for(const ProcessIcon& icon, ImageSession& session);
    void show_context_menu(QPoint global, const std::vector<ProcessIcons::Id>& ids);
    void run_ended(Run* run, bool success, const QString& message);
    void report(const QString& message, bool problem);
    /// Loads the icon of a command into the window of its command; reports a refusal and missing
    /// files, and with replacing, settings that differed. Returns whether it was loaded.
    bool load_command(QWidget& contents, const ProcessIcon& icon, bool replacing);
    [[nodiscard]] QString unique_name(const QString& name) const;

    MainWindow& window_;
    QMdiArea& workspace_;
    ProcessIcons* icons_;
    QPointer<ProcessIconLayer> layer_;
    std::vector<QPointer<Run>> runs_;
    QString last_message_;

    QAction* load_action_;
    QAction* save_action_;
    QAction* arrange_action_;
    QAction* in_front_action_;
};

/// Keeps the icons of the workspace in store_file between runs while the settings ask for it
/// (Settings::keep_process_icons): reads the file now if they do (use_store_file), and follows
/// the setting from now on. Switched on while the program runs, the icons on the workspace then
/// are kept: they replace those the file held, written soon if there are any, at the first
/// change if there are none, and the file is not read into the workspace, but copied before its
/// contents are replaced (ProcessIcons::keep_in_store_file). Switched off, the file is no
/// longer written and stays as it is.
void keep_icons_as_set(ProcessIconWorkspace& workspace, Settings& settings,
                       const QString& store_file);

} // namespace starbench::app
