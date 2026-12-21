// SPDX-License-Identifier: GPL-3.0-or-later

#include "calibration_options.h"

#include "file_io.h"
#include "language.h"
#include "saved_samples_text.h"
#include "star_width_text.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QVariantMap>

#include <starbench/frame_commands.h>

#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

namespace starbench::app::calibration {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(Calibration)
};

const QString setup_group = QStringLiteral("calibration");

QString path_text(const QString& path) { return QDir::toNativeSeparators(path); }

QString from_path(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

std::optional<std::filesystem::path> master_path(const QString& path) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) {
        return std::nullopt;
    }
    return to_path(trimmed);
}

QString number(double value, int decimals) { return QLocale::c().toString(value, 'f', decimals); }

} // namespace

QString& Masters::operator[](Master master) {
    return const_cast<QString&>(std::as_const(*this)[master]);
}

const QString& Masters::operator[](Master master) const {
    switch (master) {
    case Master::bias:
        return bias;
    case Master::dark:
        return dark;
    case Master::flat:
        return flat;
    case Master::flat_dark:
        return flat_dark;
    case Master::defect_map:
        return defect_map;
    case Master::defect_list:
        break;
    }
    return defect_list;
}

QString master_name(Master master) {
    switch (master) {
    case Master::bias:
        return Texts::tr("master bias");
    case Master::dark:
        return Texts::tr("master dark");
    case Master::flat:
        return Texts::tr("master flat");
    case Master::flat_dark:
        return Texts::tr("master flat-dark");
    case Master::defect_map:
        return Texts::tr("defect map");
    case Master::defect_list:
        break;
    }
    return Texts::tr("defect list");
}

const ProcessDeclaration& options_declaration() {
    static const ProcessDeclaration declaration =
        translated_command_declaration(starbench::calibration_declaration());
    return declaration;
}

void store_setup(QSettings& store, const Setup& setup) {
    store.beginGroup(setup_group);
    QVariantMap options;
    for (const auto& [identifier, value] : setup.options) {
        options.insert(identifier, value);
    }
    store.setValue(QStringLiteral("options"), options);
    store.setValue(QStringLiteral("input_pedestal_keyword"), setup.keyword);
    store.setValue(QStringLiteral("suffix"), setup.suffix);
    store.endGroup();
}

Setup stored_setup(QSettings& store) {
    Setup setup;
    store.beginGroup(setup_group);
    const QVariantMap options = store.value(QStringLiteral("options")).toMap();
    for (auto entry = options.begin(); entry != options.end(); ++entry) {
        setup.options[entry.key()] = entry.value().toString();
    }
    setup.keyword = store.value(QStringLiteral("input_pedestal_keyword"), setup.keyword).toString();
    setup.suffix = store.value(QStringLiteral("suffix"), setup.suffix).toString();
    store.endGroup();
    return setup;
}

CalibrationOptions engine_options(const ParameterSet& parameters, const Masters& masters,
                                  const QString& keyword) {
    starbench::CalibrationFiles files;
    files.master_bias = master_path(masters.bias);
    files.master_dark = master_path(masters.dark);
    files.master_flat = master_path(masters.flat);
    files.master_flat_dark = master_path(masters.flat_dark);
    files.defect_map = master_path(masters.defect_map);
    files.defect_list = master_path(masters.defect_list);
    files.input_pedestal_keyword = keyword.trimmed().toStdString();
    return starbench::calibration_options(parameters, files);
}

CalibrationOutput engine_output(const ParameterSet& parameters, const QString& output_folder,
                                const QString& suffix) {
    CalibrationOutput output = starbench::calibration_output(parameters);
    output.directory = to_path(output_folder.trimmed());
    output.suffix = suffix.trimmed().toStdString();
    return output;
}

