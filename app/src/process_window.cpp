// SPDX-License-Identifier: GPL-3.0-or-later

#include "process_window.h"

#include "background.h"
#include "black_point_line.h"
#include "colour_calibration_panel.h"
#include "colour_ranges_panel.h"
#include "compute_devices.h"
#include "continuum_panel.h"
#include "curve_editor.h"
#include "dual_band_panel.h"
#include "faint_star_panel.h"
#include "file_io.h"
#include "form_layout.h"
#include "geometry_panel.h"
#include "gradient_grid.h"
#include "halo_panel.h"
#include "header_editor.h"
#include "help_tip.h"
#include "icons.h"
#include "image_session.h"
#include "layer_input.h"
#include "licence_dialog.h"
#include "mask_brush_tool.h"
#include "match_panel.h"
#include "multiscale_editor.h"
#include "object_catalogue_panel.h"
#include "parameter_form.h"
#include "poster_panel.h"
#include "process_catalogue.h"
#include "process_help.h"
#include "process_icon_handle.h"
#include "script_processes.h"
#include "small_widgets.h"
#include "step_feedback.h"
#include "style.h"
#include "target_line.h"

#include <starbench/background_model_check.h>
#include <starbench/colour_ranges.h>
#include <starbench/continuum.h>
#include <starbench/dual_band.h>
#include <starbench/external_tools.h>
#include <starbench/field_matching.h>
#include <starbench/geometry.h>
#include <starbench/halo_findings.h>
#include <starbench/header_keywords.h>
#include <starbench/lrgb_combine.h>
#include <starbench/pixel_math_images.h>
#include <starbench/sky_mosaic.h>
#include <starbench/stretch_curve.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMdiSubWindow>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QStyle>
#include <QTextCursor>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

constexpr const char* help_property = "starbench_help";

/// Widest name of a layer in the target line, in average characters.
constexpr int target_name_characters = 28;

/// How long the settings of a bound window stay unchanged before they are stored.
constexpr int default_settle_delay = 400;

/// The check that the apply button shows after an applied step: in the colour of the button's
/// words on the accent, as an icon of the program's set would not be.
QIcon done_icon(const QWidget& button) {
    const int side = button.style()->pixelMetric(QStyle::PM_ButtonIconSize, nullptr, &button);
    const qreal ratio = button.devicePixelRatioF();
    QPixmap pixmap(QSize(side, side) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    draw_icon(painter, Icon::check, QRectF(0.0, 0.0, side, side), on_accent_colour());
    painter.end();
    QIcon icon;
    for (const QIcon::Mode mode : {QIcon::Normal, QIcon::Active, QIcon::Selected}) {
        icon.addPixmap(pixmap, mode);
    }
    return icon;
}

QString layer_line_help() {
    return ProcessWindow::tr(
        "The adjustment layer acts continuously: a change of the settings shows at once and is "
        "stored in the layer when you let go. One run of changes is one step of the history, "
        "which undo takes back. The pixels below stay as they are.");
}

QString flatten_help() {
    return ProcessWindow::tr(
        "Flatten: puts what the adjustment layer does into the pixels of the layer below it and "
        "removes the adjustment layer, as one step that you can undo. The image looks the same. "
        "Where several layers make up what the adjustment layer acts on, they become one.");
}

/// What the problem line says while the licence of the tool named waits for acceptance: before
/// a decision, and after a decline.
QStringList licence_texts(const QString& name) {
    return {ProcessWindow::tr("%1 runs only after you have accepted its licence agreement: Apply "
                              "shows it first.")
                .arg(name),
            ProcessWindow::tr("You declined the licence agreement of %1, so %1 does not run. "
                              "Apply shows the agreement again.")
                .arg(name)};
}

/// The choice of the Result box of a process that can also make new images: the label of the
/// choice that changes the target and of the one that makes new images, which of the two comes
/// first and is chosen in a new window, the help of the box, whether the new images are made
/// from the target, the apply button's tip for it (%1 the target's name, where it has one) and
/// the message while they are made; none for every other process.
struct NewImageChoice {
    QString target_label;
    QString label;
    bool new_image_first = false;
    QString help;
    bool from_target = false;
    QString tip;
    QString making;
};

std::optional<NewImageChoice> new_image_choice(const ProcessDeclaration& declaration) {
    const std::string_view identifier = declaration.identifier;
    if (identifier == lrgb_process_identifier) {
        return NewImageChoice{
            .target_label = ProcessWindow::tr("Change the target image"),
            .label = ProcessWindow::tr("Make a new image"),
            .help = ProcessWindow::tr(
                "Result: Change the target image combines the chosen images with the target, a "
                "colour image. Make a new image makes a colour image from the chosen red, green "
                "and blue images and, if one is chosen, the luminance image; it needs no "
                "target."),
            .from_target = false,
            .tip = ProcessWindow::tr("Apply: makes a new image from the chosen images."),
            .making = ProcessWindow::tr("Making the new image...")};
    }
    if (identifier == dual_band_identifier) {
        return NewImageChoice{
            .target_label = ProcessWindow::tr("Change the target image"),
            .label = ProcessWindow::tr("Open the lines as new images"),
            .help = ProcessWindow::tr(
                "Result: Change the target image puts H-alpha into its red channel and O III into "
                "green and blue. Open the lines as new images leaves the target as it is and "
                "opens H-alpha and O III as two grey images, named after it with _Ha and _OIII, "
                "with its header and plate solution, for Combine Channels, Pixel Math or Linear "
                "Fit."),
            .from_target = true,
            .tip = ProcessWindow::tr("Apply: opens the lines of %1 as new images."),
            .making = ProcessWindow::tr("Making the new images...")};
    }
    if (identifier == pixel_math_identifier) {
        return NewImageChoice{
            .target_label = ProcessWindow::tr("Change the target image"),
            .label = ProcessWindow::tr("Make a new image"),
            .help = ProcessWindow::tr(
                "Result: Change the target image replaces its samples and keeps its channels. "
                "Make a new image leaves the target as it is and opens the result as a new image "
                "of its size: grey where by_channel gives one value, colour where it gives three, "
                "and otherwise with the most channels among the target and the images the "
                "expression reads without naming a channel. So three grey images make a colour "
                "image without a colour image to start from."),
            .from_target = true,
            .tip = ProcessWindow::tr("Apply: makes a new image from the expression on %1; %1 "
                                     "stays as it is."),
            .making = ProcessWindow::tr("Making the new image...")};
    }
    if (identifier == join_fields_identifier) {
        // The mosaic of the chosen fields first: joined into the target, the target is replaced.
        return NewImageChoice{
            .target_label = ProcessWindow::tr("Change the target image"),
            .label = ProcessWindow::tr("Make a new image"),
            .new_image_first = true,
            .help = ProcessWindow::tr(
                "Result: Make a new image joins the chosen fields into a new image, the mosaic; "
                "it needs no target, and the fields stay as they are. Change the target image "
                "joins the target with the chosen fields and replaces it by the mosaic."),
            .from_target = false,
            .tip = ProcessWindow::tr("Apply: joins the chosen fields into a new image."),
            .making = ProcessWindow::tr("Joining the fields...")};
    }
    if (declaration.makes_selection) {
        // A mask image first: worked on as an image, then attached as a mask or the selection.
        return NewImageChoice{
            .target_label = ProcessWindow::tr("Select in the target image"),
            .label = ProcessWindow::tr("Make a mask image"),
            .new_image_first = true,
            .help = ProcessWindow::tr(
                "Result: Make a mask image leaves the target as it is and opens a grey image of "
                "its size, white where the selection would select, to work on as any image; "
                "dragged by its name onto a layer in the layers panel it becomes the layer's "
                "mask, with Shift onto the image its selection. Select in the target image makes "
                "the selection at once."),
            .from_target = true,
            .tip = ProcessWindow::tr("Apply: opens what the process selects in %1 as a new mask "
                                     "image; %1 stays as it is."),
            .making = ProcessWindow::tr("Making the mask image...")};
    }
    return std::nullopt;
}

/// What the preview note says of a quick result (ImageSession::quick_preview) of the kind and
/// stride, approximate or not (QuickPreview::approximate), while the full preview follows or
/// waits for Full Preview (whose button then says the rest). Short, so that it takes one line
/// of the window.
QString quick_note(ReducedPreview kind, bool approximate, std::size_t stride, bool waits) {
    const int k = static_cast<int>(stride);
    if (kind == ReducedPreview::scaled) {
        return waits ? ProcessWindow::tr("Preview: reduced to 1/%1, lengths scaled.").arg(k)
                     : ProcessWindow::tr("Preview: reduced to 1/%1, lengths scaled; full follows.")
                           .arg(k);
    }
    if (approximate) {
        // A layer above the change ran with what it measured before the change.
        if (stride == 1) {
            return waits
                       ? ProcessWindow::tr("Preview: the part in view, approximate.")
                       : ProcessWindow::tr("Preview: the part in view, approximate; full follows.");
        }
        return waits ? ProcessWindow::tr("Preview: reduced to 1/%1, approximate.").arg(k)
                     : ProcessWindow::tr("Preview: reduced to 1/%1, approximate; full follows.")
                           .arg(k);
    }
    if (stride == 1) {
        return waits ? ProcessWindow::tr("Preview: the part in view, full resolution.")
                     : ProcessWindow::tr("Preview: the part in view; the whole follows.");
    }
    // The means of blocks of stride by stride pixels: exact at no pixel.
    return waits ? ProcessWindow::tr("Preview: reduced to 1/%1.").arg(k)
                 : ProcessWindow::tr("Preview: reduced to 1/%1; full follows.").arg(k);
}

/// What Gradient Removal's check of its polynomial background model warns about, with the
/// figures of the channel whose darkest cells lie deepest and what to try (the words of the
/// engine's caution, shorter); empty where it did not warn.
QString model_check_message(const GradientRemovalFindings& findings) {
    const GradientModelCheck* worst = nullptr;
    int warned = 0;
    for (const GradientModelCheck& check : findings.channels) {
        if (check.warned) {
            ++warned;
            if (worst == nullptr || check.depth / check.noise > worst->depth / worst->noise) {
                worst = &check;
            }
        }
    }
    if (worst == nullptr) {
        for (const auto& sample : findings.samples) {
            if (const auto advice = GradientGrid::advice(sample, findings.flexible);
                !advice.isEmpty()) {
                return advice;
            }
        }
        return {};
    }
    const QString depth = QString::number(worst->depth / worst->noise, 'f', 1);
    const QString range = QString::number(worst->range / worst->noise, 'f', 1);
    const QString found =
        findings.channels.size() == 1
            ? ProcessWindow::tr("The background model may hold light of an object, such as a "
                                "nebula that fills the frame: the darkest cells lie %1 noise "
                                "widths below it, and it spans %2 noise widths.")
                  .arg(depth, range)
            : ProcessWindow::tr("The background model of %1 of the %2 channels may hold light "
                                "of an object, such as a nebula that fills the frame: in the "
                                "worst the darkest cells lie %3 noise widths below it, and it "
                                "spans %4 noise widths.")
                  .arg(warned)
                  .arg(findings.channels.size())
                  .arg(depth, range);
    QString advice;
    if (findings.degree <= 1) {
        advice = ProcessWindow::tr("Compare Result: Background model with the image: if it shows "
                                   "the object, try Method: By reference; if it shows a gradient "
                                   "that it does not follow, a higher degree or Method: Flexible "
                                   "surface.");
    } else if (findings.degree >= gradient_removal_highest_degree) {
        advice = ProcessWindow::tr("Compare Result: Background model with the image: if it shows "
                                   "the object, try a lower degree or Method: By reference; if "
                                   "it shows a gradient that it does not follow, Method: "
                                   "Flexible surface.");
    } else {
        advice = ProcessWindow::tr("Compare Result: Background model with the image: if it shows "
                                   "the object, try a lower degree or Method: By reference; if "
                                   "it shows a gradient that it does not follow, a higher degree "
                                   "or Method: Flexible surface.");
    }
    return found + QLatin1Char(' ') + advice;
}

/// The longest messages of the check of model_check_message, for the place of the messages.
QStringList model_check_messages() {
    QStringList messages;
    for (const std::size_t degree :
         {std::size_t{1}, std::size_t{2}, gradient_removal_highest_degree}) {
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            GradientRemovalFindings findings{.degree = degree, .channels = {}, .warnings = {}};
            for (std::size_t c = 0; c < channels; ++c) {
                findings.channels.push_back(GradientModelCheck{.channel = {},
                                                               .noise = 1.0,
                                                               .range = 888.8,
                                                               .depth = 88.8,
                                                               .measuring = 0.0,
                                                               .warned = true});
            }
            messages << model_check_message(findings);
        }
    }
    return messages;
}

/// The longest messages of sample_range_message for a process, for the place of the messages:
/// what a bridge limited, or what Pixel Math's result holds, with every part at large counts.
QStringList sample_range_messages(bool limited) {
    SampleRangeFindings findings;
    findings.kind =
        limited ? SampleRangeFindings::Kind::limited : SampleRangeFindings::Kind::computed;
    findings.tool = "RC-Astro";
    findings.count = SampleRangeCount{.above = 88888888,
                                      .highest = -8.888e+38,
                                      .below = 88888888,
                                      .lowest = -8.888e+38,
                                      .infinite = 88888888,
                                      .without_value = 88888888};
    return {ProcessWindow::sample_range_message(findings)};
}

/// What Halo Removal's cautions about one star say, one line each, shorter than the engine's
/// words; the cautions of the whole run are left to halo_message.
QStringList halo_star_lines(const HaloRemovalFindings& findings) {
    QStringList lines;
    const auto number = [](double value, int decimals) {
        return QString::number(value, 'f', decimals);
    };
    for (const HaloCaution kind : findings.caution_kinds) {
        switch (kind) {
        case HaloCaution::no_room:
            lines << ProcessWindow::tr("The halo could not be measured: the reach of %1 pixels "
                                       "leaves no room outside the star's core of %2 pixels. "
                                       "Nothing is subtracted.")
                         .arg(number(findings.reach, 0), number(findings.core_radius, 0));
            break;
        case HaloCaution::no_background:
            lines << ProcessWindow::tr("The halo could not be measured: too little sky lies "
                                       "between the reach and 1.25 times it inside the frame. "
                                       "Nothing is subtracted.");
            break;
        case HaloCaution::no_rings:
            lines << ProcessWindow::tr("The halo could not be measured: too few rings between the "
                                       "core and the reach have pixels without a mask. Nothing is "
                                       "subtracted.");
            break;
        case HaloCaution::no_star:
            lines << ProcessWindow::tr("No star stands out near the position: the halo was "
                                       "measured about the position as given.");
            break;
        case HaloCaution::edge:
            lines << ProcessWindow::tr("The reach of %1 pixels crosses the edge of the frame, %2 "
                                       "pixels from the halo's centre: the rings are measured on "
                                       "part of the circle.")
                         .arg(number(findings.reach, 0), number(findings.edge_distance, 0));
            break;
        case HaloCaution::centre_at_bound:
            lines << ProcessWindow::tr("The halo centre lies at the bound of %1 pixels: a larger "
                                       "Centre bound may find it farther off.")
                         .arg(number(findings.centre_bound, 0));
            break;
        case HaloCaution::stretched: {
            const double level =
                findings.background.empty()
                    ? 0.0
                    : *std::max_element(findings.background.begin(), findings.background.end());
            lines << ProcessWindow::tr("The image looks stretched (its background lies at %1): "
                                       "the process expects linear data.")
                         .arg(number(level, 2));
            break;
        }
        case HaloCaution::below_background: {
            std::size_t worst = 0;
            for (std::size_t c = 1; c < findings.below_background.size(); ++c) {
                if (findings.below_background[c] - findings.below_background_beyond[c] >
                    findings.below_background[worst] - findings.below_background_beyond[worst]) {
                    worst = c;
                }
            }
            if (worst < findings.below_background.size()) {
                lines << ProcessWindow::tr("%1 % of the pixels within the reach end more than 2 "
                                           "widths below the background, %2 % beyond it: the halo "
                                           "may be over-subtracted. Compare Result: Halo model.")
                             .arg(number(100.0 * findings.below_background[worst], 1),
                                  number(100.0 * findings.below_background_beyond[worst], 1));
            }
            break;
        }
        case HaloCaution::no_disc:
            lines << ProcessWindow::tr("No reflection disc stands out near where it was sought: "
                                       "none is subtracted. Give Disc x and Disc y near its "
                                       "centre where one is seen.");
            break;
        case HaloCaution::disc_at_bound:
            if (findings.disc.at_bound) {
                lines << ProcessWindow::tr("The disc's centre lies at the bound of %1 pixels, so "
                                           "none is subtracted: Disc x and Disc y nearer its "
                                           "centre, or a larger Disc bound, may find it.")
                             .arg(number(findings.disc.bound, 0));
            } else {
                lines << ProcessWindow::tr("The disc's outer radius of %1 pixels is the largest "
                                           "the reach allows, so none is subtracted: a larger "
                                           "Reach measures it whole.")
                             .arg(number(findings.disc.outer, 0));
            }
            break;
        case HaloCaution::same_star:
            lines << ProcessWindow::tr("The position finds the same star as star %1: it is "
                                       "measured once.")
                         .arg(findings.same_as.value_or(0) + 1);
            break;
        case HaloCaution::own_shape:
            if (std::isfinite(findings.shape_misfit)) {
                lines << ProcessWindow::tr("Its halo differs from the shape the stars share (worse "
                                           "by %1 per ring): it keeps its own shape.")
                             .arg(number(findings.shape_misfit, 1));
            } else {
                lines << ProcessWindow::tr("Too few of its rings stand above the background to "
                                           "share the shape of the others: it keeps its own.");
            }
            break;
        case HaloCaution::shape_refused:
        case HaloCaution::not_settled:
            // The whole run's, in halo_message.
            break;
        }
    }
    return lines;
}

