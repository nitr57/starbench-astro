// SPDX-License-Identifier: GPL-3.0-or-later

#include "command_icons.h"

#include "calibration_options.h"
#include "cosmetic_correction_window.h"
#include "debayer_window.h"
#include "display_stretch_window.h"
#include "drizzle_run.h"
#include "file_io.h"
#include "integration_run.h"
#include "local_normalisation_run.h"
#include "plate_solve_window.h"
#include "process_catalogue.h"
#include "star_alignment_run.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <array>

namespace starbench::app {

namespace {

/// The longest path of a master that is read.
constexpr qsizetype max_path_length = process_icon_max_path_length;

// The fields of the windows, keyed as the windows name their fields, labelled in the windows'
// words. The defaults are those of a new window (calibration::Setup, StarAlignmentWindow,
// IntegrationWindow, DrizzleWindow).
/// The longest name of an open image that is read.
constexpr qsizetype max_image_name_length = 255;

constexpr std::array<IconField, 13> calibration_fields{{
    {"input_pedestal_keyword", QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Keyword"),
     "PEDESTAL", 68, false},
    {"suffix", QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Suffix"), "_calibrated", 255,
     false},
    {"master_bias", QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Master bias"), "",
     max_path_length, true},
    {"master_dark", QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Master dark"), "",
     max_path_length, true},
    {"master_flat", QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Master flat"), "",
     max_path_length, true},
    {"master_flat_dark", QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Master flat-dark"),
     "", max_path_length, true},
    {"defect_map", QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Defect map"), "",
     max_path_length, true},
    {"defect_list", QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Defect list"), "",
     max_path_length, true},
    // An open image chosen as a master, by its name, looked up again when the icon is opened.
    {"defect_map_image",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Defect map, open image"), "",
     max_image_name_length, false, true},
    {"master_bias_image",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Master bias, open image"), "",
     max_image_name_length, false, true},
    {"master_dark_image",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Master dark, open image"), "",
     max_image_name_length, false, true},
    {"master_flat_image",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Master flat, open image"), "",
     max_image_name_length, false, true},
    {"master_flat_dark_image",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Master flat-dark, open image"), "",
     max_image_name_length, false, true},
}};

// The source files of Cosmetic Correction are kept as the masters of Calibration are.
constexpr std::array<IconField, 6> cosmetic_correction_fields{{
    {"master_dark_image",
     QT_TRANSLATE_NOOP("starbench::app::CosmeticCorrectionWindow", "Master dark, open image"), "",
     max_image_name_length, false, true},
    {"defect_map_image",
     QT_TRANSLATE_NOOP("starbench::app::CosmeticCorrectionWindow", "Defect map, open image"), "",
     max_image_name_length, false, true},
    {"suffix", QT_TRANSLATE_NOOP("starbench::app::CosmeticCorrectionWindow", "Suffix"), "_cc", 255,
     false},
    {"master_dark", QT_TRANSLATE_NOOP("starbench::app::CosmeticCorrectionWindow", "Master dark"),
     "", max_path_length, true},
    {"defect_map", QT_TRANSLATE_NOOP("starbench::app::CosmeticCorrectionWindow", "Defect map"), "",
     max_path_length, true},
    {"defect_list", QT_TRANSLATE_NOOP("starbench::app::CosmeticCorrectionWindow", "Defect list"),
     "", max_path_length, true},
}};

constexpr std::array<IconField, 1> debayer_fields{{
    {"suffix", QT_TRANSLATE_NOOP("starbench::app::DebayerWindow", "Suffix"), "_debayered", 255,
     false},
}};

constexpr std::array<IconField, 1> star_alignment_fields{{
    {"suffix", QT_TRANSLATE_NOOP("starbench::app::StarAlignmentWindow", "Suffix"), "_registered",
     255, false},
}};

constexpr std::array<IconField, 1> integration_fields{{
    {"weight_keyword", QT_TRANSLATE_NOOP("starbench::app::IntegrationWindow", "Keyword"), "", 8,
     false},
}};

constexpr std::array<IconField, 3> local_normalisation_fields{{
    {"reference_file",
     QT_TRANSLATE_NOOP("starbench::app::LocalNormalisationWindow", "Reference file"), "",
     max_path_length, true},
    {"reference_image",
     QT_TRANSLATE_NOOP("starbench::app::LocalNormalisationWindow", "Reference, open image"), "",
     max_image_name_length, false, true},
    {"normalised_suffix", QT_TRANSLATE_NOOP("starbench::app::LocalNormalisationWindow", "Suffix"),
     "_n", 64, false},
}};

constexpr std::array<IconField, 1> drizzle_fields{{
    {"weight_keyword", QT_TRANSLATE_NOOP("starbench::app::DrizzleWindow", "Keyword"), "", 8, false},
}};

// The centre of Plate Solve as the user typed it, kept only when it is not what the image gave
// (PlateSolveWindow::icon); empty, the centre comes from the image the icon is applied to.
constexpr std::array<IconField, 2> plate_solve_fields{{
    {"right_ascension", QT_TRANSLATE_NOOP("starbench::app::PlateSolveWindow", "Right ascension"),
     "", plate_solve_max_centre_length, false},
    {"declination", QT_TRANSLATE_NOOP("starbench::app::PlateSolveWindow", "Declination"), "",
     plate_solve_max_centre_length, false},
}};

// The files the windows work on: their lists and their single paths, keyed as the windows name
// their fields, labelled in the windows' words.
constexpr std::array<IconList, 1> calibration_lists{{
    {"lights", QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Lights"), false, false, true},
}};
constexpr std::array<IconPath, 1> calibration_paths{{
    {"output_folder", QT_TRANSLATE_NOOP("starbench::app::CalibrationWindow", "Output folder"),
     IconPathKind::output},
}};

constexpr std::array<IconList, 1> cosmetic_correction_lists{{
    {"frames", QT_TRANSLATE_NOOP("starbench::app::CosmeticCorrectionWindow", "Frames"), false, false, true},
}};
constexpr std::array<IconPath, 1> cosmetic_correction_paths{{
    {"output_folder",
     QT_TRANSLATE_NOOP("starbench::app::CosmeticCorrectionWindow", "Output folder"),
     IconPathKind::output},
}};

constexpr std::array<IconList, 1> debayer_lists{{
    {"frames", QT_TRANSLATE_NOOP("starbench::app::DebayerWindow", "Frames"), false, false, true},
}};
constexpr std::array<IconPath, 1> debayer_paths{{
    {"output_folder", QT_TRANSLATE_NOOP("starbench::app::DebayerWindow", "Output folder"),
     IconPathKind::output},
}};

// The frame marked is the reference when the option Reference says Marked frame.
constexpr std::array<IconList, 1> star_alignment_lists{{
    {"frames", QT_TRANSLATE_NOOP("starbench::app::StarAlignmentWindow", "Frames"), true, true,
     true},
}};
constexpr std::array<IconPath, 1> star_alignment_paths{{
    {"output_folder", QT_TRANSLATE_NOOP("starbench::app::StarAlignmentWindow", "Output folder"),
     IconPathKind::output},
}};

// The reference of Local Normalisation is a field, not a mark of the list.
constexpr std::array<IconList, 1> local_normalisation_lists{{
    {"frames", QT_TRANSLATE_NOOP("starbench::app::LocalNormalisationWindow", "Frames"), true, false, true},
}};
constexpr std::array<IconPath, 1> local_normalisation_paths{{
    {"output_folder",
     QT_TRANSLATE_NOOP("starbench::app::LocalNormalisationWindow", "Output folder"),
     IconPathKind::output},
}};

constexpr std::array<IconList, 1> integration_lists{{
    {"frames", QT_TRANSLATE_NOOP("starbench::app::IntegrationWindow", "Frames"), true, true, true},
}};
constexpr std::array<IconPath, 2> integration_paths{{
    {"output_folder", QT_TRANSLATE_NOOP("starbench::app::FrameWorkspace", "Output folder"),
     IconPathKind::output},
    {"local_normalisation_folder",
     QT_TRANSLATE_NOOP("starbench::app::IntegrationWindow", "Data folder"), IconPathKind::folder},
}};

// The frames of Drizzle come from its record; the list keeps which of them are used.
constexpr std::array<IconList, 1> drizzle_lists{{
    {"frames", QT_TRANSLATE_NOOP("starbench::app::DrizzleWindow", "Frames"), true},
}};
constexpr std::array<IconPath, 3> drizzle_paths{{
    {"record", QT_TRANSLATE_NOOP("starbench::app::DrizzleWindow", "Registration record"),
     IconPathKind::file},
    {"weight_map_file", QT_TRANSLATE_NOOP("starbench::app::DrizzleWindow", "Weight-map file"),
     IconPathKind::output},
    {"output_file", QT_TRANSLATE_NOOP("starbench::app::DrizzleWindow", "Output file"),
     IconPathKind::output},
}};

// In the order of the work, as in the group Preprocessing, then Plate Solve, then Display
// Stretch, whose icon sets the display stretch of the image it is dropped on.
const std::array<IconCommand, 9> commands{{
    {"calibration", &calibration::options_declaration, calibration_fields, calibration_lists,
     calibration_paths},
    {"cosmetic_correction", &cosmetic_correction_declaration, cosmetic_correction_fields,
     cosmetic_correction_lists, cosmetic_correction_paths},
    {"debayer", &debayer_declaration, debayer_fields, debayer_lists, debayer_paths},
    {"star_alignment", &star_alignment_declaration, star_alignment_fields, star_alignment_lists,
     star_alignment_paths},
    {"local_normalisation", &local_normalisation_declaration, local_normalisation_fields,
     local_normalisation_lists, local_normalisation_paths},
    {"integration", &integration_declaration, integration_fields, integration_lists,
     integration_paths},
    {"drizzle_integration", &drizzle_declaration, drizzle_fields, drizzle_lists, drizzle_paths},
    // Plate Solve works on the image the icon is applied to, never kept; it has no files.
    {"plate_solve",
     &plate_solve_declaration,
     plate_solve_fields,
     {},
     {},
     true,
     &plate_solve_image_note},
    {"display_stretch",
     &display_stretch_declaration,
     {},
     {},
     {},
     true,
     &display_stretch_image_note},
}};

} // namespace

QString IconCommand::label() const {
    const CatalogueCommand* command = find_command(identifier);
    return command != nullptr ? CatalogueEntry(*command).label() : to_qstring(declaration().label);
}

QString IconCommand::field_label(const IconField& field) const {
    const CatalogueCommand* command = find_command(identifier);
    return command != nullptr ? QCoreApplication::translate(command->context, field.label)
                              : QString::fromUtf8(field.label);
}

QString IconCommand::label_of(const char* label) const {
    const CatalogueCommand* command = find_command(identifier);
    return command != nullptr ? QCoreApplication::translate(command->context, label)
                              : QString::fromUtf8(label);
}

namespace {

/// The entry of the span with the key, or null.
template <typename Entry>
const Entry* find_key(std::span<const Entry> entries, const QString& key) {
    const auto found = std::find_if(entries.begin(), entries.end(), [&](const Entry& entry) {
        return QLatin1String(entry.key) == key;
    });
    return found == entries.end() ? nullptr : &*found;
}

} // namespace

const IconField* IconCommand::find_field(const QString& key) const { return find_key(fields, key); }

const IconList* IconCommand::find_list(const QString& key) const { return find_key(lists, key); }

const IconPath* IconCommand::find_path(const QString& key) const { return find_key(paths, key); }

std::optional<std::vector<IconListFile>> present_list_files(const ProcessIcon& icon,
                                                            const char* key, IconMissing& missing) {
    const auto found = icon.lists.find(QString::fromLatin1(key));
    if (icon.command == nullptr || found == icon.lists.end()) {
        return std::nullopt;
    }
    const IconList* list = icon.command->find_list(found->first);
    const QString label = list != nullptr ? icon.command->label_of(list->label) : found->first;
    std::vector<IconListFile> present;
    for (const IconListFile& file : found->second) {
        if ((file.image && list != nullptr && list->images) || QFileInfo(file.path).isFile()) {
            present.push_back(file);
        } else {
            missing.left_out << QCoreApplication::translate("starbench::app::ProcessIcon", "%1: %2")
                                    .arg(label, QDir::toNativeSeparators(file.path));
        }
    }
    return present;
}

std::optional<QString> icon_path(const ProcessIcon& icon, const char* key, IconMissing& missing) {
    const auto found = icon.paths.find(QString::fromLatin1(key));
    if (icon.command == nullptr || found == icon.paths.end()) {
        return std::nullopt;
    }
    const IconPath* path = icon.command->find_path(found->first);
    const QString text = found->second.trimmed();
    if (path != nullptr && !text.isEmpty()) {
        const QFileInfo info(QDir::fromNativeSeparators(text));
        const bool there = (path->kind == IconPathKind::file && info.isFile()) ||
                           (path->kind == IconPathKind::folder && info.isDir()) ||
                           path->kind == IconPathKind::output;
        if (!there) {
            missing.fields << QCoreApplication::translate("starbench::app::ProcessIcon", "%1: %2")
                                  .arg(icon.command->label_of(path->label),
                                       QDir::toNativeSeparators(text));
        }
    }
    return found->second;
}

std::span<const IconCommand> icon_commands() { return commands; }

const IconCommand* find_icon_command(std::string_view identifier) {
    const auto found =
        std::find_if(commands.begin(), commands.end(),
                     [&](const IconCommand& command) { return command.identifier == identifier; });
    return found == commands.end() ? nullptr : &*found;
}

} // namespace starbench::app
