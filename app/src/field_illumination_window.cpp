// SPDX-License-Identifier: GPL-3.0-or-later

#include "field_illumination_window.h"

#include "background.h"
#include "field_contours.h"
#include "file_io.h"
#include "form_layout.h"
#include "image_session.h"
#include "numbers.h"
#include "small_widgets.h"
#include "spacing.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/data_numbers.h>
#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <QApplication>
#include <QComboBox>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <system_error>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

/// How long the window waits after a change for more that come with it, in ms.
constexpr int coalesce_interval = 30;

/// The widest text a figure can show.
const char* const widest_figure = "-00.00, -00.00 / -00.00, -00.00 %";

/// Index 0 of the flat box: the search for the flat; 1 none; then the files the search found,
/// then the open images. Index 0 of the bias or dark box: none.
constexpr int search_flat = 0;
constexpr int no_flat = 1;
constexpr int first_flat_file = 2;
constexpr int first_offset = 1;

QString number(double value, int decimals) {
    if (!std::isfinite(value)) {
        return QStringLiteral("–");
    }
    QString text = number_locale().toString(value, 'f', decimals);
    // No minus sign before a zero.
    if (text.startsWith(QLatin1Char('-')) &&
        text.mid(1).remove(QLatin1Char('0')).remove(number_locale().decimalPoint()).isEmpty()) {
        text.remove(0, 1);
    }
    return text;
}

/// A share as per cent: two decimals below 1 %, one below 10 %, none above.
QString percent(double share) {
    const double value = 100.0 * share;
    return number(value, std::abs(value) < 1.0 ? 2 : std::abs(value) < 10.0 ? 1 : 0);
}

/// An error as per cent: one decimal below 10 %, at least 0.1.
QString percent_error(double share) {
    const double value = std::max(100.0 * share, 0.1);
    return number(value, value < 10.0 ? 1 : 0);
}

QString pixels(double value) { return FieldIlluminationWindow::tr("%1 px").arg(number(value, 0)); }

QString degrees_text(double degrees) {
    double turned = std::fmod(degrees, 360.0);
    if (turned < 0.0) {
        turned += 360.0;
    }
    return FieldIlluminationWindow::tr("%1°").arg(number(turned, 0));
}

double magnitudes(double falloff) { return -2.5 * std::log10(std::max(1.0 - falloff, 1e-6)); }

QString side_words(double degrees) {
    const double turned = std::fmod(std::fmod(degrees, 360.0) + 360.0 + 22.5, 360.0);
    switch (static_cast<int>(turned / 45.0)) {
    case 0:
        return FieldIlluminationWindow::tr("the right");
    case 1:
        return FieldIlluminationWindow::tr("the bottom right");
    case 2:
        return FieldIlluminationWindow::tr("the bottom");
    case 3:
        return FieldIlluminationWindow::tr("the bottom left");
    case 4:
        return FieldIlluminationWindow::tr("the left");
    case 5:
        return FieldIlluminationWindow::tr("the top left");
    case 6:
        return FieldIlluminationWindow::tr("the top");
    default:
        break;
    }
    return FieldIlluminationWindow::tr("the top right");
}

QString corner_words(std::size_t corner) {
    switch (corner) {
    case 0:
        return FieldIlluminationWindow::tr("the top left");
    case 1:
        return FieldIlluminationWindow::tr("the top right");
    case 2:
        return FieldIlluminationWindow::tr("the bottom left");
    default:
        break;
    }
    return FieldIlluminationWindow::tr("the bottom right");
}

QString tile_words(std::size_t tile) {
    switch (tile) {
    case 0:
        return FieldIlluminationWindow::tr("The top left corner");
    case 1:
        return FieldIlluminationWindow::tr("The top edge");
    case 2:
        return FieldIlluminationWindow::tr("The top right corner");
    case 3:
        return FieldIlluminationWindow::tr("The left edge");
    case 5:
        return FieldIlluminationWindow::tr("The right edge");
    case 6:
        return FieldIlluminationWindow::tr("The bottom left corner");
    case 7:
        return FieldIlluminationWindow::tr("The bottom edge");
    default:
        break;
    }
    return FieldIlluminationWindow::tr("The bottom right corner");
}

QString strength_words(IlluminationStrength strength) {
    switch (strength) {
    case IlluminationStrength::even:
        return FieldIlluminationWindow::tr("even");
    case IlluminationStrength::slight:
        return FieldIlluminationWindow::tr("a slight falloff");
    case IlluminationStrength::marked:
        return FieldIlluminationWindow::tr("a marked falloff");
    case IlluminationStrength::strong:
        break;
    }
    return FieldIlluminationWindow::tr("a strong falloff");
}

/// The offset that would explain a correction error: in data numbers for samples beyond 0 to 1,
/// else as a share of the full scale and in 16-bit data numbers.
QString offset_words(double offset, double level) {
    if (std::abs(level) > 1.5) {
        return FieldIlluminationWindow::tr("%1 data numbers").arg(number(std::abs(offset), 0));
    }
    return FieldIlluminationWindow::tr("%1 (about %2 in 16-bit data numbers)")
        .arg(number(std::abs(offset), 5), number(std::abs(offset) * data_number_full_scale, 0));
}

QString situation_words(IlluminationSituation situation) {
    switch (situation) {
    case IlluminationSituation::light:
        return FieldIlluminationWindow::tr("light frame");
    case IlluminationSituation::flat:
        return FieldIlluminationWindow::tr("flat");
    case IlluminationSituation::corrected:
        return FieldIlluminationWindow::tr("flat-corrected image");
    case IlluminationSituation::stack:
        break;
    }
    return FieldIlluminationWindow::tr("stack");
}

QString place_text(IlluminationFlatPlace place, const std::filesystem::path& path) {
    const QString folder =
        path.empty() ? QString()
                     : QString::fromStdU16String(path.parent_path().filename().u16string());
    switch (place) {
    case IlluminationFlatPlace::beside:
        return FieldIlluminationWindow::tr("beside the image");
    case IlluminationFlatPlace::beside_folder:
        return FieldIlluminationWindow::tr("in the subfolder %1 beside the image").arg(folder);
    case IlluminationFlatPlace::above:
        return FieldIlluminationWindow::tr("in the folder above the image's");
    case IlluminationFlatPlace::above_folder:
        break;
    }
    return FieldIlluminationWindow::tr("in the subfolder %1 of the folder above the image's")
        .arg(folder);
}

/// What the search for the master flat found when it gave none (as search_words of the engine).
QString search_text(const IlluminationReport& report) {
    if (!report.flat_search) {
        return QString();
    }
    const IlluminationFlatSearch& search = *report.flat_search;
    QStringList names;
    for (const IlluminationFlatCandidate& candidate : search.candidates) {
        names.append(QString::fromStdU16String(candidate.path.filename().u16string()));
    }
    QString text;
    if (!search.named.empty() &&
        std::none_of(search.candidates.begin(), search.candidates.end(),
                     [](const IlluminationFlatCandidate& c) { return c.named; })) {
        text = QLatin1Char(' ') +
               FieldIlluminationWindow::tr(
                   "%1, which the header names, was not found fitting beside the image, "
                   "in the folder above or in their folders for masters.")
                   .arg(to_qstring(search.named));
    }
    if (search.candidates.size() > 1) {
        text += QLatin1Char(' ') +
                FieldIlluminationWindow::tr("%n master flats there fit the image (%1): choose "
                                            "the one its frames were divided by in Flat; none "
                                            "is taken by itself.",
                                            nullptr, static_cast<int>(names.size()))
                    .arg(names.join(FieldIlluminationWindow::tr(", ")));
    } else if (search.candidates.size() == 1) {
        text += QLatin1Char(' ') +
                (search.named.empty()
                     ? FieldIlluminationWindow::tr(
                           "One master flat there fits the image (%1): choose it in Flat "
                           "if it is the one.")
                     : FieldIlluminationWindow::tr(
                           "One other master flat there fits the image (%1): choose it in "
                           "Flat if it is the one."))
                    .arg(names.join(FieldIlluminationWindow::tr(", ")));
    }
    return text;
}

/// The name of a part of the report as shown: the colours of a colour filter array and the
/// channels in the program's language.
QString part_name(const std::string& name) {
    if (name == "red") {
        return FieldIlluminationWindow::tr("red");
    }
    if (name == "green") {
        return FieldIlluminationWindow::tr("green");
    }
    if (name == "green 1") {
        return FieldIlluminationWindow::tr("green 1");
    }
    if (name == "green 2") {
        return FieldIlluminationWindow::tr("green 2");
    }
    if (name == "blue") {
        return FieldIlluminationWindow::tr("blue");
    }
    if (name.starts_with("channel ")) {
        return FieldIlluminationWindow::tr("channel %1").arg(to_qstring(name.substr(8)));
    }
    return to_qstring(name);
}

