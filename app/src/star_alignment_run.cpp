// SPDX-License-Identifier: GPL-3.0-or-later

#include "star_alignment_run.h"

#include "file_io.h"
#include "language.h"

#include <starbench/image_io.h>
#include <starbench/process.h>

#include <QCoreApplication>
#include <QFileInfo>
#include <QObject>
#include <QThreadPool>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <utility>

namespace starbench::app {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(StarAlignment)
};

QString frame_name(const std::filesystem::path& path) {
    return QFileInfo(QString::fromStdU16String(path.u16string())).fileName();
}

QString fixed(double value, int decimals) { return QString::number(value, 'f', decimals); }

/// Why a frame failed or was left out, without the path the engine puts first.
QString reason(const RegisteredFrame& frame) {
    const QString text = to_qstring(frame.error);
    const QString path = QString::fromStdU16String(frame.input.u16string()) + QStringLiteral(": ");
    return text.startsWith(path) ? text.mid(path.size()) : text;
}

} // namespace

const ProcessDeclaration& star_alignment_declaration() {
    static const ProcessDeclaration declaration = [] {
        auto window = translated_command_declaration(starbench::star_alignment_declaration());
        for (auto& parameter : window.parameters) {
            if (parameter.identifier == "output") {
                parameter.label = Texts::tr("Destination").toStdString();
                parameter.help = Texts::tr("Where to put the aligned frames.").toStdString();
                auto& choice = std::get<ChoiceParameter>(parameter.kind);
                choice.options.push_back(
                    {"open_images", Texts::tr("New images").toStdString(),
                     Texts::tr("Open each result as a new unsaved image. All results stay in "
                               "memory. No files or registration record are written.")
                         .toStdString()});
                choice.options.push_back(
                    {"images_and_open", Texts::tr("Files and new images").toStdString(),
                     Texts::tr("Save and open each aligned frame.").toStdString()});
            } else if (parameter.identifier == "format") {
                parameter.used_when =
                    ParameterCondition{"output", {"images", "images_and_record", "images_and_open"}};
            } else if (parameter.identifier == "overwrite") {
                parameter.used_when =
                    ParameterCondition{"output", {"images", "images_and_record", "record", "images_and_open"}};
            }
        }
        return window;
    }();
    return declaration;
}

const ProcessDeclaration& star_alignment_source_declaration() {
    return starbench::star_alignment_declaration();
}

RegistrationOptions
star_alignment_options_from(const ParameterSet& parameters,
                            const std::optional<std::filesystem::path>& reference) {
    return starbench::star_alignment_options(parameters, reference);
}

RegistrationOutput star_alignment_output_from(const ParameterSet& parameters,
                                              const std::filesystem::path& folder,
                                              const QString& suffix) {
    RegistrationOutput output = starbench::star_alignment_output(parameters);
    if (parameters.choice("output") == "open_images") {
        output.write_images = false;
        output.return_images = true;
        output.record.clear();
    } else {
        output.directory = folder;
        if (parameters.choice("output") == "images_and_open") {
            output.return_images = true;
            output.record.clear();
        }
    }
    output.suffix = suffix.toStdString();
    return output;
}

