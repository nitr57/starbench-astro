// SPDX-License-Identifier: GPL-3.0-or-later

#include "cosmetic_correction_window.h"

#include "file_io.h"
#include "language.h"
#include "parameter_form.h"
#include "saved_samples_text.h"
#include "star_width_text.h"

#include <starbench/cosmetic_correction.h>
#include <starbench/defects.h>
#include <starbench/frame_commands.h>
#include <starbench/line_pattern.h>

#include <QDoubleSpinBox>

#include <string>
#include <utility>

namespace starbench::app {

namespace {

const QString master_dark_key = QStringLiteral("master_dark");
const QString defect_map_key = QStringLiteral("defect_map");
const QString defect_list_key = QStringLiteral("defect_list");

QString details_text(const CosmeticCorrection& correction) {
    const DefectCorrection& d = correction.defects;
    QString text =
        CosmeticCorrectionWindow::tr("%n replaced", nullptr, static_cast<int>(d.replaced)) +
        CosmeticCorrectionWindow::tr(" (%1 hot, %2 cold; %3 from the sources, %4 "
                                     "found)")
            .arg(d.hot)
            .arg(d.cold)
            .arg(d.from_map)
            .arg(d.found);
    if (d.kept_in_stars > 0) {
        text += CosmeticCorrectionWindow::tr(", %n kept in stars", nullptr,
                                             static_cast<int>(d.kept_in_stars));
    }
    if (d.without_neighbours > 0) {
        text += CosmeticCorrectionWindow::tr(", %n without neighbours", nullptr,
                                             static_cast<int>(d.without_neighbours));
    }
    if (const QString stars = star_width_message(d.star_width); !stars.isEmpty()) {
        text += CosmeticCorrectionWindow::tr("; sharpest stars kept: %1").arg(stars);
    }
    if (correction.line_pattern) {
        text += CosmeticCorrectionWindow::tr("; line pattern: %1")
                    .arg(to_qstring(line_pattern_summary(*correction.line_pattern)));
    }
    return text;
}

QString series_line(const SeriesDefectReport& series) {
    if (!series.judged) {
        return CosmeticCorrectionWindow::tr(
                   "Defects that recur: %n frame(s), fewer than %1, so none were looked for.",
                   nullptr, static_cast<int>(series.frames))
            .arg(fewest_series_frames);
    }
    return CosmeticCorrectionWindow::tr(
               "Defects that recur in %n frame(s): %1 hot and %2 cold pixels.", nullptr,
               static_cast<int>(series.frames))
        .arg(series.hot)
        .arg(series.cold);
}

QStringList sources_lines(const CosmeticCorrectionOptions& options,
                          const CosmeticDefects& sources) {
    QStringList lines;
    if (options.master_dark) {
        lines << CosmeticCorrectionWindow::tr(
                     "Master dark: %1 hot and %2 cold pixels, %3 defective columns.")
                     .arg(sources.dark_hot)
                     .arg(sources.dark_cold)
                     .arg(sources.dark_columns);
    }
    if (options.defect_map) {
        lines << CosmeticCorrectionWindow::tr("Defect map: %n pixel(s).", nullptr,
                                              static_cast<int>(sources.from_map));
    }
    if (options.defect_list) {
        lines << CosmeticCorrectionWindow::tr("Defect list: %n pixel(s).", nullptr,
                                              static_cast<int>(sources.listed));
    }
    return lines;
}

} // namespace

const ProcessDeclaration& cosmetic_correction_declaration() {
    static const ProcessDeclaration declaration =
        translated_command_declaration(starbench::cosmetic_correction_declaration());
    return declaration;
}

CosmeticCorrectionWindow::CosmeticCorrectionWindow(QThreadPool& pool, Log& log, QSettings* store,
                                                   QWidget* parent)
    : FrameBatchWindow(*find_icon_command("cosmetic_correction"), pool, log, store, parent) {
    Texts texts;
    texts.run = tr("Correct");
    texts.no_frames = tr("Add the frames to correct: Add Files, Add Folder, or drop them on the "
                         "window. Use calibrated frames, before Debayer.");
    texts.run_help = tr("Correct: corrects the frames in the background and writes the results "
                        "into the output folder. The line above says what keeps it from "
                        "running.");
    texts.apply_help = tr("Apply to Active Image: corrects the active image and opens the "
                          "result as a new image; the image stays as it is.");
    texts.field_help[QStringLiteral("suffix")] =
        tr("Suffix: added to each frame's name for its result.");
    texts.field_help[master_dark_key] =
        tr("Master dark: its hot and cold pixels and defective columns, found with the limits "
           "of the section Master Dark, are replaced in every frame; hot pixels in a star keep "
           "their values unless they are too sharp for it.");
    texts.field_help[defect_map_key] =
        tr("Defect map: a map of the frames' size, as Calibration's defect map; its marked "
           "pixels are replaced in every frame.");
    texts.field_help[defect_list_key] =
        tr("Defect list: a text file with one defect per line, 'pixel X Y', 'column X', "
           "'column X FIRST LAST', 'row Y' or 'row Y FIRST LAST', counted from 0 at the top "
           "left pixel; text after # is ignored. Listed pixels are always replaced.");
    build(std::move(texts));
    // The sharpest stars of 0 px are chosen for each frame: said so.
    if (auto* sharpest = form().findChild<QDoubleSpinBox*>(QStringLiteral("star_fwhm"))) {
        sharpest->setSpecialValueText(tr("Automatic"));
    }
}

namespace {

CosmeticCorrectionOptions engine_options(const ParameterSet& set,
                                         std::optional<std::filesystem::path> dark,
                                         std::optional<std::filesystem::path> map,
                                         std::optional<std::filesystem::path> list) {
    CosmeticCorrectionOptions options = starbench::cosmetic_correction_options(set);
    options.master_dark = std::move(dark);
    options.defect_map = std::move(map);
    options.defect_list = std::move(list);
    return options;
}

} // namespace

QString CosmeticCorrectionWindow::command_problem() const {
    if (!parameters().boolean("detect") && !parameters().boolean("line_pattern") &&
        !file_field(master_dark_key) && !file_field(defect_map_key) &&
        !file_field(defect_list_key)) {
        return tr("Nothing to correct: choose a master dark, a defect map or a defect list, "
                  "find defects in each frame, or remove the line pattern.");
    }
    return star_fwhm_problem(parameters().real("star_fwhm"));
}

FrameBatchWindow::BatchWork CosmeticCorrectionWindow::batch_work() const {
    const ParameterSet set = parameters();
    const CosmeticCorrectionOptions options = engine_options(
        set, file_field(master_dark_key), file_field(defect_map_key), file_field(defect_list_key));
    CosmeticOutput output = starbench::cosmetic_correction_output(set);
    output.suffix = field(QStringLiteral("suffix")).trimmed().toStdString();
    return [options, output](const std::vector<std::filesystem::path>& frames,
                             const std::filesystem::path& folder, const ExecutionContext& context,
                             const FrameIO& io) {
        auto settings = options;
        settings.io = io;
        CosmeticOutput to = output;
        to.directory = folder;
        const CosmeticReport report = cosmetic_correct_frames(frames, settings, to, context);
        BatchOutcome outcome;
        outcome.lines = sources_lines(options, report.sources);
        if (report.series) {
            outcome.lines << series_line(*report.series);
        }
        outcome.warnings = frame_batch::texts(report.sources.warnings);
        for (const CosmeticFrame& frame : report.frames) {
            FrameOutcome row;
            switch (frame.status) {
            case CosmeticFrame::Status::corrected:
                row.status = FrameOutcome::Status::done;
                if (!frame.output.empty()) {
                    row.outputs = {frame.output};
                }
                row.details = details_text(frame.correction);
                if (const QString warning = star_width_warning(frame.correction.defects.star_width);
                    !warning.isEmpty()) {
                    row.warnings << warning;
                }
                break;
            case CosmeticFrame::Status::failed:
                row.status = FrameOutcome::Status::failed;
                break;
            case CosmeticFrame::Status::not_started:
                break;
            }
            row.error = to_qstring(frame.error);
            // What an integer sample format limited in the result.
            if (const QString limited = saved_samples_message(frame.limited); !limited.isEmpty()) {
                row.warnings << limited;
            }
            outcome.frames.push_back(std::move(row));
        }
        outcome.summary =
            tr("%1 of %n frame(s) corrected.", nullptr, static_cast<int>(report.frames.size()))
                .arg(report.corrected);
        return outcome;
    };
}

FrameBatchWindow::ImageWork CosmeticCorrectionWindow::image_work() const {
    CosmeticCorrectionOptions options =
        engine_options(parameters(), file_field(master_dark_key), file_field(defect_map_key),
                       file_field(defect_list_key));
    capture_sources(options.io);
    return [options](const Image& image, const QString& name, const ExecutionContext& context) {
        check_cosmetic_sources(options);
        const CosmeticDefects sources = cosmetic_defects(options, image.width(), image.height(),
                                                         image.channels(), context.part(0.0, 0.2));
        FrameBatchImage made;
        made.image = image;
        const CosmeticCorrection correction =
            cosmetic_correct_image(made.image, sources.map.empty() ? nullptr : &sources.map,
                                   options, nullptr, context.part(0.2, 1.0));
        made.base = tr("%1_cc").arg(name_without_extension(name));
        made.origin = ImageOrigin::from([&] {
            return tr("the cosmetic correction of %1 (%2)").arg(name, details_text(correction));
        });
        return made;
    };
}

} // namespace starbench::app
