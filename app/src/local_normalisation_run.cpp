// SPDX-License-Identifier: GPL-3.0-or-later

#include "local_normalisation_run.h"

#include "file_io.h"
#include "language.h"

#include <starbench/frame_commands.h>
#include <starbench/process.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <QThreadPool>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <utility>

namespace starbench::app {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(LocalNormalisation)
};

QString frame_name(const std::filesystem::path& path) {
    return QFileInfo(QString::fromStdU16String(path.u16string())).fileName();
}

/// The measure of a frame's weight within a sentence: "star signal".
QString ranking_measure_name(ReferenceCriterion criterion) {
    switch (criterion) {
    case ReferenceCriterion::psf_signal_weight:
        return Texts::tr("PSF signal weight");
    case ReferenceCriterion::stars:
        return Texts::tr("star count");
    case ReferenceCriterion::star_signal:
        break;
    }
    return Texts::tr("star signal");
}

QString status_line(const NormalisedFrame& frame, ReferenceCriterion criterion) {
    const QString name = frame_name(frame.path);
    if (frame.status == NormalisationStatus::failed) {
        return Texts::tr("%1: failed: %2").arg(name, to_qstring(frame.message));
    }
    QStringList stars;
    for (const std::size_t count : frame.stars) {
        stars << QString::number(count);
    }
    QStringList outliers;
    for (const double share : frame.outliers) {
        outliers << QString::number(100.0 * share, 'f', 2) + QStringLiteral(" %");
    }
    QString line = Texts::tr("%1: %2 %3, scale %4 from %5 star(s), offsets %6, outliers %7.")
                       .arg(name, ranking_measure_name(criterion),
                            std::isfinite(frame.weight) ? QString::number(frame.weight, 'f', 3)
                                                        : QStringLiteral("-"),
                            scale_text(frame), stars.join(QStringLiteral(", ")),
                            offsets_text(frame), outliers.join(QStringLiteral(", ")));
    if (frame.status == NormalisationStatus::invalid) {
        line += QLatin1Char(' ') + Texts::tr("Marked invalid: %1").arg(to_qstring(frame.message));
    }
    return line;
}

} // namespace

const ProcessDeclaration& local_normalisation_declaration() {
    static const ProcessDeclaration declaration =
        translated_command_declaration(starbench::local_normalisation_declaration());
    return declaration;
}

QString saved_reference_name() {
    return QString::fromUtf8(starbench::local_normalisation_reference_file);
}

LocalNormalisationOptions local_normalisation_options_from(const ParameterSet& parameters,
                                                           const QString& reference_file,
                                                           const QString& output_folder,
                                                           const QString& suffix) {
    const QString folder = QDir::cleanPath(output_folder.trimmed());
    LocalNormalisationOptions options = starbench::local_normalisation_options(
        parameters, to_path(folder), to_path(QDir::cleanPath(reference_file.trimmed())));
    if (parameters.boolean("save_reference")) {
        // Named as the window has always named it, with the separators of the folder it was
        // given.
        options.reference_output = to_path(QDir(folder).filePath(saved_reference_name()));
    }
    options.normalised_suffix = suffix.toStdString();
    return options;
}

LocalNormalisationReport normalise_on_device(const std::vector<std::filesystem::path>& frames,
                                             const LocalNormalisationOptions& options,
                                             ExecutionContext context,
                                             const IntegrationDevice& device) {
    const bool combined = options.reference == NormalisationReference::best_frames;
    // Kept open by the pool; this reference keeps it for the run as well.
    const OpenedIntegrationDevice opened =
        combined ? open_integration_device(device) : OpenedIntegrationDevice{};
    context.gpu.device = opened.gpu.get();
    LocalNormalisationReport report = compute_local_normalisation(frames, options, context);
    if (!opened.unopened.isEmpty()) {
        report.device_note = opened.unopened.toStdString();
    }
    return report;
}