void run_star_alignment(QThreadPool& pool, QObject* receiver,
                        std::vector<std::filesystem::path> frames, RegistrationOptions options,
                        RegistrationOutput output, std::shared_ptr<std::atomic<bool>> cancel,
                        std::function<void(StarAlignmentOutcome)> done,
                        std::function<void(double)> progress, IntegrationDevice device) {
    run_in_background<StarAlignmentResult>(
        pool, receiver,
        [frames = std::move(frames), options = std::move(options), output = std::move(output),
         cancel = std::move(cancel),
         device = std::move(device)](const std::function<void(double)>& report) {
            const auto start = std::chrono::steady_clock::now();
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = report;
            // Kept open by the pool; this reference keeps it for the run as well.
            const OpenedIntegrationDevice opened = open_integration_device(device);
            context.gpu.device = opened.gpu.get();
            const bool makes_images = output.write_images || output.return_images;
            StarAlignmentResult result{register_frames(frames, options, output, context), 0.0};
            // The reference is resampled only where its channels are aligned.
            const bool resampled =
                makes_images &&
                std::any_of(result.report.frames.begin(), result.report.frames.end(),
                            [](const RegisteredFrame& frame) {
                                return frame.status == RegisteredFrame::Status::registered &&
                                       (!frame.is_reference || !frame.channels.empty());
                            });
            if (!opened.reason.isEmpty() && resampled) {
                result.report.device_note =
                    Texts::tr("The frames were resampled on the CPU: the GPU device %1 could not "
                              "be opened (%2).")
                        .arg(device.choice.name, opened.reason)
                        .toStdString();
            }
            result.seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            return result;
        },
        std::move(done), std::move(progress));
}

QString star_alignment_summary(const RegistrationReport& report, double seconds) {
    QString text =
        Texts::tr("Registered %1 of %2 frame(s) in %3 s onto %4")
            .arg(report.registered)
            .arg(report.frames.size())
            .arg(fixed(seconds, 1), report.reference.empty() ? Texts::tr("no reference")
                                                             : frame_name(report.reference));
    if (report.failed > 0) {
        text += Texts::tr(", %n failed", nullptr, static_cast<int>(report.failed));
    }
    if (report.rejected > 0) {
        text += Texts::tr(", %n left out", nullptr, static_cast<int>(report.rejected));
    }
    text += QLatin1Char('.');
    if (!report.record.empty()) {
        text += QLatin1Char(' ') + Texts::tr("Record: %1.").arg(frame_name(report.record));
    }
    return text;
}

QString star_alignment_reason(const RegisteredFrame& frame) { return reason(frame); }

QString star_alignment_channel_text(const RegisteredFrame& frame) {
    if (frame.channels.empty()) {
        return {};
    }
    const std::array<QString, 3> names{Texts::tr("red"), Texts::tr("green"), Texts::tr("blue")};
    QStringList parts;
    for (std::size_t c = 0; c < frame.channels.size(); ++c) {
        const ChannelAlignment& channel = frame.channels[c];
        const QString name = c < names.size() ? names[c] : QString::number(c + 1);
        switch (channel.fit) {
        case ChannelAlignment::Fit::none:
            parts << Texts::tr("%1 the frame's transformation (%n star(s), too few)", nullptr,
                               static_cast<int>(channel.stars))
                         .arg(name);
            break;
        case ChannelAlignment::Fit::shift:
            parts << Texts::tr("%1 shift %2, %3 px ± %4 (%5 pairs, too few for the scale)")
                         .arg(name, fixed(channel.shift_x, 2), fixed(channel.shift_y, 2),
                              fixed(channel.shift_error, 3))
                         .arg(channel.pairs);
            break;
        case ChannelAlignment::Fit::shift_and_scale:
            parts << Texts::tr("%1 shift %2, %3 px ± %4, scale %5 (%6 pairs)")
                         .arg(name, fixed(channel.shift_x, 2), fixed(channel.shift_y, 2),
                              fixed(channel.shift_error, 3), fixed(channel.scale, 5))
                         .arg(channel.pairs);
            break;
        }
    }
    return Texts::tr("Channels against the frame's transformation: %1.")
        .arg(parts.join(QStringLiteral("; ")));
}

QString undersampled_caution(double median_fwhm) {
    if (!(median_fwhm < undersampled_fwhm)) {
        return {};
    }
    return Texts::tr("The reference's stars are undersampled: their median FWHM is %1 px, below "
                     "%2 px. Resampling widens such stars and lowers their peaks, though it "
                     "keeps their light; Drizzle Integration works from the frames without "
                     "resampling them.")
        .arg(fixed(median_fwhm, 2), fixed(undersampled_fwhm, 1));
}

