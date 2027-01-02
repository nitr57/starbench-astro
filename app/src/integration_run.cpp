// SPDX-License-Identifier: GPL-3.0-or-later

#include "integration_run.h"

#include "file_io.h"
#include "language.h"

#include <starbench/common_area.h>
#include <starbench/image_io.h>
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
#include <utility>

namespace starbench::app {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(Integration)
};

// The files a run writes into its output folder.
constexpr const char* image_file_name = "Integration.fits";
constexpr const char* low_map_file_name = "Rejection_low.fits";
constexpr const char* high_map_file_name = "Rejection_high.fits";

QString frame_name(const std::filesystem::path& path) {
    return QFileInfo(QString::fromStdString(path.string())).fileName();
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

QString percent_text(const IntegrationReport& report, const std::vector<std::uint64_t>& counts) {
    QStringList parts;
    for (const std::uint64_t count : counts) {
        parts << QString::number(100.0 * rejected_share(report, count), 'f', 2) +
                     QStringLiteral(" %");
    }
    return parts.join(QStringLiteral(", "));
}

QString noise_source_text(NoiseSource source) {
    switch (source) {
    case NoiseSource::keyword:
        return Texts::tr("from the header");
    case NoiseSource::measured:
        return Texts::tr("measured");
    case NoiseSource::none:
        break;
    }
    return {};
}

} // namespace

const ProcessDeclaration& integration_declaration() {
    static const ProcessDeclaration declaration =
        translated_command_declaration(starbench::integration_declaration());
    return declaration;
}

IntegrationOptions integration_options_from(const ParameterSet& parameters,
                                            const QString& weight_keyword, std::size_t reference) {
    IntegrationOptions options = starbench::integration_options(parameters);
    options.reference_frame = reference;
    options.weight_keyword = weight_keyword.trimmed().toUpper().toStdString();
    return options;
}

LocalNormalisationSource local_normalisation_source(const ParameterSet& parameters,
                                                    const QString& folder) {
    const std::string& chosen = parameters.choice("local_normalisation");
    if (chosen == "beside") {
        return LocalNormalisationSource{true, {}};
    }
    if (chosen == "folder") {
        return LocalNormalisationSource{true, to_path(QDir::cleanPath(folder.trimmed()))};
    }
    return {};
}

OpenedIntegrationDevice open_integration_device(const IntegrationDevice& device) {
    OpenedIntegrationDevice opened;
    if (device.choice.gpu_index && device.devices) {
        try {
            opened.gpu = device.devices->device(*device.choice.gpu_index);
        } catch (const GpuError& error) {
            QString reason = to_qstring(error.what());
            if (reason.endsWith(QLatin1Char('.'))) {
                reason.chop(1);
            }
            opened.unopened = Texts::tr("The rejection and combination ran on the CPU: the GPU "
                                        "device %1 could not be opened (%2).")
                                  .arg(device.choice.name, reason);
            opened.reason = reason;
        }
    }
    return opened;
}

QStringList device_report_lines(const std::string& device, std::size_t device_rows,
                                std::size_t rows, std::uint64_t cpu_pixels,
                                const std::string& note) {
    QStringList lines;
    if (!device.empty()) {
        QString line = Texts::tr("Rejected and combined on the GPU device %1: %2 of %3 row(s), "
                                 "the others on the CPU.")
                           .arg(to_qstring(device))
                           .arg(device_rows)
                           .arg(rows);
        if (cpu_pixels > 0) {
            line += QLatin1Char(' ') +
                    Texts::tr("%1 pixel(s) of those rows were computed on the CPU, where the "
                              "device's arithmetic would not have given the CPU's result.")
                        .arg(cpu_pixels);
        }
        lines << line;
    }
    if (!note.empty()) {
        lines << to_qstring(note);
    }
    return lines;
}