void run_local_normalisation(QThreadPool& pool, QObject* receiver,
                             std::vector<std::filesystem::path> frames,
                             LocalNormalisationOptions options,
                             std::shared_ptr<std::atomic<bool>> cancel,
                             std::function<void(LocalNormalisationOutcome)> done,
                             std::function<void(double)> progress, IntegrationDevice device) {
    using Made = std::shared_ptr<LocalNormalisationRun>;
    run_in_background<Made>(
        pool, receiver,
        [frames = std::move(frames), options = std::move(options), cancel = std::move(cancel),
         device = std::move(device)](const std::function<void(double)>& report) {
            const auto start = std::chrono::steady_clock::now();
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = report;
            auto made = std::make_shared<LocalNormalisationRun>();
            made->report = normalise_on_device(frames, options, context, device);
            made->seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            return made;
        },
        std::move(done), std::move(progress));
}

QString local_normalisation_summary(const LocalNormalisationReport& report, double seconds) {
    QString text = Texts::tr("Normalised %1 of %2 frame(s) locally in %3 s, scale %4 px, "
                             "reference %5.")
                       .arg(report.normalised)
                       .arg(report.frames.size())
                       .arg(QString::number(seconds, 'f', 1))
                       .arg(report.scale)
                       .arg(to_qstring(report.reference));
    if (report.invalid > 0) {
        text += QLatin1Char(' ') +
                Texts::tr("%n marked invalid.", nullptr, static_cast<int>(report.invalid));
    }
    if (report.failed > 0) {
        text +=
            QLatin1Char(' ') + Texts::tr("%n failed.", nullptr, static_cast<int>(report.failed));
    }
    return text;
}

QString ranking_measure_heading(ReferenceCriterion criterion) {
    switch (criterion) {
    case ReferenceCriterion::psf_signal_weight:
        return Texts::tr("PSF signal weight");
    case ReferenceCriterion::stars:
        return Texts::tr("Star count");
    case ReferenceCriterion::star_signal:
        break;
    }
    return Texts::tr("Star signal");
}

QStringList local_normalisation_report_lines(const LocalNormalisationReport& report) {
    QStringList lines;
    for (const NormalisedFrame& frame : report.frames) {
        lines << status_line(frame, report.options.reference_criterion);
    }
    for (const QString& line :
         device_report_lines(report.device, report.device_rows, report.reference_height,
                             report.device_cpu_pixels, report.device_note)) {
        lines << Texts::tr("Reference: %1").arg(line);
    }
    for (const std::string& warning : report.warnings) {
        lines << to_qstring(warning);
    }
    for (const NormalisedFrame& frame : report.frames) {
        for (const std::string& warning : frame.warnings) {
            lines << frame_name(frame.path) + QStringLiteral(": ") + to_qstring(warning);
        }
    }
    return lines;
}

QString offsets_text(const NormalisedFrame& frame) {
    QStringList parts;
    for (std::size_t c = 0; c < frame.offset_low.size() && c < frame.offset_high.size(); ++c) {
        parts << Texts::tr("%1 to %2")
                     .arg(QString::number(frame.offset_low[c], 'g', 3),
                          QString::number(frame.offset_high[c], 'g', 3));
    }
    return parts.join(QStringLiteral(", "));
}

QString scale_text(const NormalisedFrame& frame) {
    QStringList parts;
    for (std::size_t c = 0; c < frame.brightness.size(); ++c) {
        const QString value = QString::number(frame.brightness[c], 'g', 5);
        const double change = c < frame.brightness_change.size() ? frame.brightness_change[c] : 0.0;
        QString part =
            change > 0.0
                ? Texts::tr("%1 (%2 % across)").arg(value, QString::number(100.0 * change, 'f', 2))
                : value;
        // The correction for the stars' light outside the aperture, where k holds it.
        if (c < frame.aperture_corrected.size() && frame.aperture_corrected[c]) {
            part = Texts::tr("%1, aperture x %2")
                       .arg(part, QString::number(frame.aperture_correction[c], 'f', 4));
        }
        parts << part;
    }
    return parts.join(QStringLiteral(", "));
}

QString channel_values_text(const std::vector<double>& values, int digits) {
    QStringList parts;
    for (const double value : values) {
        parts << QString::number(value, 'g', digits);
    }
    return parts.join(QStringLiteral(", "));
}

} // namespace starbench::app
