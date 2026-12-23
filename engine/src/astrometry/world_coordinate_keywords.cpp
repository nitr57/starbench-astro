// SPDX-License-Identifier: GPL-3.0-or-later

// Reading and writing an astrometric solution as FITS header keywords. The keywords and their
// defaults are those of Greisen & Calabretta (2002, A&A 395, 1061; Paper I), sections 2 and 6,
// and of Calabretta & Greisen (2002, A&A 395, 1077; Paper II), sections 2.4 and 3.1; the
// distortion keywords those of the SIP convention (Shupe et al. 2005, ASP Conf. Ser. 347, 491).
// Keywords travel with ImageMetadata, so a solution written here is saved in FITS records and in
// the FITSKeyword elements of XISF alike.

#include "frames/acquisition.h"
#include "io/header_text.h"
#include "text/number_text.h"

#include <starbench/world_coordinates.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace starbench {

namespace {

bool all_digits(std::string_view text) {
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

/// "<prefix><digits>" such as CTYPE1.
bool indexed(std::string_view name, std::string_view prefix) {
    return name.starts_with(prefix) && all_digits(name.substr(prefix.size()));
}

/// "<prefix><digits>_<digits>" such as CD1_2 or A_2_0 (with prefix "A_").
bool double_indexed(std::string_view name, std::string_view prefix) {
    if (!name.starts_with(prefix)) {
        return false;
    }
    const std::string_view rest = name.substr(prefix.size());
    const auto separator = rest.find('_');
    return separator != std::string_view::npos && all_digits(rest.substr(0, separator)) &&
           all_digits(rest.substr(separator + 1));
}

const HeaderKeyword* find(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (detail::to_upper_ascii(keyword.name) == name) {
            return &keyword;
        }
    }
    return nullptr;
}

std::optional<std::string> text_value(const ImageMetadata& metadata, std::string_view name) {
    const HeaderKeyword* keyword = find(metadata, name);
    if (keyword == nullptr) {
        return std::nullopt;
    }
    if (const auto* text = std::get_if<std::string>(&keyword->value)) {
        return detail::to_upper_ascii(detail::trim(*text));
    }
    return std::nullopt;
}

std::optional<double> number(const ImageMetadata& metadata, std::string_view name) {
    return detail::numeric_keyword(metadata, name);
}

/// Thrown inside read_world_coordinates for a header whose solution cannot be used.
struct Unusable {
    std::string problem;
};

double required(const ImageMetadata& metadata, const std::string& name) {
    if (find(metadata, name) == nullptr) {
        throw Unusable{name + " is missing"};
    }
    if (auto value = number(metadata, name)) {
        return *value;
    }
    throw Unusable{name + " is not a number"};
}

double optional_number(const ImageMetadata& metadata, const std::string& name, double fallback) {
    if (find(metadata, name) == nullptr) {
        return fallback;
    }
    if (auto value = number(metadata, name)) {
        return *value;
    }
    throw Unusable{name + " is not a number"};
}

SipPolynomial read_polynomial(const ImageMetadata& metadata, const std::string& prefix,
                              bool needed) {
    const std::string order_name = prefix + "_ORDER";
    if (find(metadata, order_name) == nullptr) {
        if (needed) {
            throw Unusable{"the SIP distortion has no " + order_name};
        }
        return {};
    }
    const double order = required(metadata, order_name);
    if (order != std::floor(order) || order < 0.0 || order > 9.0) {
        throw Unusable{order_name + " is not an order from 0 to 9"};
    }
    SipPolynomial polynomial(static_cast<int>(order));
    for (int p = 0; p <= polynomial.order(); ++p) {
        for (int q = 0; p + q <= polynomial.order(); ++q) {
            const std::string name = prefix + "_" + std::to_string(p) + "_" + std::to_string(q);
            polynomial.set_coefficient(p, q, optional_number(metadata, name, 0.0));
        }
    }
    return polynomial;
}

std::array<double, 4> read_matrix(const ImageMetadata& metadata) {
    const bool has_cd = std::any_of(
        metadata.keywords.begin(), metadata.keywords.end(), [](const HeaderKeyword& keyword) {
            return double_indexed(detail::to_upper_ascii(keyword.name), "CD");
        });
    if (has_cd) {
        // Paper I, section 2.1.2: elements of CD that are not given are 0.
        return {optional_number(metadata, "CD1_1", 0.0), optional_number(metadata, "CD1_2", 0.0),
                optional_number(metadata, "CD2_1", 0.0), optional_number(metadata, "CD2_2", 0.0)};
    }
    // CDELTi defaults to 1 and PC to the unit matrix (Paper I, sections 2.1.2 and 2.1.3).
    const double cdelt1 = optional_number(metadata, "CDELT1", 1.0);
    const double cdelt2 = optional_number(metadata, "CDELT2", 1.0);
    const bool has_pc = std::any_of(
        metadata.keywords.begin(), metadata.keywords.end(), [](const HeaderKeyword& keyword) {
            return double_indexed(detail::to_upper_ascii(keyword.name), "PC");
        });
    if (!has_pc && find(metadata, "CROTA2") != nullptr) {
        // The older rotation keyword, as Paper II, section 6.1, converts it.
        const double rho = required(metadata, "CROTA2") * std::numbers::pi / 180.0;
        return {cdelt1 * std::cos(rho), -cdelt2 * std::sin(rho), cdelt1 * std::sin(rho),
                cdelt2 * std::cos(rho)};
    }
    return {cdelt1 * optional_number(metadata, "PC1_1", 1.0),
            cdelt1 * optional_number(metadata, "PC1_2", 0.0),
            cdelt2 * optional_number(metadata, "PC2_1", 0.0),
            cdelt2 * optional_number(metadata, "PC2_2", 1.0)};
}

void check_reference_system(const ImageMetadata& metadata) {
    auto system = text_value(metadata, "RADESYS");
    if (!system) {
        system = text_value(metadata, "RADECSYS");
    }
    const std::optional<double> equinox = number(metadata, "EQUINOX");
    if (system) {
        if (*system == "ICRS") {
            return;
        }
        if (*system == "FK5" && (!equinox || *equinox == 2000.0)) {
            return;
        }
        throw Unusable{"the reference system " + *system +
                       (equinox ? " of equinox " + detail::shortest_real_text(*equinox) : "") +
                       " is not supported (only ICRS and FK5 J2000)"};
    }
    // Without RADESYS, Paper II (section 3.1) means FK4 for an equinox before 1984, else FK5.
    if (equinox && *equinox != 2000.0) {
        throw Unusable{"the equinox " + detail::shortest_real_text(*equinox) +
                       " is not supported (only ICRS and FK5 J2000)"};
    }
}

WorldCoordinates read_solution(const ImageMetadata& metadata) {
    const auto ctype1 = text_value(metadata, "CTYPE1");
    const auto ctype2 = text_value(metadata, "CTYPE2");
    if (!ctype1 || !ctype2) {
        throw Unusable{"CTYPE1 and CTYPE2 are missing"};
    }
    if (ctype1->starts_with("DEC-") || ctype1->starts_with("GLON") || ctype1->starts_with("ELON")) {
        throw Unusable{"the axes " + *ctype1 + ", " + *ctype2 +
                       " are not supported (only RA---TAN, DEC--TAN)"};
    }
    if (ctype1->size() < 8 || ctype2->size() < 8 || !ctype1->starts_with("RA--") ||
        !ctype2->starts_with("DEC-")) {
        throw Unusable{"the axes " + *ctype1 + ", " + *ctype2 +
                       " are not celestial coordinates in the form RA---TAN, DEC--TAN"};
    }
    const std::string projection = ctype1->substr(5, 3);
    if (projection != "TAN" || ctype2->substr(5, 3) != "TAN") {
        throw Unusable{"the projection " + projection + " is not supported (only TAN)"};
    }
    const std::string suffix1 = ctype1->substr(8);
    const std::string suffix2 = ctype2->substr(8);
    const bool sip = suffix1 == "-SIP" || suffix2 == "-SIP";
    for (const std::string& suffix : {suffix1, suffix2}) {
        if (!suffix.empty() && suffix != "-SIP") {
            throw Unusable{"the distortion " + suffix.substr(1) + " is not supported (only SIP)"};
        }
    }
    for (const char* unit : {"CUNIT1", "CUNIT2"}) {
        if (const auto text = text_value(metadata, unit); text && *text != "DEG") {
            throw Unusable{std::string(unit) + " is " + *text + ", not deg"};
        }
    }
    check_reference_system(metadata);
    WorldCoordinates solution;
    solution.reference = {required(metadata, "CRVAL1"), required(metadata, "CRVAL2")};
    // Without LONPOLE, Paper II (section 2.2) means 0 for a reference point at the north pole, else
    // 180. At the pole, 0 with the right ascension CRVAL1 is 180 with CRVAL1 + 180.
    const bool at_pole = solution.reference.dec == 90.0;
    const double lonpole = number(metadata, "LONPOLE").value_or(at_pole ? 0.0 : 180.0);
    if (at_pole && lonpole == 0.0) {
        solution.reference.ra += solution.reference.ra < 180.0 ? 180.0 : -180.0;
    } else if (lonpole != 180.0) {
        throw Unusable{"LONPOLE " + detail::shortest_real_text(lonpole) +
                       " is not supported (only 180)"};
    }
    solution.reference_pixel = {required(metadata, "CRPIX1") - 0.5,
                                required(metadata, "CRPIX2") - 0.5};
    solution.matrix = read_matrix(metadata);
    if (sip) {
        solution.distortion.a = read_polynomial(metadata, "A", true);
        solution.distortion.b = read_polynomial(metadata, "B", true);
        solution.distortion.ap = read_polynomial(metadata, "AP", false);
        solution.distortion.bp = read_polynomial(metadata, "BP", false);
    }
    if (!solution.valid()) {
        throw Unusable{"the solution is degenerate (a value is not finite, the declination is "
                       "beyond 90 degrees or the matrix cannot be inverted)"};
    }
    return solution;
}

/// The distortion terms of the header that read_solution leaves out, as WorldCoordinatesReading
/// ::note says them; sip is whether the solution took the SIP terms.
std::string distortion_note(const ImageMetadata& metadata, bool sip) {
    // PV1_1 to PV1_4 alone can restate the reference point and the poles. Any other PVi_j has no
    // meaning for TAN: they are then the coefficients of a polynomial, all of them.
    const bool polynomial = std::any_of(
        metadata.keywords.begin(), metadata.keywords.end(), [](const HeaderKeyword& keyword) {
            const std::string name = detail::to_upper_ascii(keyword.name);
            return double_indexed(name, "PV") && name != "PV1_0" && name != "PV1_1" &&
                   name != "PV1_2" && name != "PV1_3" && name != "PV1_4";
        });
    // A polynomial of zeros alone would put every pixel at one point: the terms are only filled in.
    const bool zeros = std::none_of(
        metadata.keywords.begin(), metadata.keywords.end(), [&](const HeaderKeyword& keyword) {
            const std::string name = detail::to_upper_ascii(keyword.name);
            return double_indexed(name, "PV") && number(metadata, name).value_or(0.0) != 0.0;
        });
    std::vector<std::string> terms;
    for (const HeaderKeyword& keyword : metadata.keywords) {
        const std::string name = detail::to_upper_ascii(keyword.name);
        const bool pv = polynomial && !zeros && double_indexed(name, "PV");
        const bool sip_term = !sip && (double_indexed(name, "A_") || double_indexed(name, "B_"));
        if (!pv && !sip_term) {
            continue;
        }
        // The polynomial that changes nothing has the linear term 1 and all others 0.
        const double unchanged = name == "PV1_1" || name == "PV2_1" ? 1.0 : 0.0;
        if (const auto value = number(metadata, name); value && *value != unchanged) {
            terms.push_back(name);
        }
    }
    if (terms.empty()) {
        return {};
    }
    constexpr std::size_t named = 3;
    std::string text = "distortion terms of the header that CTYPE does not announce are not read (";
    for (std::size_t i = 0; i < std::min(terms.size(), named); ++i) {
        text += (i == 0 ? "" : ", ") + terms[i];
    }
    if (terms.size() > named) {
        text += " and " + std::to_string(terms.size() - named) + " more";
    }
    return text + ")";
}

void append_number(ImageMetadata& metadata, std::string name, double value, std::string comment) {
    metadata.keywords.push_back({std::move(name), value, std::move(comment)});
}

void append_polynomial(ImageMetadata& metadata, const std::string& prefix,
                       const SipPolynomial& polynomial, const std::string& what) {
    metadata.keywords.push_back(
        {prefix + "_ORDER", std::int64_t{polynomial.order()}, "SIP polynomial order, " + what});
    for (int p = 0; p <= polynomial.order(); ++p) {
        for (int q = 0; p + q <= polynomial.order(); ++q) {
            if (const double c = polynomial.coefficient(p, q); c != 0.0) {
                append_number(metadata, prefix + "_" + std::to_string(p) + "_" + std::to_string(q),
                              c, "");
            }
        }
    }
}

} // namespace

