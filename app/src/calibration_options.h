// SPDX-License-Identifier: GPL-3.0-or-later

// What the calibration window (calibration_window.h) sets up, without its widgets: the
// declaration of its options, from which a ParameterForm makes their sections, how they become
// the engine's CalibrationOptions and CalibrationOutput (starbench/calibration.h), the checks
// that keep a run from starting, the texts of a report, and the setup as the window keeps it in
// the program's settings.
//
// The options are declared in the units the window shows: the trimmed share of the flat and the
// share the automatic pedestal may leave below 0 in per cent, pedestals in data numbers (DN) of
// 16 bits as the engine takes them. The keyword of the input pedestal and the suffix of the
// results are texts, which the window shows in fields of its own next to their options.

#pragma once

#include <starbench/calibration.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <QSettings>
#include <QString>
#include <QStringList>

#include <limits>
#include <map>
#include <optional>
#include <set>

namespace starbench::app::calibration {

/// The options of the calibration window, in the sections Dark, Flat, Pedestals, Output,
/// Overscan, Checks, Cosmetic Correction and Defects, their titles in the user's language; Flat
/// and Pedestals start folded, as do the last four, and the window shows Defects only while
/// settings of an earlier version switch it on. Existing results (the identifier "overwrite",
/// kept from when it was a switch) says what becomes of a light whose result exists: Skip, by
/// default, Replace or Fail. Its credits are those of the cosmetic correction
/// (starbench/cosmetic_correction.h), which the window shows.
[[nodiscard]] const ProcessDeclaration& options_declaration();

/// The files a run subtracts, divides by or corrects with. The defect list is a text file that
/// only the cosmetic correction reads.
enum class Master { bias, dark, flat, flat_dark, defect_map, defect_list };

/// The masters of a run, as paths; empty for none.
struct Masters {
    QString bias;
    QString dark;
    QString flat;
    QString flat_dark;
    QString defect_map;
    QString defect_list;

    [[nodiscard]] QString& operator[](Master master);
    [[nodiscard]] const QString& operator[](Master master) const;

    friend bool operator==(const Masters&, const Masters&) = default;
};

/// What a master is, in words: "master bias", "master dark", "master flat", "master flat-dark",
/// "defect map", "defect list".
[[nodiscard]] QString master_name(Master master);

/// Everything the window holds: the lights, the masters, the options (by identifier, as text in
/// the form of ParameterSet::to_text), the keyword of the input pedestal, the suffix and the
/// output folder.
struct Setup {
    QStringList lights;
    Masters masters;
    std::map<QString, QString> options;
    QString keyword = QStringLiteral("PEDESTAL");
    QString suffix = QStringLiteral("_calibrated");
    QString output_folder;

    friend bool operator==(const Setup&, const Setup&) = default;
};

/// Writes the options, the keyword and the suffix of the setup to the store under
/// "calibration/" (options, input_pedestal_keyword, suffix), and reads them back into a setup
/// without lights, masters or output folder, which are not kept; reading a store without them
/// gives the defaults.
void store_setup(QSettings& store, const Setup& setup);
[[nodiscard]] Setup stored_setup(QSettings& store);

/// The engine's options from the window's: the parameters of options_declaration, the masters
/// and the keyword. With Cosmetic correction on, the defect map, the defect list and (with From
/// the master dark) the master dark are its sources, and the options of the section Defects are
/// not used.
[[nodiscard]] CalibrationOptions engine_options(const ParameterSet& parameters,
                                                const Masters& masters, const QString& keyword);
/// Where and how the results are written.
[[nodiscard]] CalibrationOutput engine_output(const ParameterSet& parameters,
                                              const QString& output_folder, const QString& suffix);

/// What keeps a run from starting, in sentences for the user: no lights, no output folder, no
/// master or defect correction, a suffix or keyword that cannot be used, options that need a
/// master that is not given (the rules of CalibrationMasters). Empty when it can start.
/// dark_header says whether the master dark's header holds the bias, where it says so; Contains
/// the bias at Automatic follows it, else, without a master bias, takes the dark as holding it.
/// The masters in open_images are open images (open_image_input.h): given without a path, and
/// not checked as files.
[[nodiscard]] QStringList problems(const ParameterSet& parameters, const Setup& setup,
                                   std::optional<bool> dark_header = std::nullopt,
                                   const std::set<Master>& open_images = {},
                                   bool write_files = true);

/// The status of a frame in words: "calibrated", "failed", "skipped", "not started".
[[nodiscard]] QString status_text(CalibratedFrame::Status status);
/// The status as the MCP tool names it: "calibrated", "failed", "skipped", "not_started".
[[nodiscard]] QString status_identifier(CalibratedFrame::Status status);
/// A pedestal in data numbers, such as "100 DN" or "12.5 DN".
[[nodiscard]] QString pedestal_text(double data_numbers);
/// The factor of the dark, such as "× 0.500", with its standard error where it is finite, such
/// as "× 0.722 ± 0.0013"; "none" without a master dark (NaN).
[[nodiscard]] QString dark_scale_text(double scale,
                                      double error = std::numeric_limits<double>::quiet_NaN());
/// dark_scale_text of a frame's calibration, with the standard error of an optimised factor.
[[nodiscard]] QString dark_scale_text(const starbench::FrameCalibration& calibration);
/// The noise of the channels in units of the samples, such as "0.00213" or "0.00213, 0.00190,
/// 0.00201"; empty without a measurement.
[[nodiscard]] QString noise_text(const std::vector<double>& noise);
/// The normalisation of the flat in words, such as "per CFA colour".
[[nodiscard]] QString normalisation_text(FlatNormalisation normalisation);
/// The report as text: the masters' warnings and the defects of the cosmetic correction's
/// sources, then a line per frame with its status, result, dark factor, pedestals, noise and the
/// samples repaired, and its failure and warnings below it.
[[nodiscard]] QString report_text(const CalibrationReport& report);

/// What the series of the cosmetic correction found, as a sentence.
[[nodiscard]] QString series_text(const SeriesDefectReport& series);

} // namespace starbench::app::calibration
