// SPDX-License-Identifier: GPL-3.0-or-later

// Process icons as data, and the file format in which they are kept, shared and dragged.
//
// A process icon is a process with a full set of its parameters, a name the user gives it and a
// place on the workspace. The file format (docs/formats/process-icon.md) is JSON text: a format
// tag and version, the version of the program that wrote it, and per icon the process
// identifier, each reusable parameter by identifier with its value in the engine's text form
// (ParameterSet::to_text, read back with ParameterSet::set_from_text), the name and the
// position. Each icon of a process is a ProcessStep of starbench/process_sequence.h with a name
// and a position: the parameters are the step's, written as text.
//
// An icon can also keep the settings of a command of the process catalogue that is no process,
// such as Calibration (command_icons.h): instead of the process it names the command, its
// parameters are the options of the command's window, and the window's other settings are
// fields; the files the window works on are lists of paths, each file with what the user set for
// it (used, marked), and single paths such as the output folder. Such an icon is no ProcessStep;
// only one of Plate Solve is applied to an image, by the command itself.
//
// Reading validates everything through the engine and never runs a process. An icon whose
// process or command or one of whose parameters or fields this version does not know, or whose
// value the engine refuses, is left out with a sentence that names it; the other icons are read.

#pragma once

#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>

#include <QByteArray>
#include <QPoint>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace starbench::app {

/// What becomes of the part a process takes out (image_session.h).
enum class RemovedPart;

struct IconCommand;

/// A file of a list of a command's window (IconCommand::lists) as an icon keeps it: its path as
/// the window holds it, and what the user set for it in the list.
struct IconListFile {
    QString path;
    /// Whether it is used (the check box of its row); true in a list without check boxes.
    bool used = true;
    /// Whether it is the one file marked in its list (the reference); false in a list without
    /// a mark.
    bool marked = false;
    /// With image set, path is the name of an open image.
    bool image = false;

    friend bool operator==(const IconListFile&, const IconListFile&) = default;
};

/// A process, or a command of the process catalogue (command_icons.h), with its parameters, a
/// name and, once it is on the workspace, a position.
struct ProcessIcon {
    /// A process of the engine's process list; null for an icon of a command.
    const Process* process = nullptr;
    /// A full set of the process's parameters, or of the options of the command.
    ParameterSet parameters;
    /// The name the user gave it; never empty once the icon is on the workspace.
    QString name;
    /// The top left corner on the workspace, in pixels; none where a file gives none.
    std::optional<QPoint> position;
    /// The choices of the process window that are no parameters: what becomes of the part the
    /// process takes out (image_session.h; for processes that take one out), and how the
    /// selection a process makes combines with the image's (for processes that make one).
    RemovedPart removed{};
    SelectionCombination combination = SelectionCombination::replace;
    /// What becomes of the model the process fits (for processes that fit one, the background
    /// of Gradient Removal): not kept, as a separate image, or as a layer that corrects.
    ModelKept model = ModelKept::none;
    /// For a process that makes a selection: whether the window's Result makes a mask image (a
    /// new window's choice, and with_defaults') rather than the selection, which is what an icon
    /// of a file without the choice does, as it did when it was written.
    bool mask_image = false;
    /// The command whose settings the icon keeps; null for an icon of a process. Exactly one of
    /// process and command is set.
    const IconCommand* command = nullptr;
    /// For a command: the settings of its window that are no parameters, every field of the
    /// command (IconCommand::fields) by key.
    std::map<QString, QString> fields{};
    /// For a command: the lists of files its window works on (IconCommand::lists) by key, each
    /// in the window's order, and the single paths it works on (IconCommand::paths), such as the
    /// output folder, by key. Unlike the fields, an icon holds only those the window had: an
    /// icon without a list or a path (written before icons held them, or kept from a window
    /// whose list or field was empty) leaves the window's as it is when it is opened.
    std::map<QString, std::vector<IconListFile>> lists{};
    std::map<QString, QString> paths{};
    QString destination{};

    /// An icon of the process with its default parameters and the choices of a new process
    /// window (mask_image, removed), named after the process.
    [[nodiscard]] static ProcessIcon with_defaults(const Process& process);
    /// An icon of the command with the settings of a new window, named after the command.
    [[nodiscard]] static ProcessIcon with_defaults(const IconCommand& command);

    /// The identifier of the process or the command.
    [[nodiscard]] std::string_view identifier() const;
    /// The label of the process or the command, as the process catalogue shows it.
    [[nodiscard]] QString label() const;