QStringList problems(const ParameterSet& parameters, const Setup& setup,
                     std::optional<bool> dark_header, const std::set<Master>& open_images,
                     bool write_files) {
    QStringList found;
    if (setup.lights.isEmpty()) {
        found << Texts::tr("Add light frames.");
    }
    if (write_files && setup.output_folder.trimmed().isEmpty()) {
        found << Texts::tr("Choose an output folder.");
    }
    const Masters& masters = setup.masters;
    const auto given = [&](Master master) {
        return !masters[master].trimmed().isEmpty() || open_images.count(master) > 0;
    };
    const bool cosmetic = parameters.boolean("cosmetic_correction");
    if (!given(Master::bias) && !given(Master::dark) && !given(Master::flat) &&
        !given(Master::defect_map) && !parameters.boolean("detect_defects") && !cosmetic) {
        found << Texts::tr("Choose a master bias, dark or flat, or a defect correction.");
    }
    if (cosmetic && !parameters.boolean("cosmetic_detect") && !given(Master::defect_map) &&
        !given(Master::defect_list) &&
        !(parameters.boolean("cosmetic_from_dark") && given(Master::dark))) {
        found << Texts::tr("The cosmetic correction has nothing to correct: find defects in each "
                           "light, or take them from the master dark, a defect map or a defect "
                           "list.");
    }
    if (given(Master::defect_list) && !cosmetic) {
        found << Texts::tr("A defect list needs the cosmetic correction.");
    }
    // The sharpest stars of the correction in effect, refused before any light is read.
    const bool defects = parameters.boolean("detect_defects") || given(Master::defect_map);
    if (const QString problem =
            star_fwhm_problem(parameters.real(cosmetic ? "cosmetic_star_fwhm" : "star_fwhm"));
        (cosmetic || defects) && !problem.isEmpty()) {
        found << problem;
    }
    for (const Master master : {Master::bias, Master::dark, Master::flat, Master::flat_dark,
                                Master::defect_map, Master::defect_list}) {
        const QString path = masters[master].trimmed();
        if (open_images.count(master) == 0 && !path.isEmpty() && !QFileInfo(path).isFile()) {
            found
                << Texts::tr("The %1 %2 is not a file.").arg(master_name(master), path_text(path));
        }
    }
    const bool by_time =
        parameters.choice("dark_optimisation") == "never" && parameters.boolean("scale_dark");
    if (by_time && !given(Master::dark)) {
        found << Texts::tr("Scaling by dark time needs a master dark.");
    }
    // Whether the dark is taken as holding the bias where no master bias is there to compare.
    const std::string& includes = parameters.choice("dark_includes_bias");
    const bool with_bias = includes == "automatic" ? dark_header.value_or(true) : includes == "yes";
    if (by_time && given(Master::dark) && with_bias && !given(Master::bias)) {
        found << Texts::tr("Scaling a dark that contains the bias needs a master bias, to "
                           "separate the two.");
    }
    if (given(Master::dark) && !with_bias && !given(Master::bias)) {
        found << Texts::tr("A dark without the bias needs a master bias as well.");
    }
    if (given(Master::flat_dark) && !given(Master::flat)) {
        found << Texts::tr("A master flat-dark needs a master flat.");
    }
    const QString suffix = setup.suffix.trimmed();
    if (suffix.isEmpty() || suffix.contains(QLatin1Char('/')) ||
        suffix.contains(QLatin1Char('\\'))) {
        found << Texts::tr("The suffix must not be empty or contain a folder separator.");
    }
    if (parameters.choice("input_pedestal") == input_pedestal_identifier(InputPedestal::keyword) &&
        setup.keyword.trimmed().isEmpty()) {
        found << Texts::tr("Name the keyword of the input pedestal.");
    }
    try {
        (void)parse_overscan(parameters.text("overscan"));
    } catch (const ParameterError&) {
        found << Texts::tr("The overscan is not x,y,width,height of the image area followed by up "
                           "to four regions source > target, all separated by semicolons, with "
                           "targets that do not overlap.");
    }
    return found;
}

QString status_text(CalibratedFrame::Status status) {
    switch (status) {
    case CalibratedFrame::Status::calibrated:
        return Texts::tr("calibrated");
    case CalibratedFrame::Status::failed:
        return Texts::tr("failed");
    case CalibratedFrame::Status::skipped:
        return Texts::tr("skipped");
    case CalibratedFrame::Status::kept:
        return Texts::tr("kept");
    case CalibratedFrame::Status::not_started:
        break;
    }
    return Texts::tr("not started");
}

QString status_identifier(CalibratedFrame::Status status) {
    switch (status) {
    case CalibratedFrame::Status::calibrated:
        return QStringLiteral("calibrated");
    case CalibratedFrame::Status::failed:
        return QStringLiteral("failed");
    case CalibratedFrame::Status::skipped:
        return QStringLiteral("skipped");
    case CalibratedFrame::Status::kept:
        return QStringLiteral("kept");
    case CalibratedFrame::Status::not_started:
        break;
    }
    return QStringLiteral("not_started");
}

QString pedestal_text(double data_numbers) {
    const bool whole = std::abs(data_numbers - std::round(data_numbers)) < 1e-9;
    return Texts::tr("%1 DN").arg(number(data_numbers, whole ? 0 : 1));
}

QString dark_scale_text(double scale, double error) {
    if (!std::isfinite(scale)) {
        return Texts::tr("none");
    }
    QString text = QStringLiteral("× ") + number(scale, 3);
    if (std::isfinite(error)) {
        text += QStringLiteral(" ± ") + QLocale::c().toString(error, 'g', 2);
    }
    return text;
}