bool is_world_coordinate_keyword(std::string_view name) {
    const std::string upper = detail::to_upper_ascii(name);
    const std::string_view n = upper;
    for (const std::string_view exact :
         {"WCSAXES", "WCSNAME", "LONPOLE", "LATPOLE", "RADESYS", "RADECSYS", "A_ORDER", "B_ORDER",
          "AP_ORDER", "BP_ORDER", "A_DMAX", "B_DMAX"}) {
        if (n == exact) {
            return true;
        }
    }
    for (const std::string_view prefix : {"CTYPE", "CUNIT", "CRVAL", "CRPIX", "CDELT", "CROTA"}) {
        if (indexed(n, prefix)) {
            return true;
        }
    }
    for (const std::string_view prefix : {"CD", "PC", "PV", "PS", "A_", "B_", "AP_", "BP_"}) {
        if (double_indexed(n, prefix)) {
            return true;
        }
    }
    return false;
}

void remove_world_coordinates(ImageMetadata& metadata) {
    std::erase_if(metadata.keywords, [](const HeaderKeyword& keyword) {
        return is_world_coordinate_keyword(keyword.name);
    });
}

bool reverse_world_coordinate_rows(ImageMetadata& metadata, std::size_t height) {
    const WorldCoordinatesReading reading = read_world_coordinates(metadata);
    if (reading.solution) {
        write_world_coordinates(metadata, with_rows_reversed(*reading.solution, height));
        return true;
    }
    const std::size_t before = metadata.keywords.size();
    remove_world_coordinates(metadata);
    return metadata.keywords.size() != before;
}

