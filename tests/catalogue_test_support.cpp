// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogue_test_support.h"

#include "catalogue/gaia_archive.h"
#include "catalogue/gaia_bulk.h"
#include "catalogue/healpix.h"
#include "catalogue/service_chain.h"
#include "catalogue/vizier.h"
#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numbers>
#include <random>
#include <stdexcept>
#include <thread>
#include <tuple>

#include <zlib.h>

namespace starbench::test {

namespace {

/// A double from 0 to 1 from the raw bits of the generator (the standard distributions differ
/// between libraries).
double uniform(std::mt19937_64& random) { return static_cast<double>(random() >> 11) * 0x1.0p-53; }

std::string number(double value) {
    if (!std::isfinite(value)) {
        return {};
    }
    return detail::shortest_real_text(value);
}

std::string number(float value) {
    return std::isfinite(value) ? number(static_cast<double>(value)) : std::string();
}

/// The integer after a word in a query, such as the 500 of "TOP 500".
std::int64_t after(const std::string& text, std::string_view word) {
    const auto at = text.find(word);
    if (at == std::string::npos) {
        throw std::runtime_error("the query has no " + std::string(word));
    }
    std::size_t start = at + word.size();
    std::size_t end = start;
    while (end < text.size() &&
           (std::isdigit(static_cast<unsigned char>(text[end])) != 0 || text[end] == '-')) {
        ++end;
    }
    return std::stoll(text.substr(start, end - start));
}

double real_after(const std::string& text, std::string_view word) {
    const auto at = text.find(word);
    if (at == std::string::npos) {
        throw std::runtime_error("the query has no " + std::string(word));
    }
    std::size_t start = at + word.size();
    std::size_t end = start;
    while (end < text.size() && text[end] != ' ') {
        ++end;
    }
    return std::stod(text.substr(start, end - start));
}

CatalogueSource random_source(std::mt19937_64& random, const SkyPosition& position,
                              std::int64_t serial) {
    const auto g = static_cast<float>(6.0 + 10.0 * uniform(random));
    const bool spectrum = g < 15.0F && serial % 3 == 0;
    float pm_ra = std::numeric_limits<float>::quiet_NaN();
    float pm_dec = std::numeric_limits<float>::quiet_NaN();
    if (serial % 5 == 0) {
        pm_ra = static_cast<float>(400.0 * uniform(random) - 200.0);
        pm_dec = static_cast<float>(400.0 * uniform(random) - 200.0);
    } else if (serial % 7 == 0) {
        // A two-parameter solution: no parallax and no proper motion.
    } else {
        pm_ra = static_cast<float>(10.0 * uniform(random) - 5.0);
        pm_dec = static_cast<float>(10.0 * uniform(random) - 5.0);
    }
    CatalogueSource source = make_source(position, g, serial, spectrum, pm_ra, pm_dec);
    if (serial % 11 == 0) {
        source.bp = std::numeric_limits<float>::quiet_NaN();
    }
    return source;
}

} // namespace

CatalogueSource make_source(const SkyPosition& position, float g, std::int64_t serial,
                            bool has_spectrum, float pm_ra, float pm_dec) {
    CatalogueSource source;
    source.source_id = (detail::healpix_pixel(12, position) << 35) + serial;
    source.position = position;
    source.parallax = std::isfinite(pm_ra) ? 1.5F : std::numeric_limits<float>::quiet_NaN();
    source.pm_ra = pm_ra;
    source.pm_dec = pm_dec;
    source.g = g;
    source.bp = g + 0.3F;
    source.rp = g - 0.5F;
    source.has_spectrum = has_spectrum;
    return source;
}

SampledSpectrum fake_spectrum(std::int64_t source_id) {
    SampledSpectrum spectrum;
    const double scale = 1e-14 * static_cast<double>(source_id % 7 + 1);
    for (std::size_t i = 0; i < SampledSpectrum::samples; ++i) {
        const double wavelength = SampledSpectrum::wavelength(i);
        spectrum.flux[i] = static_cast<float>(scale * (1.0 + 0.5 * std::sin(wavelength / 90.0)));
        spectrum.flux_error[i] = spectrum.flux[i] * 0.03F;
    }
    return spectrum;
}

double test_star_temperature(std::int64_t source_id) {
    // splitmix64 of the source_id (S. Vigna), as a share from 0 to 1.
    std::uint64_t z = static_cast<std::uint64_t>(source_id) + 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    z ^= z >> 31U;
    const double share = static_cast<double>(z >> 11U) * 0x1.0p-53;
    return 3200.0 * std::pow(12000.0 / 3200.0, share);
}

SampledSpectrum black_body_spectrum(double temperature, double g) {
    // Planck's law over wavelength, relative to its value at 550 nm.
    constexpr double c2 = 6.62607015e-34 * 299792458.0 / 1.380649e-23 * 1e9; // nm K
    const auto planck = [&](double wavelength) {
        return std::pow(wavelength, -5.0) / std::expm1(c2 / (wavelength * temperature));
    };
    const double scale = 1e-15 * std::pow(10.0, -0.4 * (g - 10.0)) / planck(550.0);
    SampledSpectrum spectrum;
    for (std::size_t i = 0; i < SampledSpectrum::samples; ++i) {
        spectrum.flux[i] = static_cast<float>(scale * planck(SampledSpectrum::wavelength(i)));
        spectrum.flux_error[i] = spectrum.flux[i] * 0.01F;
    }
    return spectrum;
}

std::vector<CatalogueSource> random_sky(std::size_t count, unsigned seed) {
    std::mt19937_64 random(seed);
    std::vector<CatalogueSource> sky;
    for (std::size_t i = 0; i < count; ++i) {
        const double z = 2.0 * uniform(random) - 1.0;
        const SkyPosition position{360.0 * uniform(random) * 0.999999999,
                                   std::asin(z) * 180.0 / std::numbers::pi};
        sky.push_back(random_source(random, position, static_cast<std::int64_t>(i)));
    }
    return sky;
}

std::vector<CatalogueSource> random_cone(const SkyPosition& centre, double radius,
                                         std::size_t count, unsigned seed,
                                         std::int64_t first_serial) {
    std::mt19937_64 random(seed);
    std::vector<CatalogueSource> sources;
    const double cos_radius = std::cos(radius * std::numbers::pi / 180.0);
    for (std::size_t i = 0; i < count; ++i) {
        const double distance =
            std::acos(1.0 - uniform(random) * (1.0 - cos_radius)) * 180.0 / std::numbers::pi;
        const SkyPosition position =
            starbench::offset_position(centre, 360.0 * uniform(random), distance);
        sources.push_back(
            random_source(random, position, first_serial + static_cast<std::int64_t>(i)));
    }
    return sources;
}

std::vector<CatalogueSource> fake_curl_sky() {
    auto sky = random_sky(2000, 21);
    const auto field = random_cone({83.8, -5.4}, 3.0, 3000, 22, 500'000);
    sky.insert(sky.end(), field.begin(), field.end());
    return sky;
}

void FitsTableWriter::add_column(std::string name, std::string form,
                                 std::vector<std::pair<std::string, std::string>> keywords) {
    columns_.push_back({std::move(name), std::move(form), std::move(keywords)});
}

void FitsTableWriter::add_keyword(std::string name, std::string value) {
    keywords_.emplace_back(std::move(name), std::move(value));
}

FitsTableWriter& FitsTableWriter::integer(std::int64_t value, std::size_t size) {
    const auto bits = static_cast<std::uint64_t>(value);
    for (std::size_t i = size; i > 0; --i) {
        data_.push_back(static_cast<char>((bits >> (8U * (i - 1))) & 0xFFU));
    }
    return *this;
}

FitsTableWriter& FitsTableWriter::real(double value) {
    return integer(std::bit_cast<std::int64_t>(value), 8);
}

FitsTableWriter& FitsTableWriter::single(float value) {
    return integer(std::bit_cast<std::int32_t>(value), 4);
}

FitsTableWriter& FitsTableWriter::bytes(const std::string& value) {
    data_ += value;
    return *this;
}

void FitsTableWriter::end_row() {
    if (data_.size() - row_start_ != row_width()) {
        throw std::logic_error("a row of the test table does not have the width of its columns");
    }
    row_start_ = data_.size();
    ++rows_;
}

std::size_t FitsTableWriter::row_width() const {
    std::size_t width = 0;
    for (const Column& column : columns_) {
        std::size_t letter = 0;
        while (std::isdigit(static_cast<unsigned char>(column.form[letter])) != 0) {
            ++letter;
        }
        const std::size_t repeat = letter == 0 ? 1 : std::stoul(column.form.substr(0, letter));
        std::size_t size = 0;
        switch (column.form[letter]) {
        case 'X':
            width += (repeat + 7) / 8;
            continue;
        case 'L':
        case 'B':
        case 'A':
            size = 1;
            break;
        case 'I':
            size = 2;
            break;
        case 'J':
        case 'E':
            size = 4;
            break;
        case 'K':
        case 'D':
        case 'C':
        case 'P':
            size = 8;
            break;
        default: // M, Q
            size = 16;
            break;
        }
        width += repeat * size;
    }
    return width;
}

std::string FitsTableWriter::record(std::string_view name, std::string_view value) {
    std::string text(name);
    text.resize(8, ' ');
    if (!value.empty()) {
        text += "= ";
        // Strings start in column 11; other values end in column 30.
        if (value.front() != '\'' && value.size() < 20) {
            text += std::string(20 - value.size(), ' ');
        }
        text += value;
    }
    text.resize(80, ' ');
    return text;
}

std::string FitsTableWriter::file(std::size_t row_padding,
                                  std::optional<std::size_t> naxis2) const {
    const auto header = [](std::string& out, const std::vector<std::string>& records) {
        for (const std::string& text : records) {
            out += text;
        }
        out += record("END", "");
        out.resize((out.size() + 2879) / 2880 * 2880, ' ');
    };
    std::string out;
    header(out, {record("SIMPLE", "T"), record("BITPIX", "8"), record("NAXIS", "0"),
                 record("EXTEND", "T")});
    std::vector<std::string> records{record("XTENSION", "'BINTABLE'"),
                                     record("BITPIX", "8"),
                                     record("NAXIS", "2"),
                                     record("NAXIS1", std::to_string(row_width() + row_padding)),
                                     record("NAXIS2", std::to_string(naxis2.value_or(rows_))),
                                     record("PCOUNT", "0"),
                                     record("GCOUNT", "1"),
                                     record("TFIELDS", std::to_string(columns_.size()))};
    for (std::size_t i = 0; i < columns_.size(); ++i) {
        const std::string number = std::to_string(i + 1);
        if (!columns_[i].name.empty()) {
            records.push_back(record("TTYPE" + number, "'" + columns_[i].name + "'"));
        }
        records.push_back(record("TFORM" + number, "'" + columns_[i].form + "'"));
        for (const auto& [name, value] : columns_[i].keywords) {
            records.push_back(record(name + number, value));
        }
    }
    for (const auto& [name, value] : keywords_) {
        records.push_back(record(name, value));
    }
    header(out, records);
    const std::size_t width = row_width();
    for (std::size_t row = 0; row < rows_; ++row) {
        out += data_.substr(row * width, width);
        out += std::string(row_padding, '\0');
    }
    out.resize((out.size() + 2879) / 2880 * 2880, '\0');
    return out;
}

std::string form_value(const std::string& body, std::string_view name) {
    const std::string key = std::string(name) + "=";
    std::size_t start = 0;
    while (start < body.size()) {
        const std::size_t end = std::min(body.find('&', start), body.size());
        const std::string_view field(body.data() + start, end - start);
        if (field.starts_with(key)) {
            std::string decoded;
            for (std::size_t i = key.size(); i < field.size(); ++i) {
                if (field[i] == '%' && i + 2 < field.size()) {
                    decoded.push_back(static_cast<char>(
                        std::stoi(std::string(field.substr(i + 1, 2)), nullptr, 16)));
                    i += 2;
                } else if (field[i] == '+') {
                    decoded.push_back(' ');
                } else {
                    decoded.push_back(field[i]);
                }
            }
            return decoded;
        }
        start = end + 1;
    }
    return {};
}

FakeArchive::FakeArchive(std::vector<CatalogueSource> sky) : sky_(std::move(sky)) {
    detail::forget_service_failures();
    detail::forget_bulk_files();
}

std::string gzip(std::string_view text) {
    z_stream stream{};
    // 16 + 15 window bits: a gzip header and trailer around the deflate data.
    if (deflateInit2(&stream, Z_BEST_SPEED, Z_DEFLATED, 16 + MAX_WBITS, 9, Z_DEFAULT_STRATEGY) !=
        Z_OK) {
        throw std::runtime_error("zlib could not start");
    }
    std::string out(deflateBound(&stream, static_cast<uLong>(text.size())) + 64, '\0');
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(text.data()));
    stream.avail_in = static_cast<uInt>(text.size());
    stream.next_out = reinterpret_cast<Bytef*>(out.data());
    stream.avail_out = static_cast<uInt>(out.size());
    const int result = deflate(&stream, Z_FINISH);
    out.resize(stream.total_out);
    deflateEnd(&stream);
    if (result != Z_STREAM_END) {
        throw std::runtime_error("zlib could not compress");
    }
    return out;
}

std::size_t services_without_files() {
    const auto& services = detail::catalogue_services();
    return static_cast<std::size_t>(
        std::count_if(services.begin(), services.end(), [](const detail::CatalogueService& s) {
            return s.protocol != detail::CatalogueService::Protocol::gaia_bulk;
        }));
}

void FakeArchive::serve_files(bool serve) {
    const std::lock_guard lock(mutex_);
    files_ = serve;
}

bool FakeArchive::fetches_files() const {
    const std::lock_guard lock(mutex_);
    return files_;
}

void FakeArchive::damage_files(bool damage) {
    const std::lock_guard lock(mutex_);
    damage_ = damage;
}

void FakeArchive::ignore_ranges(bool ignore) {
    const std::lock_guard lock(mutex_);
    ignore_ranges_ = ignore;
}

namespace {

/// The header of a fake file: ECSV 1.0 with the columns (name, datatype, unit; "" for none).
std::string ecsv_header(std::string_view table,
                        const std::vector<std::array<std::string_view, 3>>& columns) {
    std::string text =
        "# %ECSV 1.0\n# ---\n# delimiter: ','\n# meta: !!omap\n# - TABLE: " + std::string(table) +
        "\n# datatype:\n";
    std::string names;
    for (const auto& [name, datatype, unit] : columns) {
        text += "# - \n#   name: " + std::string(name) +
                "\n#   datatype: " + std::string(datatype) + "\n";
        if (datatype == "string" && name.starts_with("flux")) {
            text += "#   subtype: 'float32[null]'\n";
        }
        if (!unit.empty()) {
            text += "#   unit: " + std::string(unit) + "\n";
        }
        text += "#   meta:\n#     ucd: test.value\n";
        names += (names.empty() ? "" : ",") + std::string(name);
    }
    return text + names + "\n";
}

std::string bulk_number(double value) { return std::isfinite(value) ? number(value) : "null"; }

/// A float as the files write it: the shortest decimal that reads back as the float (as the
/// files' float32 columns and lists).
std::string bulk_number(float value) {
    if (!std::isfinite(value)) {
        return "null";
    }
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
    std::array<char, 32> text{};
    const auto [end, error] = std::to_chars(text.data(), text.data() + text.size(), value);
    if (error == std::errc()) {
        return {text.data(), end};
    }
#endif
    return number(value);
}

} // namespace

void FakeArchive::make_files() const {
    if (!file_bodies_.empty()) {
        return;
    }
    std::vector<const CatalogueSource*> sorted;
    for (const CatalogueSource& source : sky_) {
        sorted.push_back(&source);
    }
    std::sort(sorted.begin(), sorted.end(), [](const CatalogueSource* a, const CatalogueSource* b) {
        return a->source_id < b->source_id;
    });
    const std::string source_header =
        ecsv_header("gaia_source", {{"source_id", "int64", ""},
                                    {"designation", "string", ""},
                                    {"ref_epoch", "float64", "yr"},
                                    {"ra", "float64", "deg"},
                                    {"dec", "float64", "deg"},
                                    {"parallax", "float64", "mas"},
                                    {"pmra", "float64", "mas.yr**-1"},
                                    {"pmdec", "float64", "mas.yr**-1"},
                                    {"phot_g_mean_mag", "float32", "mag"},
                                    {"phot_bp_mean_mag", "float32", "mag"},
                                    {"phot_rp_mean_mag", "float32", "mag"},
                                    {"has_xp_sampled", "bool", ""}});
    const std::string spectrum_header =
        ecsv_header("xp_sampled_mean_spectrum", {{"source_id", "int64", ""},
                                                 {"solution_id", "int64", ""},
                                                 {"ra", "float64", "deg"},
                                                 {"dec", "float64", "deg"},
                                                 {"flux", "string", "W.m**-2.nm**-1"},
                                                 {"flux_error", "string", "W.m**-2.nm**-1"}});
    const auto list = [](const std::array<float, SampledSpectrum::samples>& values) {
        std::string text = "\"[";
        for (std::size_t i = 0; i < values.size(); ++i) {
            text += (i == 0 ? "" : ",") + bulk_number(values[i]);
        }
        return text + "]\"";
    };
    std::string source_index;
    std::string spectrum_index;
    std::size_t next = 0;
    for (std::int64_t first = 0; first < detail::bulk_file_pixels; first += fake_bulk_file_pixels) {
        const std::int64_t last =
            std::min(first + fake_bulk_file_pixels, detail::bulk_file_pixels) - 1;
        char range[32];
        std::snprintf(range, sizeof range, "%06lld-%06lld", static_cast<long long>(first),
                      static_cast<long long>(last));
        std::string sources = source_header;
        std::string spectra = spectrum_header;
        for (; next < sorted.size() &&
               detail::pixel_of_source_id(detail::bulk_file_order, sorted[next]->source_id) <= last;
             ++next) {
            const CatalogueSource& s = *sorted[next];
            const std::string id = detail::integer_text(s.source_id);
            sources += id + ",\"Made-up " + id + "\",2016.0," + bulk_number(s.position.ra) + "," +
                       bulk_number(s.position.dec) + "," + bulk_number(s.parallax) + "," +
                       bulk_number(s.pm_ra) + "," + bulk_number(s.pm_dec) + "," + bulk_number(s.g) +
                       "," + bulk_number(s.bp) + "," + bulk_number(s.rp) + "," +
                       (s.has_spectrum ? "\"True\"" : "\"False\"") + "\n";
            if (s.has_spectrum) {
                const SampledSpectrum spectrum = spectrum_of(s.source_id);
                spectra += id + ",4545469030156206080," + bulk_number(s.position.ra) + "," +
                           bulk_number(s.position.dec) + "," + list(spectrum.flux) + "," +
                           list(spectrum.flux_error) + "\n";
            }
        }
        const std::array<std::tuple<detail::BulkTable, std::string, std::string, std::string*>, 2>
            tables{{{detail::BulkTable::sources, "GaiaSource_", std::move(sources), &source_index},
                    {detail::BulkTable::spectra, "XpSampledMeanSpectrum_", std::move(spectra),
                     &spectrum_index}}};
        for (const auto& [table, prefix, text, index] : tables) {
            const std::string name = prefix + range + ".csv.gz";
            std::string body = gzip(text);
            *index += detail::md5_hex(body) + "  " + name + "\n";
            file_bodies_[detail::bulk_folder_url(table) + name] = std::move(body);
        }
    }
    for (const auto table : {detail::BulkTable::sources, detail::BulkTable::spectra}) {
        std::string& index = table == detail::BulkTable::sources ? source_index : spectrum_index;
        // The list names itself too, as the real one does.
        index += "0123456789abcdef0123456789abcdef  _MD5SUM.txt\n";
        file_bodies_[detail::bulk_index_url(table)] = index;
    }
}

HttpPartResponse
FakeArchive::get_part(const HttpPartRequest& request, const std::atomic<bool>* cancel,
                      const std::function<void(const TransferProgress&)>& received) {
    Mode mode = Mode::normal;
    std::string body;
    bool whole = false;
    {
        const std::lock_guard lock(mutex_);
        if (!files_) {
            throw CatalogueError("this transport cannot fetch parts of files");
        }
        parts_.push_back(request);
        if (const auto found = host_modes_.find(detail::url_host(request.url));
            found != host_modes_.end()) {
            mode = found->second;
        }
        make_files();
        if (const auto found = file_bodies_.find(request.url); found != file_bodies_.end()) {
            body = found->second;
        }
        whole = ignore_ranges_;
        if (damage_ && body.size() > 40 && !request.url.ends_with("_MD5SUM.txt")) {
            // A byte of the deflate data, so that the checksum (and likely the gzip CRC) fails.
            body[body.size() / 2] = static_cast<char>(body[body.size() / 2] ^ 0x01);
        }
    }
    if (cancel != nullptr && cancel->load()) {
        throw CatalogueCancelled();
    }
    switch (mode) {
    case Mode::normal:
        break;
    case Mode::silent:
        throw CatalogueTimeout("no answer from " + detail::url_host(request.url) +
                               " in time (no byte within 20 seconds)");
    case Mode::unreachable:
        throw CatalogueError("cannot reach " + detail::url_host(request.url) +
                             ": Could not resolve host");
    case Mode::hang:
        while (cancel == nullptr || !cancel->load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        throw CatalogueCancelled();
    case Mode::unavailable:
        return {404, "text/html", "<html><body>Not found</body></html>", std::nullopt};
    case Mode::refuse:
    case Mode::server_error:
    case Mode::database_error:
    case Mode::malformed:
        return {503, "text/html", "<html><body>Service unavailable</body></html>", std::nullopt};
    }
    if (body.empty()) {
        return {404, "text/html", "<html><body>Not found</body></html>", std::nullopt};
    }
    const std::string type =
        request.url.ends_with(".txt") ? "text/plain" : "application/octet-stream";
    HttpPartResponse response;
    if (whole) {
        response = {200, type, body, std::nullopt};
    } else {
        if (request.first >= body.size()) {
            return {416, "text/html", "", body.size()};
        }
        const std::uint64_t length =
            std::min<std::uint64_t>(request.length, body.size() - request.first);
        response = {206, type, body.substr(request.first, length), body.size()};
    }
    if (received) {
        received({response.body.size(), response.body.size()});
    }
    if (cancel_on_part_ != nullptr) {
        cancel_on_part_->store(true);
    }
    return response;
}

std::vector<HttpPartRequest> FakeArchive::part_requests() const {
    const std::lock_guard lock(mutex_);
    return parts_;
}

std::size_t FakeArchive::part_requests_for(std::string_view prefix) const {
    const std::lock_guard lock(mutex_);
    return static_cast<std::size_t>(
        std::count_if(parts_.begin(), parts_.end(), [&](const HttpPartRequest& request) {
            const auto slash = request.url.rfind('/');
            return request.url.compare(slash + 1, prefix.size(), prefix) == 0;
        }));
}

std::string FakeArchive::served_file(const std::string& url) const {
    const std::lock_guard lock(mutex_);
    make_files();
    const auto found = file_bodies_.find(url);
    return found == file_bodies_.end() ? std::string() : found->second;
}

void FakeArchive::set_host_mode(const std::string& host, Mode mode) {
    const std::lock_guard lock(mutex_);
    host_modes_[host] = mode;
}

void FakeArchive::set_host_spectrum_mode(const std::string& host, Mode mode) {
    const std::lock_guard lock(mutex_);
    host_spectrum_modes_[host] = mode;
}

void FakeArchive::time_out(std::size_t first, std::size_t count) {
    const std::lock_guard lock(mutex_);
    time_out_first_ = first;
    time_out_count_ = count;
}

void FakeArchive::set_mode_from(std::size_t first, Mode mode) {
    const std::lock_guard lock(mutex_);
    mode_from_ = first;
    later_mode_ = mode;
}

void FakeArchive::refuse_fits(bool refuse) {
    const std::lock_guard lock(mutex_);
    refuse_fits_ = refuse;
}

void FakeArchive::truncate_tables(std::size_t count) {
    const std::lock_guard lock(mutex_);
    truncate_tables_ = count;
}

void FakeArchive::set_spectrum_mode(Mode mode) {
    const std::lock_guard lock(mutex_);
    spectrum_mode_ = mode;
}

HttpResponse FakeArchive::post(const HttpRequest& request, const std::atomic<bool>* cancel) {
    bool late = false;
    Mode mode = mode_;
    {
        const std::lock_guard lock(mutex_);
        received_.push_back(request);
        late = time_out_count_ > 0 && received_.size() >= time_out_first_;
        if (late) {
            --time_out_count_;
        }
        if (mode_from_ > 0 && received_.size() >= mode_from_) {
            mode = later_mode_;
        }
        if (request.url == detail::gaia_datalink_url && spectrum_mode_ != Mode::normal) {
            mode = spectrum_mode_;
        }
        const std::string host = detail::url_host(request.url);
        if (const auto found = host_modes_.find(host); found != host_modes_.end()) {
            mode = found->second;
        }
        const bool for_spectra =
            request.url == detail::gaia_datalink_url ||
            form_value(request.body, "-source") == detail::vizier_spectrum_table;
        if (const auto found = host_spectrum_modes_.find(host);
            for_spectra && found != host_spectrum_modes_.end()) {
            mode = found->second;
        }
    }
    if (late) {
        throw CatalogueTimeout("no answer from " + detail::url_host(request.url) +
                               " in time (within 20 seconds)");
    }
    if (cancel_on_request_ != nullptr) {
        cancel_on_request_->store(true);
    }
    if (cancel != nullptr && cancel->load()) {
        throw CatalogueCancelled();
    }
    switch (mode) {
    case Mode::normal:
        break;
    case Mode::refuse:
        return {400, "text/xml",
                "<VOTABLE version=\"1.2\" xmlns=\"http://www.ivoa.net/xml/VOTable/v1.2\">\n"
                "<RESOURCE type=\"results\">\n<INFO name=\"QUERY_STATUS\" value=\"ERROR\">\n"
                "Cannot parse query 'SELECT x &lt; 1': Encountered \" &lt;REGULAR_IDENTIFIER> "
                "\"x \"\"\n</INFO>\n<INFO name=\"HttpErrorCode\" value=\"400\"/>\n</RESOURCE>\n"
                "</VOTABLE>\n"};
    case Mode::server_error:
        return {500, "text/html;charset=UTF-8",
                "<html><head><title>Error</title></head><body><h2>SERVICE ERROR</h2></body>"
                "</html>"};
    case Mode::database_error:
        return {500, "text/html;charset=UTF-8",
                "<html><body><h1>SERVICE ERROR</h1><p>Context: DataRetrieval</p>\n"
                "<p>Message: Code: -1, msg: Could not retrieve data</p>\n<p>Source: Unable to "
                "create connection to database</p><p>Cannot process request: 'x'</p></body>"
                "</html>"};
    case Mode::malformed:
        return {200, "text/csv", "source_id,ra\n12,\"unterminated\n"};
    case Mode::unreachable:
        throw CatalogueError("cannot reach " + detail::url_host(request.url) +
                             ": Could not resolve host");
    case Mode::hang:
        while (cancel == nullptr || !cancel->load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        throw CatalogueCancelled();
    case Mode::silent: {
        const auto seconds =
            std::chrono::duration_cast<std::chrono::seconds>(
                request.silence_limit.count() > 0 ? request.silence_limit : std::chrono::minutes(5))
                .count();
        throw CatalogueTimeout("no answer from " + detail::url_host(request.url) +
                               " in time (no byte within " + std::to_string(seconds) + " seconds)");
    }
    case Mode::unavailable:
        return {404, "text/html; charset=utf-8",
                "<!doctype html><html><head><title>Page unavailable - CDS</title></head><body>"
                "<h1>404</h1><p>This page is currently unavailable.</p></body></html>"};
    }
    if (request.url.ends_with("/viz-bin/asu-tsv")) {
        return {200, "text/tab-separated-values", vizier_answer(request.body)};
    }
    if (request.url == detail::gaia_tap_url) {
        const std::string query = form_value(request.body, "QUERY");
        const std::string format = form_value(request.body, "FORMAT");
        if ((format != "csv" && format != "fits") || form_value(request.body, "LANG") != "ADQL") {
            return {400, "text/plain", "unexpected parameters"};
        }
        if (format == "csv") {
            return {200, "text/csv", tile_answer(query)};
        }
        bool refuse = false;
        bool truncate = false;
        {
            const std::lock_guard lock(mutex_);
            refuse = refuse_fits_;
            truncate = !refuse && truncate_tables_ > 0;
            truncate_tables_ -= truncate ? 1 : 0;
        }
        if (refuse) {
            // What the archive sends for a format it does not know: the result as a VOTable.
            return {200, "application/x-votable+xml",
                    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<VOTABLE version=\"1.4\" "
                    "xmlns=\"http://www.ivoa.net/xml/VOTable/v1.3\">\n<RESOURCE "
                    "type=\"results\">\n<INFO name=\"QUERY_STATUS\" value=\"OK\"/>\n<TABLE>\n"
                    "<FIELD datatype=\"long\" name=\"source_id\"/>\n<DATA><TABLEDATA>"
                    "</TABLEDATA></DATA>\n</TABLE>\n</RESOURCE>\n</VOTABLE>\n"};
        }
        std::string table = tile_table(query);
        if (truncate) {
            // Half the rows' bytes after the headers; inside the table's header when there are
            // no rows.
            const std::size_t row_bytes = answer_sources(query).size() * 61;
            const std::size_t headers = table.size() - (row_bytes + 2879) / 2880 * 2880;
            table.resize(row_bytes > 0 ? headers + row_bytes / 2 : headers - 1000);
        }
        return {200, "application/fits", table};
    }
    if (request.url == detail::gaia_datalink_url) {
        if (form_value(request.body, "RETRIEVAL_TYPE") != "XP_SAMPLED" ||
            form_value(request.body, "RELEASE") != "Gaia DR3") {
            return {400, "text/plain", "unexpected parameters"};
        }
        return {200, "text/csv", spectrum_answer(form_value(request.body, "ID"))};
    }
    return {404, "text/plain", "not found"};
}

namespace {

std::vector<std::pair<std::int64_t, std::int64_t>> query_ranges(const std::string& query) {
    // The ranges are "source_id BETWEEN <first> AND <last>", joined by OR.
    std::vector<std::pair<std::int64_t, std::int64_t>> ranges;
    constexpr std::string_view range_start = "source_id BETWEEN ";
    for (auto at = query.find(range_start); at != std::string::npos;
         at = query.find(range_start, at + 1)) {
        const std::string rest = query.substr(at);
        ranges.emplace_back(after(rest, "BETWEEN "), after(rest, " AND "));
    }
    if (ranges.empty()) {
        throw std::runtime_error("the query has no range of source_id");
    }
    return ranges;
}

} // namespace

void FakeArchive::keep_ranges(const std::string& query) const {
    const auto ranges = query_ranges(query);
    const std::lock_guard lock(mutex_);
    auto& kept = const_cast<FakeArchive*>(this)->ranges_;
    kept.insert(kept.end(), ranges.begin(), ranges.end());
}

std::vector<const CatalogueSource*> FakeArchive::answer_sources(const std::string& query) const {
    const auto rows = std::min(static_cast<std::size_t>(after(query, "TOP ")), row_limit_);
    const auto ranges = query_ranges(query);
    const double limit = real_after(query, "phot_g_mean_mag <= ");
    std::vector<const CatalogueSource*> selected;
    for (const CatalogueSource& source : sky_) {
        const bool inside = std::any_of(ranges.begin(), ranges.end(), [&](const auto& range) {
            return source.source_id >= range.first && source.source_id <= range.second;
        });
        if (inside && source.g <= limit) {
            selected.push_back(&source);
        }
    }
    std::sort(selected.begin(), selected.end(), [](const auto* a, const auto* b) {
        return a->g != b->g ? a->g < b->g : a->source_id < b->source_id;
    });
    if (selected.size() > rows) {
        selected.resize(rows);
    }
    return selected;
}

std::string FakeArchive::tile_answer(const std::string& query) const {
    keep_ranges(query);
    std::string csv = "source_id,ra,dec,parallax,pmra,pmdec,phot_g_mean_mag,phot_bp_mean_mag,"
                      "phot_rp_mean_mag,has_xp_sampled\n";
    for (const CatalogueSource* source : answer_sources(query)) {
        csv += detail::integer_text(source->source_id) + "," + number(source->position.ra) + "," +
               number(source->position.dec) + "," + number(source->parallax) + "," +
               number(source->pm_ra) + "," + number(source->pm_dec) + "," + number(source->g) +
               "," + number(source->bp) + "," + number(source->rp) + "," +
               (source->has_spectrum ? "true" : "false") + "\n";
    }
    return csv;
}

std::string FakeArchive::tile_table(const std::string& query) const {
    keep_ranges(query);
    // The columns of the archive's answer, with some of the descriptions it gives them.
    FitsTableWriter writer;
    writer.add_column("source_id", "K", {{"TUCD", "'meta.id'"}});
    for (const char* name : {"ra", "dec"}) {
        writer.add_column(name, "D", {{"TUNIT", "'deg'"}});
    }
    writer.add_column("parallax", "D", {{"TUNIT", "'mas'"}});
    for (const char* name : {"pmra", "pmdec"}) {
        writer.add_column(name, "D", {{"TUNIT", "'mas.yr**-1'"}});
    }
    for (const char* name : {"phot_g_mean_mag", "phot_bp_mean_mag", "phot_rp_mean_mag"}) {
        writer.add_column(name, "E", {{"TUNIT", "'mag'"}});
    }
    writer.add_column("has_xp_sampled", "L", {{"TUCD", "'meta.code.status'"}});
    for (const CatalogueSource* source : answer_sources(query)) {
        // The archive's reals are doubles for the astrometry and floats for the magnitudes, NaN
        // for null.
        writer.integer(source->source_id, 8)
            .real(source->position.ra)
            .real(source->position.dec)
            .real(source->parallax)
            .real(source->pm_ra)
            .real(source->pm_dec)
            .single(source->g)
            .single(source->bp)
            .single(source->rp)
            .bytes(source->has_spectrum ? "T" : "F");
        writer.end_row();
    }
    return writer.file();
}

std::string FakeArchive::spectrum_answer(const std::string& ids) const {
    std::vector<std::int64_t> wanted;
    std::size_t start = 0;
    while (start < ids.size()) {
        const std::size_t end = std::min(ids.find(',', start), ids.size());
        wanted.push_back(std::stoll(ids.substr(start, end - start)));
        start = end + 1;
    }
    std::string csv;
    for (const CatalogueSource& source : sky_) {
        if (!source.has_spectrum ||
            std::find(wanted.begin(), wanted.end(), source.source_id) == wanted.end()) {
            continue;
        }
        if (csv.empty()) {
            csv = "source_id,solution_id,ra,dec,flux,flux_error\n";
        }
        const SampledSpectrum spectrum = spectrum_of(source.source_id);
        const auto list = [](const std::array<float, SampledSpectrum::samples>& values) {
            std::string text = "\"(";
            for (std::size_t i = 0; i < values.size(); ++i) {
                text += (i == 0 ? "" : ", ") + number(values[i]);
            }
            return text + ")\"";
        };
        csv += detail::integer_text(source.source_id) + ",4545469030156206080," +
               number(source.position.ra) + "," + number(source.position.dec) + "," +
               list(spectrum.flux) + "," + list(spectrum.flux_error) + "\n";
    }
    return csv;
}

namespace {

/// A number as VizieR writes a column of the format: fixed decimals in a field of the width,
/// with a sign or zeros in front where the column has them; empty for a null.
std::string vizier_fixed(double value, int width, int decimals, bool sign = false,
                         bool zeros = false) {
    if (!std::isfinite(value)) {
        return std::string(static_cast<std::size_t>(width), ' ');
    }
    std::array<char, 64> buffer{};
    const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), std::abs(value),
                                   std::chars_format::fixed, decimals)
                         .ptr;
    const std::string digits(buffer.data(), end);
    const std::string front = value < 0.0 ? "-" : (sign ? "+" : "");
    const std::size_t used = front.size() + digits.size();
    const std::size_t pad =
        used < static_cast<std::size_t>(width) ? static_cast<std::size_t>(width) - used : 0;
    return zeros ? front + std::string(pad, '0') + digits : std::string(pad, ' ') + front + digits;
}

/// A number as VizieR writes a column of format D14.7.
std::string vizier_exponent(float value) {
    if (!std::isfinite(value)) {
        return std::string(14, ' ');
    }
    std::array<char, 64> buffer{};
    const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(),
                                   static_cast<double>(value), std::chars_format::scientific, 7)
                         .ptr;
    std::string text(buffer.data(), end);
    return std::string(text.size() < 14 ? 14 - text.size() : 0, ' ') + text;
}

/// The lines of description that VizieR writes before a table: those the reader looks at.
std::string vizier_description(std::string_view table) {
    return "#\n#   VizieR Astronomical Server (a test's stand-in)\n#\n"
           "#INFO\tservice_protocol=ASU\t  IVOID of the protocol\n\n"
           "#RESOURCE=yCat_1355\n#Name: I/355\n#Coosys\tH_2016.000:\tICRS\n#Table\t" +
           std::string(table) + ":\n";
}

/// The source_ids of a constraint on Source: a range "first..last" or a list "a,b,c".
std::vector<std::pair<std::int64_t, std::int64_t>> vizier_sources(const std::string& text) {
    std::vector<std::pair<std::int64_t, std::int64_t>> ranges;
    if (const auto dots = text.find(".."); dots != std::string::npos) {
        ranges.emplace_back(std::stoll(text.substr(0, dots)), std::stoll(text.substr(dots + 2)));
        return ranges;
    }
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = std::min(text.find(',', start), text.size());
        const std::int64_t id = std::stoll(text.substr(start, end - start));
        ranges.emplace_back(id, id);
        start = end + 1;
    }
    return ranges;
}

} // namespace

