// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogue/gaia_archive.h"

#include "catalogue/csv.h"
#include "catalogue/fits_table.h"
#include "catalogue/gaia_release.h"
#include "io/header_text.h"
#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>

namespace starbench::detail {

namespace {

std::string lower_case(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return result;
}

/// The columns of the source query, in the order of the SELECT.
constexpr std::array<std::string_view, 10> source_columns{"source_id",
                                                          "ra",
                                                          "dec",
                                                          "parallax",
                                                          "pmra",
                                                          "pmdec",
                                                          "phot_g_mean_mag",
                                                          "phot_bp_mean_mag",
                                                          "phot_rp_mean_mag",
                                                          gaia_sources.spectrum_column};

/// What an error page of the archive says went wrong: the text between "Message:" and the
/// request it repeats, without the page's markup and cut to a line's length; empty if the page
/// has no such part.
std::string service_message(std::string_view page) {
    std::string text;
    bool in_tag = false;
    for (const char c : page) {
        if (c == '<') {
            in_tag = true;
        } else if (c == '>') {
            in_tag = false;
            text.push_back(' ');
        } else if (!in_tag) {
            text.push_back(c == '\n' || c == '\r' || c == '\t' ? ' ' : c);
        }
    }
    constexpr std::string_view start = "Message:";
    const std::size_t from = text.find(start);
    if (from == std::string::npos) {
        return {};
    }
    std::size_t to = text.find("Cannot process request", from);
    to = std::min({to, text.size(), from + start.size() + 200});
    std::string message;
    for (const char c :
         std::string_view(text).substr(from + start.size(), to - from - start.size())) {
        if (c != ' ' || (!message.empty() && message.back() != ' ')) {
            message.push_back(c);
        }
    }
    while (!message.empty() && message.back() == ' ') {
        message.pop_back();
    }
    return message;
}

[[noreturn]] void refuse(const HttpResponse& response, std::string_view what) {
    std::string message = votable_error(response.body);
    if (!message.empty()) {
        const std::string text =
            "the Gaia archive refused the request for " + std::string(what) + ": " + message;
        if (response.status >= 500) {
            throw CatalogueServiceError(text);
        }
        throw CatalogueError(text);
    }
    if (response.status != 200) {
        std::string text = "the Gaia archive answered the request for " + std::string(what) +
                           " with HTTP status " + std::to_string(response.status);
        if (response.status >= 500) {
            // A fault of the archive itself, not of the request: nothing here can mend it.
            const std::string said = service_message(response.body);
            text += said.empty() ? std::string() : " (it says: " + said + ")";
            text += ". That is a fault of the archive's own service; try again later";
            throw CatalogueServiceError(text);
        }
        throw CatalogueError(text);
    }
    throw CatalogueError("the Gaia archive's answer to the request for " + std::string(what) +
                         " is not a table in the expected form");
}

/// Whether the body starts as gzip data does (RFC 1952).
bool compressed(std::string_view body) {
    return body.size() >= 2 && static_cast<unsigned char>(body[0]) == 0x1f &&
           static_cast<unsigned char>(body[1]) == 0x8b;
}

void check_response(const HttpResponse& response, std::string_view what) {
    if (response.status != 200) {
        refuse(response, what);
    }
    if (compressed(response.body)) {
        throw CatalogueError("the Gaia archive's answer to the request for " + std::string(what) +
                             " is compressed, which the transport should have undone");
    }
    const std::string_view start = trim(
        std::string_view(response.body).substr(0, std::min<std::size_t>(response.body.size(), 64)));
    if (start.starts_with("<")) {
        refuse(response, what);
    }
}

[[noreturn]] void malformed(std::string_view what, std::string_view detail) {
    throw CatalogueError("the Gaia archive's answer to the request for " + std::string(what) +
                         " is malformed: " + std::string(detail));
}

std::optional<double> real_value(std::string_view text) {
    text = trim(text);
    if (text.empty() || text == "null" || text == "NaN" || text == "nan") {
        return std::numeric_limits<double>::quiet_NaN();
    }
    return parse_real(text);
}

float float_value(std::string_view text, std::string_view what, std::string_view column) {
    const auto value = real_value(text);
    if (!value) {
        malformed(what, "the value '" + std::string(text) + "' of " + std::string(column) +
                            " is not a number");
    }
    return static_cast<float>(*value);
}

std::map<std::string, std::size_t, std::less<>> column_indices(const CsvRecord& header) {
    std::map<std::string, std::size_t, std::less<>> indices;
    for (std::size_t i = 0; i < header.size(); ++i) {
        indices.emplace(lower_case(trim(header[i])), i);
    }
    return indices;
}

/// Adds the source after checking its position; a source without G is left out, since it cannot
/// be ranked (the query asks for none).
void add_source(std::vector<CatalogueSource>& sources, CatalogueSource source,
                std::string_view what) {
    const double ra = source.position.ra;
    const double dec = source.position.dec;
    if (!(ra >= 0.0 && ra <= 360.0) || !(dec >= -90.0 && dec <= 90.0)) {
        malformed(what,
                  "the position of source " + integer_text(source.source_id) + " is not valid");
    }
    source.position.ra = ra >= 360.0 ? 0.0 : ra;
    if (std::isfinite(source.g)) {
        sources.push_back(source);
    }
}

/// The sources of a FITS answer to tile_request.
std::vector<CatalogueSource> fits_sources(std::string_view body) {
    constexpr std::string_view what = "sources";
    std::vector<CatalogueSource> sources;
    try {
        const FitsTable table(body);
        std::array<std::size_t, source_columns.size()> index{};
        index[0] = table.column(source_columns[0], "K");
        for (std::size_t c = 1; c < 9; ++c) {
            index[c] = table.column(source_columns[c], "DE");
        }
        index[9] = table.column(source_columns[9], "L");
        sources.reserve(table.rows());
        // Reals go to the stored precision as the CSV values do: through a double, NaN for null.
        const auto single = [&](std::size_t row, std::size_t c) {
            return static_cast<float>(table.real(row, index[c]));
        };
        for (std::size_t row = 0; row < table.rows(); ++row) {
            const auto id = table.integer(row, index[0]);
            if (!id || *id < 0) {
                malformed(what, "the source_id of row " + std::to_string(row + 1) +
                                    (id ? " is negative" : " is null"));
            }
            CatalogueSource source;
            source.source_id = *id;
            source.position = {table.real(row, index[1]), table.real(row, index[2])};
            source.parallax = single(row, 3);
            source.pm_ra = single(row, 4);
            source.pm_dec = single(row, 5);
            source.g = single(row, 6);
            source.bp = single(row, 7);
            source.rp = single(row, 8);
            source.has_spectrum = table.logical(row, index[9]).value_or(false);
            add_source(sources, source, what);
        }
    } catch (const FitsTableError& error) {
        if (error.kind() == FitsTableError::Kind::incomplete) {
            throw IncompleteAnswer("the Gaia archive's answer to the request for sources was cut "
                                   "off: " +
                                   std::string(error.what()));
        }
        malformed(what, std::string("its FITS table cannot be read: ") + error.what());
    }
    return sources;
}

/// The sources of a CSV answer to tile_request.
std::vector<CatalogueSource> csv_sources(const HttpResponse& response) {
    constexpr std::string_view what = "sources";
    check_response(response, what);
    const auto records = parse_csv(response.body);
    if (!records || records->empty()) {
        malformed(what, records ? "it is empty" : "it is not valid CSV");
    }
    const auto indices = column_indices(records->front());
    std::array<std::size_t, source_columns.size()> index{};
    for (std::size_t c = 0; c < source_columns.size(); ++c) {
        const auto found = indices.find(source_columns[c]);
        if (found == indices.end()) {
            malformed(what, "the column " + std::string(source_columns[c]) + " is missing");
        }
        index[c] = found->second;
    }
    std::vector<CatalogueSource> sources;
    for (std::size_t r = 1; r < records->size(); ++r) {
        const CsvRecord& record = (*records)[r];
        if (record.size() == 1 && trim(record[0]).empty()) {
            continue;
        }
        if (record.size() != records->front().size()) {
            malformed(what, "row " + std::to_string(r) + " has " + std::to_string(record.size()) +
                                " values instead of " + std::to_string(records->front().size()));
        }
        const auto field = [&](std::size_t c) -> std::string_view { return record[index[c]]; };
        CatalogueSource source;
        const auto id = parse_integer(trim(field(0)));
        if (!id || *id < 0) {
            malformed(what, "the source_id '" + std::string(field(0)) + "' is not valid");
        }
        source.source_id = *id;
        const auto ra = real_value(field(1));
        const auto dec = real_value(field(2));
        if (!ra || !dec) {
            malformed(what, "the position of source " + integer_text(*id) + " is not valid");
        }
        source.position = {*ra, *dec};
        source.parallax = float_value(field(3), what, source_columns[3]);
        source.pm_ra = float_value(field(4), what, source_columns[4]);
        source.pm_dec = float_value(field(5), what, source_columns[5]);
        source.g = float_value(field(6), what, source_columns[6]);
        source.bp = float_value(field(7), what, source_columns[7]);
        source.rp = float_value(field(8), what, source_columns[8]);
        const std::string flag = lower_case(trim(field(9)));
        if (flag == "true" || flag == "t" || flag == "1") {
            source.has_spectrum = true;
        } else if (!(flag == "false" || flag == "f" || flag == "0" || flag.empty())) {
            malformed(what, "the value '" + std::string(field(9)) + "' of " +
                                std::string(gaia_sources.spectrum_column) +
                                " is not true or false");
        }
        add_source(sources, source, what);
    }
    return sources;
}

std::string decode_xml(std::string_view text) {
    std::string result;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '&') {
            result.push_back(text[i]);
            continue;
        }
        const auto end = text.find(';', i);
        if (end == std::string_view::npos) {
            result.push_back('&');
            continue;
        }
        const std::string_view entity = text.substr(i + 1, end - i - 1);
        if (entity == "lt") {
            result.push_back('<');
        } else if (entity == "gt") {
            result.push_back('>');
        } else if (entity == "amp") {
            result.push_back('&');
        } else if (entity == "quot") {
            result.push_back('"');
        } else if (entity == "apos") {
            result.push_back('\'');
        } else {
            result.append(text.substr(i, end - i + 1));
        }
        i = end;
    }
    return result;
}

} // namespace