WorldCoordinatesReading read_world_coordinates(const ImageMetadata& metadata) {
    WorldCoordinatesReading reading;
    const bool any = std::any_of(
        metadata.keywords.begin(), metadata.keywords.end(),
        [](const HeaderKeyword& keyword) { return is_world_coordinate_keyword(keyword.name); });
    if (!any) {
        return reading;
    }
    try {
        reading.solution = read_solution(metadata);
        const bool sip = text_value(metadata, "CTYPE1").value_or("").ends_with("-SIP") ||
                         text_value(metadata, "CTYPE2").value_or("").ends_with("-SIP");
        reading.note = distortion_note(metadata, sip);
    } catch (const Unusable& unusable) {
        reading.problem = unusable.problem;
    }
    return reading;
}

void write_world_coordinates(ImageMetadata& metadata, const WorldCoordinates& solution) {
    if (!solution.valid()) {
        throw std::invalid_argument("the astrometric solution is not valid");
    }
    remove_world_coordinates(metadata);
    const bool sip = !solution.distortion.empty();
    metadata.keywords.push_back({"WCSAXES", std::int64_t{2}, "number of world coordinate axes"});
    metadata.keywords.push_back({"CTYPE1", std::string(sip ? "RA---TAN-SIP" : "RA---TAN"),
                                 "right ascension, gnomonic projection"});
    metadata.keywords.push_back({"CTYPE2", std::string(sip ? "DEC--TAN-SIP" : "DEC--TAN"),
                                 "declination, gnomonic projection"});
    metadata.keywords.push_back({"CUNIT1", std::string("deg"), ""});
    metadata.keywords.push_back({"CUNIT2", std::string("deg"), ""});
    append_number(metadata, "CRVAL1", solution.reference.ra, "right ascension of CRPIX, degrees");
    append_number(metadata, "CRVAL2", solution.reference.dec, "declination of CRPIX, degrees");
    append_number(metadata, "CRPIX1", solution.reference_pixel.x + 0.5,
                  "reference pixel, first pixel 1, top row first");
    append_number(metadata, "CRPIX2", solution.reference_pixel.y + 0.5,
                  "reference pixel, first pixel 1, top row first");
    append_number(metadata, "CD1_1", solution.matrix[0], "degrees per pixel");
    append_number(metadata, "CD1_2", solution.matrix[1], "degrees per pixel");
    append_number(metadata, "CD2_1", solution.matrix[2], "degrees per pixel");
    append_number(metadata, "CD2_2", solution.matrix[3], "degrees per pixel");
    metadata.keywords.push_back({"RADESYS", std::string("ICRS"), ""});
    append_number(metadata, "LONPOLE", 180.0, "");
    if (sip) {
        // An empty A or B is written as order 0, as the convention needs both.
        append_polynomial(metadata, "A", solution.distortion.a, "first axis");
        append_polynomial(metadata, "B", solution.distortion.b, "second axis");
        if (!solution.distortion.ap.empty() || !solution.distortion.bp.empty()) {
            append_polynomial(metadata, "AP", solution.distortion.ap, "inverse, first axis");
            append_polynomial(metadata, "BP", solution.distortion.bp, "inverse, second axis");
        }
    }
}

} // namespace starbench
