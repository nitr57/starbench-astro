// SPDX-License-Identifier: GPL-3.0-or-later

// What the tool panel and the Process menu list: the processes of the engine in groups along the
// path from the frames of a night to a finished photo, the commands (catalogue_commands) among
// them, the search over them, and the entries used last.
//
// The groups come from one table in process_catalogue.cpp that names processes and commands by
// identifier. Every process of the engine that the table does not name is listed under "Other",
// so a new process of the engine appears without a change here; identifiers in the table that are
// neither a process given nor a command given are skipped.
//
// An entry is a process or a command. A command is not a process of the engine: the commands on
// channels (Combine Channels, Split Channels, Extract Luminance) read or make whole images
// instead of changing one, and opening one does what its entry in File › Channels does
// (channel_commands.h); Plate Solve changes the header keywords, not the pixels, and opens its
// window (plate_solve.h); Calibration, Cosmetic Correction, Debayer, Star Alignment, Local
// Normalisation, Integration and Drizzle Integration work on frame files, not on an image, and open
// their windows (calibration_window.h, cosmetic_correction_window.h, debayer_window.h,
// star_alignment_window.h, local_normalisation_window.h, integration_window.h, drizzle_window.h);
// Statistics, Line Profile, Star Measurement, Aberration Inspector and Field Illumination measure
// an image and change nothing in it (statistics_window.h, line_profile_window.h,
// star_measurement_window.h, aberration_inspector_window.h, field_illumination_window.h); Frame
// Review looks through frame files and opens its one window (frame_review_window.h), empty with a
// list of its own the first time, as it was left afterwards; it keeps no settings as an icon,
// since its choices are views kept in the program's settings and its frames are files; Display
// Stretch changes how an image window shows the image, not the image, and opens its window
// (display_stretch_window.h). A command
// cannot be applied again from the history or reached through the MCP tools or Python as a process;
// only the windows of Calibration, Cosmetic Correction, Debayer, Star Alignment, Local
// Normalisation, Integration, Drizzle Integration, Plate Solve and Display Stretch keep their
// settings as icons of commands (command_icons.h).
//
// Every row can be dragged: into the favourites, and where a drop does something. A process
// dropped on the workspace becomes a process icon with its defaults, and so does a command that
// keeps its settings as icons; a process dropped on an image opens for that image, and a command
// that acts on the active image (CatalogueCommand::on_image) is opened with that image made the
// active one.
//
// The user's favourites, the entries used last and those hidden from the tool panel are kept in
// the program's settings by identifier, so that they survive a restart and a change of language. A
// process that shares the window of another (WindowMethod) is listed, kept and found as that one's
// entry.

#pragma once

#include <starbench/process.h>

#include <QString>
#include <QStringList>

#include <span>
#include <string_view>
#include <vector>

class QSettings;

namespace starbench::app {

/// The MIME name of a process or a command dragged from the tool panel: its identifier as UTF-8
/// text.
inline constexpr const char* process_mime_type = "application/x-starbench-process";

/// A command of the program listed among the processes. Its identifier is never that of a
/// process of the engine; it keys its symbol and its place among the entries used last.
struct CatalogueCommand {
    std::string_view identifier;
    /// The label and the one-line summary, untranslated; CatalogueEntry gives them translated
    /// in the context.
    const char* label;
    const char* summary;
    const char* context;
    /// Whether the command acts on the active image (Plate Solve, the measuring windows, Split
    /// Channels, Extract Luminance): its row can be dropped on an image.
    bool on_image = false;
    /// Words the search finds the command by besides its label, identifier and summary, separated
    /// by spaces, untranslated (null for none): another name of the same tool, which the label
    /// does not show ("blink" for Frame Review).
    const char* search_words = nullptr;
};

/// Every command, in the order of their table: those on frame files, those on channels, Plate
/// Solve, those that measure an image, and Display Stretch.
[[nodiscard]] std::span<const CatalogueCommand> catalogue_commands();
/// The command with the identifier, or null.
[[nodiscard]] const CatalogueCommand* find_command(std::string_view identifier);

/// One entry of the list: a process of the engine or a command; empty for none.
class CatalogueEntry {
  public:
    CatalogueEntry() = default;
    // Implicit, so that a process is passed where an entry is asked for.
    CatalogueEntry(const Process& process) : process_(&process) {}
    CatalogueEntry(const CatalogueCommand& command) : command_(&command) {}