/// What Halo Removal's cautions say, one line each, shorter than the engine's words; empty where
/// it gave none. With several stars each star's lines begin with its number.
QString halo_message(const HaloRemovalFindings& findings) {
    QStringList lines;
    if (findings.stars.size() > 1) {
        for (const HaloRemovalFindings& star : findings.stars) {
            for (const QString& line : halo_star_lines(star)) {
                lines << ProcessWindow::tr("Star %1: %2").arg(star.index + 1).arg(line);
            }
        }
    } else {
        lines = halo_star_lines(findings);
    }
    for (const HaloCaution kind : findings.caution_kinds) {
        if (kind == HaloCaution::shape_refused) {
            lines << ProcessWindow::tr("Wing shape Shared needs at least two measured stars whose "
                                       "rings fit one shape: each star keeps its own.");
        } else if (kind == HaloCaution::not_settled) {
            lines << ProcessWindow::tr("The stars' models still changed after %1 passes: where "
                                       "their halos overlap they may be separated only roughly.")
                         .arg(findings.passes);
        }
    }
    return lines.join(QLatin1Char('\n'));
}

/// The longest messages of halo_message, for the place of the messages.
QStringList halo_messages() {
    HaloRemovalFindings findings;
    findings.reach = 8888.0;
    findings.core_radius = 888.0;
    findings.edge_distance = 8888.0;
    findings.centre_bound = 88.0;
    findings.background = {0.88};
    findings.below_background = {0.888};
    findings.below_background_beyond = {0.888};
    findings.disc.bound = 888.0;
    findings.disc.outer = 8888.0;
    QStringList messages;
    for (const auto& kinds : std::vector<std::vector<HaloCaution>>{
             {HaloCaution::no_star, HaloCaution::no_room},
             {HaloCaution::no_star, HaloCaution::no_background},
             {HaloCaution::no_star, HaloCaution::no_rings},
             {HaloCaution::edge, HaloCaution::below_background},
             {HaloCaution::centre_at_bound, HaloCaution::stretched},
             {HaloCaution::no_star, HaloCaution::edge},
             {HaloCaution::edge, HaloCaution::no_disc},
             {HaloCaution::centre_at_bound, HaloCaution::disc_at_bound}}) {
        findings.caution_kinds = kinds;
        for (const bool at_bound : {false, true}) {
            findings.disc.at_bound = at_bound;
            messages << halo_message(findings);
        }
    }
    // Several stars: a caution of one star and one of the whole run, two lines as above (more
    // cautions are cut, whole in the tooltip).
    findings.same_as = 88;
    findings.shape_misfit = 888.8;
    findings.passes = 88;
    for (const auto& [kind, run] : std::vector<std::pair<HaloCaution, HaloCaution>>{
             {HaloCaution::edge, HaloCaution::not_settled},
             {HaloCaution::own_shape, HaloCaution::shape_refused},
             {HaloCaution::same_star, HaloCaution::not_settled}}) {
        HaloRemovalFindings star = findings;
        star.index = 88;
        star.caution_kinds = {kind};
        HaloRemovalFindings quiet = findings;
        quiet.caution_kinds = {};
        HaloRemovalFindings several = findings;
        several.stars = {star, quiet};
        several.caution_kinds = {kind, run};
        messages << halo_message(several);
    }
    findings.caution_kinds = {HaloCaution::own_shape};
    findings.shape_misfit = std::nan("");
    messages << halo_message(findings);
    return messages;
}

/// Whether a stretch still has defaults with which it changes nothing. Arcsinh Stretch and the
/// others start with settings that show what they do.
bool changes_nothing_yet(const Process& process, const ParameterSet& parameters) {
    const std::string& identifier = process.declaration().identifier;
    return (identifier == "midtone_stretch" || identifier == "generalised_hyperbolic_stretch") &&
           parameters == process.default_parameters();
}

} // namespace

QString ProcessWindow::sample_range_message(const SampleRangeFindings& findings) {
    const SampleRangeCount& count = findings.count;
    const auto figure = [](double value) { return QString::number(value, 'g', 4); };
    const QString factor = QString::number(sample_range_scale(count.highest), 'g', 15);
    // A count as Qt's numerus takes it: the count itself where an int holds it, otherwise one
    // with the same last six digits, which choose the form in every language; the count shows
    // in full as %1.
    const auto form = [](std::size_t n) {
        constexpr std::size_t largest = 2'000'000'000;
        return static_cast<int>(n <= largest ? n : 1'000'000 + n % 1'000'000);
    };
    const auto number = [](std::size_t n) { return QString::number(static_cast<qulonglong>(n)); };
    QStringList parts;
    if (findings.kind == SampleRangeFindings::Kind::limited) {
        if (count.empty()) {
            return {};
        }
        if (count.above > 0) {
            parts << tr("%1 sample(s) above 1 (the highest %2) became 1", nullptr,
                        form(count.above))
                         .arg(number(count.above), figure(count.highest));
        }
        if (count.below > 0) {
            parts << tr("%1 sample(s) below 0 (the lowest %2) became 0", nullptr, form(count.below))
                         .arg(number(count.below), figure(count.lowest));
        }
        if (count.infinite > 0) {
            parts << tr("%1 infinite sample(s) became 1 or 0", nullptr, form(count.infinite))
                         .arg(number(count.infinite));
        }
        if (count.without_value > 0) {
            parts << tr("%1 sample(s) without a value became 0", nullptr, form(count.without_value))
                         .arg(number(count.without_value));
        }
        const QString tool = to_qstring(findings.tool);
        QString text = tr("Before %1 saw the image, Starbench limited it to 0 to 1: %2.")
                           .arg(tool, parts.join(QStringLiteral("; ")));
        // What the tool did not see; its result is its own.
        if (count.above > 0 && count.below > 0) {
            text += QLatin1Char(' ') +
                    tr("What lay above 1 or below 0 is lost to the result of %1.").arg(tool);
        } else if (count.above > 0) {
            text +=
                QLatin1Char(' ') + tr("What lay above 1 is lost to the result of %1.").arg(tool);
        } else if (count.below > 0) {
            text +=
                QLatin1Char(' ') + tr("What lay below 0 is lost to the result of %1.").arg(tool);
        } else if (count.infinite > 0) {
            text += QLatin1Char(' ') +
                    tr("The infinite values are lost to the result of %1.").arg(tool);
        }
        if (count.above > 0) {
            text += QLatin1Char(' ') + tr("If those values matter, scale the image down before "
                                          "this step and back up after it, for instance with "
                                          "Pixel Math: v / %1 before, v * %1 after.")
                                           .arg(factor);
        }
        return text;
    }
    QStringList sentences;
    if (count.above > 0 || count.below > 0) {
        if (count.above > 0) {
            parts << tr("%1 sample(s) above 1 (the highest %2)", nullptr, form(count.above))
                         .arg(number(count.above), figure(count.highest));
        }
        if (count.below > 0) {
            parts << tr("%1 sample(s) below 0 (the lowest %2)", nullptr, form(count.below))
                         .arg(number(count.below), figure(count.lowest));
        }
        const QString listed = parts.join(QStringLiteral("; "));
        // Counted over the whole image: a selection or a mask keeps what lay there. Dividing
        // brings the samples above 1 within 0 to 1, not those below 0.
        if (count.below == 0) {
            sentences << tr("The expression gave samples outside 0 to 1, counted over the whole "
                            "image before any selection or mask: %1. Where the image takes them "
                            "it keeps them; to keep the result within 0 to 1, write the "
                            "expression inside clamp(..., 0, 1), or scale it down, as (...) / %2 "
                            "does.")
                             .arg(listed, factor);
        } else if (count.above == 0) {
            sentences << tr("The expression gave samples outside 0 to 1, counted over the whole "
                            "image before any selection or mask: %1. Where the image takes them "
                            "it keeps them; to keep the result within 0 to 1, write the "
                            "expression inside clamp(..., 0, 1).")
                             .arg(listed);
        } else {
            sentences << tr("The expression gave samples outside 0 to 1, counted over the whole "
                            "image before any selection or mask: %1. Where the image takes them "
                            "it keeps them; to keep the result within 0 to 1, write the "
                            "expression inside clamp(..., 0, 1). Scaling it down, as (...) / %2 "
                            "does, brings the samples above 1 within 0 to 1 but leaves those "
                            "below 0 below it.")
                             .arg(listed, factor);
        }
        parts.clear();
    }
    if (count.infinite > 0 || count.without_value > 0) {
        if (count.infinite > 0) {
            parts << tr("%1 infinite sample(s)", nullptr, form(count.infinite))
                         .arg(number(count.infinite));
        }
        if (count.without_value > 0) {
            parts << tr("%1 sample(s) without a value", nullptr, form(count.without_value))
                         .arg(number(count.without_value));
        }
        // "Names": also a sample named in a branch of if() that the pixel does not take.
        sentences << tr("The expression made %1 where the samples it names had values, which is "
                        "often a mistake, such as a division by 0. if(finite(...), ..., 0) puts "
                        "0 in place of an infinite value or none that the expression gives; a "
                        "value too large for the image (beyond about 3.4e38) becomes infinite "
                        "only when it is stored, which clamp(..., -1e38, 1e38) prevents.")
                         .arg(parts.join(QStringLiteral("; ")));
    }
    return sentences.join(QLatin1Char(' '));
}

