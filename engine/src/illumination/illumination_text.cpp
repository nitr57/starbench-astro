// SPDX-License-Identifier: GPL-3.0-or-later

// The words of Field Illumination (illumination/illumination_text.h) and what the header says
// (read_illumination_header). The findings are decided here once, from the figures and the
// limits of starbench/illumination.h; the program's window words the same findings in its own
// language.

#include "illumination/illumination_text.h"

#include <starbench/data_numbers.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace starbench {

namespace {

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

/// A share as per cent: two decimals below 1 %, one below 10 %, none above.
std::string percent(double share) {
    const double value = 100.0 * share;
    return detail::illumination_number(value, std::abs(value) < 1.0    ? 2
                                              : std::abs(value) < 10.0 ? 1
                                                                       : 0);
}

/// An error as per cent: one decimal below 10 %, at least 0.1.
std::string percent_error(double share) {
    const double value = std::max(100.0 * share, 0.1);
    return detail::illumination_number(value, value < 10.0 ? 1 : 0);
}

std::string pixels(double value) { return detail::illumination_number(value, 0) + " px"; }

/// The side of the image a direction points to (degrees from the x axis towards y, downwards).
std::string side_words(double degrees) {
    static const std::array<const char*, 8> sides{
        "the right", "the bottom right", "the bottom", "the bottom left",
        "the left",  "the top left",     "the top",    "the top right"};
    double turned = std::fmod(degrees + 22.5, 360.0);
    if (turned < 0.0) {
        turned += 360.0;
    }
    return sides[static_cast<std::size_t>(turned / 45.0) % 8];
}

const std::array<const char*, 4> corner_names{"the top left", "the top right", "the bottom left",
                                              "the bottom right"};

std::string tile_name(std::size_t tile) {
    static const std::array<const char*, 9> names{
        "The top left corner",    "The top edge",    "The top right corner",
        "The left edge",          "The centre",      "The right edge",
        "The bottom left corner", "The bottom edge", "The bottom right corner"};
    return names[std::min<std::size_t>(tile, 8)];
}

std::string strength_word(IlluminationStrength strength) {
    switch (strength) {
    case IlluminationStrength::even:
        return "even";
    case IlluminationStrength::slight:
        return "slight";
    case IlluminationStrength::marked:
        return "marked";
    case IlluminationStrength::strong:
        break;
    }
    return "strong";
}

double magnitudes(double falloff) { return -2.5 * std::log10(std::max(1.0 - falloff, 1e-6)); }

/// The offset in data units and, for samples of 0 to 1, in 16-bit data numbers.
std::string offset_words(double offset, double level) {
    if (std::abs(level) > 1.5) {
        return detail::illumination_number(std::abs(offset), 0) + " data numbers";
    }
    return detail::illumination_number(std::abs(offset), 5) + " (about " +
           detail::illumination_number(std::abs(offset) * data_number_full_scale, 0) +
           " in 16-bit data numbers)";
}

std::string join(const std::vector<std::string>& sentences) {
    std::string text;
    for (const std::string& sentence : sentences) {
        text += (text.empty() ? "" : " ") + sentence;
    }
    return text;
}

void add(IlluminationReport& report, IlluminationFindingKind kind, double size, double error,
         std::string sentence, std::size_t detail = 0, double direction = 0.0) {
    report.findings.push_back({.kind = kind,
                               .size = size,
                               .error = error,
                               .direction = direction,
                               .detail = detail,
                               .sentence = std::move(sentence)});
}

/// The falloff and what belongs to it.
void falloff_findings(IlluminationReport& report) {
    const FalloffFit& fit = report.overall.fit;
    const IlluminationSituation situation = report.situation;
    const IlluminationStrength strength = illumination_strength(fit.falloff);
    const auto& c = fit.corners;
    const std::size_t low =
        static_cast<std::size_t>(std::min_element(c.begin(), c.end()) - c.begin());
    const std::size_t high =
        static_cast<std::size_t>(std::max_element(c.begin(), c.end()) - c.begin());
    const std::string range = "from " + percent(c[low]) + " % at " + corner_names[low] + " to " +
                              percent(c[high]) + " % at " + corner_names[high];
    std::string sentence;
    if (situation == IlluminationSituation::corrected) {
        if (strength == IlluminationStrength::even) {
            sentence = "After the flat, the illumination is even: the corners are on average "
                       "within " +
                       percent(std::abs(fit.falloff)) + " ± " + percent_error(fit.falloff_error) +
                       " % of the centre.";
        } else if (fit.falloff > 0.0) {
            sentence = "After the flat, the corners are still on average " + percent(fit.falloff) +
                       " ± " + percent_error(fit.falloff_error) + " % darker than the centre (" +
                       range + "): a " + strength_word(strength) + " falloff remains.";
        } else {
            sentence = "After the flat, the corners are on average " + percent(-fit.falloff) +
                       " ± " + percent_error(fit.falloff_error) +
                       " % brighter than the centre: a sign that the flat corrected too much.";
        }
    } else if (situation == IlluminationSituation::stack) {
        if (strength == IlluminationStrength::even) {
            sentence = "The stack's illumination is even: the corners are on average " +
                       percent(std::abs(fit.falloff)) + " ± " + percent_error(fit.falloff_error) +
                       (fit.falloff >= 0.0 ? " % darker" : " % brighter") + " than the centre.";
        } else if (fit.falloff > 0.0) {
            sentence = "In the stack, the corners are on average " + percent(fit.falloff) + " ± " +
                       percent_error(fit.falloff_error) + " % (" +
                       detail::illumination_number(magnitudes(fit.falloff), 2) +
                       " mag) darker than the centre, " + range + ": a " + strength_word(strength) +
                       " falloff.";
        } else {
            sentence = "In the stack, the corners are on average " + percent(-fit.falloff) + " ± " +
                       percent_error(fit.falloff_error) +
                       " % brighter than the centre: a flat that corrected too much, or a sky "
                       "brighter towards the edges.";
        }
    } else if (strength == IlluminationStrength::even) {
        sentence = "The illumination is even: the corners are on average " +
                   percent(std::abs(fit.falloff)) + " ± " + percent_error(fit.falloff_error) +
                   (fit.falloff >= 0.0 ? " % darker" : " % brighter") + " than the centre.";
    } else if (fit.falloff < 0.0) {
        sentence =
            std::string(situation == IlluminationSituation::flat ? "In the flat, the" : "The") +
            " corners are on average " + percent(-fit.falloff) + " ± " +
            percent_error(fit.falloff_error) + " % brighter than the centre.";
    } else {
        sentence = "The corners are on average " + percent(fit.falloff) + " ± " +
                   percent_error(fit.falloff_error) + " % (" +
                   detail::illumination_number(magnitudes(fit.falloff), 2) +
                   " mag) darker than the centre, " + range + ": a " + strength_word(strength) +
                   " falloff" + (situation == IlluminationSituation::flat ? " in the flat." : ".");
    }
    add(report, IlluminationFindingKind::falloff, fit.falloff, fit.falloff_error, sentence);

    // Where it is centred; in a stack, frames turned against each other pull it towards the
    // image centre.
    const std::string turned = situation == IlluminationSituation::stack
                                   ? " In a stack of frames turned against each other (a "
                                     "meridian flip), the falloffs of both turns add up and "
                                     "their centre lies nearer the image centre."
                                   : "";
    if (fit.falloff >= illumination_centre_falloff) {
        const double dx = fit.centre_x - 0.5 * static_cast<double>(report.width);
        const double dy = fit.centre_y - 0.5 * static_cast<double>(report.height);
        const double direction = std::atan2(dy, dx) * 180.0 / 3.14159265358979323846;
        const double distance = std::hypot(dx, dy);
        if (fit.centre_confounded) {
            add(report, IlluminationFindingKind::centre, distance,
                std::max(fit.centre_x_error, fit.centre_y_error),
                "Where the falloff is centred cannot be told apart from the slope of the sky in "
                "this image: a shift of the centre and a slope look alike. A flat shows it.",
                3, direction);
        } else if (!fit.centre_known) {
            add(report, IlluminationFindingKind::centre, distance,
                std::max(fit.centre_x_error, fit.centre_y_error),
                "Where the falloff is centred cannot be told closely from this image (± " +
                    pixels(std::max(fit.centre_x_error, fit.centre_y_error)) + ").",
                2, direction);
        } else if (std::abs(dx) <= 2.0 * fit.centre_x_error &&
                   std::abs(dy) <= 2.0 * fit.centre_y_error) {
            add(report, IlluminationFindingKind::centre, distance,
                std::max(fit.centre_x_error, fit.centre_y_error),
                "The falloff is centred on the image centre (within ± " +
                    pixels(2.0 * std::max(fit.centre_x_error, fit.centre_y_error)) + ")." + turned,
                1, direction);
        } else {
            add(report, IlluminationFindingKind::centre, distance,
                std::max(fit.centre_x_error, fit.centre_y_error),
                "The falloff is centred " + pixels(std::abs(dx)) + " ± " +
                    pixels(fit.centre_x_error) + (dx < 0.0 ? " left" : " right") + " of and " +
                    pixels(std::abs(dy)) + " ± " + pixels(fit.centre_y_error) +
                    (dy < 0.0 ? " above" : " below") + " the image centre." + turned,
                0, direction);
        }
    }

    // The slope.
    if (std::isfinite(fit.tilt) && fit.tilt >= illumination_least_tilt &&
        fit.tilt >= illumination_significance * fit.tilt_error) {
        const std::string figure =
            percent(fit.tilt) + " ± " + percent_error(fit.tilt_error) + " % from corner to corner";
        const std::string side = side_words(fit.tilt_direction);
        std::string text;
        switch (situation) {
        case IlluminationSituation::light:
            text = "On top of the falloff, the sky is brighter towards " + side + " by " + figure +
                   ": a gradient of the sky (light pollution, the moon), which Gradient Removal "
                   "takes out.";
            break;
        case IlluminationSituation::flat:
            text = "The flat is brighter towards " + side + " by " + figure +
                   ": an uneven light source or tilted optics; a flat taken with the light "
                   "source turned by 180 degrees tells which.";
            break;
        case IlluminationSituation::corrected:
            text = "The background is brighter towards " + side + " by " + figure +
                   ": a gradient that does not follow the shape of a falloff, as the sky's "
                   "does; Gradient Removal takes it out.";
            break;
        case IlluminationSituation::stack:
            text = "The stack's background is brighter towards " + side + " by " + figure +
                   ": a gradient of the sky (light pollution, the moon) as the frames hold it "
                   "together, which Gradient Removal takes out.";
            break;
        }
        add(report, IlluminationFindingKind::tilt, fit.tilt, fit.tilt_error, text, 0,
            fit.tilt_direction);
    }

    // The colours.
    if (report.parts.size() > 1) {
        double lowest = 1e300;
        double highest = -1e300;
        double error = 0.0;
        bool all = true;
        std::string list;
        for (const IlluminationPart& part : report.parts) {
            if (!part.fit.fitted) {
                all = false;
                break;
            }
            lowest = std::min(lowest, part.fit.falloff);
            highest = std::max(highest, part.fit.falloff);
            error = std::max(error, part.fit.falloff_error);
            list += (list.empty() ? "" : ", ") + part.name + " " + percent(part.fit.falloff) + " %";
        }
        const double spread = highest - lowest;
        if (all && spread >= illumination_slight &&
            spread >= illumination_significance * std::sqrt(2.0) * error) {
            add(report, IlluminationFindingKind::colour, spread, std::sqrt(2.0) * error,
                "The colours fall off differently: " + list +
                    (situation == IlluminationSituation::flat
                         ? ". A flat corrects this when each colour is divided by its own "
                           "part of the flat, as calibration does."
                         : "."));
        }
    }
}

void dust_findings(IlluminationReport& report) {
    if (!report.dust_searched) {
        return;
    }
    const std::string blurred = " Dithering and turning between the frames blur dust shadows in "
                                "a stack and make them shallower, so fainter ones can be there "
                                "unseen, and after a turn of the camera one grain can show "
                                "twice.";
    if (report.dust.empty()) {
        if (report.situation == IlluminationSituation::flat) {
            add(report, IlluminationFindingKind::dust, 0.0, 0.0,
                "No dust shadow deeper than " + percent(report.dust_limit) + " % was found.");
        } else if (report.situation == IlluminationSituation::stack) {
            add(report, IlluminationFindingKind::dust, 0.0, 0.0,
                "No dust shadow deeper than " + percent(report.dust_limit) +
                    " % was found in the stack." + blurred);
        }
        return;
    }
    double deepest = 0.0;
    double widest = 0.0;
    for (const DustShadow& shadow : report.dust) {
        deepest = std::max(deepest, shadow.depth);
        widest = std::max(widest, shadow.diameter);
    }
    const std::size_t count = report.dust.size();
    const std::string counted =
        count == 1 ? std::string("1 dust shadow") : std::to_string(count) + " dust shadows";
    std::string text;
    switch (report.situation) {
    case IlluminationSituation::light:
        text = counted + " (marked on the map), up to " + percent(deepest) + " % deep and " +
               pixels(widest) + " across: only flats correct them.";
        break;
    case IlluminationSituation::flat:
        text = "The flat holds " + counted + " (marked on the map), up to " + percent(deepest) +
               " % deep and " + pixels(widest) + " across.";
        break;
    case IlluminationSituation::corrected:
        text = counted + (count == 1 ? " remains" : " remain") +
               " in the image (marked on the "
               "map), up to " +
               percent(deepest) + " % deep and " + pixels(widest) + " across.";
        break;
    case IlluminationSituation::stack:
        text = counted + (count == 1 ? " remains" : " remain") + " in the stack (marked on the " +
               "map), up to " + percent(deepest) + " % deep and " + pixels(widest) +
               " across: its frames were not divided by a flat, or by one whose dust lay " +
               "elsewhere." + blurred;
        break;
    }
    add(report, IlluminationFindingKind::dust, static_cast<double>(count), 0.0, text, count);
}

void excess_findings(IlluminationReport& report) {
    for (const LocalExcess& excess : report.excess) {
        std::string why;
        switch (report.situation) {
        case IlluminationSituation::flat:
            why = "light reaching the sensor past the optics, or an uneven light source.";
            break;
        case IlluminationSituation::light:
            why = "amplifier glow, a light leak, or a bright part of the sky there; a flat "
                  "cannot correct glow or a leak.";
            break;
        case IlluminationSituation::corrected:
            why = "not shaped like a falloff: amplifier glow, a light leak, or a bright part of "
                  "the sky there, which a flat cannot correct.";
            break;
        case IlluminationSituation::stack:
            why = "not shaped like a falloff: amplifier glow of the frames, a bright part of the "
                  "sky there, or an edge that fewer frames cover after dithering, which a flat "
                  "cannot correct.";
            break;
        }
        add(report, IlluminationFindingKind::local_excess, excess.size, excess.error,
            tile_name(excess.tile) + " is " + percent(excess.size) + " ± " +
                percent_error(excess.error) + " % brighter than the falloff explains: " + why,
            excess.tile);
    }
}

/// What the search for the master flat found when it gave none: several that fit, or the file
/// the HISTORY names not found; empty otherwise.
std::string search_words(const IlluminationReport& report) {
    if (!report.flat_search) {
        return {};
    }
    const IlluminationFlatSearch& search = *report.flat_search;
    std::string names;
    for (const IlluminationFlatCandidate& candidate : search.candidates) {
        const std::u8string name = candidate.path.filename().u8string();
        names += (names.empty() ? "" : ", ") + std::string(name.begin(), name.end());
    }
    std::string text;
    if (!search.named.empty() &&
        std::none_of(search.candidates.begin(), search.candidates.end(),
                     [](const IlluminationFlatCandidate& c) { return c.named; })) {
        text = " " + search.named +
               ", which the header names, was not found fitting beside the image, in the folder "
               "above or in their folders for masters.";
    }
    if (search.candidates.size() > 1) {
        text += " " + std::to_string(search.candidates.size()) +
                " master flats there fit the image (" + names +
                "): choose the one its frames were divided by; none is taken by itself.";
    } else if (search.candidates.size() == 1) {
        text += std::string(search.named.empty() ? " One" : " One other") +
                " master flat there fits the image (" + names + "): choose it if it is the one.";
    }
    return text;
}

void correction_findings(IlluminationReport& report) {
    const bool stack = report.situation == IlluminationSituation::stack;
    if (report.situation != IlluminationSituation::corrected && !stack) {
        return;
    }
    if (stack && report.header.mosaic) {
        return;
    }
    if (!report.correction) {
        std::string text;
        if (stack && !report.header.flat_divided && report.header.flat_file.empty()) {
            text = "If the frames were divided by a flat, give that flat to test whether it "
                   "corrected too much or too little.";
        } else {
            text = "Give the master flat to test whether it corrected too much or too little";
            if (!report.header.flat_file.empty()) {
                text += " (the header names " + report.header.flat_file + ")";
            }
            text += ".";
        }
        add(report, IlluminationFindingKind::cannot_judge, 0.0, 0.0, text + search_words(report),
            1);
        return;
    }
    const CorrectionTest& test = *report.correction;
    if (!test.tested || !test.judged) {
        add(report, IlluminationFindingKind::cannot_judge, 0.0, 0.0,
            "Whether the flat corrected right cannot be judged from this image: " + test.problem +
                ". The figures above do not need the flat.",
            1);
        return;
    }
    const std::size_t outer = test.outer_only ? 1 : 0;
    const std::string uncertain =
        test.outer_only ? " An object covers the centre, so only the cells beyond half the half "
                          "diagonal were used; its halo can still mimic an error, so this is "
                          "uncertain."
                        : "";
    const bool named = std::abs(test.error) >= illumination_correction_error &&
                       std::abs(test.error) >= illumination_significance * test.error_error;
    if (named && test.error > 0.0) {
        add(report, IlluminationFindingKind::over_corrected, test.error, test.error_error,
            "Over-corrected: at the dimmest part of the flat the image is " + percent(test.error) +
                " ± " + percent_error(test.error_error) +
                " % too bright, as if an offset of about " +
                offset_words(test.offset, report.overall.level) +
                " were left in the lights: a master dark or bias missing, or one of another "
                "offset. A flat of another shape (another filter, focus or rotation of the "
                "camera) looks the same." +
                uncertain,
            outer);
    } else if (named) {
        add(report, IlluminationFindingKind::under_corrected, test.error, test.error_error,
            "Under-corrected: at the dimmest part of the flat the image is " +
                percent(-test.error) + " ± " + percent_error(test.error_error) +
                " % too dark, as if the flat kept an offset of its own, or about " +
                offset_words(test.offset, report.overall.level) +
                " too much were subtracted from the lights; a flat that does not suit these "
                "lights (another filter, focus or rotation of the camera) looks the same." +
                uncertain,
            outer);
    } else {
        const double bound =
            std::max(std::abs(test.error) + illumination_significance * test.error_error,
                     illumination_correction_error);
        add(report, IlluminationFindingKind::correct, bound, test.error_error,
            "The flat corrects right: at its dimmest part the error is within ± " + percent(bound) +
                " %. What follows the flat's shape scales with the sky and would be an error of "
                "the correction; none is left." +
                uncertain,
            outer);
    }
    if (stack) {
        add(report, IlluminationFindingKind::stack, 0.0, 0.0,
            "In a stack the flat lay under each frame shifted by the dithering, which matters "
            "little to a smooth falloff; the test holds for frames that were not turned against "
            "each other (a meridian flip, nights in another orientation), whose falloffs would "
            "not lie on the flat's. The flat's dust shadows are not compared, and the offset is "
            "in the stack's units, which a normalisation may have scaled.",
            5);
    }
    if (!test.remaining_dust.empty()) {
        const std::size_t count = test.remaining_dust.size();
        add(report, IlluminationFindingKind::remaining_dust, static_cast<double>(count), 0.0,
            (count == 1 ? std::string("1 of the flat's dust shadows remains")
                        : std::to_string(count) + " of the flat's dust shadows remain") +
                " in the image as a shadow: the dust moved since the flats were taken, or the "
                "flat is of another night.",
            0);
    }
    if (!test.bright_dust.empty()) {
        const std::size_t count = test.bright_dust.size();
        add(report, IlluminationFindingKind::remaining_dust, static_cast<double>(count), 0.0,
            (count == 1 ? std::string("1 of the flat's dust shadows shows")
                        : std::to_string(count) + " of the flat's dust shadows show") +
                " brighter than its surroundings in the image: over-corrected there, or the dust "
                "moved.",
            1);
    }
}

} // namespace