/// What holds for a stack (IlluminationFindingKind::stack).
QString stack_words(const IlluminationReport& report, const IlluminationFinding& finding) {
    const IlluminationHeader& header = report.header;
    switch (finding.detail) {
    case 0:
        return header.frames > 0
                   ? FieldIlluminationWindow::tr(
                         "This is a stack of %n frame(s); its header does not say "
                         "whether they were divided by a flat, so what follows describes "
                         "the stack as it is and cannot tell flats that were missing from "
                         "a falloff that a flat left.",
                         nullptr, static_cast<int>(header.frames))
                   : FieldIlluminationWindow::tr(
                         "This is a stack; its header does not say whether its frames "
                         "were divided by a flat, so what follows describes the stack as "
                         "it is and cannot tell flats that were missing from a falloff "
                         "that a flat left.");
    case 1:
        return header.frames > 0
                   ? FieldIlluminationWindow::tr(
                         "This is a stack of %n frame(s); its header says they were "
                         "divided by a flat (%1).",
                         nullptr, static_cast<int>(header.frames))
                         .arg(to_qstring(header.flat_evidence))
                   : FieldIlluminationWindow::tr(
                         "This is a stack; its header says its frames were divided by a "
                         "flat (%1).")
                         .arg(to_qstring(header.flat_evidence));
    case 2:
        return FieldIlluminationWindow::tr(
            "A stack's zero point is not known from its header: a pedestal added "
            "in calibration, the normalisation of the frames or a rescaling of the "
            "result shifts it, which changes the falloff in per cent (a pedestal "
            "makes it look smaller) but not its shape or where it is centred.");
    case 3:
        return FieldIlluminationWindow::tr(
            "The ± figures come from how the cells scatter about the model and "
            "take them as independent; in a stack, rejection and normalisation "
            "shape that scatter more than noise does, so take them as lower "
            "limits.");
    case 4:
        return FieldIlluminationWindow::tr(
                   "Local normalisation matched the large-scale background of every "
                   "frame to its reference (%1), so the falloff in the stack is that of "
                   "the reference rather than the frames' own.")
            .arg(to_qstring(header.local_normalisation));
    default:
        break;
    }
    return FieldIlluminationWindow::tr(
        "In a stack the flat lay under each frame shifted by the dithering, which "
        "matters little to a smooth falloff; the test holds for frames that were "
        "not turned against each other (a meridian flip, nights in another "
        "orientation), whose falloffs would not lie on the flat's. The flat's dust "
        "shadows are not compared, and the offset is in the stack's units, which a "
        "normalisation may have scaled.");
}