ProcessWindow::ProcessWindow(const Process& process, ComputeDevices& devices, QWidget* parent)
    : QWidget(parent), process_(process), devices_(devices) {
    const ProcessDeclaration& declaration = process_.declaration();
    // A window that serves more than one process bears the name of the first.
    const Process* serving = find_process(window_process(declaration.identifier));
    setWindowTitle(to_qstring((serving != nullptr ? *serving : process_).declaration().label));
    setObjectName(QStringLiteral("process_") + to_qstring(declaration.identifier));

    form_ = new ParameterForm(declaration, this);
    if (auto* editor = form_->target_editor()) {
        editor->follow_preview(nullptr, this);
        connect(this, &ProcessWindow::target_changed, editor,
                [this, editor](ImageSession* session) { editor->follow_preview(session, this); });
    }
    // Its host keeps the window within the workspace or the screen: where the settings do not
    // fit there, they scroll between the plot and the command row.
    form_->allow_scrolling();

    // The problem line and the message line come and go in one place of fixed height, kept
    // whether they show or not, so that the window keeps its size and its buttons their place.
    message_place_ = new SteadyTextPlace(this);
    message_place_->setObjectName(QStringLiteral("messages"));
    message_place_->set_least_lines(2);
    problem_label_ = message_place_->add_text(QStringLiteral("problem"), problem_colour());
    message_label_ = message_place_->add_text(QStringLiteral("message"), text_colour());

    QString combination_help;
    if (declaration.makes_selection) {
        combination_ = new QComboBox(this);
        combination_->setObjectName(QStringLiteral("combination"));
        combination_->addItem(tr("Replace the selection"),
                              static_cast<int>(SelectionCombination::replace));
        combination_->addItem(tr("Add to the selection"),
                              static_cast<int>(SelectionCombination::add));
        combination_->addItem(tr("Subtract from the selection"),
                              static_cast<int>(SelectionCombination::subtract));
        combination_->addItem(tr("Intersect with the selection"),
                              static_cast<int>(SelectionCombination::intersect));
        // A setting of the window among those of the process, in the same columns.
        form_->add_row(tr("New selection"), combination_);
        combination_help =
            tr("New selection: how it combines with the selection the image has, with old "
               "weight s and new weight r. Replace drops the old one; add gives s + (1 - s) r, "
               "subtract s (1 - r), intersect s r. Without a selection the new one is taken as "
               "it is. A mask image holds the new selection alone, as Replace gives it.");
        connect(combination_, &QComboBox::currentIndexChanged, this, [this] {
            clear_preview_failure();
            request_preview();
        });
    }

    QString removed_help;
    if (const auto part = process_.takes_out(process_.default_parameters())) {
        removed_ = new QComboBox(this);
        removed_->setObjectName(QStringLiteral("removed_part"));
        removed_->addItem(tr("Not kept"), static_cast<int>(RemovedPart::discarded));
        removed_->addItem(tr("As a layer above, added"), static_cast<int>(RemovedPart::added));
        removed_->addItem(tr("As a layer above, screened"),
                          static_cast<int>(RemovedPart::screened));
        removed_->addItem(tr("As a separate image, added"),
                          static_cast<int>(RemovedPart::image_added));
        removed_->addItem(tr("As a separate image, screened"),
                          static_cast<int>(RemovedPart::image_screened));
        removed_->setCurrentIndex(removed_->findData(static_cast<int>(standard_removed_part)));
        // A setting of the window among those of the process, in the same columns.
        form_->add_row(to_qstring(*part), removed_);
        removed_help =
            tr("%1: what becomes of the part the process takes out of the image. Kept as a "
               "layer, it lies directly above the layer the process acts on, from the same run, "
               "so that both together show the image as it was. Kept as a separate image, it "
               "opens in a window of its own, unsaved. Added: the image minus the result, to "
               "put back with the blend mode Add; fits a linear image. Screened: the part that "
               "the blend mode Screen puts back; fits a stretched image.")
                .arg(to_qstring(*part));
    }

    QString kept_model_help;
    if (const auto fitted = process_.fitted_model(process_.default_parameters())) {
        kept_model_ = new QComboBox(this);
        kept_model_->setObjectName(QStringLiteral("kept_model"));
        kept_model_->addItem(tr("Not kept"), static_cast<int>(ModelKept::none));
        kept_model_->addItem(tr("As a separate image"),
                             static_cast<int>(ModelKept::separate_image));
        kept_model_->addItem(tr("As a layer that corrects"), static_cast<int>(ModelKept::layer));
        // A setting of the window among those of the process, in the same columns.
        const QString name = to_qstring(fitted->name);
        form_->add_row(name, kept_model_);
        kept_model_help =
            tr("%1: what becomes of the fitted %2. Not kept: the image is corrected. As a "
               "separate image: the image is corrected, and the %2 opens in a window of its "
               "own, unsaved. As a layer that corrects: the layer stays as it is, and a new "
               "layer directly above it holds the correction with the blend mode Subtract "
               "(Divide for the correction Divide), so that the image shows corrected; fade, "
               "mask or hide that layer to judge the correction. A process applied afterwards "
               "acts on the active layer, which still holds the uncorrected pixels, and a "
               "stretch of it no longer fits the layer made from the linear data: merge the "
               "layer down (Layer › Merge Down) before going on, which gives exactly the "
               "corrected image.")
                .arg(name, name.toLower());
    }

    if (declaration.identifier == statistical_stretch_identifier) {
        // What the black points clip, below the setting that places them.
        black_point_line_ = new BlackPointLine(*form_, this);
        form_->add_row(BlackPointLine::label_text(), black_point_line_,
                       QStringLiteral("shadow_clipping"));
    }

    // The bottom of the window: the target line, with the pin at its right end, and below it the
    // command row: Keep as Icon and the preview at the left, Reset and the apply button at the
    // right, whose place the progress and Cancel take while a step runs. A window bound to an
    // adjustment layer says in the target line what it is bound to and offers to flatten the
    // layer in the place of the apply button.
    reset_button_ = new QPushButton(tr("Reset"), this);
    reset_button_->setObjectName(QStringLiteral("reset"));
    set_button_look(*reset_button_, ButtonLook::quiet);
    keep_button_ = new ProcessIconHandle(
        [this] {
            ProcessIcon icon{&process_, form_->parameters(),
                             to_qstring(process_.declaration().label), std::nullopt};
            // The choices of the window go with the settings, as the boxes show them (also
            // while a box is disabled for the image of the moment).
            if (removed_ != nullptr) {
                icon.removed = static_cast<RemovedPart>(removed_->currentData().toInt());
            }
            if (kept_model_ != nullptr) {
                icon.model = static_cast<ModelKept>(kept_model_->currentData().toInt());
            }
            icon.combination = combination();
            icon.mask_image = process_.declaration().makes_selection && makes_new_image();
            return icon;
        },
        this);
    // Settings that fail the process's check, whatever the image, are kept by a click but not
    // dragged anywhere.
    keep_button_->set_problem_source([this] {
        if (const QStringList list = form_->problems(); !list.isEmpty()) {
            return list.front();
        }
        const std::optional<std::string> problem = process_.check(form_->parameters());
        return problem ? to_qstring(*problem) : QString();
    });
    connect(keep_button_, &QToolButton::clicked, this, &ProcessWindow::keep_as_icon_requested);
    busy_ = new BusyIndicator(this);
    preview_box_ = new QCheckBox(tr("Preview"), this);
    preview_box_->setObjectName(QStringLiteral("preview"));
    set_switch_look(*preview_box_);
    if (declaration.reduced_preview == ReducedPreview::exact ||
        declaration.reduced_preview == ReducedPreview::scaled) {
        // What the preview shows at the preview resolution (View menu), quietly in the message
        // line while it has no message; Full Preview, while the full preview waits to be asked
        // for.
        full_preview_button_ = new QPushButton(tr("Full Preview"), this);
        full_preview_button_->setObjectName(QStringLiteral("full_preview"));
        full_preview_button_->hide();
        connect(full_preview_button_, &QPushButton::clicked, this, [this] {
            if (connected_ != nullptr) {
                connected_->compute_full_preview(this);
            }
        });
    }

    target_line_ = new TargetLine(this);
    target_line_->set_least_asked(tr("Target: %1").arg(TargetLine::name_marker),
                                  tr("follows the active image"));
    pin_button_ = target_line_->pin();
    pin_button_->setObjectName(QStringLiteral("pin"));
    pin_button_->setCheckable(true);
    // The pin stands upright while the target is pinned and is tilted while it follows the
    // active image; its text ("Follows", "Fixed") is its name, its tooltip says what a click does.
    pin_button_->setIcon(line_icon(Icon::pin_loose, Icon::pin));
    pin_button_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    // The layer part of the line: the active layer or all layers (see the header).
    connect(target_line_->chooser(), &QComboBox::activated, this,
            [this](int index) { set_all_layers(index == 1); });
    // The target line names what the window acts on; the button says only what it does.
    apply_button_ = new QPushButton(tr("Apply"), this);
    apply_button_->setObjectName(QStringLiteral("apply"));
    apply_button_->setDefault(true);
    set_button_look(*apply_button_, ButtonLook::primary);
    // Reserve room for the check and the full translated label before laying out the row.
    const QString initial = process_.declaration().makes_selection ? tr("Select") : tr("Apply");
    const int apply_width = apply_button_->sizeHint().width();
    apply_button_->setIcon(done_icon(*apply_button_));
    apply_button_->setText(tr("Applied"));
    const int applied_width = apply_button_->sizeHint().width();
    apply_button_->setIcon(QIcon());
    apply_button_->setText(initial);
    apply_button_->setMinimumWidth(
        std::max({apply_width, applied_width, apply_button_->sizeHint().width()}));
    flatten_button_ = new QPushButton(tr("Flatten into the pixels"), this);
    flatten_button_->setObjectName(QStringLiteral("flatten"));
    {
        // As wide as its widest text, with the layer's name as long as update_state lets it be,
        // so that the name of another layer does not make the window wider.
        const int name_room =
            target_line_->fontMetrics().averageCharWidth() * target_name_characters / 2;
        flatten_button_->setText(tr("Flatten into %1").arg(QString()));
        const int widest = flatten_button_->sizeHint().width() + name_room;
        flatten_button_->setText(tr("Flatten into the pixels"));
        flatten_button_->setMinimumWidth(std::max(widest, flatten_button_->sizeHint().width()));
    }
    flatten_button_->hide();
    connect(flatten_button_, &QPushButton::clicked, this, &ProcessWindow::flatten);
    settle_timer_ = new QTimer(this);
    settle_timer_->setSingleShot(true);
    settle_timer_->setInterval(default_settle_delay);
    connect(settle_timer_, &QTimer::timeout, this, &ProcessWindow::settle);

    // The bar, and below it the time of the step.
    progress_box_ = new QWidget(this);
    progress_box_->setObjectName(QStringLiteral("progress_box"));
    progress_box_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    progress_ = new QProgressBar(progress_box_);
    progress_->setObjectName(QStringLiteral("progress"));
    progress_->setRange(0, progress_steps);
    progress_->setTextVisible(false);
    progress_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    progress_->hide();
    time_ = new ElidedLabel(progress_box_);
    time_->setObjectName(QStringLiteral("step_time"));
    {
        QPalette colours = time_->palette();
        colours.setColor(QPalette::WindowText, secondary_text_colour());
        time_->setPalette(colours);
    }
    auto* progress_layout = new QVBoxLayout(progress_box_);
    progress_layout->setContentsMargins(0, 0, 0, 0);
    progress_layout->setSpacing(0);
    progress_layout->addWidget(progress_);
    progress_layout->addWidget(time_);
    progress_box_->hide();
    time_timer_ = new QTimer(this);
    connect(time_timer_, &QTimer::timeout, this, &ProcessWindow::update_progress);
    // The number beside the bar, as wide as its widest text so that the bar keeps its length.
    percent_ = new QLabel(this);
    percent_->setObjectName(QStringLiteral("percent"));
    percent_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    percent_->setMinimumWidth(percent_->fontMetrics().horizontalAdvance(tr("%1 %").arg(100)));
    percent_->hide();
    cancel_button_ = new QPushButton(tr("Cancel"), this);
    cancel_button_->setObjectName(QStringLiteral("cancel"));
    cancel_button_->hide();

    // Where the method comes from, at the top; the help, below the settings until closed.
    credit_line_ = make_credit_line(declaration.credits, this);
    help_view_ = new ProcessHelpView(declaration, this);
    help_view_->hide();
    help_button_ = new QToolButton(this);
    help_button_->setObjectName(QStringLiteral("help"));
    help_button_->setCheckable(true);
    help_button_->setIcon(line_icon(Icon::help));
    help_button_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    help_button_->setText(tr("Help"));
    help_button_->setToolTip(tr("Help (F1)"));
    help_button_->setAccessibleName(tr("Help"));
    if (const std::string& named = process_.declaration().applies_to_named_images; !named.empty()) {
        // The process applied to every image the settings name, each in its own history.
        const ParameterDeclaration* list = process_.declaration().find_parameter(named);
        apply_to_named_ = new QPushButton(
            tr("Apply to All %1").arg(list != nullptr ? to_qstring(list->label) : QString()), this);
        apply_to_named_->setObjectName(QStringLiteral("apply_to_named"));
    }

    auto* command_row = new QHBoxLayout;
    form_layout::set_row(*command_row);
    command_row->addWidget(keep_button_);
    command_row->addWidget(preview_box_);
    command_row->addWidget(busy_);
    if (full_preview_button_ != nullptr) {
        // In the place of the busy indicator, which is still while the full preview waits.
        command_row->addWidget(full_preview_button_);
    }
    command_row->addStretch(1);
    command_row->addWidget(help_button_);
    command_row->addWidget(reset_button_);
    if (apply_to_named_ != nullptr) {
        command_row->addWidget(apply_to_named_);
    }
    command_row->addWidget(apply_button_);
    command_row->addWidget(flatten_button_);
    command_row->addWidget(progress_box_, 1, Qt::AlignVCenter);
    command_row->addWidget(percent_);
    command_row->addWidget(cancel_button_);
    // The row keeps its height while a step runs: as high as its highest button.
    const int row_height =
        std::max({apply_button_->sizeHint().height(), cancel_button_->sizeHint().height(),
                  keep_button_->sizeHint().height(), preview_box_->sizeHint().height()});
    for (QWidget* part : std::initializer_list<QWidget*>{reset_button_, keep_button_, apply_button_,
                                                         flatten_button_, cancel_button_}) {
        part->setFixedHeight(row_height);
    }
    if (full_preview_button_ != nullptr) {
        full_preview_button_->setFixedHeight(row_height);
    }
    help_button_->setFixedSize(row_height, row_height);
    // The bar takes what the time below it leaves of the row.
    progress_box_->setFixedHeight(row_height);
    progress_->setFixedHeight(std::max(8, row_height - time_->sizeHint().height()));
    if (apply_to_named_ != nullptr) {
        apply_to_named_->setFixedHeight(row_height);
    }

    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("explanation"));

    // From top to bottom: the controls, the lines of problems and messages, the target line and
    // the command row. Height the window gets beyond what it needs goes to an editor that can
    // use it (a curve), or else above the messages, so that the lines below the controls stay at
    // the bottom.
    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    if (declaration.identifier == halo_removal_identifier) {
        // The list of the stars in the panel shows More stars and edits it (halo_panel.h); its
        // text field, which grows with room, is hidden before the window's size is decided.
        form_->hide_parameter(QStringLiteral("more_stars"));
    }
    if (declaration.identifier == "faint_stars") {
        form_->hide_parameter(QStringLiteral("star_edits"));
    }
    if (declaration.identifier == "gradient_removal") {
        form_->hide_parameter(QStringLiteral("excluded_cells"));
    }
    resizable_ = can_keep_size() || form_->gains_from_room();
    if (credit_line_ != nullptr) {
        // Above the settings, below a plot, scrolling with the settings where room is short.
        form_->set_leading_line(credit_line_);
    }
    const QString method_help =
        window_methods(declaration.identifier).empty() ? QString() : add_method_box(*layout);
    QString result_help;
    if (const std::optional<NewImageChoice> choice = new_image_choice(declaration)) {
        // Whether Apply changes the target or makes new images: from the chosen images, or from
        // the target. Each choice says whether it makes new images.
        new_image_from_target_ = choice->from_target;
        new_image_tip_ = choice->tip;
        new_image_making_ = choice->making;
        result_box_ = new QComboBox(this);
        result_box_->setObjectName(QStringLiteral("result"));
        if (choice->new_image_first) {
            result_box_->addItem(choice->label, true);
            result_box_->addItem(choice->target_label, false);
        } else {
            result_box_->addItem(choice->target_label, false);
            result_box_->addItem(choice->label, true);
        }
        auto* result_label = new QLabel(tr("Result"), this);
        result_label->setBuddy(result_box_);
        auto* result_row = new QHBoxLayout;
        result_row->addWidget(result_label);
        result_row->addWidget(result_box_, 1);
        layout->addLayout(result_row);
        layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
        result_help = choice->help;
        watch_for_help(result_label, result_help);
        watch_for_help(result_box_, result_help);
        connect(result_box_, &QComboBox::currentIndexChanged, this, [this] {
            clear_preview_failure();
            update_state();
            request_preview();
        });
    }
    if (declaration.header_only) {
        // The table of the header in the place of the settings, whose one text, the edits, it
        // writes; it grows with the window.
        header_editor_ = new HeaderEditor(this);
        form_->hide();
        resizable_ = true;
        layout->addWidget(header_editor_, 1);
        connect(header_editor_, &HeaderEditor::edits_changed, this,
                &ProcessWindow::header_edits_changed);
        connect(header_editor_, &HeaderEditor::refused, this,
                [this](const QString& reason) { show_message(reason, true); });
    }
    if (declaration.identifier == colour_ranges_identifier) {
        // Above the settings: the hue strip, the choice of the range edited, whose section alone
        // the settings show, Pick on Image and the resets.
        colour_ranges_panel_ = new ColourRangesPanel(*form_, *this);
        layout->addWidget(colour_ranges_panel_);
        connect(colour_ranges_panel_, &ColourRangesPanel::hint_changed, this,
                &ProcessWindow::set_image_hint);
        connect(colour_ranges_panel_, &ColourRangesPanel::pick_message, this,
                [this](const QString& text) { show_message(text, false); });
        connect(colour_ranges_panel_, &ColourRangesPanel::strip_hint_changed, this,
                &ProcessWindow::show_explanation);
    }
    layout->addWidget(form_, resizable_ && header_editor_ == nullptr ? 1 : 0);
    // What a run found can be higher than a low workspace: it scrolls with the settings, so that
    // the message and the buttons stay in sight, and comes into view once the window has its new
    // height.
    const auto add_findings_panel = [this](auto* panel) {
        using Panel = std::remove_pointer_t<decltype(panel)>;
        form_->set_trailing_part(panel);
        connect(panel, &Panel::size_changed, this, &ProcessWindow::size_hint_changed);
        connect(panel, &Panel::findings_shown, form_, &ParameterForm::show_trailing_part,
                Qt::QueuedConnection);
        // Rather the settings in view than the room of the last findings while the next run goes
        // on.
        connect(panel, &Panel::findings_cleared, form_, &ParameterForm::show_first_row);
    };
    if (has_colour_calibration_panel(declaration.identifier)) {
        // What the header suggests, the import of curves and what the latest run found.
        colour_panel_ = new ColourCalibrationPanel(*form_, this);
        add_findings_panel(colour_panel_);
        connect(this, &ProcessWindow::target_changed, colour_panel_,
                &ColourCalibrationPanel::set_target);
    }
    if (is_geometry_process(declaration.identifier)) {
        // The size of the result, and for crop the frame on the image.
        geometry_panel_ = new GeometryPanel(*form_, *this);
        layout->addWidget(geometry_panel_);
        connect(geometry_panel_, &GeometryPanel::hint_changed, this,
                &ProcessWindow::set_image_hint);
        connect(geometry_panel_, &GeometryPanel::apply_requested, this, [this] { apply(); });
    }
    if (declaration.identifier == "annotate") {
        poster_panel_ = new PosterPanel(*this);
        layout->addWidget(poster_panel_);
        // Whether the catalogue of objects is stored, its download, and the further catalogues
        // ticked in the form.
        auto* objects = new ObjectCataloguePanel(this);
        objects->bind_form(*form_);
        layout->addWidget(objects);
    }
    if (declaration.identifier == dual_band_identifier) {
        // The curves of the target's colour calibration.
        dual_band_panel_ = new DualBandPanel(*form_, this);
        layout->addWidget(dual_band_panel_);
        connect(this, &ProcessWindow::target_changed, dual_band_panel_, &DualBandPanel::set_target);
    }
    if (declaration.identifier == continuum_subtraction_identifier) {
        // What the latest run measured from the stars.
        continuum_panel_ = new ContinuumPanel(this);
        add_findings_panel(continuum_panel_);
    }
    if (declaration.identifier == match_fields_identifier) {
        // What the latest run found about the fields and their overlaps.
        match_panel_ = new MatchPanel(this);
        add_findings_panel(match_panel_);
    }
    if (declaration.identifier == "faint_stars") {
        faint_star_panel_ = new FaintStarPanel(*this);
        layout->addWidget(faint_star_panel_);
    }
    if (declaration.identifier == "gradient_removal") {
        gradient_grid_ = new GradientGrid(*this);
        layout->addWidget(gradient_grid_);
    }
    if (declaration.identifier == halo_removal_identifier) {
        // The star picked on the image, the circles on it and the profile of the measurement.
        halo_panel_ = new HaloPanel(*form_, *this);
        layout->addWidget(halo_panel_);
        connect(halo_panel_, &HaloPanel::hint_changed, this, &ProcessWindow::set_image_hint);
        // What Find Stars found.
        connect(halo_panel_, &HaloPanel::stars_found, this,
                [this](const QString& text) { show_message(text, false); });
        // The cautions of a previewed measurement, as Apply gives them, until the parameters
        // change or the preview ends.
        connect(halo_panel_, &HaloPanel::preview_measured, this,
                [this](const std::shared_ptr<const HaloRemovalFindings>& findings) {
                    if (const QString cautions = halo_message(*findings); !cautions.isEmpty()) {
                        show_message(cautions, true);
                        preview_failure_shown_ = true;
                    } else {
                        clear_preview_failure();
                    }
                });
    }
    // Below the settings and their panels, above the lines that stay at the bottom.
    layout->addWidget(help_view_);
    if (!resizable_) {
        layout->addStretch(1);
    }
    layout->addWidget(message_place_);
    layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    layout->addWidget(target_line_);
    layout->addLayout(command_row);

    const QString preview_help =
        declaration.uses_catalogue && settles_images(declaration)
            ? tr("Preview: not for a process that reads another image or asks online services, "
                 "which it does as they are when the process is applied. Apply it, and undo if "
                 "the result does not suit.")
        : declaration.uses_catalogue
            ? tr("Preview: not for a process that asks the star catalogue, which would ask it "
                 "again at every change. Apply it, and undo if the result does not suit.")
        : settles_images(declaration)
            ? tr("Preview: not for a process that reads another image, which it reads as it is "
                 "when the process is applied. Apply it, and undo if the result does not suit.")
        : declaration.repeatable
            ? tr("Preview: shows the result on the target image while you change the settings, "
                 "without changing the image. One process window at a time can preview an image. "
                 "%1 switches it on and off.")
                  .arg(preview_shortcut().toString(QKeySequence::NativeText))
        : previews_script(declaration)
            ? tr("Preview: runs the script on the target image again at every change, without "
                 "changing the image; a slow script shows its result late. Available once you "
                 "have allowed the script.")
            : tr("Preview: not for a process that runs an external program, which would run the "
                 "program again at every change. Apply it, and undo if the result does not "
                 "suit.");
    if (declaration.header_only || declaration.uses_catalogue || settles_images(declaration)) {
        // A process without a live preview needs neither the switch nor its indicator.
        preview_box_->hide();
        busy_->hide();
    }
    const QString reset_help =
        method_box_ != nullptr
            ? tr("Reset: sets every setting of the method back to its default; the method stays.")
            : tr("Reset: sets every setting back to its default.");
    const QString apply_help =
        declaration.makes_selection
            ? tr("Select: makes the selection in the target image named in the line above, on "
                 "the device chosen in the Device menu.")
            : tr("Apply: runs the process on the target named in the line above, on the device "
                 "chosen in the Device menu.");
    // While the Result box makes a mask image, the button says so.
    apply_help_ = apply_help;
    new_image_help_ =
        declaration.makes_selection
            ? tr("Apply: opens what the process selects in the target image named in the line "
                 "above as a new grey mask image, white where it selects; the target stays as "
                 "it is.")
            : apply_help;
    const QString target_help =
        tr("Target: the image the window acts on and, with more than one layer, the layer "
           "chosen in its layers panel.");
    const QString pin_help =
        tr("Pin: keeps acting on this image whichever image is active. Released, or once the "
           "image is closed, the window follows the active image.");
    const QString cancel_help = tr("Cancel: stops the running step; the image stays unchanged.");
    const QString keep_help =
        tr("Keep as Icon: keeps the process with these settings as an icon on the workspace.") +
        QLatin1Char(' ') + ProcessIconHandle::drag_text(ProcessIconHandle::Drops::process);
    // What the process does, where the help of the process is asked for.
    const QString help_help =
        to_qstring(declaration.summary) + QStringLiteral("\n\n") +
        tr("Help: shows what the process and each setting do, below the settings, to read and "
           "copy. F1 opens it; the button or Escape closes it.");
    watch_for_help(help_button_, help_help);
    watch_for_help(help_view_, help_help);
    const QString credit_help = credit_help_text(line_credits(declaration.credits));
    if (credit_line_ != nullptr) {
        watch_for_help(credit_line_, credit_help);
    }
    watch_for_help(keep_button_, keep_help);
    watch_for_help(preview_box_, preview_help);
    if (full_preview_button_ != nullptr) {
        const QString resolution_help =
            tr("View › Preview Resolution controls the quick preview. Automatic uses individual "
               "pixels from 50 % zoom upwards and block means below that. When you edit an "
               "adjustment layer, the preview can use two means per block to keep bright stars "
               "visible. The 1/2, 1/4 and 1/8 settings use blocks at least 2, 4 or 8 pixels "
               "across. Full and Apply always use the whole image.");
        watch_for_help(full_preview_button_,
                       tr("Full Preview: computes the preview of the whole image at full "
                          "resolution, which does not follow on its own for an image this "
                          "large."));
        watch_for_help(message_place_, resolution_help);
    }
    watch_for_help(reset_button_, reset_help);
    watch_for_help(apply_button_, apply_help);
    watch_for_help(pin_button_, pin_help);
    watch_for_help(cancel_button_, cancel_help);
    watch_for_help(target_line_, target_help);
    watch_for_help(target_line_->chooser(),
                   tr("What the process acts on: the active layer, as the layers panel chooses "
                      "it, or all layers, the pixels of every pixel layer as one step that undo "
                      "takes back, hidden layers included. A process that measures the image "
                      "measures each layer for itself; masks and adjustment layers stay as they "
                      "are."));
    watch_for_help(flatten_button_, flatten_help());
    if (combination_ != nullptr) {
        watch_for_help(combination_, combination_help);
    }
    if (removed_ != nullptr) {
        watch_for_help(removed_, removed_help);
    }
    if (kept_model_ != nullptr) {
        watch_for_help(kept_model_, kept_model_help);
    }
    if (black_point_line_ != nullptr) {
        watch_for_help(black_point_line_, BlackPointLine::help_text());
    }
    if (header_editor_ != nullptr) {
        for (const auto& [part, text] : header_editor_->helped_parts()) {
            watch_for_help(part, text);
        }
    }
    if (halo_panel_ != nullptr) {
        for (const auto& [part, text] : halo_panel_->helped_parts()) {
            watch_for_help(part, text);
        }
    }
    if (colour_ranges_panel_ != nullptr) {
        for (const auto& [part, text] : colour_ranges_panel_->helped_parts()) {
            watch_for_help(part, text);
        }
    }
    // The messages known beforehand fit the place of the messages whole; others (the engine's
    // words) are cut where they need more room, and whole in the tooltip. A process that waits
    // for the star catalogue says how far it is in a few lines.
    QStringList messages{tr("There is no image to apply the process to. Open an image first."),
                         tr("The pinned image was closed. The window follows the active image "
                            "again.")};
    if (const std::string& tool = declaration.external_tool; !tool.empty()) {
        const QString name = to_qstring(find_external_tool(tool)->name);
        messages << licence_texts(name)
                 << tr("%1 was not applied: %2 runs only after you have accepted its licence "
                       "agreement.")
                        .arg(to_qstring(declaration.label), name);
    }
    if (!declaration.script.empty()) {
        messages << script_approval_note(process_, false) << script_approval_note(process_, true)
                 << tr("%1 was not applied: its script runs only after you have allowed it.")
                        .arg(to_qstring(declaration.label));
    }
    // The problems of the settings the window opens with (a bridge whose program is missing says
    // so at length), alone and above the longest message: whole as well.
    if (const QStringList first = problems(); !first.isEmpty()) {
        const QString problem = tr("Cannot apply or preview: %1").arg(first.join(QLatin1Char(' ')));
        messages << problem << problem + QLatin1Char('\n') + messages.front();
    }
    if (full_preview_button_ != nullptr) {
        messages << tr("Preview: the whole image, full resolution.");
        for (const bool waits : {false, true}) {
            for (const ReducedPreview kind : {ReducedPreview::exact, ReducedPreview::scaled}) {
                for (const std::size_t stride : {std::size_t{1}, std::size_t{16}}) {
                    for (const bool approximate : {false, true}) {
                        messages << quick_note(kind, approximate, stride, waits);
                    }
                }
            }
        }
    }
    if (declaration.identifier == "gradient_removal") {
        // A step that took a nebula for background says so below its line.
        const QString done =
            tr("%1 in %2.").arg(to_qstring(declaration.label), QStringLiteral("888.8 s"));
        for (const QString& warning : model_check_messages()) {
            messages << done + QLatin1Char('\n') + warning;
        }
    }
    if (!declaration.external_tool.empty() || declaration.identifier == "pixel_math") {
        // Samples a bridge limited to 0 to 1, or that Pixel Math's result holds outside it: below
        // the line of the step, also the line of a layer whose settings changed.
        const bool limited = !declaration.external_tool.empty();
        const QString done =
            tr("%1 in %2.").arg(to_qstring(declaration.label), QStringLiteral("888.8 s"));
        for (const QString& warning : sample_range_messages(limited)) {
            messages << done + QLatin1Char('\n') + warning << warning;
        }
    }
    if (declaration.identifier == halo_removal_identifier) {
        // Its cautions below the line of the step.
        const QString done =
            tr("%1 in %2.").arg(to_qstring(declaration.label), QStringLiteral("888.8 s"));
        for (const QString& warning : halo_messages()) {
            messages << done + QLatin1Char('\n') + warning;
        }
        // What Find Stars says.
        messages << HaloPanel::message_texts();
    }
    message_place_->set_least_lines(declaration.uses_catalogue ? 3 : 2);
    message_place_->set_possible_texts(messages);
    show_explanation(QString());

    connect(form_, &ParameterForm::help_requested, this, &ProcessWindow::show_explanation);
    connect(form_, &ParameterForm::changed, this, [this] {
        if (header_editor_ != nullptr && !syncing_header_) {
            // Reset, or an icon's edits.
            form_edits_changed();
        }
        // Editing ends inspection of the original scale, so the change is visible at once.
        if (auto* editor = form_->multiscale_editor()) {
            editor->clear_solo();
        }
        // A failed preview belongs to the parameters before.
        clear_preview_failure();
        if (bound_layer_) {
            bound_parameters_changed();
            return;
        }
        update_state();
        request_preview();
    });
    connect(form_, &ParameterForm::sections_toggled, this, &ProcessWindow::size_hint_changed);
    connect(form_, &ParameterForm::layout_changed, this, &ProcessWindow::size_hint_changed);
    if (auto* editor = form_->target_editor()) {
        mask_brush_ = editor->mask_brush();
        if (mask_brush_) {
            mask_brush_->show();
            connect(mask_brush_, &MaskBrushTool::activated, this, [this] {
                if (!bound_layer_ && !preview_on()) {
                    set_preview(true);
                }
            });
            connect(mask_brush_, &MaskBrushTool::preview_requested, this,
                    &ProcessWindow::request_preview);
        }
    }
    if (auto* editor = form_->multiscale_editor()) {
        connect(editor, &MultiscaleEditor::solo_changed, this, [this] {
            if (!preview_on()) {
                set_preview(true);
            } else {
                request_preview();
            }
        });
    }
    // Show Range of the curve editor: the preview shows where the range acts, so it is on.
    connect(form_, &ParameterForm::range_view_changed, this, [this] {
        if (form_->range_selection() && !preview_on()) {
            preview_box_->setChecked(true);
            return;
        }
        request_preview();
    });
    // Only a new width (or font) changes the room the lines keep, never a new text.
    if (credit_line_ != nullptr) {
        connect(credit_line_, &SteadyText::reserve_changed, this,
                &ProcessWindow::size_hint_changed);
    }
    connect(message_place_, &SteadyTextPlace::reserve_changed, this,
            &ProcessWindow::size_hint_changed);
    connect(preview_box_, &QCheckBox::toggled, this, [this](bool on) {
        if (on) {
            request_preview();
        } else {
            preview_waits_ = false;
            clear_preview_failure();
            preview_refused_ = false;
            if (connected_) {
                connected_->end_preview(this);
            }
        }
        update_state();
    });
    connect(reset_button_, &QPushButton::clicked, this, &ProcessWindow::reset_settings);
    connect(apply_button_, &QPushButton::clicked, this, &ProcessWindow::apply);
    connect(help_button_, &QToolButton::toggled, this, &ProcessWindow::set_help_shown);
    connect(help_view_, &ProcessHelpView::close_requested, this, [this] {
        set_help_shown(false);
        help_button_->setFocus(Qt::OtherFocusReason);
    });
    auto* help_key = new QShortcut(QKeySequence::HelpContents, this);
    help_key->setContext(Qt::WidgetWithChildrenShortcut);
    connect(help_key, &QShortcut::activated, this, &ProcessWindow::show_help);
    if (apply_to_named_ != nullptr) {
        const ParameterDeclaration* list =
            process_.declaration().find_parameter(process_.declaration().applies_to_named_images);
        watch_for_help(apply_to_named_,
                       tr("Apply to All %1: applies the process to each image ticked in %1, "
                          "each in its own history, with the settings as they are; every image "
                          "reads the others as they were before any of them changed.")
                           .arg(list != nullptr ? to_qstring(list->label) : QString()));
        connect(apply_to_named_, &QPushButton::clicked, this,
                &ProcessWindow::apply_to_named_images);
    }
    connect(pin_button_, &QToolButton::toggled, this, &ProcessWindow::set_pinned);
    connect(cancel_button_, &QPushButton::clicked, this, [this] {
        if (step_session_ && step_running_) {
            step_session_->cancel_step();
        }
    });
    connect(&devices_, &ComputeDevices::choice_changed, this, &ProcessWindow::request_preview);
    update_state();
}

