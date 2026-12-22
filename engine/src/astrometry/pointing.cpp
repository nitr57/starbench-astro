// SPDX-License-Identifier: GPL-3.0-or-later

// The approximate pointing of an image from its acquisition keywords, and the epoch of the
// observation. The keywords are those that acquisition programs commonly write: RA and DEC (in
// degrees), OBJCTRA and OBJCTDEC (sexagesimal text), FOCALLEN (millimetres), XPIXSZ (micrometres
// after binning, as the SBIG FITS extension SBFITSEXT 1.0 defines it) and XBINNING, DATE-OBS
// (ISO 8601, FITS Standard 4.0, section 9.1.1) and MJD-OBS; besides them PIXSIZE1 and YPIXSZ for
// the pixel size, PIXSCALE or SCALE for the scale in arcseconds per pixel, and the reference
// point CRVAL1/CRVAL2 of a celestial solution (CTYPE1 RA--, CTYPE2 DEC-; FITS Standard 4.0,
// section 8) when there is no other position. XISF files carry the same keywords as FITSKeyword
// elements.
//
// The Julian day number of a Gregorian date is the integer formula of Fliegel and Van Flandern
// (Communications of the ACM 11, 657, 1968); a Julian year is 2000.0 + (JD - 2451545.0) / 365.25
// (IAU 1976 system of astronomical constants), the scale in which Gaia gives its reference epoch.

#include "frames/acquisition.h"
#include "io/header_text.h"
#include "text/number_text.h"

#include <starbench/world_coordinates.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace starbench {

namespace {

const HeaderKeyword* find(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (detail::to_upper_ascii(keyword.name) == name) {
            return &keyword;
        }
    }
    return nullptr;
}

/// An angle from a keyword: a number as it is (degrees), or text that is sexagesimal (in the
/// unit given by the factor: 15 for hours) or a plain number of degrees.
std::optional<double> angle_keyword(const ImageMetadata& metadata, std::string_view name,
                                    double sexagesimal_factor) {
    const HeaderKeyword* keyword = find(metadata, name);
    if (keyword == nullptr) {
        return std::nullopt;
    }
    if (const auto* real = std::get_if<double>(&keyword->value)) {
        return std::isfinite(*real) ? std::optional(*real) : std::nullopt;
    }
    if (const auto* integer = std::get_if<std::int64_t>(&keyword->value)) {
        return static_cast<double>(*integer);
    }
    if (const auto* text = std::get_if<std::string>(&keyword->value)) {
        const std::string_view trimmed = detail::trim(*text);
        if (const auto plain = detail::parse_real(trimmed)) {
            return plain;
        }
        if (const auto value = parse_sexagesimal(trimmed)) {
            return *value * sexagesimal_factor;
        }
    }
    return std::nullopt;
}

std::optional<SkyPosition> position(std::optional<double> ra, std::optional<double> dec) {
    if (!ra || !dec || !(*ra >= 0.0 && *ra <= 360.0) || !(*dec >= -90.0 && *dec <= 90.0)) {
        return std::nullopt;
    }
    return SkyPosition{*ra >= 360.0 ? 0.0 : *ra, *dec};
}

std::optional<int> digits(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    int value = 0;
    for (const char c : text) {
        if (!detail::is_digit(c)) {
            return std::nullopt;
        }
        value = value * 10 + (c - '0');
    }
    return value;
}

std::int64_t julian_day_number(std::int64_t year, std::int64_t month, std::int64_t day) {
    const std::int64_t a = (month - 14) / 12;
    return (1461 * (year + 4800 + a)) / 4 + (367 * (month - 2 - 12 * a)) / 12 -
           (3 * ((year + 4900 + a) / 100)) / 4 + day - 32075;
}

double julian_year(double julian_date) { return 2000.0 + (julian_date - 2451545.0) / 365.25; }

} // namespace

std::optional<double> parse_sexagesimal(std::string_view text) {
    text = detail::trim(text);
    double sign = 1.0;
    if (!text.empty() && (text.front() == '-' || text.front() == '+')) {
        sign = text.front() == '-' ? -1.0 : 1.0;
        text.remove_prefix(1);
    }
    // Fields separated by spaces, colons or the unit letters h, m, s, d.
    std::vector<std::string_view> fields;
    std::size_t start = 0;
    const auto separator = [](char c) {
        return c == ' ' || c == ':' || c == 'h' || c == 'm' || c == 's' || c == 'd' || c == 'H' ||
               c == 'M' || c == 'S' || c == 'D';
    };
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || separator(text[i])) {
            if (i > start) {
                fields.push_back(text.substr(start, i - start));
            }
            start = i + 1;
        }
    }
    if (fields.empty() || fields.size() > 3) {
        return std::nullopt;
    }
    double value = 0.0;
    double unit = 1.0;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const auto field = detail::parse_real(fields[i]);
        if (!field || *field < 0.0 || fields[i].front() == '-' || fields[i].front() == '+') {
            return std::nullopt;
        }
        if (i > 0 && *field >= 60.0) {
            return std::nullopt;
        }
        // Only the last field may have a fraction.
        if (i + 1 < fields.size() && *field != std::floor(*field)) {
            return std::nullopt;
        }
        value += *field / unit;
        unit *= 60.0;
    }
    return sign * value;
}