void run_integration(QThreadPool& pool, QObject* receiver,
                     std::vector<std::filesystem::path> frames, IntegrationOptions options,
                     std::shared_ptr<std::atomic<bool>> cancel,
                     std::function<void(IntegrationOutcome)> done,
                     std::function<void(double)> progress, LocalNormalisationSource local,
                     IntegrationDevice device, std::filesystem::path output_folder) {
    using Made = std::shared_ptr<IntegratedDocuments>;
    run_in_background<Made>(
        pool, receiver,
        [frames = std::move(frames), options = std::move(options), cancel = std::move(cancel),
         local = std::move(local), output_folder = std::move(output_folder),
         device = std::move(device)](const std::function<void(double)>& report) mutable {
            const auto start = std::chrono::steady_clock::now();
            // Writing replaces no file: one that is there already stops the run before its work,
            // in the words of the writer. One that appears meanwhile is noticed when it writes.
            if (!output_folder.empty()) {
                std::vector<const char*> names{image_file_name};
                if (options.rejection_maps) {
                    names.insert(names.end(), {low_map_file_name, high_map_file_name});
                }
                for (const char* name : names) {
                    const std::filesystem::path path = output_folder / name;
                    std::error_code error;
                    if (std::filesystem::exists(std::filesystem::symlink_status(path, error))) {
                        throw ImageIoError(path, "the file exists and is not to be replaced");
                    }
                }
            }
            // Local chosen as a normalisation without a source: the data beside the frames.
            if (local.use) {
                options.local_normalisation = find_local_normalisation(frames, local.folder);
            } else if (options.output_normalisation == IntegrationNormalisation::local ||
                       options.rejection_normalisation == IntegrationNormalisation::local) {
                options.local_normalisation = find_local_normalisation(frames);
            }
            ExecutionContext context;
            context.cancel = cancel.get();
            // The integration takes most of the time; making the documents measures the
            // images' statistics, the last part.
            context.progress = [&report](double fraction) { report(0.95 * fraction); };
            // Kept open by the pool; this reference keeps it for the run as well.
            const OpenedIntegrationDevice opened = open_integration_device(device);
            const QString& unopened = opened.unopened;
            context.gpu.device = opened.gpu.get();
            // A caution (such as noise measured on resampled frames) is shown with the warnings.
            std::vector<std::string> cautions;
            context.cautions = [&cautions](std::string_view message) {
                cautions.emplace_back(message);
            };
            Integration integration = integrate_frames(frames, options, context);
            if (!output_folder.empty()) {
                std::vector<std::pair<std::filesystem::path, const Image*>> outputs{
                    {output_folder / image_file_name, &integration.image}};
                if (integration.low_rejection_map) {
                    outputs.emplace_back(output_folder / low_map_file_name,
                                         &*integration.low_rejection_map);
                }
                if (integration.high_rejection_map) {
                    outputs.emplace_back(output_folder / high_map_file_name,
                                         &*integration.high_rejection_map);
                }
                SaveOptions save;
                save.replace_existing = false;
                std::size_t written = 0;
                try {
                    for (const auto& [path, image] : outputs) {
                        if (context.cancel_requested()) {
                            throw ProcessCancelled();
                        }
                        save_image(*image, path, save);
                        ++written;
                    }
                } catch (...) {
                    while (written > 0) {
                        std::error_code ignored;
                        std::filesystem::remove(outputs[--written].first, ignored);
                    }
                    throw;
                }
            }
            for (std::string& caution : cautions) {
                integration.report.warnings.push_back(std::move(caution));
            }
            if (!unopened.isEmpty()) {
                integration.report.device_note = unopened.toStdString();
            }
            auto made = std::make_shared<IntegratedDocuments>(IntegratedDocuments{
                make_rendered_document(std::move(integration.image)), std::nullopt, std::nullopt,
                std::move(integration.report), 0.0});
            if (integration.low_rejection_map) {
                made->low_rejection_map =
                    make_rendered_document(std::move(*integration.low_rejection_map));
            }
            if (integration.high_rejection_map) {
                made->high_rejection_map =
                    make_rendered_document(std::move(*integration.high_rejection_map));
            }
            report(1.0);
            made->seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            return made;
        },
        std::move(done), std::move(progress));
}

QString integration_summary(const IntegrationReport& report, double seconds) {
    const IntegrationOptions& options = report.options;
    const QString reference = report.reference < report.frames.size()
                                  ? frame_name(report.frames[report.reference].path)
                                  : QString();
    return Texts::tr("Integrated %1 of %2 frame(s) in %3 s: %4, rejection %5, weights %6, "
                     "normalisation %7, reference %8.")
        .arg(report.included)
        .arg(report.frames.size())
        .arg(QString::number(seconds, 'f', 1), to_qstring(identifier(options.combination)),
             to_qstring(identifier(options.rejection)), to_qstring(identifier(options.weighting)),
             to_qstring(identifier(options.output_normalisation)), reference);
}

QStringList common_area_report_lines(const CommonArea& area, bool cropped,
                                     const std::vector<QString>& names) {
    if (!area.found()) {
        return {};
    }
    const PixelRectangle& r = area.rectangle;
    QString line =
        (cropped ? Texts::tr("Cropped to the area all frames cover, where %1 of the %2 frames "
                             "have data at every pixel: %3 × %4 pixels from %5, %6, %7 % of the "
                             "stack.")
                 : Texts::tr("The area all frames cover, where %1 of the %2 frames have data at "
                             "every pixel: %3 × %4 pixels from %5, %6, %7 % of the stack; "
                             "recorded in its header for Crop."))
            .arg(area.required)
            .arg(area.frames)
            .arg(r.width)
            .arg(r.height)
            .arg(r.x)
            .arg(r.y)
            .arg(QString::number(100.0 * area.kept_share(), 'f', 1));
    if (!area.limiting.empty()) {
        QStringList frames;
        for (const LimitingFrame& frame : area.limiting) {
            QStringList sides;
            if (frame.left) {
                sides << Texts::tr("left");
            }
            if (frame.top) {
                sides << Texts::tr("top");
            }
            if (frame.right) {
                sides << Texts::tr("right");
            }
            if (frame.bottom) {
                sides << Texts::tr("bottom");
            }
            const QString name = frame.frame < names.size()
                                     ? names[frame.frame]
                                     : Texts::tr("frame %1").arg(frame.frame + 1);
            frames << Texts::tr("%1 (%2)").arg(name, sides.join(QStringLiteral(", ")));
        }
        line += QLatin1Char(' ') +
                Texts::tr("Limited most by %1.").arg(frames.join(QStringLiteral("; ")));
    }
    return {line};
}