    [[nodiscard]] explicit operator bool() const noexcept {
        return process_ != nullptr || command_ != nullptr;
    }
    /// The process, or null for a command: only a process is dragged out of the list as a
    /// process icon, and only a process opens a process window.
    [[nodiscard]] const Process* process() const noexcept { return process_; }
    /// The command, or null for a process.
    [[nodiscard]] const CatalogueCommand* command() const noexcept { return command_; }

    /// The identifier of the process or the command (empty for none).
    [[nodiscard]] std::string_view identifier() const;
    /// The label and the one-line summary, translated.
    [[nodiscard]] QString label() const;
    [[nodiscard]] QString summary() const;
    /// The words the search also finds the entry by, as given and translated (empty for none);
    /// for a process whose window serves others, their names and identifiers and the names of
    /// the window's methods, as given and translated.
    [[nodiscard]] QString search_words() const;

    friend bool operator==(const CatalogueEntry&, const CatalogueEntry&) = default;

  private:
    const Process* process_ = nullptr;
    const CatalogueCommand* command_ = nullptr;
};

/// The process of the engine or the command with the identifier; empty if there is neither.
[[nodiscard]] CatalogueEntry find_entry(std::string_view identifier);

/// Whether the process or command belongs to the Stretch group.
[[nodiscard]] bool is_stretch_tool(std::string_view identifier) noexcept;

/// One method of a process window that serves more than one process of the engine: Gradient
/// Removal's window offers Polynomial and Flexible surface, the choice Model of the process
/// gradient_removal, and By reference, the process reference_gradient_removal. The engine, the
/// command line, Python and the MCP tools keep the processes apart; only the program shows them
/// in one window, listed once, under the name of the first method's process. Each method's
/// process keeps its own form, help, credits and icons; a window of either process shows the
/// method choice at the top (process_window.h), and a choice of a method of the other process
/// opens that process's window in the place of this one (MainWindow::switch_method).
struct WindowMethod {
    /// The identifier of the method's process.
    std::string_view process;
    /// The choice of the process that the method sets, and the option it sets it to; empty for
    /// a method that is the whole process.
    std::string_view parameter;
    std::string_view option;
    /// The label, untranslated, in the context "starbench::app::ProcessWindow".
    const char* label;
};

/// The methods of the window that serves the process, in the order of the window's choice; empty
/// for a process with a window of its own.
[[nodiscard]] std::span<const WindowMethod> window_methods(std::string_view process);
/// The process whose name the window that serves the process bears, and under which the window
/// is listed and keeps its place: the first method's process, or the process itself.
[[nodiscard]] std::string_view window_process(std::string_view process);
/// The method of the process's window that the parameters of the process stand for (the first of
/// its process whose option they choose, else the first of its process); 0 for a process without
/// methods.
[[nodiscard]] std::size_t method_of(const Process& process, const ParameterSet& parameters);
/// The parameters that the processes of one window share in meaning, which a change of method
/// carries over: the choice Result (corrected image, background model, correction layer).
[[nodiscard]] std::span<const std::string_view> shared_window_parameters();
/// The entry under which the entry is listed: the process whose window serves it (the entry of
/// Gradient Removal for Gradient Removal by Reference), otherwise the entry itself.
[[nodiscard]] CatalogueEntry listed_entry(const CatalogueEntry& entry);

/// One group of the list.
struct CatalogueGroup {
    /// The title, translated.
    QString title;
    std::vector<CatalogueEntry> entries;
    /// The title untranslated: what the tool panel keeps a folded group by.
    QString key;
};

/// The processes and commands in the groups of the table, in the table's order, then the bridges
/// to external tools under "External Tools", the processes of the user's scripts under "Scripts"
/// (script_processes.h), then the other processes under "Other" in the order of the list. Groups
/// without an entry are left out, so that the processes alone (commands empty) give the groups of a
/// list of processes only. A process served by the window of another process given too is not
/// listed itself (WindowMethod).
[[nodiscard]] std::vector<CatalogueGroup>
catalogue_groups(std::span<const Process* const> processes,
                 std::span<const CatalogueCommand> commands);

/// The processes the program lists: those of the engine, then those of the user's scripts as last
/// loaded (starbench/scripts.h).
[[nodiscard]] std::vector<const Process*> listed_processes();

/// The title of the group of processes the table does not name.
[[nodiscard]] QString other_group_title();

/// Whether the entry matches the search text: every word of it is found, ignoring case, in the
/// label, the identifier (also with spaces for underscores), the summary or the search words. An
/// empty text matches every entry.
[[nodiscard]] bool entry_matches(const CatalogueEntry& entry, const QString& search);

/// The groups with only the entries that match the search; groups left empty are dropped.
[[nodiscard]] std::vector<CatalogueGroup> filter_groups(const std::vector<CatalogueGroup>& groups,
                                                        const QString& search);

/// The entries used last, most recent first, kept in the program's settings by identifier.
class RecentProcesses {
  public:
    /// How many are listed.
    static constexpr int limit = 5;
    /// How many are kept, so that as many are listed when favourites are left out of them.
    static constexpr int kept = 20;

