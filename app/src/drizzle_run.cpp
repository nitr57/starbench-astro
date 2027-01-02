// SPDX-License-Identifier: GPL-3.0-or-later

#include "drizzle_run.h"

#include "file_io.h"
#include "language.h"

#include <starbench/common_area.h>
#include <starbench/frame_commands.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <QThreadPool>

#include <chrono>
#include <string>
#include <system_error>
#include <utility>

namespace starbench::app {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(DrizzleIntegration)
};

QString frame_name(const std::filesystem::path& path) {
    return QFileInfo(QString::fromStdU16String(path.u16string())).fileName();
}

QString number(double value, int digits = 4) { return QString::number(value, 'g', digits); }

/// The values of the channels, "0.0123" or "0.0123, 0.0145, 0.0201".
QString values_text(const std::vector<double>& values, int digits = 4) {
    QStringList parts;
    for (const double value : values) {
        parts << number(value, digits);
    }
    return parts.join(QStringLiteral(", "));
}

bool fits_or_xisf(const QString& path) {
    const auto format = format_from_extension(to_path(path));
    return format && format_keeps_header(*format);
}

} // namespace

const ProcessDeclaration& drizzle_declaration() {
    static const ProcessDeclaration declaration =
        translated_command_declaration(starbench::drizzle_integration_declaration());
    return declaration;
}

const ProcessDeclaration& drizzle_source_declaration() {
    return starbench::drizzle_integration_declaration();
}

DrizzleOptions drizzle_options_from(const ParameterSet& parameters, const QString& weight_keyword) {
    DrizzleOptions options = starbench::drizzle_integration_options(parameters);
    options.integration.weight_keyword = weight_keyword.trimmed().toUpper().toStdString();
    return options;
}

QString drizzle_weight_map_path(const QString& output) {
    const QFileInfo info(output);
    const QString suffix = info.suffix();
    const QString base = info.completeBaseName() + QStringLiteral("_weights");
    return QDir::cleanPath(
        info.dir().filePath(suffix.isEmpty() ? base : base + QLatin1Char('.') + suffix));
}

QString drizzle_output_problem(const QString& path, bool overwrite) {
    if (path.isEmpty() || !QDir::isAbsolutePath(path)) {
        return Texts::tr("The output file must be an absolute path.");
    }
    if (!fits_or_xisf(path)) {
        return Texts::tr("The output file must be a FITS or XISF file (.fits, .fit, .fts or "
                         ".xisf).");
    }
    const QFileInfo info(QDir::cleanPath(path));
    if (!info.dir().exists()) {
        return Texts::tr("The folder of %1 does not exist.")
            .arg(QDir::toNativeSeparators(info.filePath()));
    }
    if (info.isDir()) {
        return Texts::tr("%1 is a folder.").arg(QDir::toNativeSeparators(info.filePath()));
    }
    if (info.exists() && !overwrite) {
        return Texts::tr("%1 exists already; allow Replace files to replace it.")
            .arg(QDir::toNativeSeparators(info.filePath()));
    }
    return {};
}

QString drizzle_input_problem(const QString& path, const QString& record_file,
                              const RegistrationRecord& record) {
    const std::filesystem::path output = to_path(QDir::cleanPath(path));
    std::error_code error;
    if (!std::filesystem::exists(output, error)) {
        return {}; // What the run reads exists.
    }
    const auto same = [&output](const std::filesystem::path& input) {
        std::error_code failed;
        return std::filesystem::equivalent(output, input, failed) && !failed;
    };
    const QString shown = QDir::toNativeSeparators(QDir::cleanPath(path));
    std::filesystem::path folder;
    if (!record_file.isEmpty()) {
        const std::filesystem::path file = to_path(QDir::cleanPath(record_file));
        if (same(file)) {
            return Texts::tr("%1 is the registration record; choose another file.").arg(shown);
        }
        folder = file.parent_path();
    }
    for (const RecordedFrame& frame : record.frames) {
        const std::filesystem::path found = find_recorded_frame(frame.input, folder);
        if (!found.empty() && same(found)) {
            return Texts::tr("%1 is one of the frames; choose another file.").arg(shown);
        }
    }
    return {};
}