bool ProcessWindow::can_keep_size() const noexcept {
    return header_editor_ != nullptr || form_->stretch_editor() != nullptr ||
           form_->target_editor() != nullptr || is_stretch_tool(process_.declaration().identifier);
}

ProcessWindow::~ProcessWindow() {
    // The parts of the window are destroyed after its members; what they signal on the way must
    // not reach the window any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
    if (bound_layer_ && change_pending_ && bound_ && bound_layer() && problems().isEmpty()) {
        auto* session = bound_.data();
        if (storing_ && session->busy()) {
            // The session owns this last edit. A failed store ends the editing run.
            connect(
                session, &ImageSession::step_finished, session,
                [session, id = *bound_layer_,
                 settings = form_->parameters()](QObject*, const StepResult& result) {
                    const auto& document = session->document();
                    if (result.kind == StepResult::Kind::applied && !session->busy() &&
                        document.contains(id) && document.layer(id).parameters() &&
                        &document.layer(id).parameters()->declaration() ==
                            &settings.declaration()) {
                        session->set_adjustment_parameters(nullptr, id, settings,
                                                           ParameterEdit::continue_step);
                    }
                },
                Qt::SingleShotConnection);
        } else if (!session->busy()) {
            session->set_adjustment_parameters(nullptr, *bound_layer_, form_->parameters());
        }
    }
    if (connected_) {
        connected_->end_preview(this);
    }
}

void ProcessWindow::watch_for_help(QWidget* widget, const QString& text) {
    widget->setProperty(help_property, text);
    widget->installEventFilter(this);
}

bool ProcessWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == help_button_ && help_shown() &&
        (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        // Escape on the button closes the open help, before any shortcut of the program.
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape && key->modifiers() == Qt::NoModifier) {
            event->accept();
            if (event->type() == QEvent::KeyPress) {
                set_help_shown(false);
            }
            return true;
        }
    }
    if (event->type() == QEvent::Enter) {
        show_explanation(watched->property(help_property).toString());
    } else if (event->type() == QEvent::Leave) {
        show_explanation(QString());
    }
    return QWidget::eventFilter(watched, event);
}

bool ProcessWindow::event(QEvent* event) {
    // The program of a bridge can be set or removed elsewhere (Edit › Settings, the file system):
    // whether it is there is checked again when the pointer or the focus comes to the window.
    if (!process_.declaration().external_tool.empty() && !step_running_ &&
        (event->type() == QEvent::Enter || event->type() == QEvent::WindowActivate)) {
        update_state();
    }
    return QWidget::event(event);
}

void ProcessWindow::show_explanation(const QString& text) {
    pointer_help_ = text;
    update_explanation();
}

bool ProcessWindow::help_shown() const { return !help_view_->isHidden(); }

void ProcessWindow::set_help_shown(bool shown) {
    if (help_button_->isChecked() != shown) {
        const QSignalBlocker blocker(help_button_);
        help_button_->setChecked(shown);
    }
    if (help_shown() == shown) {
        return;
    }
    if (shown) {
        // From the top each time: nothing of a former reading is kept.
        help_view_->moveCursor(QTextCursor::Start);
        help_view_->ensureCursorVisible();
    } else if (help_view_->hasFocus()) {
        help_button_->setFocus(Qt::OtherFocusReason);
    }
    help_view_->setVisible(shown);
    emit size_hint_changed();
}

void ProcessWindow::show_help() {
    set_help_shown(true);
    help_view_->setFocus(Qt::ShortcutFocusReason);
}

void ProcessWindow::update_explanation() { explanation_->set_text(pointer_help_); }

void ProcessWindow::set_image_hint(const QString& text) {
    if (text == image_hint_) {
        return;
    }
    image_hint_ = text;
    emit image_hint_changed(image_hint_);
}

void ProcessWindow::set_active_session(ImageSession* session) {
    active_ = session;
    retarget();
}

ImageSession* ProcessWindow::target() const {
    if (bound_layer_) {
        return bound_.data();
    }
    return pin_button_->isChecked() && pinned_ ? pinned_.data() : active_.data();
}

void ProcessWindow::bind_to_adjustment_layer(ImageSession& session, LayerId layer) {
    bound_ = &session;
    bound_layer_ = layer;
    connect(&session, &ImageSession::check_pending_adjustments, this,
            [this, &session](bool& pending) {
                if (bound_ == &session && change_pending_)
                    pending = true;
            });
    form_->set_range_view_available(false);
    pinned_ = nullptr;
    {
        const QSignalBlocker blocker(pin_button_);
        pin_button_->setChecked(false);
    }
    {
        // A preview of the window before ends: the layer shows itself now.
        const QSignalBlocker blocker(preview_box_);
        preview_box_->setChecked(false);
        preview_waits_ = false;
        clear_preview_failure();
    }
    if (connected_) {
        connected_->end_preview(this);
    }
    // The layer acts continuously: there is nothing to apply, preview or pin. The target line
    // says what the window is bound to.
    pin_button_->hide();
    target_line_->updateGeometry();
    target_line_->setProperty(help_property, layer_line_help());
    apply_button_->hide();
    preview_box_->hide();
    flatten_button_->show();
    change_pending_ = false;
    run_.reset();
    const Document& document = session.document();
    if (document.contains(layer) && document.layer(layer).parameters() &&
        &document.layer(layer).parameters()->declaration() == &process_.declaration()) {
        const QSignalBlocker blocker(form_);
        if (mask_brush_) {
            mask_brush_->follow(&session);
            mask_brush_->reset();
        }
        form_->set_parameters(*document.layer(layer).parameters());
    }
    if (dual_band_panel_ != nullptr) {
        dual_band_panel_->update_kept();
    }
    retarget();
    // The target may be the one of before, which retarget leaves as it is.
    update_target_image();
    update_state();
    widen_to_contents();
    emit size_hint_changed();
}

void ProcessWindow::widen_to_contents() {
    // The frame of the window on the workspace, if it is in one.
    QWidget* frame = parentWidget();
    if (frame == nullptr) {
        return;
    }
    if (frame->isWindow()) {
        // A window of its own out of the main window, which fits itself to its contents
        // (floating_process_window.h).
        emit size_hint_changed();
        return;
    }
    if (frame->parentWidget() == nullptr) {
        return;
    }
    const QWidget& area = *frame->parentWidget();
    const int wanted = std::min(frame->sizeHint().width(), area.width());
    if (frame->width() >= wanted) {
        return;
    }
    // Wider, and moved left as far as needed to stay on the workspace.
    QRect geometry = frame->geometry();
    geometry.setWidth(wanted);
    if (geometry.right() >= area.width()) {
        geometry.moveRight(area.width() - 1);
    }
    geometry.moveLeft(std::max(0, geometry.left()));
    frame->setGeometry(geometry);
}

int ProcessWindow::settle_delay() const { return settle_timer_->interval(); }

void ProcessWindow::set_settle_delay(int milliseconds) { settle_timer_->setInterval(milliseconds); }

const Layer* ProcessWindow::bound_layer() const {
    if (!bound_layer_ || !bound_) {
        return nullptr;
    }
    const Document& document = bound_->document();
    if (!document.contains(*bound_layer_)) {
        return nullptr;
    }
    const Layer& layer = document.layer(*bound_layer_);
    if (layer.kind() != LayerKind::adjustment || !layer.parameters() ||
        &layer.parameters()->declaration() != &process_.declaration()) {
        return nullptr;
    }
    return &layer;
}

void ProcessWindow::bound_parameters_changed() {
    show_message(QString(), false);
    update_state();
    const Layer* layer = bound_layer();
    // While a store runs the layer still holds the settings of before; once it ends it holds the
    // stored ones. Settings back at those of before (Reset on a new layer) still wait.
    const ParameterSet* stored = storing_ && storing_parameters_ ? &*storing_parameters_
                                 : layer != nullptr              ? &*layer->parameters()
                                                                 : nullptr;
    change_pending_ = stored != nullptr && *stored != form_->parameters();
    if (!change_pending_ || !problems().isEmpty()) {
        // Nothing to store: the image shows the layer as it is, and a problem says why.
        settle_timer_->stop();
        if (connected_) {
            connected_->end_preview(this);
        }
        return;
    }
    request_preview();
    settle_timer_->start();
}