    explicit RecentProcesses(QSettings& store);

    /// The entries, most recent first, at most limit of them, without those of left_out;
    /// identifiers of neither a process of the engine nor a command are skipped.
    [[nodiscard]] std::vector<CatalogueEntry>
    entries(const std::vector<CatalogueEntry>& left_out = {}) const;
    /// Puts the entry first.
    void note(const CatalogueEntry& entry);
    void clear();

  private:
    /// Every entry kept, most recent first.
    [[nodiscard]] std::vector<CatalogueEntry> all() const;

    QSettings& store_;
};

/// The entries the user chose as favourites, in the user's order, kept in the program's settings
/// by identifier. Each is there once. An identifier that is unknown now, such as that of a script
/// that is not loaded, stays kept in its place among the others.
class FavouriteProcesses {
  public:
    explicit FavouriteProcesses(QSettings& store);

    /// The favourites in their order; identifiers of neither a process of the engine nor a
    /// command are skipped.
    [[nodiscard]] std::vector<CatalogueEntry> entries() const;
    [[nodiscard]] bool contains(const CatalogueEntry& entry) const;
    /// Adds the entry at the place (at the end for a place out of range); an entry that is a
    /// favourite already moves there. The place counts the other favourites without those of
    /// uncounted and without the unknown ones, of which the entry passes no more than it has to.
    void add(const CatalogueEntry& entry, int place = -1,
             const std::vector<CatalogueEntry>& uncounted = {});
    void remove(const CatalogueEntry& entry);

  private:
    QSettings& store_;
};

/// The entries the user hid from the tool panel (tool_panel_settings.h), kept in the program's
/// settings by identifier. An entry is shown unless it is hidden, so that a new process of the
/// engine appears; an identifier that is unknown now, such as that of a script that is not
/// loaded, stays kept.
class HiddenProcesses {
  public:
    explicit HiddenProcesses(QSettings& store);

    /// The hidden entries; identifiers of neither a process nor a command are skipped.
    [[nodiscard]] std::vector<CatalogueEntry> entries() const;
    [[nodiscard]] bool contains(const CatalogueEntry& entry) const;
    /// Hides the entry, or shows it again.
    void set_hidden(const CatalogueEntry& entry, bool hidden);

  private:
    QSettings& store_;
};

} // namespace starbench::app