QStringList star_alignment_report_lines(const RegistrationReport& report) {
    QStringList lines;
    if (!report.reference.empty()) {
        lines << Texts::tr("Reference %1: %2 star(s), median FWHM %3 px (%4).")
                     .arg(frame_name(report.reference))
                     .arg(report.reference_star_count)
                     .arg(fixed(report.reference_stars.median_fwhm, 2),
                          to_qstring(report.reference_reason));
        // The engine warns where frames were resampled onto undersampled stars.
        const QString caution = undersampled_caution(report.reference_stars.median_fwhm);
        if (report.warnings.size() > (report.mosaics ? 1U : 0U) && !caution.isEmpty()) {
            lines << caution;
        }
        if (report.mosaics) {
            lines << Texts::tr("The frames are mosaics of a colour camera: registration mixes the "
                               "colours of their filters, so the results are grey. Debayer the "
                               "frames first, or use Drizzle Integration, which takes the colours "
                               "from the frames themselves.");
        }
    }
    for (const RegisteredFrame& frame : report.frames) {
        const QString name = frame_name(frame.input);
        switch (frame.status) {
        case RegisteredFrame::Status::registered: {
            if (frame.is_reference) {
                lines << (frame.channels.empty()
                              ? Texts::tr("%1: the reference, written as it is.").arg(name)
                              : Texts::tr("%1: the reference, its channels measured each "
                                          "by itself against its green.")
                                    .arg(name));
                if (!frame.channels.empty()) {
                    lines << QStringLiteral("    ") + star_alignment_channel_text(frame);
                }
                break;
            }
            QString line =
                Texts::tr("%1: %2 from %3 pairs, RMS %4 px; shift %5, %6 px, rotation %7°, "
                          "scale %8%9")
                    .arg(name, to_qstring(transform_model_identifier(frame.transform.model)))
                    .arg(frame.pairs)
                    .arg(fixed(frame.rms_residual, 3), fixed(frame.summary.shift_x, 2),
                         fixed(frame.summary.shift_y, 2), fixed(frame.summary.rotation, 3),
                         fixed(frame.summary.scale, 5),
                         frame.summary.mirrored ? Texts::tr(", mirrored") : QString());
            if (frame.transform.distortion) {
                line += Texts::tr("; distortion model of up to %1 px (RMS %2 px without it)")
                            .arg(fixed(frame.transform.distortion->largest, 2),
                                 fixed(frame.rms_without_distortion, 3));
            }
            lines << line + QLatin1Char('.');
            if (!frame.channels.empty()) {
                lines << QStringLiteral("    ") + star_alignment_channel_text(frame);
            }
            break;
        }
        case RegisteredFrame::Status::failed:
            lines << Texts::tr("%1: failed: %2").arg(name, reason(frame));
            break;
        case RegisteredFrame::Status::rejected:
            lines << Texts::tr("%1: %2").arg(name, reason(frame));
            break;
        case RegisteredFrame::Status::not_started:
            lines << Texts::tr("%1: not started.").arg(name);
            break;
        }
        for (const std::string& warning : frame.warnings) {
            lines << to_qstring(warning);
        }
    }
    if (!report.device.empty()) {
        lines << Texts::tr("Resampled on the GPU device %1: %2 frame(s).")
                     .arg(to_qstring(report.device))
                     .arg(report.device_frames);
    }
    if (!report.device_note.empty()) {
        lines << to_qstring(report.device_note);
    }
    return lines;
}

QString star_alignment_status_identifier(RegisteredFrame::Status status) {
    switch (status) {
    case RegisteredFrame::Status::registered:
        return QStringLiteral("registered");
    case RegisteredFrame::Status::failed:
        return QStringLiteral("failed");
    case RegisteredFrame::Status::rejected:
        return QStringLiteral("rejected");
    case RegisteredFrame::Status::not_started:
        break;
    }
    return QStringLiteral("not_started");
}

} // namespace starbench::app
