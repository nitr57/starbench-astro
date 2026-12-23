// SPDX-License-Identifier: GPL-3.0-or-later

// The commands of the process catalogue (process_catalogue.h) whose settings a process icon can
// keep, although they are no processes of the engine: Calibration, Cosmetic Correction, Debayer,
// Star Alignment, Local Normalisation, Integration and Drizzle Integration, which work on frame
// lists, and Plate Solve and Display Stretch, which work on an image in a window of their own.
//
// An icon of such a command (ProcessIcon with a command, process_icon_file.h) holds the
// command's identifier, its options as a set of the parameters of the declaration its window
// shows them from (calibration::options_declaration, cosmetic_correction_declaration,
// debayer_declaration, star_alignment_declaration, local_normalisation_declaration,
// integration_declaration, drizzle_declaration, plate_solve_declaration,
// display_stretch_declaration), written in the icon file in the same text
// form the window keeps them in the program's settings (ParameterSet::to_text,
// preprocessing::add_option_texts), and the window's settings that are no parameters as fields:
// texts by key, each with its default and longest length. The masters of Calibration are fields,
// and so are the source files of Cosmetic Correction and the reference file of Local
// Normalisation. A field that names a file is marked so: a file that is not there is reported
// when the icon is opened, and stays in its field.
//
// The files a window works on are kept too, as the window holds them: its lists of files (the
// lights, the frames), each file with what the user set for it (whether it is used, the one
// marked as the reference), in their order, and its single paths (the output folder or file,
// the registration record of Drizzle, the folder of the local normalisation data of
// Integration). Unlike a field, a list or a path is held only where the window had it: opening
// an icon without one (written before icons held them, or kept from an empty window) leaves the
// window's as it is. A file of a list that is not there is reported and left out, as Add Files
// leaves it out, since these lists mark no file as not there; only Drizzle's list, which comes
// from its record, keeps it, marked as the window marks a frame of a record that is not found.
// Star Alignment also keeps open frames by name, resolved again when the icon opens.
// What a window measures of its files (headers, the outcomes of a run) is not kept: it reads them
// again as for files added. What Plate Solve reads from the image it solves is not frozen in an
// icon: its centre fields are empty unless the user gave another centre, and its scale is "from
// the image" unless the user gave another one; the image itself is the one the icon is applied
// to, never kept.
//
// Such an icon opens the one window of its command with its settings. An icon of a command that
// works on files is never applied to an image; one of Plate Solve (applies_to_image) is applied
// to an image by solving it with the icon's settings in the window of Plate Solve
// (PlateSolveCommand::apply_icon). Neither becomes a step of an engine process nor an
// adjustment layer. Another command with a window of its own joins with a row in the table of
// command_icons.cpp (a declaration of its options and its fields) and a window that is a
// CommandIconWindow.

#pragma once

#include "process_icon_file.h"

#include <starbench/process_declaration.h>

#include <QString>
#include <QStringList>

#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace starbench::app {

class ProcessIconHandle;

/// A setting of a command's window that is no parameter: a text under a key.
struct IconField {
    /// The key in the icon file; in the windows that work on frame files also the object name of
    /// the window's field.
    const char* key;
    /// The label, untranslated, in the context of the command's window (IconCommand::field_label).
    const char* label;
    /// The text of a new window.
    const char* standard;
    /// The longest text that is read.
    qsizetype max_length;
    /// Whether the text names a file.
    bool file = false;
    /// Whether the text names an open image that the window takes in the place of a file
    /// (open_image_input.h): that of the field whose key is this one's without "_image"; empty
    /// while a file is chosen. The window has no field of its own for it.
    bool image = false;
};

/// A list of files a command's window works on (ProcessIcon::lists).
struct IconList {
    /// The key in the icon file.
    const char* key;
    /// The label, untranslated, in the context of the command's window (IconCommand::label_of).
    const char* label;
    /// Whether each file of the list has a check box that says whether it is used.
    bool used = false;
    /// Whether one file of the list can be marked (as the reference).
    bool marked = false;
    /// Whether an entry may name an open image instead of a file.
    bool images = false;
};

/// What a single path a command's window works on names (ProcessIcon::paths).
enum class IconPathKind {
    /// A file it reads: one that is not there is reported when the icon is opened.
    file,
    /// A folder it reads: likewise.
    folder,
    /// Where it writes its results, a folder or a file: made by the run, never reported.
    output,
};