std::string detail::illumination_number(double value, int decimals) {
    if (!std::isfinite(value)) {
        return "-";
    }
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(decimals) << value;
    std::string text = stream.str();
    // No minus sign before a zero.
    if (text.find_first_not_of("-0.") == std::string::npos && text.front() == '-') {
        text.erase(0, 1);
    }
    return text;
}

IlluminationHeader read_illumination_header(const ImageMetadata& metadata) {
    IlluminationHeader header;
    std::string image_type;
    bool flat_history = false;
    const auto stack_by = [&header](std::string evidence, double frames) {
        if (!header.stack) {
            header.stack = true;
            header.stack_evidence = std::move(evidence);
        }
        if (header.frames == 0 && frames > 1.0 && frames < 1e9) {
            header.frames = static_cast<std::size_t>(std::llround(frames));
        }
    };
    for (const HeaderKeyword& keyword : metadata.keywords) {
        double count = 0.0;
        if (const auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
            count = static_cast<double>(*integer);
        } else if (const auto* real = std::get_if<double>(&keyword.value)) {
            count = *real;
        }
        if (keyword.name == "IMAGETYP") {
            if (const auto* text = std::get_if<std::string>(&keyword.value)) {
                image_type = *text;
            }
        } else if (keyword.name == "NCOMBINE" || keyword.name == "STACKCNT" ||
                   keyword.name == "NSTACK" || keyword.name == "SNAPSHOT") {
            // The counts of frames combined: NCOMBINE of IRAF imcombine (written by Integration,
            // Drizzle Integration and Seti Astro Suite Pro), STACKCNT of Siril, NSTACK of Seti
            // Astro Suite Pro, SNAPSHOT of the published FITS keywords of another implementation.
            if (count > 1.0) {
                stack_by(keyword.name + " = " + detail::illumination_number(count, 0), count);
            }
        } else if (keyword.name == "STACKED") {
            // Seti Astro Suite Pro.
            if (const auto* flag = std::get_if<bool>(&keyword.value); flag != nullptr && *flag) {
                stack_by("STACKED = T", 0.0);
            }
        } else if (keyword.name == "CALSTAT") {
            // The calibrations applied as letters (B, D, F), in the same published keyword list.
            if (const auto* text = std::get_if<std::string>(&keyword.value);
                text != nullptr && text->find_first_of("Ff") != std::string::npos) {
                header.flat_divided = true;
                header.flat_evidence = "CALSTAT '" + *text + "'";
            }
        } else if (keyword.name == "HISTORY") {
            const std::string& entry = keyword.comment;
            const std::string marker = "divided by master flat ";
            if (const auto at = entry.find(marker); at != std::string::npos) {
                flat_history = true;
                std::string rest = entry.substr(at + marker.size());
                if (const auto end = rest.find(" normalised"); end != std::string::npos) {
                    rest.erase(end);
                }
                header.flat_file = rest;
            }
            if (entry.find("subtracted master bias") != std::string::npos ||
                entry.find("subtracted master dark") != std::string::npos ||
                entry.find("subtracted from every frame") != std::string::npos) {
                header.offset_removed = true;
            }
            // This program's Integration and Drizzle Integration, and Join Fields (a mosaic).
            for (const char* producer :
                 {"Starbench integrate_frames", "Starbench drizzle_frames", "Join Fields: "}) {
                if (entry.rfind(producer, 0) == 0) {
                    stack_by("HISTORY '" + entry + "'", 0.0);
                    header.mosaic = header.mosaic || std::string_view(producer) == "Join Fields: ";
                }
            }
            if (entry.find("integrate_frames") != std::string::npos) {
                header.stack = true;
            }
            const std::string local = "local normalisation for ";
            if (entry.rfind(local, 0) == 0 && entry.find("the result") != std::string::npos) {
                if (const auto at = entry.find(", reference "); at != std::string::npos) {
                    header.local_normalisation = entry.substr(at + 12);
                }
            }
            // That the frames were divided by a flat: this program's calibration (above),
            // Siril's (core/preprocess.c) and Seti Astro Suite Pro's (stacking_suite.py).
            if (header.flat_evidence.empty() &&
                (flat_history || entry.rfind("Calibrated with a master flat", 0) == 0 ||
                 (entry.rfind("Calibrated:", 0) == 0 &&
                  entry.find("flat division") != std::string::npos))) {
                header.flat_divided = true;
                header.flat_evidence = "HISTORY '" + entry + "'";
            }
        }
    }
    const std::string type = lower(image_type);
    const bool flat_type =
        type.find("flat") != std::string::npos && type.find("dark") == std::string::npos;
    if (type.find("stack") != std::string::npos ||
        (type.find("master") != std::string::npos && type.find("light") != std::string::npos)) {
        // Seti Astro Suite Pro writes 'MASTER STACK'.
        stack_by("IMAGETYP '" + image_type + "'", 0.0);
    }
    // Masters of darks, biases and offsets count frames too, but are no stacks of lights.
    const bool calibration_type = type.find("dark") != std::string::npos ||
                                  type.find("bias") != std::string::npos ||
                                  type.find("offset") != std::string::npos;
    if (header.stack && header.stack_evidence.empty()) {
        header.stack_evidence = "the HISTORY of an integration";
    }
    if (flat_type) {
        header.situation = IlluminationSituation::flat;
        header.evidence = "IMAGETYP '" + image_type + "'";
    } else if (header.stack && !calibration_type) {
        header.situation = IlluminationSituation::stack;
        header.evidence = "a stack: " + header.stack_evidence;
        // As before stacks had a situation of their own: a light chosen for a stack keeps it.
        header.offset_removed = true;
    } else if (flat_history) {
        header.situation = IlluminationSituation::corrected;
        header.evidence = "HISTORY 'divided by master flat " + header.flat_file + "'";
        header.offset_removed = true;
    } else if (header.flat_divided) {
        // A single frame that another program calibrated (the HISTORY of Siril or of Seti Astro
        // Suite Pro) or that CALSTAT marks: divided by a flat that the header does not name.
        header.situation = IlluminationSituation::corrected;
        header.evidence = header.flat_evidence;
        header.offset_removed = true;
    } else if (!image_type.empty()) {
        header.evidence = "IMAGETYP '" + image_type + "'";
    }
    return header;
}