std::optional<double> julian_year_of_date(std::string_view text) {
    text = detail::trim(text);
    if (text.size() < 10 || text[4] != '-' || text[7] != '-') {
        return std::nullopt;
    }
    const auto year = digits(text.substr(0, 4));
    const auto month = digits(text.substr(5, 2));
    const auto day = digits(text.substr(8, 2));
    if (!year || !month || !day) {
        return std::nullopt;
    }
    const std::chrono::year_month_day date{std::chrono::year{*year},
                                           std::chrono::month{static_cast<unsigned>(*month)},
                                           std::chrono::day{static_cast<unsigned>(*day)}};
    if (!date.ok()) {
        return std::nullopt;
    }
    double seconds_of_day = 0.0;
    if (text.size() > 10) {
        const std::string_view time = text.substr(10);
        if (time.size() < 9 || time[0] != 'T' || time[3] != ':' || time[6] != ':') {
            return std::nullopt;
        }
        const auto hours = digits(time.substr(1, 2));
        const auto minutes = digits(time.substr(4, 2));
        const auto seconds = detail::parse_real(time.substr(7));
        if (!hours || !minutes || !seconds || *hours > 23 || *minutes > 59 || *seconds < 0.0 ||
            *seconds >= 61.0 || time[7] == '+' || time[7] == '-') {
            return std::nullopt;
        }
        seconds_of_day = *hours * 3600.0 + *minutes * 60.0 + *seconds;
    }
    const std::int64_t day_number = julian_day_number(*year, *month, *day);
    // The day number belongs to noon; the date starts half a day earlier.
    const double julian_date = static_cast<double>(day_number) - 0.5 + seconds_of_day / 86400.0;
    return julian_year(julian_date);
}

std::optional<double> observation_epoch(const ImageMetadata& metadata) {
    if (const HeaderKeyword* keyword = find(metadata, "DATE-OBS")) {
        if (const auto* text = std::get_if<std::string>(&keyword->value)) {
            if (auto epoch = julian_year_of_date(*text)) {
                return epoch;
            }
        }
    }
    if (const auto mjd = detail::numeric_keyword(metadata, "MJD-OBS")) {
        return julian_year(*mjd + 2400000.5);
    }
    return std::nullopt;
}

ApproximatePointing approximate_pointing(const ImageMetadata& metadata) {
    ApproximatePointing pointing;
    if (auto centre =
            position(angle_keyword(metadata, "RA", 15.0), angle_keyword(metadata, "DEC", 1.0))) {
        pointing.centre = centre;
        pointing.centre_keywords = "RA/DEC";
    } else {
        // OBJCTRA and OBJCTDEC are always sexagesimal: hours and degrees.
        const auto sexagesimal = [&](std::string_view name) -> std::optional<double> {
            const HeaderKeyword* keyword = find(metadata, name);
            const auto* text =
                keyword == nullptr ? nullptr : std::get_if<std::string>(&keyword->value);
            return text == nullptr ? std::nullopt : parse_sexagesimal(*text);
        };
        const auto hours = sexagesimal("OBJCTRA");
        if (auto object = position(hours ? std::optional(*hours * 15.0) : std::nullopt,
                                   sexagesimal("OBJCTDEC"))) {
            pointing.centre = object;
            pointing.centre_keywords = "OBJCTRA/OBJCTDEC";
        }
    }
    if (!pointing.centre) {
        // The reference point of a solution whose other keywords cannot be used (or a header
        // that has only these): near the centre for the images of a camera.
        const auto axis = [&](std::string_view name) {
            const HeaderKeyword* keyword = find(metadata, name);
            const auto* text =
                keyword == nullptr ? nullptr : std::get_if<std::string>(&keyword->value);
            return text == nullptr ? std::string() : detail::to_upper_ascii(*text);
        };
        if (axis("CTYPE1").starts_with("RA--") && axis("CTYPE2").starts_with("DEC-")) {
            if (auto reference = position(detail::numeric_keyword(metadata, "CRVAL1"),
                                          detail::numeric_keyword(metadata, "CRVAL2"))) {
                pointing.centre = reference;
                pointing.centre_keywords = "CRVAL1/CRVAL2";
            }
        }
    }
    const auto positive = [](std::optional<double> value) {
        return value && *value > 0.0 ? value : std::nullopt;
    };
    pointing.focal_length = positive(detail::numeric_keyword(metadata, "FOCALLEN"));
    for (const std::string_view name : {"XPIXSZ", "PIXSIZE1", "YPIXSZ", "PIXSIZE2"}) {
        if (const auto size = positive(detail::numeric_keyword(metadata, name))) {
            pointing.pixel_size = size;
            pointing.pixel_size_keyword = std::string(name);
            break;
        }
    }
    if (const auto binning = positive(detail::numeric_keyword(metadata, "XBINNING"))) {
        pointing.binning = *binning;
        pointing.binning_keyword = "XBINNING";
    }
    // No camera has a scale outside this range, which is also the plate solver's.
    const auto possible = [](double scale) { return scale >= 0.01 && scale <= 3600.0; };
    if (pointing.focal_length && pointing.pixel_size) {
        // 206.265 = 206264.8 arcseconds per radian times 1e-3 (micrometres over millimetres).
        const double scale = 206.264806247 * *pointing.pixel_size / *pointing.focal_length;
        if (possible(scale)) {
            pointing.pixel_scale = scale;
            pointing.scale_keywords = "FOCALLEN/" + pointing.pixel_size_keyword;
        }
    }
    if (!pointing.pixel_scale) {
        // The scale itself, in arcseconds per pixel, as some programs write it.
        for (const std::string_view name : {"PIXSCALE", "SCALE"}) {
            const auto scale = detail::numeric_keyword(metadata, name);
            if (scale && possible(*scale)) {
                pointing.pixel_scale = scale;
                pointing.scale_keywords = std::string(name);
                break;
            }
        }
    }
    pointing.epoch = observation_epoch(metadata);
    return pointing;
}

} // namespace starbench