/// The words of one finding, from its figures: what the engine says in English, in the
/// program's language.
QString finding_words(const IlluminationReport& report, const IlluminationFinding& finding) {
    const FalloffFit& fit = report.overall.fit;
    const IlluminationSituation situation = report.situation;
    switch (finding.kind) {
    case IlluminationFindingKind::offset_unknown:
        return situation == IlluminationSituation::flat
                   ? FieldIlluminationWindow::tr(
                         "The header does not say that a bias or dark was subtracted "
                         "from this flat: if its offset is still in it, the falloff is "
                         "larger than measured, and dividing by it will leave the lights "
                         "under-corrected.")
                   : FieldIlluminationWindow::tr(
                         "The camera's offset is not known (no master bias or dark was "
                         "given, and the header does not say one was subtracted), so the "
                         "falloff is at least as large as given here: the offset makes "
                         "it look smaller.");
    case IlluminationFindingKind::flat_level:
        if (finding.detail == 2) {
            return FieldIlluminationWindow::tr(
                       "The flat's level is %1 % of the full scale, close to saturation: "
                       "its brightest parts may be clipped, which flattens its falloff "
                       "there.")
                .arg(percent(finding.size));
        }
        if (finding.detail == 1) {
            return FieldIlluminationWindow::tr(
                       "The flat's level is %1 % of the full scale, low: its noise adds to "
                       "every light it corrects; a brighter flat or more flat frames "
                       "lower it.")
                .arg(percent(finding.size));
        }
        return FieldIlluminationWindow::tr("The flat's level is %1 % of the full scale.")
            .arg(percent(finding.size));
    case IlluminationFindingKind::falloff: {
        const auto& c = fit.corners;
        const auto low = static_cast<std::size_t>(std::min_element(c.begin(), c.end()) - c.begin());
        const auto high =
            static_cast<std::size_t>(std::max_element(c.begin(), c.end()) - c.begin());
        const QString range =
            FieldIlluminationWindow::tr("from %1 % at %2 to %3 % at %4")
                .arg(percent(c[low]), corner_words(low), percent(c[high]), corner_words(high));
        const IlluminationStrength strength = illumination_strength(fit.falloff);
        if (situation == IlluminationSituation::stack) {
            if (strength == IlluminationStrength::even) {
                return fit.falloff >= 0.0
                           ? FieldIlluminationWindow::tr(
                                 "The stack's illumination is even: the corners are on "
                                 "average %1 ± %2 % darker than the centre.")
                                 .arg(percent(std::abs(fit.falloff)),
                                      percent_error(fit.falloff_error))
                           : FieldIlluminationWindow::tr(
                                 "The stack's illumination is even: the corners are on "
                                 "average %1 ± %2 % brighter than the centre.")
                                 .arg(percent(std::abs(fit.falloff)),
                                      percent_error(fit.falloff_error));
            }
            if (fit.falloff > 0.0) {
                return FieldIlluminationWindow::tr(
                           "In the stack, the corners are on average %1 ± %2 % (%3 mag) "
                           "darker than the centre, %4: %5.")
                    .arg(percent(fit.falloff), percent_error(fit.falloff_error),
                         number(magnitudes(fit.falloff), 2), range, strength_words(strength));
            }
            return FieldIlluminationWindow::tr(
                       "In the stack, the corners are on average %1 ± %2 % brighter than "
                       "the centre: a flat that corrected too much, or a sky brighter "
                       "towards the edges.")
                .arg(percent(-fit.falloff), percent_error(fit.falloff_error));
        }
        if (situation == IlluminationSituation::corrected) {
            if (strength == IlluminationStrength::even) {
                return FieldIlluminationWindow::tr(
                           "After the flat, the illumination is even: the corners are on "
                           "average within %1 ± %2 % of the centre.")
                    .arg(percent(std::abs(fit.falloff)), percent_error(fit.falloff_error));
            }
            if (fit.falloff > 0.0) {
                return FieldIlluminationWindow::tr(
                           "After the flat, the corners are still on average %1 ± %2 % "
                           "darker than the centre (%3): %4 remains.")
                    .arg(percent(fit.falloff), percent_error(fit.falloff_error), range,
                         strength_words(strength));
            }
            return FieldIlluminationWindow::tr(
                       "After the flat, the corners are on average %1 ± %2 % brighter "
                       "than the centre: a sign that the flat corrected too much.")
                .arg(percent(-fit.falloff), percent_error(fit.falloff_error));
        }
        if (strength == IlluminationStrength::even) {
            return fit.falloff >= 0.0
                       ? FieldIlluminationWindow::tr(
                             "The illumination is even: the corners are on average %1 ± "
                             "%2 % darker than the centre.")
                             .arg(percent(std::abs(fit.falloff)), percent_error(fit.falloff_error))
                       : FieldIlluminationWindow::tr(
                             "The illumination is even: the corners are on average %1 ± "
                             "%2 % brighter than the centre.")
                             .arg(percent(std::abs(fit.falloff)), percent_error(fit.falloff_error));
        }
        if (fit.falloff < 0.0) {
            const QString brighter =
                situation == IlluminationSituation::flat
                    ? FieldIlluminationWindow::tr("In the flat, the corners are on average %1 ± "
                                                  "%2 % brighter than the centre.")
                    : FieldIlluminationWindow::tr("The corners are on average %1 ± %2 % brighter "
                                                  "than the centre.");
            return brighter.arg(percent(-fit.falloff), percent_error(fit.falloff_error));
        }
        const QString text =
            situation == IlluminationSituation::flat
                ? FieldIlluminationWindow::tr("The corners are on average %1 ± %2 % (%3 mag) "
                                              "darker than the centre, %4: %5 in the flat.")
                : FieldIlluminationWindow::tr("The corners are on average %1 ± %2 % (%3 mag) "
                                              "darker than the centre, %4: %5.");
        return text.arg(percent(fit.falloff), percent_error(fit.falloff_error),
                        number(magnitudes(fit.falloff), 2), range, strength_words(strength));
    }
    case IlluminationFindingKind::centre: {
        const double dx = fit.centre_x - 0.5 * static_cast<double>(report.width);
        const double dy = fit.centre_y - 0.5 * static_cast<double>(report.height);
        const QString turned =
            situation == IlluminationSituation::stack
                ? QLatin1Char(' ') +
                      FieldIlluminationWindow::tr("In a stack of frames turned against each other "
                                                  "(a meridian flip), the falloffs of both turns "
                                                  "add up and their centre lies nearer the image "
                                                  "centre.")
                : QString();
        switch (finding.detail) {
        case 3:
            return FieldIlluminationWindow::tr(
                "Where the falloff is centred cannot be told apart from the slope "
                "of the sky in this image: a shift of the centre and a slope look "
                "alike. A flat shows it.");
        case 2:
            return FieldIlluminationWindow::tr(
                       "Where the falloff is centred cannot be told closely from this "
                       "image (± %1).")
                .arg(pixels(finding.error));
        case 1:
            return FieldIlluminationWindow::tr(
                       "The falloff is centred on the image centre (within ± %1).")
                       .arg(pixels(2.0 * finding.error)) +
                   turned;
        default:
            break;
        }
        const QString horizontal = dx < 0.0 ? FieldIlluminationWindow::tr("%1 ± %2 left of")
                                                  .arg(pixels(-dx), pixels(fit.centre_x_error))
                                            : FieldIlluminationWindow::tr("%1 ± %2 right of")
                                                  .arg(pixels(dx), pixels(fit.centre_x_error));
        const QString vertical = dy < 0.0 ? FieldIlluminationWindow::tr("%1 ± %2 above")
                                                .arg(pixels(-dy), pixels(fit.centre_y_error))
                                          : FieldIlluminationWindow::tr("%1 ± %2 below")
                                                .arg(pixels(dy), pixels(fit.centre_y_error));
        return FieldIlluminationWindow::tr("The falloff is centred %1 and %2 the image centre.")
                   .arg(horizontal, vertical) +
               turned;
    }
    case IlluminationFindingKind::tilt: {
        const QString side = side_words(finding.direction);
        const QString size = percent(finding.size);
        const QString error = percent_error(finding.error);
        switch (situation) {
        case IlluminationSituation::light:
            return FieldIlluminationWindow::tr(
                       "On top of the falloff, the sky is brighter towards %1 by %2 ± %3 % "
                       "from corner to corner: a gradient of the sky (light pollution, "
                       "the moon), which Gradient Removal takes out.")
                .arg(side, size, error);
        case IlluminationSituation::flat:
            return FieldIlluminationWindow::tr(
                       "The flat is brighter towards %1 by %2 ± %3 % from corner to "
                       "corner: an uneven light source or tilted optics; a flat taken "
                       "with the light source turned by 180 degrees tells which.")
                .arg(side, size, error);
        case IlluminationSituation::stack:
            return FieldIlluminationWindow::tr(
                       "The stack's background is brighter towards %1 by %2 ± %3 % from "
                       "corner to corner: a gradient of the sky (light pollution, the "
                       "moon) as the frames hold it together, which Gradient Removal "
                       "takes out.")
                .arg(side, size, error);
        case IlluminationSituation::corrected:
            break;
        }
        return FieldIlluminationWindow::tr(
                   "The background is brighter towards %1 by %2 ± %3 % from corner to "
                   "corner: a gradient that does not follow the shape of a falloff, as "
                   "the sky's does; Gradient Removal takes it out.")
            .arg(side, size, error);
    }
    case IlluminationFindingKind::colour: {
        QStringList parts;
        for (const IlluminationPart& part : report.parts) {
            parts.append(FieldIlluminationWindow::tr("%1 %2 %").arg(part_name(part.name),
                                                                    percent(part.fit.falloff)));
        }
        return situation == IlluminationSituation::flat
                   ? FieldIlluminationWindow::tr(
                         "The colours fall off differently: %1. A flat corrects this when "
                         "each colour is divided by its own part of the flat, as "
                         "calibration does.")
                         .arg(parts.join(FieldIlluminationWindow::tr(", ")))
                   : FieldIlluminationWindow::tr("The colours fall off differently: %1.")
                         .arg(parts.join(FieldIlluminationWindow::tr(", ")));
    }
    case IlluminationFindingKind::dust: {
        const QString blurred =
            QLatin1Char(' ') +
            FieldIlluminationWindow::tr("Dithering and turning between the frames blur dust "
                                        "shadows in a stack and make them shallower, so "
                                        "fainter ones can be there unseen, and after a turn "
                                        "of the camera one grain can show twice.");
        if (report.dust.empty()) {
            return situation == IlluminationSituation::stack
                       ? FieldIlluminationWindow::tr(
                             "No dust shadow deeper than %1 % was found in the stack.")
                                 .arg(percent(report.dust_limit)) +
                             blurred
                       : FieldIlluminationWindow::tr("No dust shadow deeper than %1 % was found.")
                             .arg(percent(report.dust_limit));
        }
        double deepest = 0.0;
        double widest = 0.0;
        for (const DustShadow& shadow : report.dust) {
            deepest = std::max(deepest, shadow.depth);
            widest = std::max(widest, shadow.diameter);
        }
        const int count = static_cast<int>(report.dust.size());
        switch (situation) {
        case IlluminationSituation::light:
            return FieldIlluminationWindow::tr(
                       "%n dust shadow(s) (marked on the map), up to %1 % deep and %2 "
                       "across: only flats correct them.",
                       nullptr, count)
                .arg(percent(deepest), pixels(widest));
        case IlluminationSituation::flat:
            return FieldIlluminationWindow::tr(
                       "The flat holds %n dust shadow(s) (marked on the map), up to %1 % "
                       "deep and %2 across.",
                       nullptr, count)
                .arg(percent(deepest), pixels(widest));
        case IlluminationSituation::stack:
            return FieldIlluminationWindow::tr(
                       "%n dust shadow(s) remain in the stack (marked on the map), up to "
                       "%1 % deep and %2 across: its frames were not divided by a flat, "
                       "or by one whose dust lay elsewhere.",
                       nullptr, count)
                       .arg(percent(deepest), pixels(widest)) +
                   blurred;
        case IlluminationSituation::corrected:
            break;
        }
        return FieldIlluminationWindow::tr(
                   "%n dust shadow(s) remain in the image (marked on the map), up to %1 % "
                   "deep and %2 across.",
                   nullptr, count)
            .arg(percent(deepest), pixels(widest));
    }
    case IlluminationFindingKind::local_excess: {
        QString why;
        switch (situation) {
        case IlluminationSituation::flat:
            why = FieldIlluminationWindow::tr(
                "light reaching the sensor past the optics, or an uneven light "
                "source.");
            break;
        case IlluminationSituation::light:
            why = FieldIlluminationWindow::tr(
                "amplifier glow, a light leak, or a bright part of the sky there; a "
                "flat cannot correct glow or a leak.");
            break;
        case IlluminationSituation::corrected:
            why = FieldIlluminationWindow::tr(
                "not shaped like a falloff: amplifier glow, a light leak, or a "
                "bright part of the sky there, which a flat cannot correct.");
            break;
        case IlluminationSituation::stack:
            why = FieldIlluminationWindow::tr(
                "not shaped like a falloff: amplifier glow of the frames, a bright "
                "part of the sky there, or an edge that fewer frames cover after "
                "dithering, which a flat cannot correct.");
            break;
        }
        return FieldIlluminationWindow::tr("%1 is %2 ± %3 % brighter than the falloff explains: %4")
            .arg(tile_words(finding.detail), percent(finding.size), percent_error(finding.error),
                 why);
    }
    case IlluminationFindingKind::cannot_judge:
        if (finding.detail == 0) {
            return report.reason == IlluminationProblem::centre_covered
                       ? FieldIlluminationWindow::tr(
                             "The falloff cannot be judged from this image: an object "
                             "covers the centre, and its light falls off towards the "
                             "edges as a falloff of the optics does. A flat, or a frame "
                             "of an emptier field taken with the same optics, shows it.")
                   : report.reason == IlluminationProblem::mosaic
                       ? FieldIlluminationWindow::tr(
                             "The falloff cannot be judged from this image: it is a "
                             "mosaic of several fields, each with its own falloff about "
                             "its own centre. The map and the tiles show how even its "
                             "background is; each field's own stack shows its falloff.")
                   : report.reason == IlluminationProblem::too_small
                       ? FieldIlluminationWindow::tr(
                             "The image is too small to measure its illumination.")
                       : FieldIlluminationWindow::tr(
                             "The falloff cannot be judged from this image: too few of "
                             "its cells look like sky.");
        }
        if (finding.detail == 2) {
            return FieldIlluminationWindow::tr(
                "This is a stack: if its frames were aligned onto each other, the "
                "flat lay shifted under each by the dithering, which smears its "
                "dust shadows in the stack; the smooth falloff moves little, so its "
                "test holds, but dust shadows are not compared with the flat.");
        }
        if (!report.correction) {
            if (situation == IlluminationSituation::stack && !report.header.flat_divided &&
                report.header.flat_file.empty()) {
                return FieldIlluminationWindow::tr(
                           "If the frames were divided by a flat, choose that flat to "
                           "test whether it corrected too much or too little.") +
                       search_text(report);
            }
            return (report.header.flat_file.empty()
                        ? FieldIlluminationWindow::tr(
                              "Choose the master flat to test whether it corrected too "
                              "much or too little.")
                        : FieldIlluminationWindow::tr(
                              "Choose the master flat to test whether it corrected too "
                              "much or too little (the header names %1).")
                              .arg(to_qstring(report.header.flat_file))) +
                   search_text(report);
        }
        switch (report.correction->reason) {
        case CorrectionProblem::size:
            return FieldIlluminationWindow::tr(
                       "Whether the flat corrected right cannot be judged from this "
                       "image: the flat has %1 × %2 pixels, the image %3 × %4. The test "
                       "needs the image in the flat's pixel grid, which a crop, a drizzle "
                       "or the registration onto another frame changes: test one "
                       "calibrated frame instead. The figures above do not need the "
                       "flat.")
                .arg(report.correction->flat_width)
                .arg(report.correction->flat_height)
                .arg(report.width)
                .arg(report.height);
        case CorrectionProblem::weak_flat:
            return FieldIlluminationWindow::tr(
                       "Whether the flat corrected right cannot be judged from this "
                       "image: the flat lifts its dimmest part by less than %1 %, too "
                       "little for an error of the correction to show.")
                .arg(percent(illumination_least_flat_falloff));
        case CorrectionProblem::degenerate:
            return FieldIlluminationWindow::tr(
                "Whether the flat corrected right cannot be judged from this "
                "image: the flat's shape is close to a slope, and a slope of the "
                "sky and an error of the correction cannot be told apart.");
        default:
            break;
        }
        return FieldIlluminationWindow::tr(
            "Whether the flat corrected right cannot be judged from this image: "
            "too few of its cells look like sky.");
    case IlluminationFindingKind::over_corrected:
    case IlluminationFindingKind::under_corrected:
    case IlluminationFindingKind::correct: {
        const CorrectionTest& test = *report.correction;
        QString text;
        if (finding.kind == IlluminationFindingKind::over_corrected) {
            text = FieldIlluminationWindow::tr(
                       "Over-corrected: at the dimmest part of the flat the image is %1 ± "
                       "%2 % too bright, as if an offset of about %3 were left in the "
                       "lights: a master dark or bias missing, or one of another offset. "
                       "A flat of another shape (another filter, focus or rotation of "
                       "the camera) looks the same.")
                       .arg(percent(test.error), percent_error(test.error_error),
                            offset_words(test.offset, report.overall.level));
        } else if (finding.kind == IlluminationFindingKind::under_corrected) {
            text = FieldIlluminationWindow::tr(
                       "Under-corrected: at the dimmest part of the flat the image is %1 ± "
                       "%2 % too dark, as if the flat kept an offset of its own, or about "
                       "%3 too much were subtracted from the lights; a flat that does not "
                       "suit these lights (another filter, focus or rotation of the "
                       "camera) looks the same.")
                       .arg(percent(-test.error), percent_error(test.error_error),
                            offset_words(test.offset, report.overall.level));
        } else {
            text = FieldIlluminationWindow::tr(
                       "The flat corrects right: at its dimmest part the error is within "
                       "± %1 %. What follows the flat's shape scales with the sky and "
                       "would be an error of the correction; none is left.")
                       .arg(percent(finding.size));
        }
        if (finding.detail == 1) {
            text += QLatin1Char(' ') +
                    FieldIlluminationWindow::tr(
                        "An object covers the centre, so only the cells beyond half the "
                        "half diagonal were used; its halo can still mimic an error, so "
                        "this is uncertain.");
        }
        return text;
    }
    case IlluminationFindingKind::stack:
        return stack_words(report, finding);
    case IlluminationFindingKind::remaining_dust:
        break;
    }
    // Of the flat's dust: those still dark, or those brighter.
    const int count = static_cast<int>(finding.size);
    if (finding.detail == 0) {
        return FieldIlluminationWindow::tr(
            "%n of the flat's dust shadows remain(s) in the image as a shadow: the "
            "dust moved since the flats were taken, or the flat is of another "
            "night.",
            nullptr, count);
    }
    return FieldIlluminationWindow::tr(
        "%n of the flat's dust shadows show(s) brighter than the surroundings in "
        "the image: over-corrected there, or the dust moved.",
        nullptr, count);
}

} // namespace