void detail::write_illumination_findings(IlluminationReport& report) {
    report.findings.clear();
    std::vector<std::string> sentences;
    if (!report.offset_known && report.situation == IlluminationSituation::light) {
        add(report, IlluminationFindingKind::offset_unknown, 0.0, 0.0,
            "The camera's offset is not known (no master bias or dark was given, and the header "
            "does not say one was subtracted), so the falloff is at least as large as given "
            "here: the offset makes it look smaller.");
    }
    if (report.situation == IlluminationSituation::flat) {
        double level = report.overall.level;
        if (std::abs(level) > 1.5) {
            level /= data_number_full_scale;
        }
        const std::size_t kind = level >= 0.9 ? 2 : level <= 0.1 ? 1 : 0;
        std::string text = "The flat's level is " + percent(level) + " % of the full scale";
        if (kind == 2) {
            text += ", close to saturation: its brightest parts may be clipped, which flattens "
                    "its falloff there.";
        } else if (kind == 1) {
            text += ", low: its noise adds to every light it corrects; a brighter flat or more "
                    "flat frames lower it.";
        } else {
            text += ".";
        }
        add(report, IlluminationFindingKind::flat_level, level, 0.0, text, kind);
        if (!report.offset_known) {
            add(report, IlluminationFindingKind::offset_unknown, 0.0, 0.0,
                "The header does not say that a bias or dark was subtracted from this flat: if "
                "its offset is still in it, the falloff is larger than measured, and dividing by "
                "it will leave the lights under-corrected.");
        }
    }
    const bool stack = report.situation == IlluminationSituation::stack;
    if (stack) {
        const IlluminationHeader& header = report.header;
        const std::string what =
            header.frames > 0 ? "This is a stack of " + std::to_string(header.frames) + " frames"
                              : std::string("This is a stack");
        if (header.flat_divided) {
            add(report, IlluminationFindingKind::stack, static_cast<double>(header.frames), 0.0,
                what + "; its header says they were divided by a flat (" + header.flat_evidence +
                    ").",
                1);
        } else {
            add(report, IlluminationFindingKind::stack, static_cast<double>(header.frames), 0.0,
                what + "; its header does not say whether they were divided by a flat, so what "
                       "follows describes the stack as it is and cannot tell flats that were "
                       "missing from a falloff that a flat left.",
                0);
        }
    }
    if (!report.judged) {
        std::string text = "The falloff cannot be judged from this image: " + report.problem + ".";
        if (report.reason == IlluminationProblem::centre_covered) {
            text += " A flat, or a frame of an emptier field taken with the same optics, shows "
                    "it.";
        }
        if (report.reason == IlluminationProblem::mosaic) {
            text += " The map and the tiles show how even its background is; each field's own "
                    "stack shows its falloff.";
        }
        add(report, IlluminationFindingKind::cannot_judge, 0.0, 0.0, text, 0);
    } else {
        falloff_findings(report);
    }
    if (stack && report.judged) {
        add(report, IlluminationFindingKind::stack, 0.0, 0.0,
            "A stack's zero point is not known from its header: a pedestal added in "
            "calibration, the normalisation of the frames or a rescaling of the result shifts "
            "it, which changes the falloff in per cent (a pedestal makes it look smaller) but "
            "not its shape or where it is centred.",
            2);
        add(report, IlluminationFindingKind::stack, 0.0, 0.0,
            "The ± figures come from how the cells scatter about the model and take them as "
            "independent; in a stack, rejection and normalisation shape that scatter more than "
            "noise does, so take them as lower limits.",
            3);
    }
    if (stack && !report.header.local_normalisation.empty()) {
        add(report, IlluminationFindingKind::stack, 0.0, 0.0,
            "Local normalisation matched the large-scale background of every frame to its "
            "reference (" +
                report.header.local_normalisation +
                "), so the falloff in the stack is that of the reference rather than the "
                "frames' own.",
            4);
    }
    if (report.situation == IlluminationSituation::corrected && report.header.stack) {
        add(report, IlluminationFindingKind::cannot_judge, 0.0, 0.0,
            "This is a stack: if its frames were aligned onto each other, the flat lay shifted "
            "under each by the dithering, which smears its dust shadows in the stack; the "
            "smooth falloff moves little, so its test holds, but dust shadows are not compared "
            "with the flat.",
            2);
    }
    dust_findings(report);
    excess_findings(report);
    correction_findings(report);
    if (report.situation == IlluminationSituation::light && report.judged) {
        const bool dust = !report.dust.empty();
        if (illumination_strength(report.overall.fit.falloff) != IlluminationStrength::even ||
            dust) {
            sentences.push_back("Flats correct the falloff and the dust shadows; without "
                                "flats, Gradient Removal with Divide can take out a smooth "
                                "falloff, but not dust shadows.");
        } else {
            sentences.push_back("The falloff alone hardly calls for flats; flats still correct "
                                "dust shadows too faint to see in one light, and the "
                                "differences between pixels.");
        }
    }
    std::vector<std::string> all;
    for (const IlluminationFinding& finding : report.findings) {
        all.push_back(finding.sentence);
    }
    all.insert(all.end(), sentences.begin(), sentences.end());
    report.verdict = join(all);
}

} // namespace starbench
