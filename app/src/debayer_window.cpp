// SPDX-License-Identifier: GPL-3.0-or-later

#include "debayer_window.h"

#include "file_io.h"
#include "language.h"
#include "saved_samples_text.h"

#include <starbench/colour_filter_array.h>
#include <starbench/debayer.h>
#include <starbench/frame_commands.h>

#include <QLocale>

#include <string>
#include <utility>

namespace starbench::app {

namespace {

QString numbers_text(const std::vector<double>& values) {
    QStringList parts;
    for (const double value : values) {
        parts << QLocale::c().toString(value, 'g', 3);
    }
    return parts.join(QStringLiteral(", "));
}

QString details_text(const Debayering& debayering) {
    QString text = DebayerWindow::tr("%1, %2 %3")
                       .arg(to_qstring(debayer_method_identifier(debayering.method)).toUpper(),
                            to_qstring(debayering.pattern.text()),
                            debayering.pattern_source == Debayering::PatternSource::given
                                ? DebayerWindow::tr("as chosen")
                                : DebayerWindow::tr("from the frame"));
    if (!debayering.noise.empty()) {
        text += DebayerWindow::tr(", noise %1").arg(numbers_text(debayering.noise));
    }
    if (debayering.non_finite > 0) {
        text += DebayerWindow::tr(", %n sample(s) without a value", nullptr,
                                  static_cast<int>(debayering.non_finite));
    }
    return text;
}

} // namespace

const ProcessDeclaration& debayer_declaration() {
    static const ProcessDeclaration declaration =
        translated_command_declaration(starbench::debayer_declaration());
    return declaration;
}

DebayerWindow::DebayerWindow(QThreadPool& pool, Log& log, QSettings* store, QWidget* parent)
    : FrameBatchWindow(*find_icon_command("debayer"), pool, log, store, parent) {
    Texts texts;
    texts.run = tr("Debayer");
    texts.no_frames = tr("Add the raw colour frames to debayer: Add Files, Add Folder, or drop "
                         "them on the window. Use calibrated frames, after Cosmetic "
                         "Correction.");
    texts.run_help = tr("Debayer: debayers the frames in the background and writes the results "
                        "into the output folder. The line above says what keeps it from "
                        "running.");
    texts.apply_help = tr("Apply to Active Image: debayers the active image, a raw colour "
                          "frame, and opens the result as a new image; the image stays as it "
                          "is.");
    texts.field_help[QStringLiteral("suffix")] =
        tr("Suffix: added to each frame's name for its result.");
    build(std::move(texts));
}

FrameBatchWindow::BatchWork DebayerWindow::batch_work() const {
    const ParameterSet set = parameters();
    const DebayerOptions options = starbench::debayer_options(set);
    DebayerOutput output = starbench::debayer_output(set);
    output.suffix = field(QStringLiteral("suffix")).trimmed().toStdString();
    return [options, output](const std::vector<std::filesystem::path>& frames,
                             const std::filesystem::path& folder, const ExecutionContext& context,
                             const FrameIO& io) {
        auto settings = options;
        settings.io = io;
        DebayerOutput to = output;
        to.directory = folder;
        const DebayerReport report = debayer_frames(frames, settings, to, context);
        BatchOutcome outcome;
        for (const DebayeredFrame& frame : report.frames) {
            FrameOutcome row;
            switch (frame.status) {
            case DebayeredFrame::Status::debayered:
                row.status = FrameOutcome::Status::done;
                row.outputs = frame.outputs;
                row.details = details_text(frame.debayering);
                break;
            case DebayeredFrame::Status::failed:
                row.status = FrameOutcome::Status::failed;
                // The files written before the one that failed, which stay.
                row.outputs = frame.outputs;
                break;
            case DebayeredFrame::Status::not_started:
                break;
            }
            row.error = to_qstring(frame.error);
            row.warnings = frame_batch::texts(frame.debayering.warnings);
            if (const QString limited = saved_samples_message(frame.limited); !limited.isEmpty()) {
                row.warnings << limited;
            }
            outcome.frames.push_back(std::move(row));
        }
        outcome.summary =
            tr("%1 of %n frame(s) debayered.", nullptr, static_cast<int>(report.frames.size()))
                .arg(report.debayered);
        return outcome;
    };
}

FrameBatchWindow::ImageWork DebayerWindow::image_work() const {
    const DebayerOptions options = starbench::debayer_options(parameters());
    return [options](const Image& image, const QString& name, const ExecutionContext& context) {
        const std::string text = name.toStdString();
        const auto [pattern, source] = debayer_pattern(image, options.pattern, text);
        Debayering report;
        report.pattern_source = source;
        FrameBatchImage made;
        made.image =
            debayer_image(image, pattern, options.method, report, options.measure_noise, context);
        made.base = tr("%1_debayered").arg(name_without_extension(name));
        made.origin = ImageOrigin::from(
            [&] { return tr("the debayering of %1 (%2)").arg(name, details_text(report)); });
        return made;
    };
}

} // namespace starbench::app