void run_drizzle(QThreadPool& pool, QObject* receiver, DrizzleJob job,
                 std::shared_ptr<std::atomic<bool>> cancel,
                 std::function<void(DrizzleOutcome)> done, std::function<void(double)> progress,
                 IntegrationDevice device) {
    run_in_background<DrizzleResult>(
        pool, receiver,
        [job = std::move(job), cancel = std::move(cancel),
         device = std::move(device)](const std::function<void(double)>& report) {
            const auto start = std::chrono::steady_clock::now();
            ExecutionContext context;
            context.cancel = cancel.get();
            // The drizzle takes most of the time; writing the files the rest.
            context.progress = [&report](double fraction) { report(0.95 * fraction); };
            // Kept open by the pool; this reference keeps it for the run as well.
            const OpenedIntegrationDevice opened =
                job.options.integration.rejection != IntegrationRejection::none
                    ? open_integration_device(device)
                    : OpenedIntegrationDevice{};
            context.gpu.device = opened.gpu.get();
            Drizzle made = drizzle_frames(job.record, job.record_folder, job.options, context);
            if (made.report.first_pass && !opened.unopened.isEmpty()) {
                made.report.device_note = opened.unopened.toStdString();
            }
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            const auto& io = job.options.integration.io;
            const bool with_map = made.weight_map.has_value() && !job.weight_map.empty();
            if (io.write_files) {
                const auto refuse_existing = [&](const std::filesystem::path& path) {
                    std::error_code error;
                    if (!job.overwrite && std::filesystem::exists(path, error)) {
                        throw ProcessError(
                            QDir::toNativeSeparators(QString::fromStdU16String(path.u16string()))
                                .toStdString() +
                            " exists already");
                    }
                };
                refuse_existing(job.output);
                if (with_map) {
                    refuse_existing(job.weight_map);
                }
                // The weight map first: if the result cannot be written after it, the map is taken
                // away again, so that no pair is left half made.
                if (with_map) {
                    save_image(*made.weight_map, job.weight_map);
                }
                try {
                    save_image(made.image, job.output);
                } catch (...) {
                    if (with_map) {
                        std::error_code error;
                        std::filesystem::remove(job.weight_map, error);
                    }
                    throw;
                }
            }
            if (io.receive) {
                io.receive(0, job.output.empty() ? std::filesystem::path("Drizzle.fits") : job.output,
                           std::move(made.image));
                if (made.weight_map) {
                    io.receive(0, job.weight_map.empty() ? std::filesystem::path("Drizzle_weights.fits")
                                                         : job.weight_map,
                               std::move(*made.weight_map));
                }
            }
            report(1.0);
            DrizzleResult result{std::move(made.report), job.output,
                                 with_map ? job.weight_map : std::filesystem::path(), 0.0};
            result.seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            return result;
        },
        std::move(done), std::move(progress));
}

QString drizzle_summary(const DrizzleReport& report, double seconds) {
    const DrizzleOptions& options = report.options;
    return Texts::tr("Drizzled %1 of %2 frame(s) in %3 s onto %4 × %5 pixels: scale %6, drop "
                     "shrink %7, drop %8, rejection %9.")
        .arg(report.included)
        .arg(report.frames.size())
        .arg(QString::number(seconds, 'f', 1))
        .arg(report.width)
        .arg(report.height)
        .arg(number(options.scale), number(options.drop_shrink),
             to_qstring(identifier(options.kernel)),
             report.first_pass ? to_qstring(identifier(options.integration.rejection))
                               : Texts::tr("none"));
}

double drizzle_rejected_share(const DrizzledFrame& frame) {
    std::uint64_t rejected = 0;
    for (std::size_t c = 0; c < frame.rejected_low.size(); ++c) {
        rejected += frame.rejected_low[c];
    }
    for (std::size_t c = 0; c < frame.rejected_high.size(); ++c) {
        rejected += frame.rejected_high[c];
    }
    const double counted = static_cast<double>(frame.dropped_samples + rejected);
    return counted > 0.0 ? static_cast<double>(rejected) / counted : 0.0;
}

QStringList drizzle_report_lines(const DrizzleReport& report) {
    QStringList lines;
    for (std::size_t i = 0; i < report.frames.size(); ++i) {
        const DrizzledFrame& frame = report.frames[i];
        const QString name = frame_name(frame.path.empty() ? frame.recorded : frame.path);
        const QString marker = frame.is_reference ? Texts::tr(" (reference)") : QString();
        if (!frame.included) {
            lines << Texts::tr("%1%2: left out: %3.").arg(name, marker, to_qstring(frame.reason));
            continue;
        }
        QString line = Texts::tr("%1%2: weight %3, scale %4")
                           .arg(name, marker, values_text(frame.weight), values_text(frame.scale));
        if (report.first_pass) {
            line += Texts::tr(", rejected %1 %")
                        .arg(QString::number(100.0 * drizzle_rejected_share(frame), 'f', 2));
        }
        lines << line + QLatin1Char('.');
    }
    QStringList empty;
    for (const double share : report.empty_share) {
        empty << QString::number(100.0 * share, 'f', 2) + QStringLiteral(" %");
    }
    lines << Texts::tr("Output pixels no drop reached: %1; median weight %2.")
                 .arg(empty.join(QStringLiteral(", ")), values_text(report.median_weight));
    std::vector<QString> names;
    for (const DrizzledFrame& frame : report.frames) {
        names.push_back(frame_name(frame.path.empty() ? frame.recorded : frame.path));
    }
    lines << common_area_report_lines(report.common_area, report.cropped_to_common_area, names);
    // What holds for the first result, which the rejection compares the samples with.
    QStringList first =
        report.first_pass ? sensor_model_report_lines(report.options.integration) : QStringList();
    first << device_report_lines(report.device, report.device_rows, report.reference_height,
                                 report.device_cpu_pixels, report.device_note);
    for (const QString& line : first) {
        lines << Texts::tr("First result: %1").arg(line);
    }
    for (const std::string& warning : report.warnings) {
        lines << to_qstring(warning);
    }
    return lines;
}

} // namespace starbench::app