std::string form_encode(std::string_view text) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string result;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            result.push_back(c);
        } else {
            result.push_back('%');
            result.push_back(hex[byte >> 4]);
            result.push_back(hex[byte & 15]);
        }
    }
    return result;
}

std::string tile_query(const std::vector<SourceRange>& ranges, double limit, std::size_t rows) {
    if (ranges.empty()) {
        throw std::invalid_argument("a query for sources needs a range of source_id");
    }
    std::string columns;
    for (const std::string_view column : source_columns) {
        columns += (columns.empty() ? "" : ", ") + std::string(column);
    }
    std::string where;
    for (const SourceRange& range : ranges) {
        where += (where.empty() ? "" : " OR ") + std::string("source_id BETWEEN ") +
                 integer_text(range.first) + " AND " + integer_text(range.last);
    }
    if (ranges.size() > 1) {
        where = "(" + where + ")";
    }
    return "SELECT TOP " + std::to_string(rows) + " " + columns + " FROM " +
           std::string(gaia_sources.archive_table) + " WHERE " + where +
           " AND phot_g_mean_mag <= " + shortest_real_text(limit) +
           " ORDER BY phot_g_mean_mag ASC, source_id ASC";
}

HttpRequest tile_request(const std::vector<SourceRange>& ranges, double limit, std::size_t rows,
                         AnswerFormat format) {
    HttpRequest request;
    request.url = std::string(gaia_tap_url);
    request.body = std::string("REQUEST=doQuery&LANG=ADQL&FORMAT=") +
                   (format == AnswerFormat::fits ? "fits" : "csv") +
                   "&QUERY=" + form_encode(tile_query(ranges, limit, rows));
    return request;
}