void ProcessWindow::settle() {
    settle_timer_->stop();
    if (!bound_layer_ || !change_pending_ || !bound_ || bound_layer() == nullptr) {
        return;
    }
    if (storing_ || flattening_ || bound_->busy() ||
        QGuiApplication::mouseButtons() != Qt::NoButton) {
        // A step runs on the image, or a slider or a curve point is held: later.
        settle_timer_->start();
        return;
    }
    store();
}

void ProcessWindow::store() {
    ImageSession* session = bound_.data();
    if (session == nullptr || bound_layer() == nullptr || !problems().isEmpty()) {
        // The problem line says why nothing is stored.
        flatten_after_store_ = false;
        return;
    }
    const Document& document = session->document();
    const bool continuing = run_ && run_->first == document.history_position() &&
                            run_->second == document.history().size();
    watch_step(*session);
    storing_ = true;
    storing_parameters_ = form_->parameters();
    // StepMark reads this synchronously at step_started. Flattening from this same
    // window is an explicit action and should still announce its result.
    setProperty(StepMark::quiet_ending_property, true);
    const bool started = session->set_adjustment_parameters(
        this, *bound_layer_, form_->parameters(),
        continuing ? ParameterEdit::continue_step : ParameterEdit::new_step);
    setProperty(StepMark::quiet_ending_property, QVariant());
    if (!started) {
        storing_ = false;
        flatten_after_store_ = false;
    }
}

void ProcessWindow::follow_layer() {
    if (!bound_layer_ || storing_) {
        // The window's own store is followed when its step ends.
        return;
    }
    const Layer* layer = bound_layer();
    if (layer == nullptr) {
        change_pending_ = false;
        settle_timer_->stop();
        if (connected_) {
            connected_->end_preview(this);
        }
        update_state();
        return;
    }
    if (change_pending_ && settled_form() == *layer->parameters()) {
        // The layer holds the form's settings with what they read settled into them (the
        // imported curves of Dual-Band Separation): the form takes them over.
        change_pending_ = false;
    }
    if (!change_pending_ && *layer->parameters() != form_->parameters()) {
        // Undo, redo, another window or an assistant changed the layer: shown as it is.
        const QSignalBlocker blocker(form_);
        form_->set_parameters(*layer->parameters());
    }
    if (dual_band_panel_ != nullptr) {
        dual_band_panel_->update_kept();
    }
    if (*layer->parameters() == form_->parameters()) {
        change_pending_ = false;
        settle_timer_->stop();
        if (connected_) {
            connected_->end_preview(this);
        }
    }
    update_state();
}