QString dark_scale_text(const FrameCalibration& calibration) {
    const QString applied =
        dark_scale_text(calibration.dark_scale, calibration.dark_scaling == DarkScaling::optimise
                                                    ? calibration.dark_scale_error
                                                    : std::numeric_limits<double>::quiet_NaN());
    if (!std::isfinite(calibration.measured_dark_scale)) {
        return applied;
    }
    return Texts::tr("%1 (it fits; measured %2)")
        .arg(applied, dark_scale_text(calibration.measured_dark_scale,
                                      calibration.measured_dark_scale_error));
}

QString noise_text(const std::vector<double>& noise) {
    QStringList values;
    for (const double value : noise) {
        values << QLocale::c().toString(value, 'g', 3);
    }
    return values.join(QStringLiteral(", "));
}

QString normalisation_text(FlatNormalisation normalisation) {
    switch (normalisation) {
    case FlatNormalisation::automatic:
        return Texts::tr("automatic");
    case FlatNormalisation::per_channel:
        return Texts::tr("per channel");
    case FlatNormalisation::per_cfa_site:
        return Texts::tr("per CFA site");
    case FlatNormalisation::per_cfa_colour:
        break;
    }
    return Texts::tr("per CFA colour");
}

QString series_text(const SeriesDefectReport& series) {
    if (!series.judged) {
        return Texts::tr("Defects that recur: %n light(s), fewer than %1, so none were looked for.",
                         nullptr, static_cast<int>(series.frames))
            .arg(fewest_series_frames);
    }
    return Texts::tr("Defects that recur in %n light(s): %1 hot and %2 cold pixels, replaced in "
                     "every light.",
                     nullptr, static_cast<int>(series.frames))
        .arg(series.hot)
        .arg(series.cold);
}

QString report_text(const CalibrationReport& report) {
    QStringList lines;
    lines << Texts::tr("Calibrated %1, failed %2, skipped %3, kept %4 of %5 light(s).")
                 .arg(report.calibrated)
                 .arg(report.failed)
                 .arg(report.skipped)
                 .arg(report.kept)
                 .arg(report.frames.size());
    if (!report.flat_means.empty()) {
        QStringList means;
        for (const double mean : report.flat_means) {
            means << QLocale::c().toString(mean, 'g', 5);
        }
        lines << Texts::tr("Flat scaled %1, by the means %2.")
                     .arg(normalisation_text(report.flat_normalisation),
                          means.join(QStringLiteral(", ")));
    }
    if (report.cosmetic_sources) {
        const CosmeticDefects& sources = *report.cosmetic_sources;
        lines << Texts::tr("Cosmetic correction: %1 hot and %2 cold pixels and %3 columns of the "
                           "master dark, %4 pixels of the defect map, %5 listed.")
                     .arg(sources.dark_hot)
                     .arg(sources.dark_cold)
                     .arg(sources.dark_columns)
                     .arg(sources.from_map)
                     .arg(sources.listed);
    }
    if (report.series) {
        lines << series_text(*report.series);
    }
    for (const std::string& warning : report.warnings) {
        lines << Texts::tr("Warning: %1").arg(to_qstring(warning));
    }
    for (const CalibratedFrame& frame : report.frames) {
        QString line = QStringLiteral("%1: %2").arg(path_text(from_path(frame.input)),
                                                    status_text(frame.status));
        if (frame.status == CalibratedFrame::Status::calibrated) {
            const FrameCalibration& done = frame.calibration;
            line +=
                Texts::tr(" → %1; dark %2; pedestals %3 in, %4 out")
                    .arg(path_text(from_path(frame.output)), dark_scale_text(done),
                         pedestal_text(done.input_pedestal), pedestal_text(done.output_pedestal));
            if (!done.noise.empty()) {
                line += Texts::tr("; noise %1").arg(noise_text(done.noise));
            }
            const DefectCorrection& defects = done.defects;
            if (report.cosmetic_sources || defects.replaced + defects.without_neighbours > 0) {
                line += Texts::tr("; repaired %1 samples (%2 hot, %3 cold; %4 from the sources, "
                                  "%5 found)")
                            .arg(defects.replaced + defects.without_neighbours)
                            .arg(defects.hot)
                            .arg(defects.cold)
                            .arg(defects.from_map)
                            .arg(defects.found);
                if (const QString stars = star_width_message(defects.star_width);
                    !stars.isEmpty()) {
                    line += Texts::tr("; sharpest stars kept: %1").arg(stars);
                }
            }
        }
        lines << line;
        if (!frame.error.empty()) {
            lines << QStringLiteral("    ") + to_qstring(frame.error);
        }
        for (const std::string& warning : frame.calibration.warnings) {
            lines << QStringLiteral("    ") + Texts::tr("Warning: %1").arg(to_qstring(warning));
        }
        if (const QString limited = saved_samples_message(frame.limited); !limited.isEmpty()) {
            lines << QStringLiteral("    ") + Texts::tr("Warning: %1").arg(limited);
        }
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace starbench::app::calibration