HttpRequest spectrum_request(const std::vector<std::int64_t>& source_ids) {
    std::string ids;
    for (const std::int64_t id : source_ids) {
        ids += (ids.empty() ? "" : ",") + integer_text(id);
    }
    HttpRequest request;
    request.url = std::string(gaia_datalink_url);
    request.body = "RETRIEVAL_TYPE=" + std::string(gaia_spectra.retrieval_type) +
                   "&ID=" + form_encode(ids) + "&RELEASE=" + form_encode(gaia_spectra.name) +
                   "&FORMAT=CSV&DATA_STRUCTURE=DATAMODEL_GAIA";
    return request;
}

bool fits_not_written(const HttpResponse& response) {
    return response.status == 200 && !is_fits_file(response.body) && !compressed(response.body) &&
           votable_error(response.body).empty();
}

std::vector<CatalogueSource> parse_tile_response(const HttpResponse& response) {
    if (response.status == 200 && is_fits_file(response.body)) {
        return fits_sources(response.body);
    }
    return csv_sources(response);
}

std::map<std::int64_t, SampledSpectrum> parse_spectrum_response(const HttpResponse& response) {
    constexpr std::string_view what = "spectra";
    std::map<std::int64_t, SampledSpectrum> spectra;
    if (response.status == 200 && trim(response.body).empty()) {
        return spectra;
    }
    check_response(response, what);
    const auto records = parse_csv(response.body);
    if (!records || records->empty()) {
        malformed(what, "it is not valid CSV");
    }
    const auto indices = column_indices(records->front());
    const auto column = [&](std::string_view name) {
        const auto found = indices.find(name);
        if (found == indices.end()) {
            malformed(what, "the column " + std::string(name) + " is missing");
        }
        return found->second;
    };
    const std::size_t id_column = column("source_id");
    const std::size_t flux_column = column("flux");
    const std::size_t error_column = column("flux_error");
    const auto read_list = [&](std::string_view text,
                               std::array<float, SampledSpectrum::samples>& out, std::int64_t id) {
        text = trim(text);
        if (text.size() < 2 || text.front() != '(' || text.back() != ')') {
            malformed(what, "the spectrum of source " + integer_text(id) +
                                " is not a list in parentheses");
        }
        text = text.substr(1, text.size() - 2);
        std::size_t count = 0;
        std::size_t start = 0;
        while (start <= text.size()) {
            const std::size_t end = std::min(text.find(',', start), text.size());
            if (count == SampledSpectrum::samples) {
                malformed(what, "the spectrum of source " + integer_text(id) +
                                    " has more than 343 values");
            }
            out[count++] = float_value(text.substr(start, end - start), what, "flux");
            start = end + 1;
        }
        if (count != SampledSpectrum::samples) {
            malformed(what, "the spectrum of source " + integer_text(id) + " has " +
                                std::to_string(count) + " values instead of 343");
        }
    };
    for (std::size_t r = 1; r < records->size(); ++r) {
        const CsvRecord& record = (*records)[r];
        if (record.size() == 1 && trim(record[0]).empty()) {
            continue;
        }
        if (record.size() != records->front().size()) {
            malformed(what, "row " + std::to_string(r) + " has " + std::to_string(record.size()) +
                                " values instead of " + std::to_string(records->front().size()));
        }
        const auto id = parse_integer(trim(record[id_column]));
        if (!id || *id < 0) {
            malformed(what, "the source_id '" + record[id_column] + "' is not valid");
        }
        SampledSpectrum spectrum;
        read_list(record[flux_column], spectrum.flux, *id);
        read_list(record[error_column], spectrum.flux_error, *id);
        spectra[*id] = spectrum;
    }
    return spectra;
}

std::string votable_error(std::string_view body) {
    const auto info = body.find("name=\"QUERY_STATUS\"");
    if (info == std::string_view::npos) {
        return {};
    }
    const auto tag_end = body.find('>', info);
    const auto close = body.find("</INFO>", info);
    // An element without content (QUERY_STATUS OK or OVERFLOW) holds no message.
    if (tag_end == std::string_view::npos || body[tag_end - 1] == '/' ||
        close == std::string_view::npos || close < tag_end) {
        return {};
    }
    const std::string text = decode_xml(body.substr(tag_end + 1, close - tag_end - 1));
    // White space collapsed into single spaces, for one line of message.
    std::string result;
    for (const char c : text) {
        const bool space = c == ' ' || c == '\n' || c == '\r' || c == '\t';
        if (space) {
            if (!result.empty() && result.back() != ' ') {
                result.push_back(' ');
            }
        } else {
            result.push_back(c);
        }
    }
    while (!result.empty() && result.back() == ' ') {
        result.pop_back();
    }
    return result;
}

} // namespace starbench::detail