/// A single path a command's window works on, such as its output folder (ProcessIcon::paths).
struct IconPath {
    /// The key in the icon file; also the object name of the window's field.
    const char* key;
    /// The label, untranslated, in the context of the command's window (IconCommand::label_of).
    const char* label;
    IconPathKind kind;
};

/// A command whose settings a process icon can keep.
struct IconCommand {
    /// The identifier of the command in the process catalogue.
    std::string_view identifier;
    /// The declaration of its options.
    const ProcessDeclaration& (*declaration)();
    /// The settings of its window that are no parameters.
    std::span<const IconField> fields;
    /// The lists of files its window works on, and its single paths.
    std::span<const IconList> lists = {};
    std::span<const IconPath> paths = {};
    /// Whether an icon of the command is applied to an image (Plate Solve, Display Stretch); one of
    /// a command that works on files only opens its window.
    bool applies_to_image = false;
    /// For a command applied to an image: what an icon takes from the image it is applied to, in
    /// a sentence for its tooltip (empty for nothing); null for none.
    QString (*image_note)(const ProcessIcon& icon) = nullptr;

    /// The command's label in the process catalogue, translated ("Calibration").
    [[nodiscard]] QString label() const;
    /// The label of the field, translated as the window shows it ("Master dark").
    [[nodiscard]] QString field_label(const IconField& field) const;
    /// The label of a list or a path, translated as the window shows it ("Lights").
    [[nodiscard]] QString label_of(const char* label) const;
    /// The field, the list or the path with the key, or null.
    [[nodiscard]] const IconField* find_field(const QString& key) const;
    [[nodiscard]] const IconList* find_list(const QString& key) const;
    [[nodiscard]] const IconPath* find_path(const QString& key) const;
};

/// The files an icon names that were not there when it was opened (CommandIconWindow::load_icon),
/// one "<label>: <path>" each.
struct IconMissing {
    /// Those of fields, such as a master: they stay in their fields.
    QStringList fields;
    /// Those of lists that the window keeps only files that are there in: left out.
    QStringList left_out;
    /// Those of lists that the window marks as not there (Drizzle's frames): they stay, marked.
    QStringList marked;

    [[nodiscard]] bool empty() const {
        return fields.isEmpty() && left_out.isEmpty() && marked.isEmpty();
    }
};

/// The files of the icon's list with the key that are there, in their order; those that are not
/// are named in missing.left_out. None if the icon holds no such list: the window's stays.
[[nodiscard]] std::optional<std::vector<IconListFile>>
present_list_files(const ProcessIcon& icon, const char* key, IconMissing& missing);
/// The icon's path with the key; none if the icon holds none: the window's stays. A file or a
/// folder that is not there is named in missing.fields; it stays in its field.
[[nodiscard]] std::optional<QString> icon_path(const ProcessIcon& icon, const char* key,
                                               IconMissing& missing);

/// Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation, Integration,
/// Drizzle Integration, Plate Solve and Display Stretch.
[[nodiscard]] std::span<const IconCommand> icon_commands();
/// The command with the identifier whose settings an icon can keep, or null.
[[nodiscard]] const IconCommand* find_icon_command(std::string_view identifier);

/// The window of a command that keeps its settings as icons: its button Keep as Icon (a
/// ProcessIconHandle), the icon of its settings, and taking an icon's settings.
class CommandIconWindow {
  public:
    CommandIconWindow() = default;
    virtual ~CommandIconWindow() = default;
    CommandIconWindow(const CommandIconWindow&) = delete;
    CommandIconWindow& operator=(const CommandIconWindow&) = delete;
    CommandIconWindow(CommandIconWindow&&) = delete;
    CommandIconWindow& operator=(CommandIconWindow&&) = delete;

    /// The command of the window.
    [[nodiscard]] virtual const IconCommand& icon_command() const = 0;
    /// An icon of the command with the settings as the window has them now, named after it.
    [[nodiscard]] virtual ProcessIcon icon() const = 0;
    /// Takes every setting of the icon (of the window's command): its options and fields, and
    /// the lists and paths of files the icon holds; those it does not hold stay as the window
    /// has them. While a run goes on nothing is taken: returns false. Files the icon names that
    /// are not there are named in missing.
    virtual bool load_icon(const ProcessIcon& icon, IconMissing& missing) = 0;
    /// The button Keep as Icon.
    [[nodiscard]] virtual ProcessIconHandle* keep_button() const = 0;
};

} // namespace starbench::app
