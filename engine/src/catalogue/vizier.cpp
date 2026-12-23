// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogue/vizier.h"

#include "catalogue/gaia_archive.h"
#include "catalogue/healpix.h"
#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <optional>
#include <system_error>

namespace starbench::detail {

namespace {

/// How far a source may lie outside the tile of its source_id, in degrees: the margin the
/// catalogue gives a cone for the same reason (star_catalogue.cpp).
constexpr double source_id_margin = 2.0 / 60.0;

/// The columns of a request for sources, in the order of -out.
constexpr std::array<std::string_view, 10> source_columns{
    "Source", "RA_ICRS", "DE_ICRS", "Plx", "pmRA", "pmDE", "Gmag", "BPmag", "RPmag", "XPsamp"};
/// Their units as VizieR writes them; empty where there is none.
constexpr std::array<std::string_view, 10> source_units{"",       "deg", "deg", "mas", "mas/yr",
                                                        "mas/yr", "mag", "mag", "mag", ""};

/// A number with a fixed number of decimals, whatever the locale.
std::string fixed_text(double value, int decimals) {
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value,
                                            std::chars_format::fixed, decimals);
    if (error != std::errc()) {
        throw std::invalid_argument("a number cannot be written for VizieR");
    }
    return std::string(buffer.data(), end);
}

/// A centre as -c takes it in decimal degrees: a point in the right ascension (without one it
/// would be read as hours), a sign before the declination.
std::string centre_text(const SkyPosition& centre) {
    const std::string dec = fixed_text(centre.dec, 6);
    return fixed_text(centre.ra, 6) + " " + (dec.starts_with('-') ? dec : "+" + dec);
}

/// The value of the magnitude limit as the request writes it.
std::string limit_text(double limit) { return fixed_text(limit, 6); }

std::string form(const std::vector<std::pair<std::string_view, std::string>>& fields) {
    std::string body;
    for (const auto& [name, value] : fields) {
        body += (body.empty() ? "" : "&") + std::string(name) + "=" + form_encode(value);
    }
    return body;
}

bool compressed(std::string_view body) {
    return body.size() >= 2 && static_cast<unsigned char>(body[0]) == 0x1f &&
           static_cast<unsigned char>(body[1]) == 0x8b;
}

bool blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

std::string_view strip(std::string_view text) {
    while (!text.empty() && blank(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && blank(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

std::vector<std::string_view> split_tabs(std::string_view line) {
    std::vector<std::string_view> fields;
    std::size_t start = 0;
    for (;;) {
        const std::size_t end = line.find('\t', start);
        fields.push_back(line.substr(start, end == std::string_view::npos ? end : end - start));
        if (end == std::string_view::npos) {
            return fields;
        }
        start = end + 1;
    }
}

[[noreturn]] void malformed(std::string_view what, std::string_view detail) {
    throw CatalogueError("VizieR's answer to the request for " + std::string(what) +
                         " is malformed: " + std::string(detail));
}

/// The index of each column the reader needs, after checking the names and units.
template <std::size_t N>
std::array<std::size_t, N>
column_indices(const AsuTable& table, const std::array<std::string_view, N>& names,
               const std::array<std::string_view, N>& units, std::string_view what) {
    std::array<std::size_t, N> indices{};
    for (std::size_t c = 0; c < N; ++c) {
        const auto found = std::find(table.columns.begin(), table.columns.end(), names[c]);
        if (found == table.columns.end()) {
            malformed(what, "the column " + std::string(names[c]) + " is missing");
        }
        indices[c] = static_cast<std::size_t>(found - table.columns.begin());
        const std::string& unit = table.units[indices[c]];
        if (!units[c].empty() && unit != units[c]) {
            malformed(what, "the column " + std::string(names[c]) + " is in '" + unit +
                                "' instead of '" + std::string(units[c]) + "'");
        }
    }
    return indices;
}

/// A real value; NaN for an empty one (a null).
double real_or_null(std::string_view text, std::string_view what, std::string_view column) {
    if (text.empty()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const auto value = parse_real(text);
    if (!value) {
        malformed(what, "the value '" + std::string(text) + "' of " + std::string(column) +
                            " is not a number");
    }
    return *value;
}

} // namespace

std::string vizier_url(std::string_view host) {
    return "https://" + std::string(host) + "/viz-bin/asu-tsv";
}

HttpRequest vizier_tile_request(std::string_view host, std::int64_t tile, double limit,
                                std::size_t rows) {
    const int order = catalogue_tile_order;
    return vizier_part_request(
        host, tile, {first_source_id(order, tile), last_source_id(order, tile)}, limit, rows);
}

HttpRequest vizier_part_request(std::string_view host, std::int64_t tile, const SourceRange& part,
                                double limit, std::size_t rows) {
    const int order = catalogue_tile_order;
    std::string out;
    for (const std::string_view column : source_columns) {
        out += (out.empty() ? "" : ",") + std::string(column);
    }
    HttpRequest request;
    request.url = vizier_url(host);
    request.body = form({
        {"-source", std::string(vizier_source_table)},
        {"-out", out},
        {"-c", centre_text(healpix_centre(order, tile))},
        {"-c.rd", fixed_text(healpix_radius(order, tile) + source_id_margin, 6)},
        {"Source", integer_text(part.first) + ".." + integer_text(part.last)},
        {"Gmag", "<=" + limit_text(limit)},
        {"-sort", "Gmag"},
        {"-out.max", std::to_string(rows)},
    });
    return request;
}

HttpRequest vizier_spectrum_request(std::string_view host, std::int64_t source_id) {
    HttpRequest request;
    request.url = vizier_url(host);
    request.body = form({
        {"-source", std::string(vizier_spectrum_table)},
        {"-out", "Source,lambda,Flux,e_Flux"},
        {"Source", integer_text(source_id)},
        // One row per sample; a row more than a source has shows a constraint that was not
        // applied.
        {"-out.max", std::to_string(SampledSpectrum::samples + 1)},
    });
    return request;
}

AsuTable parse_asu_tsv(const HttpResponse& response, std::string_view what) {
    if (response.status != 200) {
        const std::string text = "VizieR answered the request for " + std::string(what) +
                                 " with HTTP status " + std::to_string(response.status);
        const int status = response.status;
        if (status == 404 || status == 408 || status == 429 || status >= 500) {
            throw CatalogueServiceError(text);
        }
        throw CatalogueError(text);
    }
    if (compressed(response.body)) {
        throw CatalogueError("VizieR's answer to the request for " + std::string(what) +
                             " is compressed, which the transport should have undone");
    }
    // An error first: the answer may then have another form (lines before the description, or no
    // table). The message is its first line; a fault of the service itself (any of its lines
    // says that something cannot be reached or connected to) may pass.
    std::string error;
    bool service_fault = false;
    constexpr std::string_view error_start = "\n#INFO\tError=";
    const std::string text = "\n" + response.body;
    for (auto at = text.find(error_start); at != std::string::npos;
         at = text.find(error_start, at + 1)) {
        const std::size_t start = at + error_start.size();
        const std::string_view part =
            strip(std::string_view(text).substr(start, text.find('\n', start) - start));
        if (error.empty()) {
            error = part;
        }
        service_fault = service_fault || part.find("reachable") != std::string_view::npos ||
                        part.find("connect") != std::string_view::npos;
    }
    if (service_fault) {
        throw CatalogueServiceError("VizieR could not answer the request for " + std::string(what) +
                                    ": " + error);
    }
    if (!error.empty()) {
        throw CatalogueError("VizieR refused the request for " + std::string(what) + ": " + error);
    }
    AsuTable table;
    enum class State { before, units, dashes, rows, after } state = State::before;
    bool described = false;
    std::string_view body = response.body;
    while (!body.empty()) {
        const std::size_t end = std::min(body.find('\n'), body.size());
        std::string_view line = body.substr(0, end);
        body.remove_prefix(std::min(end + 1, body.size()));
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line.starts_with('#')) {
            if (state == State::rows || state == State::after) {
                malformed(what, "it holds more than one table");
            }
            described = true;
            continue;
        }
        const std::vector<std::string_view> fields = split_tabs(line);
        if (state == State::units) {
            // The line under the names, blank where no column has a unit.
            for (std::size_t i = 0; i < table.columns.size(); ++i) {
                table.units.emplace_back(i < fields.size() ? strip(fields[i]) : std::string_view());
            }
            state = State::dashes;
            continue;
        }
        if (strip(line).empty()) {
            // Lines between the description and the table (VizieR writes one of a tab for a
            // table without rows), and after the rows.
            if (state == State::rows) {
                state = State::after;
            }
            continue;
        }
        if (state == State::after) {
            malformed(what, "it holds more than one table");
        }
        switch (state) {
        case State::before:
            for (const std::string_view field : fields) {
                table.columns.emplace_back(strip(field));
            }
            state = State::units;
            break;
        case State::units:
            break;
        case State::dashes:
            if (fields.size() != table.columns.size() ||
                !std::all_of(line.begin(), line.end(),
                             [](char c) { return c == '-' || c == '\t'; })) {
                malformed(what, "the line under the column names is not one of dashes");
            }
            state = State::rows;
            break;
        case State::rows: {
            if (fields.size() != table.columns.size()) {
                malformed(what, "row " + std::to_string(table.rows.size() + 1) + " has " +
                                    std::to_string(fields.size()) + " values instead of " +
                                    std::to_string(table.columns.size()));
            }
            std::vector<std::string> row;
            row.reserve(fields.size());
            for (const std::string_view field : fields) {
                row.emplace_back(strip(field));
            }
            table.rows.push_back(std::move(row));
            break;
        }
        case State::after:
            break;
        }
    }
    if (!described) {
        // Its beginning, printable, to say what came instead.
        std::string start;
        for (const char c : response.body.substr(0, 60)) {
            start += c >= ' ' && c <= '~' ? c : ' ';
        }
        malformed(what, "it is not an answer of VizieR's ASU interface (it begins '" +
                            std::string(strip(start)) + "')");
    }
    if (state == State::units || state == State::dashes) {
        malformed(what, "it ends before its rows");
    }
    return table;
}

std::vector<CatalogueSource> parse_vizier_tile_response(const HttpResponse& response,
                                                        std::int64_t tile, double limit) {
    constexpr std::string_view what = "sources";
    const AsuTable table = parse_asu_tsv(response, what);
    std::vector<CatalogueSource> sources;
    if (table.columns.empty()) {
        return sources;
    }
    const auto index = column_indices(table, source_columns, source_units, what);
    const std::int64_t first = first_source_id(catalogue_tile_order, tile);
    const std::int64_t last = last_source_id(catalogue_tile_order, tile);
    const double sent_limit = parse_real(limit_text(limit)).value_or(limit);
    double previous = -std::numeric_limits<double>::infinity();
    for (const std::vector<std::string>& row : table.rows) {
        const auto field = [&](std::size_t c) -> const std::string& { return row[index[c]]; };
        const auto id = parse_integer(field(0));
        if (!id || *id < 0) {
            malformed(what, "the Source '" + field(0) + "' is not valid");
        }
        const std::string name = integer_text(*id);
        if (*id < first || *id > last) {
            malformed(what, "the source " + name + " is not in the requested sky tile");
        }
        CatalogueSource source;
        source.source_id = *id;
        const double ra = real_or_null(field(1), what, source_columns[1]);
        const double dec = real_or_null(field(2), what, source_columns[2]);
        if (!(ra >= 0.0 && ra <= 360.0) || !(dec >= -90.0 && dec <= 90.0)) {
            malformed(what, "the position of source " + name + " is not valid");
        }
        source.position = {ra >= 360.0 ? 0.0 : ra, dec};
        source.parallax = static_cast<float>(real_or_null(field(3), what, source_columns[3]));
        source.pm_ra = static_cast<float>(real_or_null(field(4), what, source_columns[4]));
        source.pm_dec = static_cast<float>(real_or_null(field(5), what, source_columns[5]));
        const double g = real_or_null(field(6), what, source_columns[6]);
        source.g = static_cast<float>(g);
        source.bp = static_cast<float>(real_or_null(field(7), what, source_columns[7]));
        source.rp = static_cast<float>(real_or_null(field(8), what, source_columns[8]));
        if (!(g <= sent_limit)) {
            malformed(what, "the source " + name + " has no G or one beyond the requested limit");
        }
        if (g < previous) {
            malformed(what, "its rows are not ordered by G");
        }
        previous = g;
        const std::string& flag = field(9);
        if (flag == "1") {
            source.has_spectrum = true;
        } else if (!flag.empty() && flag != "0") {
            malformed(what, "the value '" + flag + "' of XPsamp is not 0 or 1");
        }
        // As the archive's query: G up to the limit.
        if (static_cast<double>(source.g) <= limit) {
            sources.push_back(source);
        }
    }
    return sources;
}

std::map<std::int64_t, SampledSpectrum>
parse_vizier_spectrum_response(const HttpResponse& response) {
    constexpr std::string_view what = "spectra";
    const AsuTable table = parse_asu_tsv(response, what);
    std::map<std::int64_t, SampledSpectrum> spectra;
    if (table.columns.empty()) {
        return spectra;
    }
    constexpr std::array<std::string_view, 4> names{"Source", "lambda", "Flux", "e_Flux"};
    constexpr std::array<std::string_view, 4> units{"", "", "W/m2/nm", "W/m2/nm"};
    const auto index = column_indices(table, names, units, what);
    const std::string& wavelength_unit = table.units[index[1]];
    if (!wavelength_unit.empty() && wavelength_unit != "nm") {
        malformed(what, "the column lambda is in '" + wavelength_unit + "' instead of nm");
    }
    std::map<std::int64_t, std::array<bool, SampledSpectrum::samples>> seen;
    for (const std::vector<std::string>& row : table.rows) {
        const auto id = parse_integer(row[index[0]]);
        if (!id || *id < 0) {
            malformed(what, "the Source '" + row[index[0]] + "' is not valid");
        }
        const auto lambda = parse_real(row[index[1]]);
        const double step = lambda ? (*lambda - SampledSpectrum::first_wavelength) /
                                         SampledSpectrum::wavelength_step
                                   : -1.0;
        if (!lambda || step < 0.0 || step != std::round(step) ||
            step >= static_cast<double>(SampledSpectrum::samples)) {
            malformed(what, "the wavelength '" + row[index[1]] + "' of source " +
                                integer_text(*id) + " is not one of 336, 338, ... 1020 nm");
        }
        const auto sample = static_cast<std::size_t>(step);
        auto& samples = seen[*id];
        if (samples[sample]) {
            malformed(what, "the spectrum of source " + integer_text(*id) + " has the wavelength " +
                                row[index[1]] + " nm twice");
        }
        samples[sample] = true;
        SampledSpectrum& spectrum = spectra[*id];
        spectrum.flux[sample] = static_cast<float>(real_or_null(row[index[2]], what, names[2]));
        spectrum.flux_error[sample] =
            static_cast<float>(real_or_null(row[index[3]], what, names[3]));
    }
    for (const auto& [id, samples] : seen) {
        const auto count = std::count(samples.begin(), samples.end(), true);
        if (count != static_cast<std::ptrdiff_t>(SampledSpectrum::samples)) {
            malformed(what, "the spectrum of source " + integer_text(id) + " has " +
                                std::to_string(count) + " of the 343 samples");
        }
    }
    return spectra;
}

} // namespace starbench::detail