std::string FakeArchive::vizier_answer(const std::string& body) const {
    const std::string table = form_value(body, "-source");
    if (table != detail::vizier_source_table && table != detail::vizier_spectrum_table) {
        return vizier_description("") + "#INFO\tError=Table or Catalog not found: " + table + "\n";
    }
    // The cone, if any: "ra +dec" in degrees and its radius in degrees. Without one, VizieR
    // applies only an equality on Source (as the fake does too, for want of a cone).
    const std::string centre_text = form_value(body, "-c");
    const bool cone = !centre_text.empty();
    const auto space = centre_text.find(' ');
    const SkyPosition centre = cone ? SkyPosition{std::stod(centre_text.substr(0, space)),
                                                  std::stod(centre_text.substr(space + 1))}
                                    : SkyPosition{};
    const double radius = cone ? std::stod(form_value(body, "-c.rd")) : 0.0;
    const auto sources = vizier_sources(form_value(body, "Source"));
    if (!cone && (sources.size() != 1 || sources.front().first != sources.front().second)) {
        throw std::runtime_error("a request to VizieR without a cone that is not by one Source");
    }
    const auto rows =
        std::min(static_cast<std::size_t>(std::stoull(form_value(body, "-out.max"))), row_limit_);
    const auto wanted = [&](const CatalogueSource& source) {
        return (!cone || starbench::angular_distance(centre, source.position) <= radius) &&
               std::any_of(sources.begin(), sources.end(), [&](const auto& range) {
                   return source.source_id >= range.first && source.source_id <= range.second;
               });
    };
    std::string answer;
    if (table == detail::vizier_source_table) {
        {
            const std::lock_guard lock(mutex_);
            auto& kept = const_cast<FakeArchive*>(this)->ranges_;
            kept.insert(kept.end(), sources.begin(), sources.end());
        }
        const std::string gmag = form_value(body, "Gmag");
        const double limit = gmag.starts_with("<=") ? std::stod(gmag.substr(2))
                                                    : std::numeric_limits<double>::infinity();
        std::vector<const CatalogueSource*> selected;
        for (const CatalogueSource& source : sky_) {
            if (wanted(source) && source.g <= limit) {
                selected.push_back(&source);
            }
        }
        std::sort(selected.begin(), selected.end(), [](const auto* a, const auto* b) {
            return a->g != b->g ? a->g < b->g : a->source_id < b->source_id;
        });
        if (selected.size() > rows) {
            selected.resize(rows);
        }
        answer = vizier_description(table);
        if (selected.empty()) {
            return answer + "\t\n";
        }
        answer += "Source\tRA_ICRS\tDE_ICRS\tPlx\tpmRA\tpmDE\tGmag\tBPmag\tRPmag\tXPsamp\n"
                  " \tdeg\tdeg\tmas\tmas/yr\tmas/yr\tmag\tmag\tmag\t\n"
                  "-------------------\t---------------\t---------------\t---------\t---------\t"
                  "---------\t---------\t---------\t---------\t-\n";
        for (const CatalogueSource* source : selected) {
            const std::string id = detail::integer_text(source->source_id);
            answer +=
                std::string(19 - id.size(), ' ') + id + "\t" +
                vizier_fixed(source->position.ra, 15, 11, false, true) + "\t" +
                vizier_fixed(source->position.dec, 15, 11, true, true) + "\t" +
                vizier_fixed(source->parallax, 9, 4) + "\t" + vizier_fixed(source->pm_ra, 9, 3) +
                "\t" + vizier_fixed(source->pm_dec, 9, 3) + "\t" + vizier_fixed(source->g, 9, 6) +
                "\t" + vizier_fixed(source->bp, 9, 6) + "\t" + vizier_fixed(source->rp, 9, 6) +
                "\t" + (source->has_spectrum ? "1" : "0") + "\n";
        }
        return answer;
    }
    answer = vizier_description(table);
    std::string lines;
    std::size_t count = 0;
    for (const CatalogueSource& source : sky_) {
        if (!source.has_spectrum || !wanted(source)) {
            continue;
        }
        const SampledSpectrum spectrum = spectrum_of(source.source_id);
        const std::string id = detail::integer_text(source.source_id);
        for (std::size_t i = 0; i < SampledSpectrum::samples && count < rows; ++i, ++count) {
            const auto wavelength = static_cast<int>(SampledSpectrum::wavelength(i));
            lines += std::string(19 - id.size(), ' ') + id + "\t " + std::to_string(wavelength) +
                     "\t" + vizier_exponent(spectrum.flux[i]) + "\t" +
                     vizier_exponent(spectrum.flux_error[i]) + "\n";
        }
    }
    if (lines.empty()) {
        return answer;
    }
    return answer +
           "Source\tlambda\tFlux\te_Flux\n \t \tW/m2/nm\tW/m2/nm\n"
           "-------------------\t----\t--------------\t--------------\n" +
           lines;
}