QStringList sensor_model_report_lines(const IntegrationOptions& options) {
    if (options.rejection != IntegrationRejection::sensor_noise_clipping) {
        return {};
    }
    const QString gain = number(options.sensor_gain);
    const QString read_noise = number(options.sensor_read_noise);
    return {options.sensor_gain_from_header
                ? Texts::tr("Sensor noise model: gain %1 e⁻/DN from the header (EGAIN), read noise "
                            "%2 e⁻.")
                      .arg(gain, read_noise)
                : Texts::tr("Sensor noise model: gain %1 e⁻/DN, read noise %2 e⁻.")
                      .arg(gain, read_noise)};
}

QStringList integration_report_lines(const IntegrationReport& report) {
    QStringList lines;
    for (std::size_t i = 0; i < report.frames.size(); ++i) {
        const IntegratedFrame& frame = report.frames[i];
        const QString name = frame_name(frame.path);
        const QString marker = i == report.reference ? Texts::tr(" (reference)") : QString();
        if (!frame.included && frame.invalid_local_normalisation) {
            lines << Texts::tr("%1%2: left out, its local normalisation data are marked "
                               "invalid.")
                         .arg(name, marker);
            continue;
        }
        if (!frame.included && frame.weight_overshoot &&
            report.options.weight_overshoot == WeightOvershoot::leave_out) {
            lines << Texts::tr("%1%2: left out, its weight lies far above the others'.")
                         .arg(name, marker);
            continue;
        }
        if (!frame.included) {
            lines << Texts::tr("%1%2: left out, its weight %3 is below the least weight.")
                         .arg(name, marker, values_text(frame.weight));
            continue;
        }
        QString line = Texts::tr("%1%2: weight %3, scale %4")
                           .arg(name, marker, values_text(frame.weight), values_text(frame.scale));
        if (frame.noise_source != NoiseSource::none) {
            line += Texts::tr(", noise %1 (%2)")
                        .arg(values_text(frame.noise), noise_source_text(frame.noise_source));
        }
        if (!frame.psf_signal_weight.empty()) {
            QString source = noise_source_text(frame.psf_signal_source);
            // A PSF signal of another profile than the one measured now (PSFSGTYP) names it.
            if (frame.psf_signal_source == NoiseSource::keyword &&
                frame.psf_signal.profile != starbench::psf_signal_profile) {
                source = frame.psf_signal.profile.empty()
                             ? Texts::tr("from the header, profile not named")
                             : Texts::tr("from the header, profile %1")
                                   .arg(to_qstring(frame.psf_signal.profile));
            }
            line +=
                Texts::tr(", PSF signal %1, PSF SNR %2 (%3)")
                    .arg(values_text(frame.psf_signal_weight), values_text(frame.psf_snr), source);
        }
        line += Texts::tr(", rejected low %1, high %2.")
                    .arg(percent_text(report, frame.rejected_low),
                         percent_text(report, frame.rejected_high));
        lines << line;
    }
    if (report.local_rejection || report.local_output) {
        lines << (report.local_rejection && report.local_output
                      ? Texts::tr("Normalised locally for the rejection and the result, to %1.")
                  : report.local_rejection
                      ? Texts::tr("Normalised locally for the rejection, to %1.")
                      : Texts::tr("Normalised locally for the result, to %1."))
                     .arg(to_qstring(report.local_reference));
    }
    lines << sensor_model_report_lines(report.options);
    if (!report.noise.empty()) {
        lines << Texts::tr("Noise of the result %1 from the frames' noise (measured on the "
                           "result %2), reduced %3 times against the reference.")
                     .arg(values_text(report.noise), values_text(report.measured_noise),
                          values_text(report.noise_reduction, 3));
    }
    std::size_t all_rejected = 0;
    for (const std::size_t count : report.all_rejected_pixels) {
        all_rejected += count;
    }
    if (all_rejected > 0) {
        lines << Texts::tr("At %1 pixel(s) every sample was rejected; the median of the samples "
                           "was taken there.")
                     .arg(all_rejected);
    }
    {
        std::vector<QString> names;
        for (const IntegratedFrame& frame : report.frames) {
            names.push_back(frame_name(frame.path));
        }
        lines << common_area_report_lines(report.common_area, report.cropped_to_common_area, names);
    }
    lines << device_report_lines(report.device, report.device_rows, report.region.height,
                                 report.device_cpu_pixels, report.device_note);
    for (const std::string& warning : report.warnings) {
        lines << to_qstring(warning);
    }
    return lines;
}

double rejected_share(const IntegrationReport& report, std::size_t rejected) {
    const double pixels =
        static_cast<double>(report.region.width) * static_cast<double>(report.region.height);
    return pixels > 0.0 ? static_cast<double>(rejected) / pixels : 0.0;
}

} // namespace starbench::app