// --- Files --------------------------------------------------------------------------------------

QString illumination_flat_source_text(const IlluminationFlatSource& source,
                                      const std::filesystem::path& path) {
    switch (source.origin) {
    case IlluminationFlatOrigin::chosen:
        return source.place ? FieldIlluminationWindow::tr("chosen among those found, %1")
                                  .arg(place_text(*source.place, path))
                            : FieldIlluminationWindow::tr("chosen");
    case IlluminationFlatOrigin::named:
        return FieldIlluminationWindow::tr("named by the image's HISTORY, found %1")
            .arg(place_text(source.place.value_or(IlluminationFlatPlace::beside), path));
    case IlluminationFlatOrigin::found:
        break;
    }
    return FieldIlluminationWindow::tr("found %1, the only master flat there that fits")
        .arg(place_text(source.place.value_or(IlluminationFlatPlace::beside), path));
}

Image open_flat_file(const std::filesystem::path& path) {
    Image image = load_image(path);
    scale_data_numbers(image);
    return image;
}

// --- The map ------------------------------------------------------------------------------------

/// The smooth background as per cent of the centre: bands between the contour lines, the lines
/// drawn smooth with their values, the centre of the falloff with its uncertainty, the dust
/// shadows, and a legend.
class IlluminationMapView : public QWidget {
  public:
    explicit IlluminationMapView(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("field_illumination_map"));
        setMinimumSize(360, 240 + legend_height);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void set_report(const IlluminationReport* report) {
        report_ = report;
        contours_ = FieldContours{};
        if (report_ != nullptr && !report_->map.values.empty()) {
            contours_ = field_contours(report_->map, report_->width, report_->height);
        }
        picture_ = QImage();
        update();
    }
    void set_stale(bool stale) {
        if (stale != stale_) {
            stale_ = stale;
            update();
        }
    }

    [[nodiscard]] const FieldContours& contours() const { return contours_; }