std::optional<ParameterSet> ProcessWindow::settled_form() const {
    const auto& settle = process_.declaration().settle_files;
    if (!settle) {
        return std::nullopt;
    }
    try {
        return settle(form_->parameters(),
                      connected_ ? connected_->document().metadata() : ImageMetadata{});
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

void ProcessWindow::flatten() {
    ImageSession* session = bound_.data();
    if (session == nullptr || !bound_layer_ || flattening_) {
        return;
    }
    if (change_pending_ && problems().isEmpty()) {
        // What the window shows is flattened: it is stored first.
        flatten_after_store_ = true;
        if (!storing_) {
            settle_timer_->stop();
            store();
        }
        return;
    }
    watch_step(*session);
    flattening_ = true;
    if (!session->flatten_adjustment_layer(this, *bound_layer_)) {
        flattening_ = false;
    }
}

bool ProcessWindow::pinned() const { return pin_button_->isChecked(); }

void ProcessWindow::set_pinned(bool pinned) {
    if (bound_layer_) {
        // Bound to a layer of one image: there is nothing to pin.
        const QSignalBlocker blocker(pin_button_);
        pin_button_->setChecked(false);
        return;
    }
    if (pinned && pinned_ == nullptr) {
        pinned_ = active_;
        if (pinned_ == nullptr) {
            // Nothing to pin to.
            const QSignalBlocker blocker(pin_button_);
            pin_button_->setChecked(false);
            update_state();
            return;
        }
    }
    if (!pinned) {
        pinned_ = nullptr;
    }
    {
        const QSignalBlocker blocker(pin_button_);
        pin_button_->setChecked(pinned);
    }
    retarget();
}

QComboBox* ProcessWindow::layer_chooser() const { return target_line_->chooser(); }

QString ProcessWindow::all_layers_reason() const {
    const ImageSession* session = target();
    if (session == nullptr || session->document().pixel_layers().size() < 2) {
        return {};
    }
    const Document& document = session->document();
    if (bound_layer_) {
        const QString layer = document.contains(*bound_layer_)
                                  ? to_qstring(document.layer(*bound_layer_).name())
                                  : QString();
        return tr("This window is bound to the adjustment layer %1: it acts as that layer does, "
                  "on what lies below it.")
            .arg(layer);
    }
    if (const QString problem = all_layers_problem(document, process_); !problem.isEmpty()) {
        return problem;
    }
    if (process_.declaration().every_layer) {
        return tr("%1 always acts on every layer, hidden ones too, and the selection does not "
                  "limit it.")
            .arg(to_qstring(process_.declaration().label));
    }
    if (makes_new_image()) {
        return tr("The Result makes new images and leaves the layers of the image as they are.");
    }
    return {};
}

bool ProcessWindow::all_layers() const {
    const ImageSession* session = target();
    return all_layers_ && session != nullptr && session->document().pixel_layers().size() > 1 &&
           all_layers_reason().isEmpty();
}

bool ProcessWindow::set_all_layers(bool all) {
    const bool before = all_layers();
    all_layers_ = all;
    // Only where the chooser offers them.
    all_layers_ = all_layers();
    if (all_layers_ != before) {
        update_process_input();
    }
    update_state();
    if (all_layers_ != before && connected_ && preview_on()) {
        request_preview();
    }
    return all_layers_;
}

QString ProcessWindow::update_layer_chooser(const Document& document, int width) {
    QComboBox* box = target_line_->chooser();
    const QFontMetrics metrics = target_line_->fontMetrics();
    const ProcessDeclaration& declaration = process_.declaration();
    const QString reason = all_layers_reason();
    const auto cut = [&](const QString& text) {
        return metrics.elidedText(text, Qt::ElideMiddle, width);
    };
    QStringList items;
    int current = 0;
    QString words;
    if (bound_layer_) {
        // The layer the window is bound to.
        const QString layer = document.contains(*bound_layer_)
                                  ? to_qstring(document.layer(*bound_layer_).name())
                                  : QString();
        items << cut(layer);
        words = layer;
    } else if (declaration.makes_selection) {
        // What it reads, the picture of all layers.
        items << tr("composite");
        words = items.front();
    } else if (declaration.header_only) {
        items << tr("header");
        words = items.front();
    } else if (!declaration.keeps_size || declaration.every_layer) {
        // It acts on every layer already.
        items << all_layers_text(document);
        words = all_layers_text(document, true);
    } else {
        const std::optional<QString> layer = target_name(document);
        const QString active =
            layer ? *layer : to_qstring(document.layer(document.active_layer()).name());
        items << cut(active) << all_layers_text(document);
        current = all_layers() ? 1 : 0;
        words = current == 1 ? all_layers_text(document, true) : cut(active);
    }
    {
        const QSignalBlocker blocker(box);
        QStringList now;
        for (int i = 0; i < box->count(); ++i) {
            now << box->itemText(i);
        }
        if (now != items) {
            box->clear();
            box->addItems(items);
        }
        box->setCurrentIndex(current);
    }
    box->setEnabled(reason.isEmpty() && items.size() > 1);
    box->setToolTip(reason.isEmpty()
                        ? tr("Act on the active layer or on all layers of the image at once.")
                        : reason);
    return words;
}

QKeySequence preview_shortcut() { return QKeySequence(Qt::CTRL | Qt::Key_P); }

bool ProcessWindow::preview_on() const { return preview_box_->isChecked(); }

void ProcessWindow::set_preview(bool on) { preview_box_->setChecked(on); }

void ProcessWindow::start_preview() {
    if (bound_layer_ || preview_on() || preview_box_->isHidden() || !preview_box_->isEnabled() ||
        previews_script(process_.declaration())) {
        return;
    }
    if (geometry_panel_ != nullptr && geometry_panel_->has_frame()) {
        // The frame is drawn on the image itself, not on another window's preview of it.
        connected_->end_preview(connected_->preview_owner());
        return;
    }
    preview_waits_ = true;
    preview_box_->setChecked(true);
}

bool ProcessWindow::preview_has_to_wait() const {
    return connected_->busy() || !problems().isEmpty() ||
           changes_nothing_yet(process_, form_->parameters());
}

void ProcessWindow::update_preview_note() {
    if (full_preview_button_ == nullptr) {
        return;
    }
    ImageSession* session = connected_;
    const bool mine = session != nullptr && session->preview_owner() == this;
    QString text;
    bool waits = false;
    if (mine) {
        const ImageSession::Shown shown = session->shown();
        waits = session->full_preview_on_request();
        if (const std::shared_ptr<const QuickPreview> quick = session->quick_preview();
            quick && shown.quick) {
            text = quick_note(quick->kind, quick->approximate, quick->grid.stride, waits);
        } else if (shown.preview_result) {
            text = tr("Preview: the whole image, full resolution.");
        }
    }
    if (text != preview_note_) {
        preview_note_ = text;
        update_message_line();
    }
    full_preview_button_->setVisible(mine && waits);
}

void ProcessWindow::retarget() {
    ImageSession* now = target();
    if (now != connected_) {
        // Disconnected first, so that ending the preview here does not look like another window
        // taking it over.
        for (const auto& connection : connections_) {
            disconnect(connection);
        }
        connections_.clear();
        if (connected_ && preview_on()) {
            connected_->end_preview(this);
            // What the preview of the image before said does not hold for the next one.
            clear_preview_failure();
        }
        connected_ = now;
        if (mask_brush_) {
            // Moving the window to another image also switches its local undo history.
            const QSignalBlocker blocker(form_);
            mask_brush_->follow(now);
        }
        // The choice of all layers was for the image before.
        all_layers_ = false;
        connect_target();
        update_target_image();
        busy_->set_busy(false);
        update_preview_note();
        if (preview_on()) {
            if (connected_) {
                request_preview();
            } else {
                const QSignalBlocker blocker(preview_box_);
                preview_box_->setChecked(false);
                preview_waits_ = false;
            }
        }
        emit target_changed(now);
    }
    update_state();
}

void ProcessWindow::connect_target() {
    ImageSession* session = connected_;
    if (session == nullptr) {
        return;
    }
    connections_.push_back(
        connect(session, &ImageSession::preview_owner_changed, this, [this](QObject* owner) {
            if (bound_layer_) {
                // Only the live display of a change ends; a change that waits is stored.
                if (owner != this) {
                    busy_->set_busy(false);
                }
                return;
            }
            if (owner != this && preview_on() && (owner != nullptr || !preview_waits_)) {
                // Another window took over the preview of this image, or a step ended it: what
                // the preview said ends with it, as when Preview is switched off.
                const QSignalBlocker blocker(preview_box_);
                preview_box_->setChecked(false);
                preview_waits_ = false;
                clear_preview_failure();
                busy_->set_busy(false);
                update_state();
            }
            if (owner != this && mask_brush_) {
                mask_brush_->stop();
            }
        }));
    connections_.push_back(
        connect(session, &ImageSession::preview_busy_changed, this, [this](bool busy) {
            busy_->set_busy(busy && connected_ && connected_->preview_owner() == this);
        }));
    connections_.push_back(
        connect(session, &ImageSession::preview_failed, this, &ProcessWindow::preview_failed));
    if (full_preview_button_ != nullptr) {
        // What the preview shows: reduced, the part in view, or the whole image.
        for (const auto signal :
             {&ImageSession::quick_preview_changed, &ImageSession::shown_changed}) {
            connections_.push_back(
                connect(session, signal, this, &ProcessWindow::update_preview_note));
        }
        connections_.push_back(connect(session, &ImageSession::full_preview_waits_changed, this,
                                       &ProcessWindow::update_preview_note));
        connections_.push_back(connect(session, &ImageSession::preview_owner_changed, this,
                                       &ProcessWindow::update_preview_note));
    }
    connections_.push_back(
        connect(session, &ImageSession::busy_changed, this, &ProcessWindow::update_state));
    connections_.push_back(connect(session, &ImageSession::busy_changed, this, [this](bool busy) {
        if (!busy) {
            restart_waiting_preview();
        }
    }));
    if (geometry_panel_ != nullptr && geometry_panel_->has_frame()) {
        // A preview of another size comes or goes, and with it the frame.
        connections_.push_back(connect(session, &ImageSession::shown_changed, geometry_panel_,
                                       &GeometryPanel::update_state));
    }
    connections_.push_back(
        connect(session, &ImageSession::file_path_changed, this, &ProcessWindow::update_state));
    if (header_editor_ != nullptr) {
        // A save writes the file anew, and with it the time the file says it was written.
        connections_.push_back(connect(session, &ImageSession::file_path_changed, this, [this] {
            if (connected_) {
                header_editor_->set_file_written(connected_->file_written());
            }
        }));
    }
    connections_.push_back(
        connect(session, &ImageSession::name_changed, this, &ProcessWindow::update_state));
    // A step, undo or redo can change the size of the image, and with it whether the parameters
    // fit it.
    connections_.push_back(connect(session, &ImageSession::history_changed, this,
                                   &ProcessWindow::target_changed_state));
    // Choosing another layer or mask changes the input without changing the history.
    connections_.push_back(connect(session, &ImageSession::active_layer_changed, this, [this] {
        if (!bound_layer_) {
            update_process_input();
        }
        update_state();
        restart_refused_preview(workflow_target_.has_value());
    }));
    connections_.push_back(connect(session, &QObject::destroyed, this, [this] {
        // The target was closed. A pin to it no longer holds.
        connections_.clear();
        connected_ = nullptr;
        if (bound_layer_) {
            // The window of a layer of the closed image has nothing left to edit. It closes once
            // the image is gone: closing makes the main window look at the active image, which may
            // still be the one that is being destroyed.
            QWidget* frame = parentWidget() != nullptr ? parentWidget() : this;
            QMetaObject::invokeMethod(frame, &QWidget::close, Qt::QueuedConnection);
            return;
        }
        if (pin_button_->isChecked() && pinned_ == nullptr) {
            {
                const QSignalBlocker blocker(pin_button_);
                pin_button_->setChecked(false);
            }
            show_message(tr("The pinned image was closed. The window follows the active image "
                            "again."),
                         false);
        }
        retarget();
    }));
}

void ProcessWindow::watch_step(ImageSession& session) {
    step_session_ = &session;
    for (const auto& connection : step_connections_) {
        disconnect(connection);
    }
    step_connections_.clear();
    step_connections_.push_back(connect(&session, &ImageSession::step_started, this,
                                        [this](QObject* owner) { step_started(owner); }));
    step_connections_.push_back(
        connect(&session, &ImageSession::step_progress, this, &ProcessWindow::step_progress));
    // What the running step says it does (a process waiting for the star catalogue).
    step_connections_.push_back(connect(&session, &ImageSession::step_text_changed, this,
                                        [this](QObject* owner, const QString& text) {
                                            if (owner == this && step_running_ && !storing_) {
                                                show_message(text, false);
                                            }
                                        }));
    step_connections_.push_back(
        connect(&session, &ImageSession::step_finished, this, &ProcessWindow::step_finished));
    step_connections_.push_back(
        connect(&session, &ImageSession::step_refused, this, &ProcessWindow::step_refused));
    step_connections_.push_back(connect(&session, &QObject::destroyed, this, [this] {
        // The image was closed while its step ran; the step was cancelled with it.
        step_connections_.clear();
        step_running_ = false;
        show_running(false);
        time_timer_->stop();
        update_progress();
        update_state();
    }));
}

void ProcessWindow::require_workflow_target(ImageSession& source, Target target) {
    workflow_source_ = &source;
    workflow_target_ = target;
    set_all_layers(false);
    update_state();
}

QStringList ProcessWindow::problems() const {
    if (workflow_target_) {
        const auto* session = target();
        if (!session || session != workflow_source_ ||
            session->document().active_layer() != workflow_target_->layer ||
            session->document().mask_selected() != (workflow_target_->part == TargetPart::mask) ||
            all_layers()) {
            return {tr("Select the original image, layer and editing target for this workflow "
                       "step or reopen the step in Workflows.")};
        }
    }
    QStringList list = form_->problems();
    if (process_.declaration().identifier == "gradient_removal" && list.isEmpty() &&
        measures_selection(form_->parameters())) {
        if (bound_layer_) {
            list << tr("Use Automatic for an adjustment layer or apply to the pixels.");
        } else if (target() && (!target()->document().selection() ||
                                !target()->document().selection()->enabled())) {
            list << tr("Enable a selection to measure the background or choose Automatic.");
        }
    }
    if (makes_new_image() && !new_image_from_target_) {
        // No target: the images are checked against each other.
        if (list.isEmpty()) {
            const ParameterSet parameters = form_->parameters();
            if (const auto problem = process_.check(parameters)) {
                list << to_qstring(*problem);
            } else if (process_.declaration().identifier == join_fields_identifier) {
                if (const std::string text = join_fields_problem(named_fields(parameters));
                    !text.empty()) {
                    list << to_qstring(text);
                }
            } else if (const std::string text =
                           lrgb_new_image_problem(parameters, open_image_sizes(parameters));
                       !text.empty()) {
                list << to_qstring(text);
            }
        }
        return list;
    }
    if (bound_layer_) {
        const ImageSession* session = bound_.data();
        if (session == nullptr || !session->document().contains(*bound_layer_) ||
            session->document().layer(*bound_layer_).kind() != LayerKind::adjustment) {
            list << tr("The adjustment layer of this window is not part of the image now.");
            return list;
        }
        if (list.isEmpty() && process_.needs_images(form_->parameters())) {
            QStringList names;
            for (const std::string& name : process_.images_read(form_->parameters())) {
                names << to_qstring(name);
            }
            list << tr("An adjustment layer cannot read another image (%1), which may change or "
                       "be closed; apply the expression to a layer instead.")
                        .arg(names.join(QStringLiteral(", ")));
            return list;
        }
    } else if (const ImageSession* session = target();
               session != nullptr && process_.declaration().every_layer) {
        // It needs no target, but does not act while a mask is being edited.
        if (const QString reason = all_layers_problem(session->document(), process_);
            !reason.isEmpty()) {
            list << reason;
            return list;
        }
    } else if (session != nullptr && process_.declaration().keeps_size &&
               !process_.declaration().makes_selection && !process_.declaration().header_only &&
               !all_layers()) {
        if (const QString reason = no_target_reason(session->document()); !reason.isEmpty()) {
            list << reason;
            return list;
        }
    }
    // A bridge whose external program is missing says what to install and where to set it. One
    // whose licence agreement waits for the user's acceptance can still be applied: Apply shows
    // the agreement first (licence_note says so).
    if (const std::optional<std::string> reason = process_.unavailable_reason();
        reason && !licence_pending(process_.declaration().external_tool) &&
        !script_waits_for_approval(process_)) {
        list << to_qstring(*reason);
        return list;
    }
    if (list.isEmpty()) {
        if (const auto problem = engine_problem()) {
            list << to_qstring(problem->message);
        }
    }
    if (list.isEmpty() && header_editor_ != nullptr && target() != nullptr) {
        // The edits on the target's header.
        if (const auto problem = header_editor_->problem()) {
            list << *problem;
        }
    }
    if (const ImageSession* session = target();
        list.isEmpty() && !bound_layer_ && session != nullptr) {
        // The other images that the settings name and that are open must fit the target. One
        // that is not open is refused when the process is applied; the names in an expression
        // (Pixel Math) have no list that marks them, so the problem line says it.
        const ParameterSet parameters = form_->parameters();
        const Document& document = session->document();
        const ImageSize size{document.width(), document.height(), document.channels()};
        const std::vector<NamedImageSize> sizes = open_image_sizes(parameters);
        const bool pixel_math = process_.declaration().identifier == pixel_math_identifier;
        if (pixel_math && image_source_) {
            for (const std::string& name : process_.images_read(parameters)) {
                if (std::none_of(sizes.begin(), sizes.end(),
                                 [&](const NamedImageSize& open) { return open.name == name; })) {
                    list << to_qstring(pixel_math_missing_image(name));
                    return list;
                }
            }
        }
        if (const auto problem = pixel_math && makes_new_image()
                                     ? pixel_math_new_image_problem(parameters, size, sizes)
                                     : process_.check_images(parameters, size, sizes)) {
            list << to_qstring(*problem);
        }
    }
    return list;
}

std::vector<FieldImage> ProcessWindow::named_fields(const ParameterSet& parameters) const {
    std::vector<FieldImage> fields;
    for (const std::string& name : field_names(parameters.text(fields_parameter))) {
        std::shared_ptr<const Image> image =
            image_source_ ? image_source_(to_qstring(name)) : nullptr;
        std::shared_ptr<const OtherImageHeader> header =
            header_source_ ? header_source_(to_qstring(name)) : nullptr;
        if (image == nullptr || header == nullptr) {
            continue;
        }
        const ImageMetadata* metadata = &header->metadata;
        fields.push_back(FieldImage{name, std::move(image),
                                    std::shared_ptr<const ImageMetadata>(header, metadata)});
    }
    return fields;
}

QString ProcessWindow::mosaic_note() const {
    const std::string_view identifier = process_.declaration().identifier;
    const ParameterSet parameters = form_->parameters();
    const auto number = [](double value, int decimals) {
        return QString::number(value, 'f', decimals);
    };
    if (identifier == join_fields_identifier && makes_new_image()) {
        const std::vector<FieldImage> fields = named_fields(parameters);
        GridBox canvas;
        for (const FieldImage& field : fields) {
            if (const auto placement = sky_grid_placement(*field.header, field.image->width(),
                                                          field.image->height())) {
                canvas = united(canvas, placement->box);
            }
        }
        if (canvas.empty()) {
            return {};
        }
        const std::size_t channels = fields.front().image->channels();
        const double bytes = static_cast<double>(
            join_memory(canvas, channels, parameters.boolean("maps"), parameters.real("feather"),
                        join_options(parameters).seam));
        return tr("The mosaic: %1 x %2 pixels, %n channel(s); joining takes about %3 GB besides "
                  "the fields.",
                  nullptr, static_cast<int>(channels))
            .arg(canvas.width)
            .arg(canvas.height)
            .arg(number(bytes / 1e9, 2));
    }
    const ImageSession* session = target();
    if (identifier != sky_grid_identifier || session == nullptr) {
        return {};
    }
    const Document& document = session->document();
    try {
        const FieldOutline own = field_outline(session->name().toStdString(), document.metadata(),
                                               document.width(), document.height());
        std::vector<FieldOutline> outlines;
        for (const std::string& name : field_names(parameters.text(fields_parameter))) {
            if (const auto header = header_source_ ? header_source_(to_qstring(name)) : nullptr) {
                outlines.push_back(
                    field_outline(name, header->metadata, header->width, header->height));
            }
        }
        if (outlines.empty()) {
            outlines.push_back(own);
        }
        const GridPlan plan =
            parameters.choice("grid") == "given"
                ? plan_on_grid(outlines, SkyGrid{{parameters.real("centre_ra"),
                                                  parameters.real("centre_dec")},
                                                 parameters.real("scale"),
                                                 parameters.real("rotation")})
                : plan_sky_grid(outlines, parameters.choice("orientation") == "north_up"
                                              ? GridOrientation::north_up
                                              : GridOrientation::smallest_area);
        const GridBox box = field_box(plan.grid, own);
        return tr("Sky grid: RA %1°, Dec %2°, %3 arcsec/px, rotation %4°. %5 takes %6 x %7 "
                  "pixels of it; the mosaic %8 x %9.")
            .arg(number(plan.grid.centre.ra, 4), number(plan.grid.centre.dec, 4),
                 number(plan.grid.scale, 3), number(plan.grid.rotation, 2), session->name())
            .arg(box.width)
            .arg(box.height)
            .arg(plan.canvas.width)
            .arg(plan.canvas.height);
    } catch (const std::exception& error) {
        return to_qstring(error.what());
    }
}

void ProcessWindow::set_header_source(HeaderSource source) {
    header_source_ = std::move(source);
    update_state();
}

void ProcessWindow::set_session_source(SessionSource source) {
    session_source_ = std::move(source);
}

bool ProcessWindow::apply_to_named_images() {
    if (workflow_target_) {
        show_message(tr("This workflow step can only be applied to its original target."), true);
        return false;
    }
    const std::string& identifier = process_.declaration().applies_to_named_images;
    if (identifier.empty()) {
        return false;
    }
    const ParameterSet parameters = form_->parameters();
    const std::vector<std::string> names = field_names(parameters.text(identifier));
    if (names.empty() || !session_source_) {
        show_message(tr("Tick the images to apply the process to."), true);
        return false;
    }
    if (const QStringList list = form_->problems(); !list.isEmpty()) {
        show_message(tr("Cannot apply: %1").arg(list.join(QLatin1Char(' '))), true);
        return false;
    }
    std::vector<ImageSession*> sessions;
    for (const std::string& name : names) {
        ImageSession* session = session_source_(to_qstring(name));
        if (session == nullptr) {
            show_message(tr("Cannot apply: %1 is not open.").arg(to_qstring(name)), true);
            return false;
        }
        if (session->busy()) {
            show_message(tr("Cannot apply: %1 is busy with another step; try again when it has "
                            "ended.")
                             .arg(to_qstring(name)),
                         true);
            return false;
        }
        sessions.push_back(session);
    }
    // All at once: each step reads the named images as they are before any of them changes.
    // The window follows the last; the console says how each ended.
    int started = 0;
    for (ImageSession* session : sessions) {
        watch_step(*session);
        if (session->apply(this, process_, parameters, devices_.current(),
                           SelectionCombination::replace, RemovedPart::discarded,
                           ModelKept::none)) {
            ++started;
        }
    }
    if (started == 0) {
        return false;
    }
    show_message(tr("%1 runs on %n image(s); the console says how each ends.", nullptr, started)
                     .arg(to_qstring(process_.declaration().label)),
                 false);
    return true;
}

QString ProcessWindow::reference_note() const {
    const ImageSession* session = target();
    if (session == nullptr || bound_layer_ ||
        process_.declaration().identifier != pixel_math_identifier) {
        return {};
    }
    const std::string name = session->name().toStdString();
    const std::vector<std::string> read = process_.images_read(form_->parameters());
    if (std::find(read.begin(), read.end(), name) == read.end()) {
        return {};
    }
    return tr("%1 names the target itself: it is read as its window shows it before the change.")
        .arg(to_qstring(pixel_math_image_reference(name)));
}

void ProcessWindow::open_images_changed() {
    if (!process_.declaration().uses_images) {
        return;
    }
    update_image_list();
    update_state();
    if (preview_on() && !bound_layer_ && process_.needs_images(form_->parameters())) {
        // The images it reads may have changed.
        request_preview();
    }
}

void ProcessWindow::update_image_list() {
    if (process_.declaration().identifier != pixel_math_identifier || !image_source_) {
        return;
    }
    const ImageSession* session = target();
    if (session == nullptr) {
        form_->set_inserted_entries(tr("Open images"),
                                    {InsertedEntry{QString(), tr("There is no target image.")}});
        return;
    }
    const Document& document = session->document();
    QList<InsertedEntry> entries;
    for (const QString& name : form_->image_names()) {
        const std::shared_ptr<const Image> image = image_source_(name);
        if (image == nullptr || image->width() != document.width() ||
            image->height() != document.height()) {
            continue;
        }
        QString help = image->channels() == 1 ? tr("grey")
                       : image->channels() == 3
                           ? tr("colour")
                           : tr("%n channel(s)", nullptr, static_cast<int>(image->channels()));
        if (name == session->name()) {
            help = tr("%1, the target itself, as it is before the change").arg(help);
        }
        entries << InsertedEntry{to_qstring(pixel_math_image_reference(name.toStdString())), help};
    }
    if (entries.isEmpty()) {
        entries << InsertedEntry{QString(), tr("No open image has the width and height of the "
                                               "target, %1 x %2 pixels.")
                                                .arg(document.width())
                                                .arg(document.height())};
    }
    form_->set_inserted_entries(tr("Open images of this size"), entries);
}

std::vector<NamedImageSize> ProcessWindow::open_image_sizes(const ParameterSet& parameters) const {
    std::vector<NamedImageSize> sizes;
    if (!image_source_) {
        return sizes;
    }
    for (const std::string& name : process_.images_read(parameters)) {
        if (name.empty()) {
            continue;
        }
        if (const std::shared_ptr<const Image> image = image_source_(to_qstring(name))) {
            sizes.push_back(NamedImageSize{
                .name = name, .size = {image->width(), image->height(), image->channels()}});
        }
    }
    return sizes;
}

bool ProcessWindow::makes_new_image() const {
    return result_box_ != nullptr && result_box_->currentData().toBool() && !bound_layer_;
}

void ProcessWindow::set_new_image(bool new_image) {
    if (result_box_ != nullptr) {
        result_box_->setCurrentIndex(std::max(0, result_box_->findData(new_image)));
    }
}

bool ProcessWindow::settles_images(const ProcessDeclaration& declaration) {
    return declaration.uses_images && declaration.settles_images;
}

QString ProcessWindow::licence_note() const {
    if (script_waits_for_approval(process_)) {
        return script_approval_note(process_, licence_declined_);
    }
    const std::string& tool = process_.declaration().external_tool;
    if (tool.empty() || !licence_pending(tool)) {
        return {};
    }
    const QStringList texts = licence_texts(to_qstring(find_external_tool(tool)->name));
    return licence_declined_ ? texts.at(1) : texts.at(0);
}

std::optional<ParameterProblem> ProcessWindow::engine_problem() const {
    // With a target, the parameters are checked against its size too, such as a crop rectangle
    // that must lie inside the image, and new images made from it (a colour image for Dual-Band
    // Separation).
    const ImageSession* session = target();
    const ParameterSet parameters = form_->parameters();
    return session != nullptr && (!makes_new_image() || new_image_from_target_)
               ? process_.check_problem_for(parameters, ImageSize{session->document().width(),
                                                                  session->document().height(),
                                                                  session->document().channels()})
               : process_.check_problem(parameters);
}

std::shared_ptr<const Image> ProcessWindow::input_image() const {
    if (bound_layer_) {
        return layer_input_ ? layer_input_->image() : nullptr;
    }
    if (!connected_) {
        return nullptr;
    }
    const ProcessDeclaration& declaration = process_.declaration();
    if (declaration.makes_selection || !declaration.keeps_size || declaration.header_only ||
        declaration.every_layer || all_layers()) {
        // Selections read the composite. With all layers there is no single input to show.
        return connected_->image();
    }
    const Document& document = connected_->document();
    try {
        const Target target = document.target();
        const Layer& layer = document.layer(target.layer);
        return target.part == TargetPart::mask ? layer.mask() : layer.pixels();
    } catch (const DocumentError&) {
        // The target line explains why there is no pixel layer to act on.
        return nullptr;
    }
}

void ProcessWindow::update_process_input() {
    if (bound_layer_) {
        if (layer_input_ == nullptr) {
            layer_input_ = new LayerInput(devices_.pool(), this);
            connect(layer_input_, &LayerInput::changed, this, &ProcessWindow::show_layer_input);
        }
        layer_input_->follow(connected_, *bound_layer_);
        return;
    }
    const auto input = input_image();
    form_->set_target_image(input);
    if (black_point_line_ != nullptr) {
        black_point_line_->set_image(input);
    }
}

void ProcessWindow::update_target_image() {
    update_process_input();
    update_image_list();
    if (header_editor_ != nullptr) {
        if (connected_) {
            const Document& document = connected_->document();
            header_editor_->set_file_written(connected_->file_written());
            header_editor_->set_header(document.metadata(), document.width(), document.height(),
                                       document.channels());
        } else {
            header_editor_->clear_header();
        }
    }
}

void ProcessWindow::show_layer_input() {
    if (poster_panel_) {
        update_state();
    }
    if (gradient_grid_ != nullptr) {
        gradient_grid_->update_state();
    }
    if (layer_input_->fetching()) {
        // The input of before stays until the new one is there.
        if (black_point_line_ != nullptr) {
            black_point_line_->set_waiting();
        }
        return;
    }
    form_->set_target_image(layer_input_->image(), true);
    if (black_point_line_ != nullptr) {
        if (layer_input_->image()) {
            black_point_line_->set_image(layer_input_->image(), true);
        } else {
            black_point_line_->set_unmeasured(layer_input_->missing());
        }
    }
}

void ProcessWindow::header_edits_changed() {
    show_message(QString(), false);
    ParameterSet parameters = form_->parameters();
    const std::string& identifier = process_.declaration().parameters.front().identifier;
    try {
        parameters.set(identifier, ParameterValue{header_edits_text(header_editor_->edits())});
    } catch (const ParameterError& error) {
        // Too long for the setting: the edits stay as the form has them.
        show_message(to_qstring(error.what()), true);
        form_edits_changed();
        return;
    }
    syncing_header_ = true;
    form_->set_parameters(parameters);
    syncing_header_ = false;
    update_state();
}

void ProcessWindow::form_edits_changed() {
    const std::string& identifier = process_.declaration().parameters.front().identifier;
    // Edits with a mistake are shown as far as they read; the problem line says the rest.
    header_editor_->set_edits(read_header_edits(form_->parameters().text(identifier)).edits);
}

void ProcessWindow::show_pointer(const ImageSession* session, std::optional<QPoint> pixel) {
    const ImageSession* now = target();
    if (session == nullptr || session != now) {
        return;
    }
    std::optional<std::vector<float>> samples;
    std::optional<std::pair<std::size_t, std::size_t>> at;
    const auto image = input_image();
    if (pixel && image && pixel->x() >= 0 && pixel->y() >= 0 &&
        static_cast<std::size_t>(pixel->x()) < image->width() &&
        static_cast<std::size_t>(pixel->y()) < image->height()) {
        std::vector<float> values;
        for (std::size_t c = 0; c < image->channels(); ++c) {
            values.push_back(image->at(static_cast<std::size_t>(pixel->x()),
                                       static_cast<std::size_t>(pixel->y()), c));
        }
        samples = std::move(values);
        at = std::pair{static_cast<std::size_t>(pixel->x()), static_cast<std::size_t>(pixel->y())};
    }
    form_->show_pointer_samples(samples, at);
}

void ProcessWindow::update_state() {
    ImageSession* session = target();
    const bool new_image = makes_new_image();
    // All layers fall back to the active layer where the chooser no longer offers them.
    if (all_layers_ && !all_layers()) {
        all_layers_ = false;
        update_process_input();
        if (connected_ && preview_on()) {
            request_preview();
        }
    }
    if (method_box_ != nullptr) {
        // Settings set with the form's signals blocked (a bound layer, undo, redo) may stand for
        // another method.
        show_method();
        // Another process's method takes the window's place, which neither a running step nor
        // a bound layer allows; a method of the process itself is a setting as any other.
        auto* items = qobject_cast<QStandardItemModel*>(method_box_->model());
        const std::span<const WindowMethod> methods =
            window_methods(process_.declaration().identifier);
        for (int i = 0; i < method_box_->count() && items != nullptr; ++i) {
            const bool own =
                methods[static_cast<std::size_t>(i)].process == process_.declaration().identifier;
            if (QStandardItem* item = items->item(i)) {
                item->setEnabled(own || (!step_running_ && !bound_layer_));
            }
        }
    }
    const QStringList list = problems();
    // The place of a mistake in a text is marked in its editor.
    form_->mark_problem(form_->problems().isEmpty() ? engine_problem() : std::nullopt);
    QString note = bound_layer_ ? QString() : licence_note();
    if (note.isEmpty()) {
        note = reference_note();
    }
    if (note.isEmpty() && list.isEmpty()) {
        note = mosaic_note();
    }
    if (apply_to_named_ != nullptr) {
        apply_to_named_->setEnabled(
            !workflow_target_ && !step_running_ && form_->problems().isEmpty() &&
            !field_names(form_->parameters().text(process_.declaration().applies_to_named_images))
                 .empty());
    }
    if (list.isEmpty() && note.isEmpty()) {
        problem_label_->hide();
    } else if (list.isEmpty()) {
        // A note, not a problem: no symbol.
        problem_label_->set_symbol(std::nullopt);
        problem_label_->setText(note);
        problem_label_->show();
    } else {
        problem_label_->set_symbol(Icon::warning);
        const QString text = list.join(QLatin1Char(' '));
        if (bound_layer_) {
            problem_label_->setText(tr("The layer keeps its settings: %1").arg(text));
        } else {
            problem_label_->setText(preview_on() && session != nullptr
                                        ? tr("Cannot apply or preview: %1").arg(text)
                                        : tr("Cannot apply: %1").arg(text));
        }
        problem_label_->show();
    }
    // The target line: the image, and with more than one layer the layer ("M31 › Stars"), and
    // what else the apply button acts by. The image's name stands as a marker in the wording, so
    // that the line can cut it where it is too narrow. The apply button's tooltip says the whole
    // of it as one sentence, with the file of the image.
    const QString line_before = target_line_->text() + target_line_->note();
    const QChar marker = TargetLine::name_marker;
    QString apply_tip;
    if (session == nullptr) {
        target_line_->set_target(tr("Target: no image is open"), QString(), QString());
    } else {
        const QFontMetrics metrics = target_line_->fontMetrics();
        const int width = metrics.averageCharWidth() * target_name_characters;
        const Document& document = session->document();
        const QString image = session->name();
        const QString file = session->file_path();
        QString name(marker);
        const std::optional<Selection>& selection = document.selection();
        // The layer part as a chooser, for an image of more than one pixel layer.
        const bool chooser = document.pixel_layers().size() > 1;
        const QString chooser_part = tr("%1 › %2").arg(name, QString(TargetLine::chooser_marker));
        // The words of the chooser's choice in the apply button's tooltip.
        QString chosen;
        if (chooser) {
            chosen = update_layer_chooser(document, width);
        }
        if (bound_layer_) {
            if (chooser) {
                name = chooser_part;
            }
            if (document.contains(*bound_layer_)) {
                const QString layer = to_qstring(document.layer(*bound_layer_).name());
                if (!chooser) {
                    name =
                        tr("%1 › %2").arg(name, metrics.elidedText(layer, Qt::ElideMiddle, width));
                }
                const QString label = to_qstring(process_.declaration().label);
                // The layer's name only where it says more than the process's label.
                setWindowTitle(layer == label ? tr("%1 – adjustment layer").arg(label)
                                              : tr("%1 – adjustment layer %2").arg(label, layer));
            }
            target_line_->set_target(tr("Bound to %1").arg(name), image,
                                     tr("adjustment layer, acts at once"), file);
            // The button names the layer the pixels go into; why it cannot is its tip.
            QString flatten_text = tr("Flatten into the pixels");
            QString flatten_tip;
            if (document.contains(*bound_layer_)) {
                if (const auto problem = document.flatten_problem(*bound_layer_)) {
                    flatten_tip = to_qstring(*problem);
                } else {
                    const QString into =
                        to_qstring(document.layer(document.flatten_target(*bound_layer_)).name());
                    flatten_text = tr("Flatten into %1")
                                       .arg(metrics.elidedText(into, Qt::ElideMiddle, width / 2));
                }
            }
            flatten_button_->setText(flatten_text);
            flatten_button_->setToolTip(flatten_tip);
            flatten_button_->setEnabled(flatten_tip.isEmpty() && bound_layer() != nullptr &&
                                        !session->busy() && !step_running_ && !storing_ &&
                                        !flattening_);
        } else {
            QString what = name;
            if (chooser) {
                what = chooser_part;
            }
            if (process_.declaration().makes_selection) {
                apply_tip = tr("Select in %1").arg(name);
            } else {
                // In the tooltip the chooser's choice in words of a sentence.
                QString tip_what = chooser ? tr("%1 › %2").arg(name, chosen) : name;
                if (!chooser && document.layer_count() > 1 && !process_.declaration().header_only) {
                    if (!process_.declaration().keeps_size || process_.declaration().every_layer) {
                        what = tr("%1 (all layers)").arg(what);
                    } else if (const auto layer = target_name(document)) {
                        what = tr("%1 › %2").arg(
                            what, metrics.elidedText(*layer, Qt::ElideMiddle, width));
                    }
                    tip_what = what;
                }
                if (selection && selection->enabled() && process_.declaration().keeps_size &&
                    !process_.declaration().header_only && !process_.declaration().every_layer &&
                    !(gradient_grid_ && measures_selection(form_->parameters()))) {
                    what = tr("%1 through the selection").arg(what);
                    tip_what = tr("%1 through the selection").arg(tip_what);
                }
                apply_tip = tr("Apply to %1").arg(tip_what);
            }
            if (pinned()) {
                target_line_->set_target(tr("Target: %1 · pinned").arg(what), image, QString(),
                                         file);
            } else {
                target_line_->set_target(tr("Target: %1").arg(what), image,
                                         tr("follows the active image"), file);
            }
            apply_tip.replace(marker, image);
            if (!file.isEmpty()) {
                apply_tip += QLatin1Char('\n') + file;
            }
        }
    }
    if (combination_ != nullptr) {
        // Without a selection there is nothing to combine with, and a mask image holds the new
        // selection alone.
        combination_->setEnabled(session != nullptr && session->document().selection() &&
                                 !new_image);
    }
    if (process_.declaration().makes_selection) {
        if (!shows_done()) {
            apply_button_->setText(new_image ? tr("Apply") : tr("Select"));
        }
        apply_button_->setProperty(help_property, new_image ? new_image_help_ : apply_help_);
    }
    if (removed_ != nullptr) {
        // Only while the result is the image without the part, and it goes to a layer's pixels.
        bool pixels = false;
        if (session != nullptr) {
            try {
                pixels = session->document().target().part == TargetPart::pixels;
            } catch (const DocumentError&) {
                pixels = false;
            }
        }
        // Beside one layer only: not with all layers.
        removed_->setEnabled(pixels && bound_layer_ == std::nullopt && list.isEmpty() &&
                             !all_layers() && process_.takes_out(form_->parameters()).has_value());
    }
    if (kept_model_ != nullptr) {
        // Only while the result is the corrected image, and it goes to a layer's pixels.
        bool pixels = false;
        if (session != nullptr) {
            try {
                pixels = session->document().target().part == TargetPart::pixels;
            } catch (const DocumentError&) {
                pixels = false;
            }
        }
        kept_model_->setEnabled(pixels && bound_layer_ == std::nullopt && list.isEmpty() &&
                                !all_layers() &&
                                process_.fitted_model(form_->parameters()).has_value());
    }
    // The header's window applies changes, and there are none yet.
    const bool nothing_to_apply = header_editor_ != nullptr && header_editor_->edits().empty();
    apply_button_->setEnabled((session != nullptr || (new_image && !new_image_from_target_)) &&
                              list.isEmpty() && !step_running_ && !nothing_to_apply);
    if (new_image && !new_image_from_target_) {
        apply_tip = new_image_tip_;
    } else if (new_image && session != nullptr) {
        apply_tip = QString(new_image_tip_).replace(QStringLiteral("%1"), session->name());
    }
    if (geometry_panel_ != nullptr) {
        geometry_panel_->update_state();
    }
    if (poster_panel_) {
        poster_panel_->update_state(input_image(), list.isEmpty());
    }
    if (faint_star_panel_) {
        faint_star_panel_->update_state();
    }
    if (gradient_grid_) {
        gradient_grid_->update_state();
    }
    if (halo_panel_ != nullptr) {
        halo_panel_->update_state();
    }
    if (colour_ranges_panel_ != nullptr) {
        colour_ranges_panel_->update_state();
    }
    apply_button_->setToolTip(apply_tip);
    pin_button_->setEnabled(!bound_layer_ && (session != nullptr || pinned()));
    pin_button_->setText(pinned() ? tr("Fixed") : tr("Follows"));
    if (session == nullptr) {
        pin_button_->setToolTip(tr("Pin: there is no image to pin the window to."));
    } else if (pinned()) {
        pin_button_->setToolTip(tr("Pinned to %1: the window acts on it whichever image is "
                                   "active. A click lets it follow the active image again.")
                                    .arg(session->name()));
    } else {
        pin_button_->setToolTip(
            tr("Pin the window to %1, so that it keeps acting on it whichever image is active.")
                .arg(session->name()));
    }
    // A mask image is previewed as the selection it holds.
    preview_box_->setEnabled(
        session != nullptr &&
        (process_.declaration().repeatable ||
         (previews_script(process_.declaration()) && !script_waits_for_approval(process_))) &&
        !process_.declaration().uses_catalogue && !settles_images(process_.declaration()) &&
        (!new_image || process_.declaration().makes_selection));
    if (auto* editor = form_->multiscale_editor()) {
        editor->set_preview_available(!bound_layer_ && preview_box_->isEnabled());
        if (!preview_on()) {
            editor->clear_solo();
        }
    }
    if (target_line_->text() + target_line_->note() != line_before) {
        // Another target: the window grows, if it must, until the line says it whole (with long
        // names cut to the length the line asks room for).
        widen_to_contents();
    }
}

void ProcessWindow::request_preview() {
    if (bound_layer_) {
        // The live display of a change that waits to be stored; a problem ends it.
        if (connected_ && change_pending_ && problems().isEmpty()) {
            preview_refused_ = false;
            connected_->show_adjustment_preview(this, *bound_layer_, form_->parameters(),
                                                devices_.current());
            busy_->set_busy(connected_->preview_busy());
        }
        return;
    }
    if (!preview_on() || !connected_ ||
        (!process_.declaration().repeatable && !previews_script(process_.declaration())) ||
        process_.declaration().uses_catalogue || settles_images(process_.declaration())) {
        return;
    }
    if (makes_new_image() && !process_.declaration().makes_selection) {
        // The new image is not the target: nothing to show on it.
        preview_refused_ = false;
        connected_->end_preview(this);
        busy_->set_busy(false);
        return;
    }
    if (preview_waits_ && preview_has_to_wait()) {
        // Nothing to show yet. The window takes the preview over all the same: what is missing may
        // be picked on the image, which another window's preview would be in the way of.
        connected_->end_preview(connected_->preview_owner());
        return;
    }
    preview_waits_ = false;
    if (const QStringList list = problems(); !list.isEmpty()) {
        // The view says that there is no preview, and why; the problem line says it here.
        preview_refused_ = true;
        connected_->refuse_preview(this, list.join(QLatin1Char(' ')));
        busy_->set_busy(false);
        return;
    }
    preview_refused_ = false;
    if (auto range = form_->range_selection()) {
        if (mask_brush_) {
            mask_brush_->include_pending(*range);
        }
        // Where the range of the curves acts, shown as a selection preview shows a selection.
        const Process& selection = *find_process("brightness_selection");
        connected_->show_preview(this, selection, *range, devices_.preview(selection));
        busy_->set_busy(connected_->preview_busy());
        return;
    }
    auto parameters = form_->parameters();
    if (auto* editor = form_->multiscale_editor()) {
        if (const auto isolated = editor->isolated_preview(parameters)) {
            const Process& preview = multiscale_detail_preview();
            connected_->show_preview(this, preview, *isolated, devices_.preview(preview),
                                     applied_combination(), all_layers());
            busy_->set_busy(connected_->preview_busy());
            return;
        }
    }
    if (mask_brush_) {
        mask_brush_->include_pending(parameters);
    }
    connected_->show_preview(this, process_, parameters, devices_.preview(process_),
                             applied_combination(), all_layers());
    busy_->set_busy(connected_->preview_busy());
}

void ProcessWindow::target_changed_state() {
    update_target_image();
    if (bound_layer_) {
        if (!storing_) {
            // Undo, redo, or a step of someone else: the editing run is over.
            run_.reset();
        }
        follow_layer();
        return;
    }
    update_state();
    restart_refused_preview(false);
}

void ProcessWindow::restart_refused_preview(bool always) {
    // The session computes an active preview again by itself after undo and redo and for another
    // layer or mask; a preview it was refused, or that is refused now, is asked for here.
    if (!bound_layer_ && preview_on() && connected_ && connected_->preview_owner() == this &&
        (always || preview_refused_ || !problems().isEmpty())) {
        request_preview();
    }
    restart_waiting_preview();
}

void ProcessWindow::restart_waiting_preview() {
    if (!bound_layer_ && preview_on() && connected_ && preview_waits_) {
        request_preview();
    }
}

void ProcessWindow::clear_preview_failure() {
    if (preview_failure_shown_) {
        preview_failure_shown_ = false;
        show_message(QString(), false);
    }
}

bool ProcessWindow::apply() {
    if (bound_layer_) {
        // Nothing to apply: the layer acts continuously. A change that waits is stored now.
        settle_timer_->stop();
        if (change_pending_ && !storing_) {
            store();
        }
        return false;
    }
    ImageSession* session = target();
    if (makes_new_image()) {
        if (new_image_from_target_ && session == nullptr) {
            show_message(tr("There is no image to make the new images from. Open an image first."),
                         true);
            return false;
        }
        if (const QStringList list = problems(); !list.isEmpty()) {
            show_message(tr("Cannot apply: %1").arg(list.join(QLatin1Char(' '))), true);
            return false;
        }
        show_message(new_image_making_, false);
        emit new_image_requested();
        return true;
    }
    if (session == nullptr) {
        show_message(tr("There is no image to apply the process to. Open an image first."), true);
        return false;
    }
    const QStringList list = problems();
    if (!list.isEmpty()) {
        show_message(tr("Cannot apply: %1").arg(list.join(QLatin1Char(' '))), true);
        return false;
    }
    if (header_editor_ != nullptr && header_editor_->edits().empty()) {
        show_message(tr("There is no change of the header to apply."), true);
        return false;
    }
    // The program of another author whose licence must be accepted first: the user reads and
    // accepts the agreement, or the process is not applied.
    if (const std::string& tool = process_.declaration().external_tool; !tool.empty()) {
        const bool declined = ask_for_licence(this, tool) == LicenceAnswer::declined;
        licence_declined_ = declined;
        update_state();
        if (declined) {
            const QString name = to_qstring(find_external_tool(tool)->name);
            show_message(tr("%1 was not applied: %2 runs only after you have accepted its licence "
                            "agreement.")
                             .arg(to_qstring(process_.declaration().label), name),
                         true);
            return false;
        }
    }
    // A script of the user runs only once the user has seen it and allowed it.
    if (!ask_for_script_approval(this, process_)) {
        licence_declined_ = true;
        update_state();
        show_message(tr("%1 was not applied: its script runs only after you have allowed it.")
                         .arg(to_qstring(process_.declaration().label)),
                     true);
        return false;
    }
    if (!process_.declaration().script.empty()) {
        licence_declined_ = false;
        update_state();
    }
    // A modal licence or script prompt can run the event loop.
    if (workflow_target_ && (session != target() || !problems().isEmpty()))
        return false;
    if (preview_waits_) {
        // Applying ends the preview, also one that has not begun.
        set_preview(false);
    }
    watch_step(*session);
    return session->apply(this, process_, form_->parameters(), devices_.current(), combination(),
                          removed_choice(), kept_model_choice(), all_layers());
}

void ProcessWindow::set_image_source(ImageSource source) {
    image_source_ = std::move(source);
    // The view of a kernel image's size.
    form_->set_image_source(image_source_);
    update_image_list();
    update_state();
}

void ProcessWindow::show_new_image_outcome(const QString& text, bool failed, bool warned) {
    show_message(text, failed || warned, !failed);
    emit new_image_ended(!failed, text);
}

RemovedPart ProcessWindow::removed_choice() const {
    if (removed_ == nullptr || !removed_->isEnabled()) {
        return RemovedPart::discarded;
    }
    return static_cast<RemovedPart>(removed_->currentData().toInt());
}

SelectionCombination ProcessWindow::combination() const {
    if (combination_ == nullptr) {
        return SelectionCombination::replace;
    }
    return static_cast<SelectionCombination>(combination_->currentData().toInt());
}

SelectionCombination ProcessWindow::applied_combination() const {
    return makes_new_image() ? SelectionCombination::replace : combination();
}

ModelKept ProcessWindow::kept_model_choice() const {
    if (kept_model_ == nullptr || !kept_model_->isEnabled()) {
        return ModelKept::none;
    }
    return static_cast<ModelKept>(kept_model_->currentData().toInt());
}

void ProcessWindow::set_kept_model(ModelKept kept) {
    if (kept_model_ != nullptr) {
        kept_model_->setCurrentIndex(std::max(0, kept_model_->findData(static_cast<int>(kept))));
    }
}

void ProcessWindow::set_combination(SelectionCombination combination) {
    if (combination_ != nullptr) {
        combination_->setCurrentIndex(combination_->findData(static_cast<int>(combination)));
    }
}

void ProcessWindow::show_message(const QString& text, bool problem, bool applied) {
    preview_failure_shown_ = false;
    message_ = text;
    message_problem_ = problem;
    message_success_ = applied;
    if (applied && !applied_) {
        // This records a successful use of this window. Later messages, including warnings
        // and failed retries, describe the current result independently.
        applied_ = true;
        apply_button_->setIcon(done_icon(*apply_button_));
        apply_button_->setText(tr("Applied"));
        apply_button_->setAccessibleName(apply_button_->text());
    }
    update_message_line();
}

void ProcessWindow::update_message_line() {
    // A message first; without one, what the preview shows, quietly.
    const bool note = message_.isEmpty();
    QPalette colours = message_label_->palette();
    colours.setColor(QPalette::WindowText, note ? secondary_text_colour()
                                           : message_problem_
                                               ? problem_colour()
                                               : palette().color(QPalette::WindowText));
    message_label_->setPalette(colours);
    // The place of the messages keeps its height: the window does not change with the text.
    const QString& text = note ? preview_note_ : message_;
    // A problem and a step applied have their symbol before them.
    if (!note && message_problem_) {
        message_label_->set_symbol(Icon::warning);
    } else if (!note && message_success_) {
        message_label_->set_symbol(Icon::check, accent_colour());
    } else {
        message_label_->set_symbol(std::nullopt);
    }
    message_label_->setText(text);
    message_label_->setVisible(!text.isEmpty());
}

void ProcessWindow::step_started(QObject* owner) {
    if (owner != this) {
        return;
    }
    step_running_ = true;
    if (storing_) {
        // Storing the settings is quick and goes on while the settings change: no bar.
        busy_->set_busy(true);
        update_state();
        return;
    }
    // An external program may report no progress; the bar shows that it works until it does.
    progress_->setRange(0, process_.declaration().external_tool.empty() ? progress_steps : 0);
    progress_->setValue(0);
    percent_->clear();
    step_start_ = std::chrono::steady_clock::now();
    step_fraction_.reset();
    update_progress();
    time_timer_->start(40);
    if (colour_panel_ != nullptr) {
        // What an earlier run found is not the result of this one.
        colour_panel_->clear_findings();
    }
    if (continuum_panel_ != nullptr) {
        continuum_panel_->clear_findings();
    }
    if (match_panel_ != nullptr) {
        match_panel_->clear_findings();
    }
    show_running(true);
    show_message(step_session_ ? step_session_->busy_text() : QString(), false);
    update_state();
}

void ProcessWindow::show_running(bool running) {
    // The progress and Cancel take the place of the button that starts the step.
    progress_box_->setVisible(running);
    progress_->setVisible(running);
    percent_->setVisible(running);
    cancel_button_->setVisible(running);
    apply_button_->setVisible(!running && !bound_layer_);
    flatten_button_->setVisible(!running && bound_layer_.has_value());
}

void ProcessWindow::step_progress(QObject* owner, double fraction) {
    if (owner == this && step_running_ && !storing_) {
        // The future reports its initial zero even before the worker has started.
        // Leave the ring turning until the first advance.
        if (!step_fraction_ && fraction == 0.0) {
            return;
        }
        if (progress_->maximum() == 0 && fraction > 0.0) {
            progress_->setRange(0, progress_steps);
        }
        progress_->setValue(static_cast<int>(fraction * progress_steps));
        if (progress_->maximum() > 0) {
            // Rounded down: 100 % only when the step has done all of it.
            percent_->setText(
                tr("%1 %").arg(static_cast<int>(std::clamp(fraction, 0.0, 1.0) * 100.0)));
            if (!step_fraction_) {
                // Now the ring moves with the share. Only the time needs a timer.
                time_timer_->setInterval(1000);
            }
            step_fraction_ = std::clamp(fraction, 0.0, 1.0);
            update_progress();
        }
    }
}

void ProcessWindow::update_progress() {
    QVariant progress;
    if (step_running_ && !storing_) {
        const double seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - step_start_).count();
        time_->setText(step_time_text(seconds, step_fraction_));
        progress = QVariant::fromValue(
            TitleProgress{step_fraction_, step_fraction_ ? 0.0 : progress_angle(seconds)});
    }
    // The floating window takes it over (floating_process_window.h).
    setProperty(title_progress_property, progress);
    if (auto* sub = qobject_cast<QMdiSubWindow*>(parentWidget())) {
        // Minimised on the workspace: its bar.
        sub->update();
    }
}

void ProcessWindow::step_finished(QObject* owner, const StepResult& result) {
    if (owner != this) {
        update_state();
        return;
    }
    step_running_ = false;
    show_running(false);
    time_timer_->stop();
    update_progress();
    const bool problem =
        result.kind == StepResult::Kind::failed || result.kind == StepResult::Kind::gpu_failed;
    if (storing_) {
        storing_ = false;
        busy_->set_busy(connected_ && connected_->preview_busy());
        const bool stored = result.kind == StepResult::Kind::applied && step_session_;
        if (stored) {
            // The run goes on while the history is as this store left it.
            const Document& document = step_session_->document();
            run_ = std::pair{document.history_position(), document.history().size()};
            // What the layer's result holds outside 0 to 1 (Pixel Math), until a store that
            // holds nothing such takes it away.
            const QString range = range_warning(result);
            if (!range.isEmpty()) {
                show_message(range, true);
                range_shown_ = true;
            } else if (range_shown_) {
                show_message(QString(), false);
            }
        } else {
            // A failure or cancellation leaves the layer as it was; the change waits until the
            // settings change again.
            show_message(result.message, problem);
            flatten_after_store_ = false;
        }
        follow_layer();
        if (stored && flatten_after_store_) {
            flatten_after_store_ = false;
            flatten();
        } else if (change_pending_ && stored) {
            // The settings changed again while they were stored.
            settle_timer_->start();
        }
        return;
    }
    if (flattening_) {
        flattening_ = false;
        if (result.kind == StepResult::Kind::applied) {
            // The layer is in the pixels now: nothing is left to edit.
            QWidget* frame = parentWidget() != nullptr ? parentWidget() : this;
            frame->close();
            return;
        }
    }
    // A background model that may hold an object: below the line of the step, as a problem.
    QString message = result.message;
    bool warned = false;
    if (const auto* model =
            std::any_cast<std::shared_ptr<const GradientRemovalFindings>>(&result.findings);
        result.kind == StepResult::Kind::applied && model != nullptr && *model != nullptr) {
        if (const QString warning = model_check_message(**model); !warning.isEmpty()) {
            message += QLatin1Char('\n') + warning;
            warned = true;
        }
    }
    // Halo Removal's cautions, as a problem too.
    if (const auto* halo =
            std::any_cast<std::shared_ptr<const HaloRemovalFindings>>(&result.findings);
        result.kind == StepResult::Kind::applied && halo != nullptr && *halo != nullptr) {
        if (const QString warning = halo_message(**halo); !warning.isEmpty()) {
            message += QLatin1Char('\n') + warning;
            warned = true;
        }
    }
    // Samples limited to 0 to 1 for an external tool, or outside it in Pixel Math's result.
    if (const QString range = range_warning(result); !range.isEmpty()) {
        message += QLatin1Char('\n') + range;
        warned = true;
    }
    show_message(message, problem || warned, result.kind == StepResult::Kind::applied);
    range_shown_ = false;
    if (header_editor_ != nullptr && result.kind == StepResult::Kind::applied) {
        // The edits are in the header now.
        header_editor_->set_edits({});
        syncing_header_ = true;
        form_->reset();
        syncing_header_ = false;
    }
    if (colour_panel_ != nullptr) {
        colour_panel_->show_findings(result.kind == StepResult::Kind::applied ? result.findings
                                                                              : std::any());
    }
    if (continuum_panel_ != nullptr) {
        continuum_panel_->show_findings(result.kind == StepResult::Kind::applied ? result.findings
                                                                                 : std::any());
    }
    if (match_panel_ != nullptr) {
        match_panel_->show_findings(result.kind == StepResult::Kind::applied ? result.findings
                                                                             : std::any());
    }
    if (halo_panel_ != nullptr && result.kind == StepResult::Kind::applied &&
        result.parameters != nullptr) {
        // What the step measured, which stays shown until the next measurement.
        halo_panel_->show_step_findings(result.findings, *result.parameters, step_session_);
    }
    update_state();
    if (result.kind == StepResult::Kind::gpu_failed) {
        offer_cpu(result);
    }
}

QString ProcessWindow::range_warning(const StepResult& result) {
    const auto* range = std::any_cast<std::shared_ptr<const SampleRangeFindings>>(&result.findings);
    if (result.kind != StepResult::Kind::applied || range == nullptr || *range == nullptr) {
        return {};
    }
    return sample_range_message(**range);
}

void ProcessWindow::step_refused(QObject* owner, const QString& reason) {
    if (owner == this) {
        storing_ = false;
        flattening_ = false;
        flatten_after_store_ = false;
        show_message(reason, true);
        update_state();
    }
}

void ProcessWindow::preview_failed(QObject* owner, const Failure& failure) {
    if (owner != this || preview_refused_) {
        // A preview this window refused is explained by the problem line.
        return;
    }
    QString text = tr("The preview failed: %1").arg(failure.message);
    if (failure.kind == Failure::Kind::gpu_failed) {
        text += QLatin1Char(' ') +
                tr("Choose the CPU in the Device menu to preview on the CPU instead.");
    }
    show_message(text, true);
    preview_failure_shown_ = true;
}

void ProcessWindow::offer_cpu(const StepResult& result) {
    const QPointer<ImageSession> session = step_session_;
    if (!session || result.process == nullptr || !result.parameters) {
        return;
    }
    auto* box =
        new QMessageBox(QMessageBox::Warning, windowTitle(),
                        result.message + QStringLiteral("\n\n") + tr("Run it on the CPU instead?"),
                        QMessageBox::NoButton, this);
    box->setObjectName(QStringLiteral("offer_cpu"));
    QPushButton* cpu = box->addButton(tr("Run on the CPU"), QMessageBox::AcceptRole);
    box->addButton(QMessageBox::Close);
    box->setAttribute(Qt::WA_DeleteOnClose);
    const Process* process = result.process;
    const auto parameters = result.parameters;
    const SelectionCombination combination = result.combination;
    connect(box, &QMessageBox::buttonClicked, this,
            [this, box, cpu, session, process, parameters, combination](QAbstractButton* button) {
                if (button == cpu && session) {
                    watch_step(*session);
                    session->apply(this, *process, *parameters, ComputeDevices::cpu(), combination);
                }
                box->close();
            });
    box->open();
}

QString ProcessWindow::add_method_box(QVBoxLayout& layout) {
    const std::string& own = process_.declaration().identifier;
    method_box_ = new QComboBox(this);
    method_box_->setObjectName(QStringLiteral("method"));
    for (const WindowMethod& method : window_methods(own)) {
        method_box_->addItem(tr(method.label));
    }
    // The choice the methods of the process set has no row of its own.
    QStringList hidden;
    for (const WindowMethod& method : window_methods(own)) {
        const QString parameter = to_qstring(method.parameter);
        if (method.process == own && !parameter.isEmpty() && !hidden.contains(parameter)) {
            form_->hide_parameter(parameter);
            hidden << parameter;
        }
    }
    auto* label = new QLabel(tr("Method"), this);
    label->setBuddy(method_box_);
    auto* row = new QHBoxLayout;
    row->addWidget(label);
    row->addWidget(method_box_, 1);
    layout.addLayout(row);
    layout.addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    show_method();
    connect(method_box_, &QComboBox::currentIndexChanged, this, &ProcessWindow::method_chosen);
    // The form's settings, from an icon, a step or Reset, may stand for another method.
    connect(form_, &ParameterForm::changed, this, &ProcessWindow::show_method);
    const QString help =
        tr("Method: how the background is found. Polynomial fits a stiff polynomial surface to "
           "the background of the image alone: for simple gradients and images filled with "
           "nebulae. Flexible surface bends wherever the background does: for a light dome to "
           "one side with darker corners. By reference compares the plate-solved image with a "
           "reference of the same sky, an open image or the H-alpha all-sky map, so that large "
           "faint nebulae stay that a model of the image alone takes for background. Result and "
           "what becomes of the background stay when the method changes.");
    watch_for_help(label, help);
    watch_for_help(method_box_, help);
    // The help view speaks of the choice the window shows: Method first among the settings, in
    // the place of the setting it stands for, which the description calls by its own name.
    const QString view_help =
        hidden.isEmpty()
            ? help + QLatin1Char(' ') +
                  tr("Polynomial and Flexible surface open the settings and the help of Gradient "
                     "Removal in this window.")
            : help + QLatin1Char(' ') +
                  tr("Polynomial and Flexible surface are the two kinds of surface that the "
                     "description calls Model; By reference opens the settings and the help of "
                     "Gradient Removal by Reference in this window.");
    help_view_->setPlainText(process_help_text(process_.declaration(), view_help, hidden));
    return help;
}

std::size_t ProcessWindow::method() const { return method_of(process_, form_->parameters()); }

bool ProcessWindow::set_method(std::size_t method) {
    const std::span<const WindowMethod> methods = window_methods(process_.declaration().identifier);
    if (method >= methods.size() || methods[method].process != process_.declaration().identifier) {
        return false;
    }
    const WindowMethod& chosen = methods[method];
    if (!chosen.parameter.empty()) {
        ParameterSet parameters = form_->parameters();
        if (parameters.choice(chosen.parameter) != chosen.option) {
            parameters.set(chosen.parameter, std::string(chosen.option));
            form_->set_parameters(parameters);
        }
    }
    show_method();
    return true;
}

void ProcessWindow::show_method() {
    if (method_box_ == nullptr) {
        return;
    }
    const QSignalBlocker blocker(method_box_);
    method_box_->setCurrentIndex(static_cast<int>(method()));
}

void ProcessWindow::method_chosen(int index) {
    if (index < 0) {
        return;
    }
    const auto method = static_cast<std::size_t>(index);
    if (set_method(method)) {
        return;
    }
    // Another process's: its window takes this one's place, if it can.
    show_method();
    emit method_requested(method);
}

void ProcessWindow::reset_settings() {
    if (mask_brush_) {
        mask_brush_->reset();
    }
    ParameterSet defaults(process_.declaration());
    const std::span<const WindowMethod> methods = window_methods(process_.declaration().identifier);
    if (const std::size_t kept = method(); kept < methods.size()) {
        // The method stays: its setting keeps the value that chooses it.
        const WindowMethod& chosen = methods[kept];
        if (chosen.process == process_.declaration().identifier && !chosen.parameter.empty()) {
            defaults.set(chosen.parameter, std::string(chosen.option));
        }
    }
    form_->set_parameters(defaults);
    // The window's choices that are no parameters (those keep_button_'s icon holds) go back to a
    // new window's as well: what becomes of the part taken out and of the fitted model, how a
    // selection combines and whether it makes a mask image.
    const ProcessIcon fresh = ProcessIcon::with_defaults(process_);
    if (removed_ != nullptr) {
        removed_->setCurrentIndex(std::max(0, removed_->findData(static_cast<int>(fresh.removed))));
    }
    set_kept_model(fresh.model);
    set_combination(fresh.combination);
    if (result_box_) {
        // A new window always puts the default choice first.
        result_box_->setCurrentIndex(0);
    }
}

void ProcessWindow::take_over_from(const ProcessWindow& other) {
    // Keep the restriction even if the image has closed or the pin was released.
    workflow_source_ = other.workflow_source_;
    workflow_target_ = other.workflow_target_;
    ParameterSet parameters = form_->parameters();
    const ParameterSet given = other.form().parameters();
    bool changed = false;
    for (const std::string_view identifier : shared_window_parameters()) {
        const ParameterDeclaration* own = process_.declaration().find_parameter(identifier);
        const ParameterDeclaration* theirs =
            other.process().declaration().find_parameter(identifier);
        if (own == nullptr || theirs == nullptr || own->type() != theirs->type()) {
            continue;
        }
        const ParameterValue& value = given.value(identifier);
        if (const auto* choice = std::get_if<ChoiceParameter>(&own->kind)) {
            // An option this process does not offer stays as it is.
            const auto* option = std::get_if<std::string>(&value);
            if (option == nullptr || std::none_of(choice->options.begin(), choice->options.end(),
                                                  [&](const ChoiceOption& offered) {
                                                      return offered.identifier == *option;
                                                  })) {
                continue;
            }
        }
        if (parameters.value(identifier) != value) {
            parameters.set(identifier, value);
            changed = true;
        }
    }
    if (changed) {
        form_->set_parameters(parameters);
    }
    if (kept_model_ != nullptr && other.kept_model_ != nullptr) {
        set_kept_model(static_cast<ModelKept>(other.kept_model_->currentData().toInt()));
    }
    if (other.pinned_ != nullptr && !bound_layer_) {
        // Pinned to the same image, which need not be the active one.
        const QPointer<ImageSession> active = active_;
        active_ = other.pinned_;
        set_pinned(true);
        active_ = active;
        retarget();
    } else if (workflow_target_) {
        update_state();
    }
    if (other.preview_on() && !preview_box_->isHidden()) {
        if (other.preview_waits_) {
            start_preview();
        } else {
            set_preview(true);
        }
    }
    if (other.help_shown()) {
        set_help_shown(true);
    }
}

} // namespace starbench::app