    /// The icon of a process as a step of a process sequence (the name as its label). Only for
    /// an icon of a process.
    [[nodiscard]] ProcessStep step() const;
};

/// The format tag, the version written, and what the reader accepts.
inline constexpr const char* process_icon_format_tag = "starbench-process-icons";
inline constexpr int process_icon_format_major = 1;
inline constexpr int process_icon_format_minor = 6;
/// The file name extension, without the dot, and the MIME name (also used for drag and drop).
inline constexpr const char* process_icon_extension = "sbicons";
inline constexpr const char* process_icon_mime_type = "application/x-starbench-process-icons+json";

/// Limits of the reader. Files and values beyond them are refused with a sentence.
inline constexpr qsizetype process_icon_max_file_bytes = 4 * 1024 * 1024;
inline constexpr std::size_t process_icon_max_icons = 1000;
inline constexpr qsizetype process_icon_max_name_length = 200;
/// A value is at most as long as the longest text a process takes (the edits of Image Header).
inline constexpr qsizetype process_icon_max_value_length = 32000;
inline constexpr int process_icon_max_coordinate = 100000;
/// A path of a file or folder of a command's window, and the files of one of its lists.
inline constexpr qsizetype process_icon_max_path_length = 4096;
inline constexpr qsizetype process_icon_max_list_files = 10000;

/// The file text of the icons in order, omitting image-specific settled text such as strokes.
[[nodiscard]] QByteArray write_process_icons(std::span<const ProcessIcon> icons);

/// The file text of the icons, if read_process_icons would read it whole and take every icon.
struct ProcessIconText {
    /// write_process_icons of the icons; empty when refusal says why not.
    QByteArray text;
    /// Why the text is not written: too many icons, an icon beyond a limit of the reader (named
    /// by its number and name, with the limit), or a text larger than a file may be (with the
    /// icon that takes the most of it); empty otherwise.
    QString refusal;
};

/// The file text of the icons, held to the limits of the reader: the writer of files and of the
/// payload of a drag uses it, so that whatever it writes reads back whole.
[[nodiscard]] ProcessIconText write_process_icons_within_limits(std::span<const ProcessIcon> icons);

/// What reading a file of icons gave.
struct ProcessIconReading {
    /// The icons that could be read, in the order of the file.
    std::vector<ProcessIcon> icons;
    /// One sentence for each icon that was left out or read with a change (a position that
    /// was not valid), naming the icon by its number and name.
    QStringList problems;
    /// Why the file as a whole was refused (not a file of process icons, a newer major
    /// version, beyond the limits); empty if it was read. No icon is read then.
    QString error;
    /// The program version the file names, as it is written there; may be empty.
    QString program_version;
    /// The format version of the file where it is newer than the one written here; empty
    /// otherwise. If the file was read all the same, what this version does not know of it was
    /// passed over (newer_icon_file_text says so to the user).
    QString newer_version;
};

/// Reads icons from the file text. Processes are looked up with resolver (find_process if it is
/// empty). Never throws; never runs a process.
[[nodiscard]] ProcessIconReading read_process_icons(const QByteArray& text,
                                                    const ProcessResolver& resolver = {});

/// That the file read has a newer format version (ProcessIconReading::newer_version), and what
/// saving over it would lose.
[[nodiscard]] QString newer_icon_file_text(const QString& version);

/// The parameters of the set that differ from the process's defaults, one line each in words
/// generated from the declaration, such as "Midtone: 0.25 instead of 0.5", in the order of the
/// declaration; point lists as their number of points with the points, texts in quotation marks,
/// both shortened to a line. Empty if every parameter has its default.
[[nodiscard]] QStringList parameter_differences(const ParameterSet& parameters);

/// The text of an icon's tooltip and explanation: its name, its process, the parameters that
/// differ from the defaults (or that none does), and the problem that keeps it from being
/// applied, if Process::check finds one. For a command, its fields that differ from a new
/// window's are listed with the parameters, a file by its path, then its lists of files by their
/// number of files and its paths, and then that it works on files, or what it takes from the
/// image it is applied to (IconCommand::image_note).
[[nodiscard]] QString process_icon_description(const ProcessIcon& icon);

/// The same in one line, for the status bar: "<name>: <process> with <differences>"; a file
/// of a command by its name.
[[nodiscard]] QString process_icon_summary(const ProcessIcon& icon);

/// The name as an icon keeps it: line breaks and other control characters become spaces,
/// spaces at the ends are removed, and it is cut to process_icon_max_name_length characters.
[[nodiscard]] QString clean_icon_name(const QString& name);

} // namespace starbench::app