    [[nodiscard]] QRectF map_area() const {
        if (report_ == nullptr || report_->map.values.empty() || report_->width == 0 ||
            report_->height == 0) {
            return {};
        }
        const QRect area = rect().adjusted(0, 0, 0, -legend_height);
        const double ratio =
            static_cast<double>(report_->width) / static_cast<double>(report_->height);
        int w = area.width();
        auto h = static_cast<int>(std::lround(w / ratio));
        if (h > area.height()) {
            h = area.height();
            w = static_cast<int>(std::lround(h * ratio));
        }
        return {static_cast<double>(area.left() + (area.width() - w) / 2),
                static_cast<double>(area.top()), static_cast<double>(w), static_cast<double>(h)};
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF area = map_area();
        if (area.isEmpty()) {
            painter.setPen(muted_text_colour());
            painter.drawText(
                rect().adjusted(0, 0, 0, -legend_height), Qt::AlignCenter | Qt::TextWordWrap,
                report_ == nullptr ? QString() : FieldIlluminationWindow::tr("No map."));
            return;
        }
        const QRect target = area.toRect();
        if (picture_.size() != target.size()) {
            picture_ = render(target.size());
        }
        painter.setOpacity(stale_ ? 0.5 : 1.0);
        painter.drawImage(target, picture_);
        QPainterPath lines;
        for (const ContourLine& line : lines_in_view(area)) {
            lines.addPath(smooth_path(line));
        }
        QColor edge = workspace_colour();
        edge.setAlpha(150);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(edge, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(lines);
        painter.setPen(
            QPen(workspace_text_colour(), 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(lines);
        std::vector<QRectF> obstacles;
        const FalloffFit& fit = report_->overall.fit;
        const double sx = area.width() / static_cast<double>(report_->width);
        const double sy = area.height() / static_cast<double>(report_->height);
        const QPointF centre(area.left() + fit.centre_x * sx, area.top() + fit.centre_y * sy);
        const bool centre_shown = fit.fitted && fit.centre_known && report_->judged;
        if (centre_shown) {
            obstacles.emplace_back(centre.x() - 12.0, centre.y() - 12.0, 24.0, 24.0);
        }
        const QFontMetricsF metrics(font());
        QColor box = workspace_colour();
        box.setAlpha(200);
        for (const ContourLabel& label : place_contour_labels(
                 lines_in_view(area), contours_.levels.decimals, area,
                 [&metrics](const QString& text) {
                     return QSizeF(metrics.horizontalAdvance(text) + 8.0, metrics.height() + 2.0);
                 },
                 obstacles)) {
            painter.fillRect(label.box, box);
            painter.setPen(workspace_text_colour());
            painter.drawText(label.box, Qt::AlignCenter, label.text);
        }
        painter.setOpacity(1.0);
        // The dust shadows: rings of their size.
        painter.setPen(QPen(on_accent_colour(), 2.5));
        for (const DustShadow& shadow : report_->dust) {
            const QPointF at(area.left() + shadow.x * sx, area.top() + shadow.y * sy);
            const double r = std::max(0.5 * shadow.diameter * sx, 4.0);
            painter.drawEllipse(at, r, r);
        }
        painter.setPen(QPen(accent_colour(), 1.5));
        for (const DustShadow& shadow : report_->dust) {
            const QPointF at(area.left() + shadow.x * sx, area.top() + shadow.y * sy);
            const double r = std::max(0.5 * shadow.diameter * sx, 4.0);
            painter.drawEllipse(at, r, r);
        }
        // The centre: a cross, and an ellipse of two standard errors.
        if (centre_shown) {
            painter.setPen(QPen(accent_colour(), 2.0));
            painter.drawLine(centre - QPointF(6.0, 0.0), centre + QPointF(6.0, 0.0));
            painter.drawLine(centre - QPointF(0.0, 6.0), centre + QPointF(0.0, 6.0));
            const double rx = std::max(2.0 * fit.centre_x_error * sx, 2.0);
            const double ry = std::max(2.0 * fit.centre_y_error * sy, 2.0);
            painter.setPen(QPen(accent_colour(), 1.2, Qt::DashLine));
            painter.drawEllipse(centre, rx, ry);
        }
        painter.setPen(border_colour());
        painter.drawRect(area.adjusted(0.5, 0.5, -0.5, -0.5));
        // The legend: the bands from the lowest to the highest value.
        const QRectF bar(area.left(), area.bottom() + 6.0, area.width(), 10.0);
        const std::vector<double> edges = band_edges();
        const double span = edges.back() - edges.front();
        for (std::size_t band = 0; band + 1 < edges.size(); ++band) {
            const double from = span > 0.0 ? (edges[band] - edges.front()) / span : 0.0;
            const double to = span > 0.0 ? (edges[band + 1] - edges.front()) / span : 1.0;
            painter.fillRect(QRectF(bar.left() + from * bar.width(), bar.top(),
                                    (to - from) * bar.width(), bar.height()),
                             band_colour(band, edges));
        }
        painter.setPen(secondary_text_colour());
        const QRectF texts(bar.left(), bar.bottom() + 2.0, bar.width(), legend_height - 18.0);
        painter.drawText(texts, Qt::AlignLeft | Qt::AlignTop,
                         FieldIlluminationWindow::tr("%1 %").arg(number(report_->map.minimum, 1)));
        painter.drawText(texts, Qt::AlignHCenter | Qt::AlignTop, legend_note());
        painter.drawText(texts, Qt::AlignRight | Qt::AlignTop,
                         FieldIlluminationWindow::tr("%1 %").arg(number(report_->map.maximum, 1)));
    }

  private:
    static constexpr int legend_height = 36;

    [[nodiscard]] QString legend_note() const {
        if (contours_.levels.flat) {
            return FieldIlluminationWindow::tr("of the centre; even within its uncertainty");
        }
        return FieldIlluminationWindow::tr("of the centre; lines every %1 %")
            .arg(number(contours_.levels.step, contours_.levels.decimals));
    }

    [[nodiscard]] QPointF to_view(QPointF point, const QRectF& area) const {
        return {area.left() + point.x() / static_cast<double>(report_->width) * area.width(),
                area.top() + point.y() / static_cast<double>(report_->height) * area.height()};
    }

    [[nodiscard]] std::vector<ContourLine> lines_in_view(const QRectF& area) const {
        std::vector<ContourLine> lines;
        for (ContourLine line : contours_.lines) {
            for (QPointF& point : line.points) {
                point = to_view(point, area);
            }
            lines.push_back(std::move(line));
        }
        return lines;
    }

    static QPainterPath smooth_path(const ContourLine& line) {
        QPainterPath path;
        const std::vector<QPointF>& p = line.points;
        if (p.size() < 2) {
            return path;
        }
        const auto middle = [](QPointF a, QPointF b) { return (a + b) * 0.5; };
        if (line.closed) {
            path.moveTo(middle(p.back(), p.front()));
            for (std::size_t i = 0; i < p.size(); ++i) {
                path.quadTo(p[i], middle(p[i], p[(i + 1) % p.size()]));
            }
            path.closeSubpath();
            return path;
        }
        path.moveTo(p.front());
        for (std::size_t i = 1; i + 1 < p.size(); ++i) {
            path.quadTo(p[i], middle(p[i], p[i + 1]));
        }
        path.lineTo(p.back());
        return path;
    }

    [[nodiscard]] std::vector<double> band_edges() const {
        std::vector<double> edges{report_->map.minimum};
        edges.insert(edges.end(), contours_.levels.levels.begin(), contours_.levels.levels.end());
        edges.push_back(report_->map.maximum);
        return edges;
    }

    [[nodiscard]] static QColor band_colour(std::size_t band, const std::vector<double>& edges) {
        const double span = edges.back() - edges.front();
        if (edges.size() <= 2 || !(span > 0.0)) {
            return map_scale_colour(0.5);
        }
        const double middle = 0.5 * (edges[band] + edges[band + 1]);
        return map_scale_colour((middle - edges.front()) / span);
    }

    [[nodiscard]] QImage render(QSize size) const {
        QImage picture(size, QImage::Format_RGB32);
        const std::vector<double> edges = band_edges();
        std::vector<QRgb> colours;
        for (std::size_t band = 0; band + 1 < edges.size(); ++band) {
            colours.push_back(band_colour(band, edges).rgb());
        }
        const std::vector<double> levels(edges.begin() + 1, edges.end() - 1);
        for (int y = 0; y < size.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(picture.scanLine(y));
            for (int x = 0; x < size.width(); ++x) {
                const double ix = (x + 0.5) / size.width() * static_cast<double>(report_->width);
                const double iy = (y + 0.5) / size.height() * static_cast<double>(report_->height);
                const double value = report_->map.value_at(ix, iy, report_->width, report_->height);
                const auto band = static_cast<std::size_t>(
                    std::upper_bound(levels.begin(), levels.end(), value) - levels.begin());
                line[x] = colours[std::min(band, colours.size() - 1)];
            }
        }
        return picture;
    }

    const IlluminationReport* report_ = nullptr;
    FieldContours contours_;
    QImage picture_;
    bool stale_ = false;
};

// --- The profiles -------------------------------------------------------------------------------

/// The radial profile and the profiles along the diagonals: per cent of the centre over the
/// distance from it in half diagonals, the radial one drawn to both sides.
class IlluminationProfileView : public QWidget {
  public:
    explicit IlluminationProfileView(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("field_illumination_profiles"));
        setMinimumSize(360, 240);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void set_part(const IlluminationPart* part) {
        part_ = part;
        update();
    }
    void set_stale(bool stale) {
        if (stale != stale_) {
            stale_ = stale;
            update();
        }
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QFontMetricsF metrics(font());
        const double left = metrics.horizontalAdvance(QStringLiteral("100.0 %")) + 10.0;
        const double bottom = 2.5 * metrics.height() + 6.0;
        const QRectF plot(left, 6.0, width() - left - 8.0, height() - bottom - 6.0);
        if (part_ == nullptr || part_->radial.values.empty() || plot.width() < 20.0 ||
            plot.height() < 20.0) {
            return;
        }
        // The range of the values, in per cent, rounded out to a step.
        double low = 100.0;
        double high = 100.0;
        for (const IlluminationProfile* line :
             {&part_->radial, &part_->diagonal_down, &part_->diagonal_up}) {
            for (const double value : line->values) {
                if (std::isfinite(value)) {
                    low = std::min(low, 100.0 * value);
                    high = std::max(high, 100.0 * value);
                }
            }
        }
        const double step = round_step(std::max((high - low) / 5.0, 0.1));
        low = std::floor(low / step) * step;
        high = std::ceil(high / step) * step;
        if (!(high > low)) {
            high = low + step;
        }
        const auto to_view = [&](double position, double value) {
            return QPointF(plot.left() + (position + 1.0) / 2.0 * plot.width(),
                           plot.bottom() - (100.0 * value - low) / (high - low) * plot.height());
        };
        // The grid and its labels.
        painter.setPen(QPen(divider_colour(), 1.0));
        painter.drawRect(plot);
        painter.setPen(secondary_text_colour());
        const int decimals = step_decimals(step);
        for (double level = low; level <= high + 0.5 * step; level += step) {
            const double y = plot.bottom() - (level - low) / (high - low) * plot.height();
            painter.setPen(QPen(divider_colour(), 1.0, Qt::DotLine));
            painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
            painter.setPen(secondary_text_colour());
            painter.drawText(QRectF(0.0, y - metrics.height() / 2.0, left - 6.0, metrics.height()),
                             Qt::AlignRight | Qt::AlignVCenter,
                             FieldIlluminationWindow::tr("%1 %").arg(number(level, decimals)));
        }
        for (const double position : {-1.0, -0.5, 0.0, 0.5, 1.0}) {
            const double x = plot.left() + (position + 1.0) / 2.0 * plot.width();
            painter.setPen(QPen(divider_colour(), 1.0, Qt::DotLine));
            painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
            painter.setPen(secondary_text_colour());
            painter.drawText(QRectF(x - 30.0, plot.bottom() + 2.0, 60.0, metrics.height()),
                             Qt::AlignHCenter | Qt::AlignTop, number(position, 1));
        }
        // The lines.
        painter.setOpacity(stale_ ? 0.5 : 1.0);
        painter.setClipRect(plot);
        const auto draw = [&](const IlluminationProfile& line, bool mirrored, const QPen& pen) {
            painter.setPen(pen);
            for (const double side :
                 mirrored ? std::vector<double>{-1.0, 1.0} : std::vector<double>{1.0}) {
                QPainterPath path;
                bool open = false;
                for (std::size_t k = 0; k < line.positions.size(); ++k) {
                    if (!std::isfinite(line.values[k])) {
                        open = false;
                        continue;
                    }
                    const QPointF at = to_view(side * line.positions[k], line.values[k]);
                    if (open) {
                        path.lineTo(at);
                    } else {
                        path.moveTo(at);
                        open = true;
                    }
                }
                painter.drawPath(path);
            }
        };
        draw(part_->diagonal_down, false, QPen(text_colour(), 1.3, Qt::DashLine));
        draw(part_->diagonal_up, false, QPen(secondary_text_colour(), 1.3, Qt::DotLine));
        draw(part_->radial, true, QPen(accent_colour(), 2.0));
        painter.setClipping(false);
        painter.setOpacity(1.0);
        // The legend below the axis.
        const double y = plot.bottom() + metrics.height() + 6.0;
        double x = plot.left();
        const auto key = [&](const QString& text, const QPen& pen) {
            painter.setPen(pen);
            painter.drawLine(QPointF(x, y + metrics.height() / 2.0),
                             QPointF(x + 22.0, y + metrics.height() / 2.0));
            painter.setPen(secondary_text_colour());
            painter.drawText(QPointF(x + 26.0, y + metrics.ascent()), text);
            x += 26.0 + metrics.horizontalAdvance(text) + 16.0;
        };
        key(FieldIlluminationWindow::tr("radial"), QPen(accent_colour(), 2.0));
        key(FieldIlluminationWindow::tr("top left to bottom right"),
            QPen(text_colour(), 1.3, Qt::DashLine));
        key(FieldIlluminationWindow::tr("bottom left to top right"),
            QPen(secondary_text_colour(), 1.3, Qt::DotLine));
    }

  private:
    const IlluminationPart* part_ = nullptr;
    bool stale_ = false;
};

// --- The window ---------------------------------------------------------------------------------

FieldIlluminationWindow::FieldIlluminationWindow(
    std::function<std::vector<ImageSession*>()> open_sessions, QSettings& store, QWidget* parent)
    : QWidget(parent), open_sessions_(std::move(open_sessions)), store_(store) {
    computation_ = [this](Request request, std::shared_ptr<std::atomic<bool>> cancel,
                          std::function<void(std::optional<Result>, QString)> done) {
        run_in_background<std::shared_ptr<Result>>(
            *QThreadPool::globalInstance(), this,
            [request = std::move(request),
             cancel = std::move(cancel)](const std::function<void(double)>& /*progress*/) {
                ExecutionContext context;
                context.cancel = cancel.get();
                auto result = std::make_shared<Result>();
                IlluminationOptions options = request.options;
                std::optional<Image> loaded;
                std::optional<IlluminationFlatSearch> search;
                if (request.flat) {
                    options.flat_source =
                        IlluminationFlatSource{.origin = IlluminationFlatOrigin::chosen,
                                               .place = std::nullopt,
                                               .name = request.flat_name.toStdString()};
                } else if (request.flat_file) {
                    result->flat_path = *request.flat_file;
                    options.flat_source =
                        IlluminationFlatSource{.origin = IlluminationFlatOrigin::chosen,
                                               .place = request.flat_place,
                                               .name = std::string()};
                } else if (request.search) {
                    search = find_illumination_flat(request.image_file, request.image->width(),
                                                    request.image->height(),
                                                    request.image->channels(), request.header);
                    if (search->taken) {
                        const IlluminationFlatCandidate& taken = search->candidates[*search->taken];
                        result->flat_path = taken.path;
                        options.flat_source = IlluminationFlatSource{
                            .origin = taken.named ? IlluminationFlatOrigin::named
                                                  : IlluminationFlatOrigin::found,
                            .place = taken.place,
                            .name = std::string()};
                    }
                    options.flat_search = &*search;
                }
                if (!result->flat_path.empty()) {
                    loaded = open_flat_file(result->flat_path);
                    result->flat_file =
                        QString::fromStdU16String(result->flat_path.filename().u16string());
                }
                options.flat = request.flat ? request.flat.get() : (loaded ? &*loaded : nullptr);
                options.offset = request.offset.get();
                result->report =
                    inspect_illumination(*request.image, request.header, options, context);
                return result;
            },
            [done = std::move(done)](Outcome<std::shared_ptr<Result>> outcome) {
                if (auto* result = std::get_if<std::shared_ptr<Result>>(&outcome)) {
                    done(std::move(**result), QString());
                    return;
                }
                const Failure& failure = std::get<Failure>(outcome);
                done(std::nullopt,
                     failure.kind == Failure::Kind::cancelled ? QString() : failure.message);
            });
    };
    update_timer_.setSingleShot(true);
    update_timer_.setInterval(coalesce_interval);
    connect(&update_timer_, &QTimer::timeout, this, &FieldIlluminationWindow::update_now);

    store_.beginGroup(QStringLiteral("field_illumination"));
    const int stored_page = store_.value(QStringLiteral("page"), 0).toInt();
    store_.endGroup();

    auto* outer = new QVBoxLayout(this);
    form_layout::set_window_margins(*outer);
    outer->setSizeConstraint(QLayout::SetMinimumSize);

    auto* choices = new QGridLayout;
    form_layout::set_grid(*choices);
    const auto add_box = [&](const QString& label_text, const QString& name, const QString& tip,
                             int row) {
        auto* label = new QLabel(label_text, this);
        auto* box = new QComboBox(this);
        box->setObjectName(name);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(24);
        box->setStatusTip(tip);
        box->setToolTip(tip);
        label->setBuddy(box);
        choices->addWidget(label, row, 0);
        auto* line = new QHBoxLayout;
        form_layout::set_row(*line);
        line->addWidget(box);
        line->addStretch(1);
        choices->addLayout(line, row, 1);
        return box;
    };
    image_box_ = add_box(tr("Image"), QStringLiteral("field_illumination_image"),
                         tr("The image measured: the active image, or another open image pinned "
                            "here."),
                         0);
    situation_box_ = add_box(
        tr("Situation"), QStringLiteral("field_illumination_situation"),
        tr("What the image is. From the header: a flat if IMAGETYP names one, a stack if a "
           "keyword of stacking says so (NCOMBINE, STACKCNT, NSTACK, SNAPSHOT, STACKED, IMAGETYP "
           "or the HISTORY of an integration), a flat-corrected image if the calibration HISTORY "
           "of Starbench, Siril or Seti Astro Suite Pro, or CALSTAT, says it was divided by a "
           "flat, else a light frame. A stack is described as it is: "
           "whether its frames were divided by a flat is said only where its header says so."),
        1);
    situation_box_->addItems({tr("From the header"), tr("Light frame"), tr("Flat"),
                              tr("Flat-corrected image"), tr("Stack")});
    offset_box_ = add_box(
        tr("Bias or dark"), QStringLiteral("field_illumination_offset"),
        tr("An open master bias or dark of the image's size, subtracted from a light frame "
           "before it is measured. Without one, and unless the header says one was subtracted, "
           "the camera's offset makes the falloff look smaller. Not for a stack."),
        2);
    flat_box_ = add_box(
        tr("Flat"), QStringLiteral("field_illumination_flat"),
        tr("The master flat of a flat-corrected image or a stack, to test whether it corrected "
           "too much or too little; it must be in the image's pixel grid. Looked for: the file "
           "the HISTORY names, else the only master flat of the image's size, binning, camera "
           "and filter, beside the image, in the folder above, and in their subfolders for "
           "masters and calibration files. Of several that fit, none is taken: they are listed "
           "here to choose from."),
        3);
    outer->addLayout(choices);
    outer->addSpacing(form_layout::section_spacing - form_layout::row_spacing);

    auto* middle = new QHBoxLayout;
    middle->setSpacing(form_layout::section_spacing);
    pages_ = new QTabWidget(this);
    pages_->setObjectName(QStringLiteral("field_illumination_pages"));
    map_ = new IlluminationMapView(pages_);
    profiles_ = new IlluminationProfileView(pages_);
    pages_->addTab(map_, tr("Map"));
    pages_->addTab(profiles_, tr("Profiles"));
    pages_->setCurrentIndex(std::clamp(stored_page, 0, 1));
    middle->addWidget(pages_, 1);

    auto* side = new QVBoxLayout;
    side->setSpacing(form_layout::row_spacing);
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (font().pointSizeF() > 0.0) {
        fixed.setPointSizeF(font().pointSizeF());
    }
    const int cell_width =
        QFontMetrics(fixed).horizontalAdvance(QString::fromUtf8(widest_figure)) + 4;
    auto* figures = new QGridLayout;
    figures->setContentsMargins(0, 0, 0, 0);
    figures->setHorizontalSpacing(spacing::form_rows);
    figures->setVerticalSpacing(spacing::tight);
    const std::array<QString, illumination_figure_count> names{
        tr("Falloff"), tr("Corners"),      tr("Centre"),    tr("Slope"),
        tr("Colours"), tr("Dust shadows"), tr("Correction")};
    const std::array<QString, illumination_figure_count> tips{
        tr("How much darker the corners are than the image centre on average, with its "
           "standard error, and in magnitudes."),
        tr("Each corner darker than the centre: top left, top right / bottom left, bottom "
           "right."),
        tr("Where the falloff is centred, in pixels from the top left, with standard errors; a "
           "dash where one image cannot tell it."),
        tr("The plane fitted with the falloff: the brightest corner over the darkest, and the "
           "direction in which it brightens."),
        tr("The falloff of each channel, or of each colour of a raw colour frame."),
        tr("The dust shadows found, and the deepest."),
        tr("The error of the flat's correction at its dimmest part (positive: too bright, "
           "over-corrected), and the offset in data units that would explain it.")};
    constexpr std::array<const char*, illumination_figure_count> keys{
        "falloff", "corners", "centre", "slope", "colours", "dust", "correction"};
    for (std::size_t i = 0; i < illumination_figure_count; ++i) {
        auto* label = new QLabel(names[i], this);
        label->setToolTip(tips[i]);
        auto* cell = new QLabel(QStringLiteral("–"), this);
        cell->setObjectName(QStringLiteral("field_illumination_") + QString::fromLatin1(keys[i]));
        cell->setFont(fixed);
        cell->setFixedWidth(cell_width);
        cell->setToolTip(tips[i]);
        cell->setTextInteractionFlags(Qt::TextSelectableByMouse);
        figures->addWidget(label, static_cast<int>(i), 0);
        figures->addWidget(cell, static_cast<int>(i), 1);
        figures_[i] = cell;
    }
    side->addLayout(figures);
    auto* tiles_title = new QLabel(tr("Tiles, per cent of the centre"), this);
    tiles_title->setToolTip(tr("The median background of each of 3 × 3 tiles of the image over "
                               "that of the centre tile."));
    side->addWidget(tiles_title);
    auto* tiles = new QGridLayout;
    tiles->setContentsMargins(0, 0, 0, 0);
    tiles->setHorizontalSpacing(spacing::form_rows);
    tiles->setVerticalSpacing(spacing::tight);
    for (std::size_t k = 0; k < 9; ++k) {
        auto* cell = new QLabel(QStringLiteral("–"), this);
        cell->setObjectName(QStringLiteral("field_illumination_tile_%1").arg(k));
        cell->setFont(fixed);
        cell->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        cell->setMinimumWidth(QFontMetrics(fixed).horizontalAdvance(QStringLiteral("100.00")));
        tiles->addWidget(cell, static_cast<int>(k / 3), static_cast<int>(k % 3));
        tiles_[k] = cell;
    }
    auto* tiles_row = new QHBoxLayout;
    tiles_row->addLayout(tiles);
    tiles_row->addStretch(1);
    side->addLayout(tiles_row);
    verdict_ = new QPlainTextEdit(this);
    verdict_->setObjectName(QStringLiteral("field_illumination_verdict"));
    verdict_->setReadOnly(true);
    verdict_->setMinimumHeight(QFontMetrics(font()).lineSpacing() * 10);
    verdict_->setMaximumWidth(cell_width + 260);
    verdict_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    side->addWidget(verdict_, 1);
    middle->addLayout(side);
    outer->addLayout(middle, 1);

    auto* bottom = new QHBoxLayout;
    form_layout::set_row(*bottom);
    busy_ = new BusyIndicator(this);
    busy_->setObjectName(QStringLiteral("field_illumination_busy"));
    // One line; a click opens a longer problem whole (steady_text.h).
    status_ = new SteadyText(this);
    status_->setObjectName(QStringLiteral("field_illumination_status"));
    status_->setMinimumWidth(0);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    background_button_ = new QPushButton(tr("New Background"), this);
    background_button_->setObjectName(QStringLiteral("field_illumination_new_background"));
    background_button_->setStatusTip(
        tr("Opens the smooth background measured as a new image, in the image's units."));
    flattened_button_ = new QPushButton(tr("New Flattened"), this);
    flattened_button_->setObjectName(QStringLiteral("field_illumination_new_flattened"));
    flattened_button_->setStatusTip(
        tr("Opens the image divided by its smooth background (over its value at the centre) as "
           "a new image: what a perfect flat for this image would leave."));
    bottom->addWidget(busy_);
    bottom->addWidget(status_, 1);
    bottom->addWidget(background_button_);
    bottom->addWidget(flattened_button_);
    outer->addLayout(bottom);

    connect(image_box_, &QComboBox::activated, this, [this](int index) {
        const auto listed = static_cast<std::size_t>(index - 1);
        pin(index > 0 && listed < listed_.size() ? listed_[listed].data() : nullptr);
    });
    connect(situation_box_, &QComboBox::currentIndexChanged, this,
            &FieldIlluminationWindow::schedule);
    connect(flat_box_, &QComboBox::activated, this, [this](int index) {
        const auto file = static_cast<std::size_t>(index - first_flat_file);
        const int first_open = first_flat_file + static_cast<int>(flat_files_.size());
        const auto listed = static_cast<std::size_t>(index - first_open);
        flat_ = index >= first_open && listed < masters_.size() ? masters_[listed] : nullptr;
        flat_file_ = index >= first_flat_file && index < first_open
                         ? std::optional<std::size_t>(file)
                         : std::nullopt;
        flat_box_->setProperty("none", index == no_flat);
        schedule();
    });
    connect(offset_box_, &QComboBox::activated, this, [this](int index) {
        const auto listed = static_cast<std::size_t>(index - first_offset);
        offset_ = index >= first_offset && listed < masters_.size() ? masters_[listed] : nullptr;
        schedule();
    });
    connect(pages_, &QTabWidget::currentChanged, this, [this](int index) {
        store_.beginGroup(QStringLiteral("field_illumination"));
        store_.setValue(QStringLiteral("page"), index);
        store_.endGroup();
    });
    connect(background_button_, &QPushButton::clicked, this, [this] { make_image(false); });
    connect(flattened_button_, &QPushButton::clicked, this, [this] { make_image(true); });
    refresh_images();
    forget();
}

FieldIlluminationWindow::~FieldIlluminationWindow() {
    cancel_running();
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

QWidget* FieldIlluminationWindow::map_view() const { return map_; }
QWidget* FieldIlluminationWindow::profile_view() const { return profiles_; }

// --- The image followed and the masters ---------------------------------------------------------

ImageSession* FieldIlluminationWindow::session() const {
    return pinning_ ? pinned_.data() : active_.data();
}

void FieldIlluminationWindow::set_active_session(ImageSession* session) {
    if (session == active_.data() && (pinning_ || session == watched_.data())) {
        return;
    }
    active_ = session;
    if (!pinning_) {
        note_.clear();
    }
    connect_session();
    refresh_images();
}

void FieldIlluminationWindow::pin(ImageSession* session) {
    pinned_ = session;
    pinning_ = session != nullptr;
    note_.clear();
    connect_session();
    refresh_images();
}

void FieldIlluminationWindow::refresh_images() {
    {
        const QSignalBlocker blocker(image_box_);
        image_box_->clear();
        listed_.clear();
        const ImageSession* active = active_.data();
        image_box_->addItem(active != nullptr ? tr("Active image: %1").arg(active->name())
                                              : tr("Active image"));
        int current = 0;
        for (ImageSession* open :
             open_sessions_ ? open_sessions_() : std::vector<ImageSession*>{}) {
            listed_.emplace_back(open);
            image_box_->addItem(open->name());
            connect(open, &ImageSession::name_changed, this,
                    &FieldIlluminationWindow::refresh_images, Qt::UniqueConnection);
            connect(open, &QObject::destroyed, this, &FieldIlluminationWindow::refresh_images,
                    static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::UniqueConnection));
            if (pinning_ && open == pinned_.data()) {
                current = static_cast<int>(listed_.size());
            }
        }
        image_box_->setCurrentIndex(current);
    }
    refresh_masters();
}

void FieldIlluminationWindow::refresh_masters() {
    const QSignalBlocker flat_blocker(flat_box_);
    const QSignalBlocker offset_blocker(offset_box_);
    const bool none = flat_box_->property("none").toBool();
    flat_box_->clear();
    offset_box_->clear();
    masters_.clear();
    flat_box_->addItem(tr("Look for it"));
    flat_box_->setItemData(search_flat,
                           tr("The file the HISTORY names, else the only master flat that fits, "
                              "beside the image or in the folder above."),
                           Qt::ToolTipRole);
    flat_box_->addItem(tr("None"));
    offset_box_->addItem(tr("None"));
    int flat_index = none ? no_flat : search_flat;
    for (std::size_t k = 0; k < flat_files_.size(); ++k) {
        const std::filesystem::path& path = flat_files_[k].path;
        flat_box_->addItem(
            tr("File: %1").arg(QString::fromStdU16String(path.filename().u16string())));
        flat_box_->setItemData(flat_box_->count() - 1, QString::fromStdU16String(path.u16string()),
                               Qt::ToolTipRole);
        if (flat_file_ == k) {
            flat_index = flat_box_->count() - 1;
        }
    }
    const int first_open = first_flat_file + static_cast<int>(flat_files_.size());
    int offset_index = 0;
    for (ImageSession* open : open_sessions_ ? open_sessions_() : std::vector<ImageSession*>{}) {
        if (open == session()) {
            continue;
        }
        masters_.emplace_back(open);
        flat_box_->addItem(open->name());
        offset_box_->addItem(open->name());
        if (open == flat_.data()) {
            flat_index = first_open + static_cast<int>(masters_.size()) - 1;
        }
        if (open == offset_.data()) {
            offset_index = first_offset + static_cast<int>(masters_.size()) - 1;
        }
    }
    if (flat_index < first_open) {
        flat_ = nullptr;
    }
    if (flat_index < first_flat_file) {
        flat_file_.reset();
    }
    if (offset_index == 0) {
        offset_ = nullptr;
    }
    flat_box_->setCurrentIndex(flat_index);
    offset_box_->setCurrentIndex(offset_index);
}

void FieldIlluminationWindow::connect_session() {
    ImageSession* target = session();
    if (target == watched_.data() && (target == nullptr || !connections_.empty())) {
        return;
    }
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    watched_ = target;
    // The files found belong to the image they were found for.
    flat_files_.clear();
    flat_file_.reset();
    if (target != nullptr) {
        connections_.push_back(connect(target, &ImageSession::shown_changed, this,
                                       &FieldIlluminationWindow::schedule));
        connections_.push_back(connect(target, &ImageSession::history_changed, this,
                                       &FieldIlluminationWindow::schedule));
        connections_.push_back(connect(target, &ImageSession::name_changed, this,
                                       &FieldIlluminationWindow::refresh_images));
        connections_.push_back(connect(target, &QObject::destroyed, this, [this] {
            connections_.clear();
            QTimer::singleShot(0, this, [this] {
                if (pinning_ && pinned_.isNull()) {
                    pinning_ = false;
                    note_ = tr("The pinned image was closed; the window follows the active "
                               "image again.");
                }
                connect_session();
                refresh_images();
                update_now();
            });
        }));
    }
    forget();
    schedule();
}

void FieldIlluminationWindow::set_situation(IlluminationChoice choice) {
    situation_box_->setCurrentIndex(static_cast<int>(choice));
}

IlluminationChoice FieldIlluminationWindow::situation() const {
    return static_cast<IlluminationChoice>(situation_box_->currentIndex());
}

void FieldIlluminationWindow::set_flat(ImageSession* flat) {
    flat_ = flat;
    flat_file_.reset();
    flat_box_->setProperty("none", false);
    refresh_masters();
    schedule();
}

void FieldIlluminationWindow::set_flat_file(std::optional<std::size_t> candidate) {
    flat_ = nullptr;
    flat_file_ = candidate && *candidate < flat_files_.size() ? candidate : std::nullopt;
    flat_box_->setProperty("none", false);
    refresh_masters();
    schedule();
}

void FieldIlluminationWindow::set_offset(ImageSession* offset) {
    offset_ = offset;
    refresh_masters();
    schedule();
}

void FieldIlluminationWindow::set_computation(Computation computation) {
    computation_ = std::move(computation);
}

// --- Measuring ----------------------------------------------------------------------------------

void FieldIlluminationWindow::schedule() { update_timer_.start(); }

void FieldIlluminationWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    schedule();
}

std::optional<FieldIlluminationWindow::Request> FieldIlluminationWindow::current_request() const {
    const ImageSession* target = session();
    if (target == nullptr || target->image() == nullptr) {
        return std::nullopt;
    }
    Request request;
    request.image = target->image();
    request.header = target->document().metadata();
    switch (situation()) {
    case IlluminationChoice::header:
        break;
    case IlluminationChoice::light:
        request.options.situation = IlluminationSituation::light;
        break;
    case IlluminationChoice::flat:
        request.options.situation = IlluminationSituation::flat;
        break;
    case IlluminationChoice::corrected:
        request.options.situation = IlluminationSituation::corrected;
        break;
    case IlluminationChoice::stack:
        request.options.situation = IlluminationSituation::stack;
        break;
    }
    const IlluminationHeader read = read_illumination_header(request.header);
    const IlluminationSituation measured = request.options.situation.value_or(read.situation);
    if (flat_ != nullptr) {
        request.flat = flat_->image();
        request.flat_name = flat_->name();
    } else if (flat_file_ && *flat_file_ < flat_files_.size()) {
        request.flat_file = flat_files_[*flat_file_].path;
        request.flat_place = flat_files_[*flat_file_].place;
    } else if (flat_box_->currentIndex() == search_flat && !target->file_path().isEmpty() &&
               illumination_flat_wanted(read, measured)) {
        request.search = true;
        request.image_file = to_path(target->file_path());
    }
    // A stack is measured as it is: no bias or dark.
    if (offset_ != nullptr && measured != IlluminationSituation::stack) {
        request.offset = offset_->image();
    }
    return request;
}

void FieldIlluminationWindow::update_now() {
    update_timer_.stop();
    // A stack is measured as it is: the bias or dark box does not apply.
    if (const ImageSession* target = session(); target != nullptr) {
        const IlluminationSituation measured =
            situation() == IlluminationChoice::stack
                ? IlluminationSituation::stack
                : (situation() == IlluminationChoice::header
                       ? read_illumination_header(target->document().metadata()).situation
                       : IlluminationSituation::light);
        offset_box_->setEnabled(measured != IlluminationSituation::stack);
    }
    if (!isVisible()) {
        return;
    }
    const std::optional<Request> request = current_request();
    if (!request) {
        forget();
        return;
    }
    if (requested_ && requested_->image == request->image &&
        requested_->options.situation == request->options.situation &&
        requested_->flat == request->flat && requested_->offset == request->offset &&
        requested_->flat_file == request->flat_file && requested_->search == request->search &&
        requested_->image_file == request->image_file) {
        return;
    }
    start(*request);
}

void FieldIlluminationWindow::start(Request request) {
    cancel_running();
    requested_ = std::move(request);
    const std::uint64_t sequence = ++sequence_;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    running_ = true;
    ++started_;
    shown_changed();
    computation_(*requested_, cancel_,
                 [this, sequence](std::optional<Result> result, const QString& problem) {
                     finished(sequence, std::move(result), problem);
                 });
}

void FieldIlluminationWindow::finished(std::uint64_t sequence, std::optional<Result> result,
                                       const QString& problem) {
    if (sequence != sequence_ || !running_) {
        // Of a request that a newer one replaced: never shown.
        return;
    }
    running_ = false;
    cancel_.reset();
    if (!result) {
        shown_.reset();
        shown_changed();
        if (!problem.isEmpty()) {
            set_status(tr("The illumination could not be measured: %1").arg(problem), true);
        }
        return;
    }
    shown_ = Shown{*requested_, std::move(*result)};
    // The files the search found to choose from.
    if (shown_->request.search) {
        std::vector<IlluminationFlatCandidate> found;
        if (shown_->result.report.flat_search && !shown_->result.report.flat_search->taken) {
            found = shown_->result.report.flat_search->candidates;
        }
        if (found.size() != flat_files_.size() ||
            !std::equal(found.begin(), found.end(), flat_files_.begin(),
                        [](const IlluminationFlatCandidate& a, const IlluminationFlatCandidate& b) {
                            return a.path == b.path;
                        })) {
            flat_files_ = std::move(found);
            flat_file_.reset();
            refresh_masters();
        }
    }
    shown_changed();
}

void FieldIlluminationWindow::cancel_running() {
    if (cancel_) {
        cancel_->store(true);
    }
    cancel_.reset();
    running_ = false;
    ++sequence_;
}

void FieldIlluminationWindow::forget() {
    cancel_running();
    requested_.reset();
    shown_.reset();
    shown_changed();
}

// --- What is shown ------------------------------------------------------------------------------

void FieldIlluminationWindow::shown_changed() {
    const IlluminationReport* report = shown_ ? &shown_->result.report : nullptr;
    map_->set_report(report);
    map_->set_stale(running_);
    profiles_->set_part(report != nullptr ? &report->overall : nullptr);
    profiles_->set_stale(running_);
    const QColor colour = running_ ? muted_text_colour() : palette().color(QPalette::WindowText);
    std::array<QString, illumination_figure_count> texts;
    texts.fill(QStringLiteral("–"));
    // A fit about one centre says nothing where the falloff cannot be judged.
    if (report != nullptr && report->judged && report->overall.fit.fitted) {
        const FalloffFit& fit = report->overall.fit;
        const auto& c = fit.corners;
        texts[0] = tr("%1 ± %2 % (%3 mag)")
                       .arg(number(100.0 * fit.falloff, 2), number(100.0 * fit.falloff_error, 2),
                            number(magnitudes(fit.falloff), 3));
        texts[1] = tr("%1, %2 / %3, %4 %")
                       .arg(number(100.0 * c[0], 1), number(100.0 * c[1], 1),
                            number(100.0 * c[2], 1), number(100.0 * c[3], 1));
        if (fit.centre_known) {
            texts[2] = tr("%1 ± %2, %3 ± %4 px")
                           .arg(number(fit.centre_x, 0), number(fit.centre_x_error, 0),
                                number(fit.centre_y, 0), number(fit.centre_y_error, 0));
        }
        if (std::isfinite(fit.tilt)) {
            texts[3] = tr("%1 ± %2 % towards %3")
                           .arg(number(100.0 * fit.tilt, 1), number(100.0 * fit.tilt_error, 1),
                                degrees_text(fit.tilt_direction));
        }
        if (!report->parts.empty()) {
            QStringList parts;
            for (const IlluminationPart& part : report->parts) {
                parts.append(number(100.0 * part.fit.falloff, 1));
            }
            texts[4] = tr("%1 %").arg(parts.join(QStringLiteral(" / ")));
        }
    }
    if (report != nullptr && report->dust_searched) {
        double deepest = 0.0;
        for (const DustShadow& shadow : report->dust) {
            deepest = std::max(deepest, shadow.depth);
        }
        texts[5] =
            report->dust.empty()
                ? tr("none")
                : tr("%1, up to %2 %").arg(report->dust.size()).arg(number(100.0 * deepest, 1));
    }
    if (report != nullptr && report->correction && report->correction->tested) {
        const CorrectionTest& test = *report->correction;
        texts[6] =
            tr("%1 ± %2 %").arg(number(100.0 * test.error, 2), number(100.0 * test.error_error, 2));
    }
    for (std::size_t i = 0; i < illumination_figure_count; ++i) {
        figures_[i]->setText(texts[i]);
        QPalette colours = figures_[i]->palette();
        colours.setColor(QPalette::WindowText, colour);
        figures_[i]->setPalette(colours);
    }
    if (report != nullptr && report->parts.size() > 1) {
        QStringList names;
        for (const IlluminationPart& part : report->parts) {
            names.append(part_name(part.name));
        }
        figures_[4]->setToolTip(names.join(QStringLiteral(" / ")));
    }
    for (std::size_t k = 0; k < 9; ++k) {
        const double value = report != nullptr ? report->overall.tiles[k] : std::nan("");
        tiles_[k]->setText(number(100.0 * value, 2));
        QPalette colours = tiles_[k]->palette();
        colours.setColor(QPalette::WindowText, colour);
        tiles_[k]->setPalette(colours);
    }
    const QString said = verdict();
    if (verdict_->toPlainText() != said) {
        verdict_->setPlainText(said);
    }
    QPalette colours = verdict_->palette();
    colours.setColor(QPalette::Text, colour);
    verdict_->setPalette(colours);
    const bool made = report != nullptr && !report->overall.background.empty() && !running_;
    background_button_->setEnabled(made);
    flattened_button_->setEnabled(made);
    update_status();
}

QString FieldIlluminationWindow::verdict() const {
    if (!shown_) {
        return QString();
    }
    const IlluminationReport& report = shown_->result.report;
    QStringList sentences;
    for (const IlluminationFinding& finding : report.findings) {
        sentences.append(finding_words(report, finding));
    }
    if (report.situation == IlluminationSituation::light && report.judged) {
        sentences.append(
            illumination_strength(report.overall.fit.falloff) != IlluminationStrength::even ||
                    !report.dust.empty()
                ? tr("Flats correct the falloff and the dust shadows; without flats, Gradient "
                     "Removal with Divide can take out a smooth falloff, but not dust shadows.")
                : tr("The falloff alone hardly calls for flats; flats still correct dust "
                     "shadows too faint to see in one light, and the differences between "
                     "pixels."));
    }
    // What the window measured as, unless the header said it.
    if (!report.situation_from_header) {
        sentences.prepend(
            tr("Measured as a %1, as chosen.").arg(situation_words(report.situation)));
    }
    return sentences.join(QLatin1Char(' '));
}

QString FieldIlluminationWindow::verdict_text() const { return verdict_->toPlainText(); }

QString FieldIlluminationWindow::figure_text(IlluminationFigure figure) const {
    return figures_[static_cast<std::size_t>(figure)]->text();
}

QString FieldIlluminationWindow::tile_text(std::size_t tile) const {
    return tiles_[std::min<std::size_t>(tile, 8)]->text();
}

QString FieldIlluminationWindow::status_text() const { return status_->text(); }

void FieldIlluminationWindow::update_status() {
    busy_->set_busy(running_);
    QString text;
    if (!note_.isEmpty()) {
        text = note_;
    } else if (session() == nullptr) {
        text = tr("No image");
    } else if (running_) {
        text = tr("Measuring the illumination...");
    } else if (shown_) {
        const IlluminationReport& report = shown_->result.report;
        QString situation = situation_words(report.situation);
        if (report.situation_from_header) {
            situation = report.header.evidence.empty()
                            ? tr("%1 (the header says nothing else)").arg(situation)
                            : tr("%1 (from the header)").arg(situation);
        }
        text = tr("A %1; %2 × %3 cells, %4 used.")
                   .arg(situation)
                   .arg(report.grid.columns)
                   .arg(report.grid.rows)
                   .arg(report.overall.fit.cells_used);
        if (report.flat_source && report.correction) {
            const QString name = !shown_->result.flat_file.isEmpty()
                                     ? shown_->result.flat_file
                                     : to_qstring(report.flat_source->name);
            text += QLatin1Char(' ') +
                    tr("Flat: %1, %2.")
                        .arg(name, illumination_flat_source_text(*report.flat_source,
                                                                 shown_->result.flat_path));
        } else if (report.flat_search && report.flat_search->candidates.size() > 1) {
            text += QLatin1Char(' ') + tr("%n master flat(s) fit: choose one in Flat.", nullptr,
                                          static_cast<int>(report.flat_search->candidates.size()));
        }
    }
    set_status(text);
}

void FieldIlluminationWindow::set_status(const QString& text, bool problem) {
    status_->setText(text);
    status_->setToolTip(text);
    QPalette colours = status_->palette();
    colours.setColor(QPalette::WindowText, problem ? problem_colour() : secondary_text_colour());
    status_->setPalette(colours);
}

void FieldIlluminationWindow::make_image(bool flattened) {
    if (!shown_ || session() == nullptr) {
        return;
    }
    const QString name = session()->name();
    try {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        ExecutionContext context;
        context.cautions = [this](std::string_view text) { emit caution(to_qstring(text)); };
        const Image made =
            flattened ? illumination_flattened(*shown_->request.image, shown_->result.report,
                                               shown_->request.offset.get(), context)
                      : illumination_background(shown_->result.report);
        QApplication::restoreOverrideCursor();
        emit new_image_requested(
            made, flattened ? tr("%1 flattened").arg(name) : tr("%1 background").arg(name),
            flattened ? QStringLiteral("%1 flattened").arg(name)
                      : QStringLiteral("%1 background").arg(name));
    } catch (const std::exception& failure) {
        QApplication::restoreOverrideCursor();
        set_status(tr("The image could not be made: %1").arg(to_qstring(failure.what())), true);
    }
}

} // namespace starbench::app