std::size_t FakeArchive::requests() const {
    const std::lock_guard lock(mutex_);
    return received_.size();
}

std::size_t FakeArchive::requests_to(std::string_view host) const {
    const std::lock_guard lock(mutex_);
    return static_cast<std::size_t>(
        std::count_if(
            received_.begin(), received_.end(),
            [&](const HttpRequest& request) { return detail::url_host(request.url) == host; }) +
        std::count_if(parts_.begin(), parts_.end(), [&](const HttpPartRequest& request) {
            return detail::url_host(request.url) == host;
        }));
}

std::size_t FakeArchive::vizier_tile_requests() const {
    const std::lock_guard lock(mutex_);
    return static_cast<std::size_t>(
        std::count_if(received_.begin(), received_.end(), [](const HttpRequest& request) {
            return request.url.ends_with("/viz-bin/asu-tsv") &&
                   form_value(request.body, "-source") == detail::vizier_source_table;
        }));
}

std::size_t FakeArchive::vizier_spectrum_requests() const {
    const std::lock_guard lock(mutex_);
    return static_cast<std::size_t>(
        std::count_if(received_.begin(), received_.end(), [](const HttpRequest& request) {
            return request.url.ends_with("/viz-bin/asu-tsv") &&
                   form_value(request.body, "-source") == detail::vizier_spectrum_table;
        }));
}

std::size_t FakeArchive::tile_requests() const {
    const std::lock_guard lock(mutex_);
    return static_cast<std::size_t>(
        std::count_if(received_.begin(), received_.end(), [](const HttpRequest& request) {
            return request.url == detail::gaia_tap_url;
        }));
}

std::size_t FakeArchive::spectrum_requests() const {
    const std::lock_guard lock(mutex_);
    return static_cast<std::size_t>(
        std::count_if(received_.begin(), received_.end(), [](const HttpRequest& request) {
            return request.url == detail::gaia_datalink_url;
        }));
}

std::size_t FakeArchive::requests_with_format(std::string_view format) const {
    const std::lock_guard lock(mutex_);
    return static_cast<std::size_t>(
        std::count_if(received_.begin(), received_.end(), [&](const HttpRequest& request) {
            return request.url == detail::gaia_tap_url &&
                   form_value(request.body, "FORMAT") == format;
        }));
}

std::size_t FakeArchive::fits_requests() const { return requests_with_format("fits"); }

std::size_t FakeArchive::csv_requests() const { return requests_with_format("csv"); }

std::vector<std::pair<std::int64_t, std::int64_t>> FakeArchive::ranges() const {
    const std::lock_guard lock(mutex_);
    return ranges_;
}

std::vector<std::int64_t> FakeArchive::requested_tiles() const {
    std::vector<std::int64_t> tiles;
    for (const auto& [first, last] : ranges()) {
        for (std::int64_t tile = detail::pixel_of_source_id(6, first);
             tile <= detail::pixel_of_source_id(6, last); ++tile) {
            tiles.push_back(tile);
        }
    }
    return tiles;
}

std::vector<HttpRequest> FakeArchive::received() const {
    const std::lock_guard lock(mutex_);
    return received_;
}

void FakeArchive::reset_counts() {
    const std::lock_guard lock(mutex_);
    received_.clear();
    ranges_.clear();
    parts_.clear();
}

std::vector<std::int64_t> expected_ids(const std::vector<CatalogueSource>& sky,
                                       const ConeQuery& query) {
    std::vector<const CatalogueSource*> selected;
    for (const CatalogueSource& source : sky) {
        const SkyPosition position =
            query.epoch ? position_at_epoch(source, *query.epoch) : source.position;
        if (source.g <= query.magnitude_limit &&
            starbench::angular_distance(query.centre, position) <= query.radius) {
            selected.push_back(&source);
        }
    }
    std::sort(selected.begin(), selected.end(), [](const auto* a, const auto* b) {
        return a->g != b->g ? a->g < b->g : a->source_id < b->source_id;
    });
    if (query.max_sources > 0 && selected.size() > query.max_sources) {
        selected.resize(query.max_sources);
    }
    std::vector<std::int64_t> ids;
    for (const CatalogueSource* source : selected) {
        ids.push_back(source->source_id);
    }
    return ids;
}

} // namespace starbench::test
