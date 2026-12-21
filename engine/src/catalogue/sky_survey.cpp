// SPDX-License-Identifier: GPL-3.0-or-later

// All-sky surveys fetched from hips2fits (starbench/sky_survey.h). The FITS answer is read from
// the FITS Standard, version 4.0 (IAU FITS Working Group, 2018 July 22): 2880-byte blocks
// (3.1), keyword records (4.1.2, read with parse_value_field of io/header_text.h), the primary
// header and its data (4.4.1.1), big-endian IEEE-754 reals (5.3); the world coordinates with
// read_world_coordinates (starbench/world_coordinates.h).
//
// Sources: the description of the service, "hips2fits", CDS, Strasbourg,
// https://alasky.cds.unistra.fr/hips-image-services/hips2fits (its parameters hips, width,
// height, format and wcs, the limit of 50 million pixels, the acknowledgement it asks for); the
// properties of the HiPS, https://alasky.cds.unistra.fr/FinkbeinerHalpha/properties (order 3,
// tiles of 128 pixels, so HEALPix pixels of order 10, about 3.4 arcminutes; ODbL-1.0; DOI
// 10.26093/cds/aladin/3a4t-avb); the map itself, D. P. Finkbeiner, "A Full-Sky H-alpha Template
// for Microwave Foreground Prediction", ApJS 146, 407 (2003), section 3 (smoothed to 6
// arcminutes FWHM; WHAM at 1 degree where neither VTSS nor SHASSA covers; rayleighs). Read as
// well, for the comparison in docs/architecture.md: src/setiastro/saspro/survey_gradient.py of
// Seti Astro Suite Pro by Franklin Marek (GPL-3.0), which reads HiPS tiles itself; no code of it
// is used.

#include "catalogue/fits_table.h"
#include "catalogue/gaia_archive.h"
#include "catalogue/service_chain.h"
#include "frames/acquisition.h"
#include "io/header_text.h"
#include "text/number_text.h"

#include <starbench/sky_survey.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numbers>
#include <span>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace starbench {

namespace {

constexpr std::size_t record_size = 80;
constexpr std::size_t block_size = 2880;
/// Pixels to spare on every side of a cutout, and points along each edge of the image.
constexpr double cutout_margin = 2.0;
constexpr int edge_points = 32;
/// The longest side of a cutout this code asks for: the 1024 of the grid rule and its margins,
/// with room for the shape of a turned field.
constexpr std::size_t longest_cutout = 2048;
/// The time limits of a request: the connection, a silence, the whole request.
constexpr std::chrono::seconds connect_limit{10};
constexpr std::chrono::seconds silence_limit{60};
constexpr std::chrono::seconds whole_limit{120};

const std::vector<SkySurvey> surveys{
    SkySurvey{
        .identifier = "halpha_survey",
        .label = "H-alpha all-sky map",
        .name = "the H-alpha all-sky map of Finkbeiner (2003)",
        .hips = "CDS/P/Finkbeiner",
        .unit = "rayleighs",
        .finest = 360.0,
        .coarsest = 3600.0,
        .finest_where = "where the surveys VTSS or SHASSA cover the sky",
        .coarsest_where = "where only WHAM does",
        .band = SurveyBand::h_alpha,
        .author = "D. P. Finkbeiner (ApJS 146, 407, 2003), from the surveys VTSS, SHASSA and "
                  "WHAM",
        // As NASA's SkyView states it for the map.
        .terms = "public domain",
        .address = "https://ui.adsabs.harvard.edu/abs/2003ApJS..146..407F",
        .hips_licence = "ODbL-1.0",
        .hips_address = "https://doi.org/10.26093/cds/aladin/3a4t-avb",
    },
};

/// A degree in radians.
constexpr double radian = std::numbers::pi / 180.0;

/// The position of the sky in the tangent plane at the centre, in degrees: xi towards the east,
/// eta towards the north (the standard coordinates).
std::array<double, 2> standard_coordinates(const SkyPosition& centre, const SkyPosition& at) {
    const double a0 = centre.ra * radian;
    const double d0 = centre.dec * radian;
    const double a = at.ra * radian;
    const double d = at.dec * radian;
    const double cosine =
        std::sin(d) * std::sin(d0) + std::cos(d) * std::cos(d0) * std::cos(a - a0);
    const double xi = std::cos(d) * std::sin(a - a0) / cosine;
    const double eta =
        (std::sin(d) * std::cos(d0) - std::cos(d) * std::sin(d0) * std::cos(a - a0)) / cosine;
    return {xi / radian, eta / radian};
}

std::uint64_t fnv_hash(std::string_view text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char c : text) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::string hex_text(std::uint64_t value) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string text(16, '0');
    for (std::size_t i = 0; i < 16; ++i) {
        text[15 - i] = digits[value & 15U];
        value >>= 4U;
    }
    return text;
}

std::optional<std::string> read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

/// Writes under a temporary name and renames it over the file; a cache that cannot be written
/// is left as it is.
void write_cache_file(const std::filesystem::path& path, std::string_view bytes) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) {
        return;
    }
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!stream) {
            stream.close();
            std::filesystem::remove(temporary, error);
            return;
        }
    }
    std::filesystem::rename(temporary, path, error);
    if (error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
    }
}

/// Removes the answers used longest ago while the folder holds more than the budget.
void trim_cache(const std::filesystem::path& folder) {
    struct Entry {
        std::filesystem::path path;
        std::filesystem::file_time_type used;
        std::uintmax_t size = 0;
    };
    std::vector<Entry> entries;
    std::uintmax_t total = 0;
    std::error_code error;
    for (const auto& item : std::filesystem::directory_iterator(folder, error)) {
        if (item.path().extension() != ".fits") {
            continue;
        }
        std::error_code ignored;
        Entry entry{item.path(), item.last_write_time(ignored), item.file_size(ignored)};
        total += entry.size;
        entries.push_back(std::move(entry));
    }
    std::sort(entries.begin(), entries.end(),
              [](const Entry& a, const Entry& b) { return a.used < b.used; });
    for (const Entry& entry : entries) {
        if (total <= survey_cache_budget) {
            break;
        }
        std::error_code ignored;
        if (std::filesystem::remove(entry.path, ignored)) {
            total -= entry.size;
        }
    }
}

/// A big-endian real of BITPIX -32 or -64.
double big_endian_real(const char* bytes, int bitpix) {
    const std::size_t size = bitpix == -32 ? 4 : 8;
    std::uint64_t bits = 0;
    for (std::size_t i = 0; i < size; ++i) {
        bits = (bits << 8U) | static_cast<unsigned char>(bytes[i]);
    }
    if (bitpix == -32) {
        return static_cast<double>(std::bit_cast<float>(static_cast<std::uint32_t>(bits)));
    }
    return std::bit_cast<double>(bits);
}

std::optional<double> real_value(const HeaderValue& value) {
    if (const auto* real = std::get_if<double>(&value)) {
        return *real;
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        return static_cast<double>(*integer);
    }
    return std::nullopt;
}

std::optional<double> keyword_real(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == name) {
            return real_value(keyword.value);
        }
    }
    return std::nullopt;
}

/// What an answer that is not a cutout says: the title and description of the service's JSON
/// error, or the start of the text.
std::string answer_text(const HttpResponse& response) {
    const auto field = [&](std::string_view key) -> std::string {
        const std::string quoted = "\"" + std::string(key) + "\"";
        std::size_t at = response.body.find(quoted);
        if (at == std::string::npos) {
            return {};
        }
        at = response.body.find('"', response.body.find(':', at + quoted.size()));
        if (at == std::string::npos) {
            return {};
        }
        std::string text;
        for (std::size_t i = at + 1; i < response.body.size() && response.body[i] != '"'; ++i) {
            if (response.body[i] == '\\' && i + 1 < response.body.size()) {
                ++i;
            }
            text.push_back(response.body[i]);
        }
        return text;
    };
    std::string said = field("title");
    const std::string description = field("description");
    if (!description.empty()) {
        said += (said.empty() ? "" : ": ") + description;
    }
    if (said.empty()) {
        said = response.body.substr(0, 200);
    }
    std::string clean;
    for (const char c : said) {
        clean.push_back(c >= 32 && c < 127 ? c : ' ');
    }
    return clean;
}

std::string capitalised_first(std::string text) {
    if (!text.empty() && text.front() >= 'a' && text.front() <= 'z') {
        text.front() = static_cast<char>(text.front() - 'a' + 'A');
    }
    return text;
}

void say(const QueryControl& control, const std::string& text) {
    if (control.progress) {
        control.progress(text);
    }
}

/// The cutout with the unit of the survey in its header.
Image with_unit(Image image, const SkySurvey& survey) {
    image.metadata().keywords.push_back(
        {"BUNIT", std::string(survey.unit), std::string(survey.hips) + " through hips2fits"});
    return image;
}

} // namespace

const std::vector<SkySurvey>& sky_surveys() { return surveys; }

std::vector<Credit> survey_credits(const SkySurvey& survey, std::string_view part) {
    return {Credit{.kind = CreditKind::data,
                   .work = std::string(survey.label),
                   .program = {},
                   .author = std::string(survey.author),
                   .licence = std::string(survey.terms),
                   .address = std::string(survey.address),
                   .part = std::string(part)},
            Credit{.kind = CreditKind::data,
                   .work = "its HiPS " + std::string(survey.hips) +
                           " and the cutout service "
                           "hips2fits",
                   .program = {},
                   .author = "CDS, Strasbourg (CNRS/Unistra)",
                   .licence = std::string(survey.hips_licence),
                   .address = std::string(survey.hips_address),
                   .part = std::string(part)}};
}

const SkySurvey* find_sky_survey(std::string_view identifier) {
    for (const SkySurvey& survey : surveys) {
        if (survey.identifier == identifier) {
            return &survey;
        }
    }
    return nullptr;
}

double survey_pixel_scale(const SkySurvey& survey, double longer_side) {
    return std::max(survey.finest / 2.0,
                    longer_side * 3600.0 / static_cast<double>(most_cutout_side));
}

std::array<double, 2> field_extent(const WorldCoordinates& solution, std::size_t width,
                                   std::size_t height) {
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    return {angular_distance(solution.pixel_to_sky({0.0, h / 2.0}),
                             solution.pixel_to_sky({w, h / 2.0})),
            angular_distance(solution.pixel_to_sky({w / 2.0, 0.0}),
                             solution.pixel_to_sky({w / 2.0, h}))};
}

SurveyCutoutRequest survey_cutout_request(const SkySurvey& survey, const WorldCoordinates& solution,
                                          std::size_t width, std::size_t height) {
    if (!solution.valid() || width == 0 || height == 0) {
        throw std::invalid_argument("a cutout needs an image with a valid solution");
    }
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    const SkyPosition centre = solution.field_centre(width, height);
    const std::array<double, 2> extent = field_extent(solution, width, height);
    const double pixel = survey_pixel_scale(survey, std::max(extent[0], extent[1])) / 3600.0;

    // The image's linear map at its centre, in the tangent plane there: its orientation and
    // parity, scaled to the cutout's pixel.
    const auto plane_at = [&](double x, double y) {
        return standard_coordinates(centre, solution.pixel_to_sky({x, y}));
    };
    const double step = 0.5;
    const auto east = plane_at(w / 2.0 + step, h / 2.0);
    const auto west = plane_at(w / 2.0 - step, h / 2.0);
    const auto south = plane_at(w / 2.0, h / 2.0 + step);
    const auto north = plane_at(w / 2.0, h / 2.0 - step);
    std::array<double, 4> matrix{
        (east[0] - west[0]) / (2.0 * step), (south[0] - north[0]) / (2.0 * step),
        (east[1] - west[1]) / (2.0 * step), (south[1] - north[1]) / (2.0 * step)};
    const double scale = std::sqrt(std::abs(matrix[0] * matrix[3] - matrix[1] * matrix[2]));
    if (!(scale > 0.0) || !std::isfinite(scale)) {
        throw std::invalid_argument("the image's solution has no scale at its centre");
    }
    for (double& value : matrix) {
        value *= pixel / scale;
    }

    SurveyCutoutRequest request;
    request.survey = std::string(survey.identifier);
    request.grid.reference = centre;
    request.grid.matrix = matrix;
    // The extent of the image on the grid, from the reference pixel.
    double half_x = 0.0;
    double half_y = 0.0;
    for (int k = 0; k <= edge_points; ++k) {
        const double t = static_cast<double>(k) / edge_points;
        for (const PixelPosition at : {PixelPosition{t * w, 0.0}, PixelPosition{t * w, h},
                                       PixelPosition{0.0, t * h}, PixelPosition{w, t * h}}) {
            const auto there = request.grid.sky_to_pixel(solution.pixel_to_sky(at));
            if (!there) {
                throw std::invalid_argument("the image's field is too wide for one cutout");
            }
            half_x = std::max(half_x, std::abs(there->x));
            half_y = std::max(half_y, std::abs(there->y));
        }
    }
    request.width = 2 * static_cast<std::size_t>(std::ceil(half_x + cutout_margin));
    request.height = 2 * static_cast<std::size_t>(std::ceil(half_y + cutout_margin));
    if (request.width > longest_cutout || request.height > longest_cutout) {
        throw std::invalid_argument("the image's field is too wide for one cutout");
    }
    request.grid.reference_pixel = {static_cast<double>(request.width) / 2.0,
                                    static_cast<double>(request.height) / 2.0};
    return request;
}

std::string survey_cutout_query(const SkySurvey& survey, const SurveyCutoutRequest& request) {
    const auto real = [](double value) { return detail::shortest_real_text(value); };
    const WorldCoordinates& grid = request.grid;
    double ra = std::fmod(grid.reference.ra, 360.0);
    if (ra < 0.0) {
        ra += 360.0;
    }
    // CRPIX in FITS counts from 1 at the centre of the first pixel (Starbench's 0.5).
    const std::string wcs =
        "{\"NAXIS1\":" + std::to_string(request.width) +
        ",\"NAXIS2\":" + std::to_string(request.height) +
        ",\"CTYPE1\":\"RA---TAN\",\"CTYPE2\":\"DEC--TAN\",\"CRVAL1\":" + real(ra) +
        ",\"CRVAL2\":" + real(grid.reference.dec) +
        ",\"CRPIX1\":" + real(grid.reference_pixel.x + 0.5) +
        ",\"CRPIX2\":" + real(grid.reference_pixel.y + 0.5) + ",\"CD1_1\":" + real(grid.matrix[0]) +
        ",\"CD1_2\":" + real(grid.matrix[1]) + ",\"CD2_1\":" + real(grid.matrix[2]) +
        ",\"CD2_2\":" + real(grid.matrix[3]) + "}";
    return "hips=" + detail::form_encode(survey.hips) + "&width=" + std::to_string(request.width) +
           "&height=" + std::to_string(request.height) +
           "&format=fits&wcs=" + detail::form_encode(wcs);
}

std::filesystem::path survey_cache_file(const std::filesystem::path& cache_folder,
                                        const SurveyCutoutRequest& request) {
    const SkySurvey* survey = find_sky_survey(request.survey);
    if (survey == nullptr) {
        throw std::invalid_argument("there is no survey " + request.survey);
    }
    std::string name(survey->hips);
    std::replace(name.begin(), name.end(), '/', '_');
    return cache_folder / "surveys" /
           (name + "-" + hex_text(fnv_hash(survey_cutout_query(*survey, request))) + ".fits");
}

std::string survey_cutout_url(const SkySurvey& survey, const SurveyCutoutRequest& request,
                              std::string_view host) {
    return "https://" + std::string(host) + "/hips-image-services/hips2fits?" +
           survey_cutout_query(survey, request);
}

Image read_survey_cutout(std::string_view bytes, const SurveyCutoutRequest& request) {
    if (!detail::is_fits_file(bytes)) {
        throw CatalogueError("the answer is not a FITS file");
    }
    ImageMetadata metadata;
    std::size_t at = 0;
    bool ended = false;
    for (; at + record_size <= bytes.size(); at += record_size) {
        const std::string_view record = bytes.substr(at, record_size);
        const std::string name(detail::trim_right(record.substr(0, 8)));
        if (name == "END") {
            ended = true;
            at += record_size;
            break;
        }
        if (record.substr(8, 2) != "= " || detail::is_commentary_name(name)) {
            continue;
        }
        detail::ParsedValue parsed = detail::parse_value_field(record.substr(10));
        metadata.keywords.push_back({name, std::move(parsed.value), std::move(parsed.comment)});
    }
    if (!ended) {
        throw CatalogueError("the answer ended within the header of the FITS file");
    }
    const std::size_t data_start = (at + block_size - 1) / block_size * block_size;
    const auto bitpix = keyword_real(metadata, "BITPIX");
    const auto axes = keyword_real(metadata, "NAXIS");
    const auto width = keyword_real(metadata, "NAXIS1");
    const auto height = keyword_real(metadata, "NAXIS2");
    if (!bitpix || (*bitpix != -32.0 && *bitpix != -64.0)) {
        throw CatalogueError("the FITS file does not hold floating-point samples");
    }
    if (!axes || *axes != 2.0 || !width || !height ||
        *width != static_cast<double>(request.width) ||
        *height != static_cast<double>(request.height)) {
        throw CatalogueError("the FITS file does not hold an image of the size asked for");
    }
    const WorldCoordinatesReading reading = read_world_coordinates(metadata);
    if (!reading.solution) {
        throw CatalogueError(
            "the FITS file has no world coordinates that can be read" +
            (reading.problem.empty() ? std::string() : " (" + reading.problem + ")"));
    }
    const WorldCoordinates& sent = *reading.solution;
    const WorldCoordinates& asked = request.grid;
    const double pixel =
        std::sqrt(std::abs(asked.matrix[0] * asked.matrix[3] - asked.matrix[1] * asked.matrix[2]));
    bool same = angular_distance(sent.reference, asked.reference) < 1e-6 &&
                std::abs(sent.reference_pixel.x - asked.reference_pixel.x) < 1e-6 &&
                std::abs(sent.reference_pixel.y - asked.reference_pixel.y) < 1e-6 &&
                sent.distortion.empty();
    for (std::size_t i = 0; i < 4; ++i) {
        same = same && std::abs(sent.matrix[i] - asked.matrix[i]) < 1e-9 * pixel;
    }
    if (!same) {
        throw CatalogueError("the FITS file holds another grid than the one asked for");
    }
    const int sample_bytes = *bitpix == -32.0 ? 4 : 8;
    const std::size_t samples = request.width * request.height;
    if (bytes.size() < data_start + samples * static_cast<std::size_t>(sample_bytes)) {
        throw CatalogueError("the answer ended within the samples of the FITS file");
    }
    const double scale = keyword_real(metadata, "BSCALE").value_or(1.0);
    const double zero = keyword_real(metadata, "BZERO").value_or(0.0);
    Image image(request.width, request.height, 1);
    float* plane = image.plane(0).data();
    const char* data = bytes.data() + data_start;
    for (std::size_t i = 0; i < samples; ++i) {
        const double value = big_endian_real(data + i * static_cast<std::size_t>(sample_bytes),
                                             static_cast<int>(*bitpix));
        plane[i] = static_cast<float>(zero + scale * value);
    }
    write_world_coordinates(image.metadata(), asked);
    return image;
}

SurveyCutout fetch_survey_cutout(const CatalogueSettings& settings,
                                 const SurveyCutoutRequest& request, const QueryControl& control) {
    const SkySurvey* survey = find_sky_survey(request.survey);
    if (survey == nullptr) {
        throw std::invalid_argument("there is no survey " + request.survey);
    }
    const auto cancelled = [&] {
        return control.cancel != nullptr && control.cancel->load(std::memory_order_relaxed);
    };
    if (cancelled()) {
        throw CatalogueCancelled();
    }
    const std::filesystem::path file = settings.cache_folder.empty()
                                           ? std::filesystem::path()
                                           : survey_cache_file(settings.cache_folder, request);
    if (!file.empty()) {
        if (const auto kept = read_file(file)) {
            try {
                Image image = read_survey_cutout(*kept, request);
                std::error_code ignored;
                std::filesystem::last_write_time(
                    file, std::filesystem::file_time_type::clock::now(), ignored);
                say(control, "Took " + std::string(survey->name) +
                                 " for this field from the cache; nothing was sent.");
                return SurveyCutout{with_unit(std::move(image), *survey), true, {}};
            } catch (const CatalogueError&) {
                // A damaged file is asked for again.
            }
        }
    }

    const std::string field = "the field around RA " +
                              detail::number_text(request.grid.reference.ra) + "°, Dec " +
                              detail::number_text(request.grid.reference.dec) + "°";
    if (settings.transport == nullptr) {
        throw CatalogueError(
            capitalised_first(std::string(survey->name)) + " for " + field +
            " is not in the cache, and "
            "online queries are off. Allow them (in the program in Edit > Settings > Star "
            "Catalogue, on the command line without --offline, in Python with online=True), or "
            "choose an image as the reference.");
    }
    const double pixel = std::sqrt(std::abs(request.grid.matrix[0] * request.grid.matrix[3] -
                                            request.grid.matrix[1] * request.grid.matrix[2]));
    OnlineQueryNotice notice;
    notice.centre = request.grid.reference;
    notice.width = pixel * static_cast<double>(request.width);
    notice.height = pixel * static_cast<double>(request.height);
    notice.radius = 0.5 * std::hypot(notice.width, notice.height);
    notice.host = std::string(survey_cutout_hosts.front());
    for (const std::string_view host : survey_cutout_hosts) {
        notice.hosts.emplace_back(host);
    }
    notice.survey = std::string(survey->name);
    if (settings.permit_online && !settings.permit_online(notice)) {
        throw CatalogueError(capitalised_first(std::string(survey->name)) + " for " + field +
                             " is not in the cache, and the online query was not allowed.");
    }
    say(control,
        "Asking " + std::string(survey_cutout_service) + " (" + notice.host + ") for " +
            std::string(survey->name) + " (" + std::string(survey->hips) +
            "): sent are the centre of the field, RA " + detail::number_text(notice.centre.ra) +
            "°, Dec " + detail::number_text(notice.centre.dec) + "°, its size, " +
            detail::number_text(notice.width) + "° x " + detail::number_text(notice.height) +
            "°, and its orientation, with the name and version of Starbench.");

    std::string failures;
    for (const std::string_view host : survey_cutout_hosts) {
        HttpRequest http;
        http.url = survey_cutout_url(*survey, request, host);
        http.connect_limit = connect_limit;
        http.silence_limit = silence_limit;
        http.time_limit = whole_limit;
        HttpResponse response;
        try {
            response = settings.transport->get(http, control.cancel);
        } catch (const CatalogueCancelled&) {
            throw;
        } catch (const CatalogueError& error) {
            failures += (failures.empty() ? "" : "; ") + std::string(host) + ": " + error.what();
            continue;
        }
        if (response.status >= 500 || response.status == 0) {
            // A fault of the service's own: its mirror may answer.
            failures += (failures.empty() ? "" : "; ") + std::string(host) + ": HTTP " +
                        std::to_string(response.status) + ", " + answer_text(response);
            continue;
        }
        if (response.status != 200) {
            throw CatalogueError(capitalised_first(std::string(survey_cutout_service)) + " (" +
                                 std::string(host) + ") refused the request for " +
                                 std::string(survey->name) + " (HTTP " +
                                 std::to_string(response.status) + "): " + answer_text(response));
        }
        Image image;
        try {
            image = read_survey_cutout(response.body, request);
        } catch (const CatalogueError& error) {
            failures += (failures.empty() ? "" : "; ") + std::string(host) + ": " + error.what();
            continue;
        }
        if (!file.empty()) {
            write_cache_file(file, response.body);
            trim_cache(file.parent_path());
        }
        say(control, capitalised_first(std::string(survey_cutout_service)) + " (" +
                         std::string(host) + ") sent " +
                         detail::number_text(static_cast<double>(response.body.size()) / 1000.0) +
                         " kB" + (file.empty() ? "." : ", kept in the cache."));
        return SurveyCutout{with_unit(std::move(image), *survey), false, std::string(host)};
    }
    if (cancelled()) {
        throw CatalogueCancelled();
    }
    throw CatalogueServiceError(capitalised_first(std::string(survey_cutout_service)) +
                                " could not give " + std::string(survey->name) + " for " + field +
                                " (" + failures +
                                "). Try again later, or choose an image as the reference.");
}

std::optional<double> fine_variance_share(const Image& cutout, std::size_t left, std::size_t top,
                                          std::size_t right, std::size_t bottom) {
    const std::size_t width = cutout.width();
    const std::span<const float> plane = cutout.plane(0);
    const auto value = [&](std::size_t x, std::size_t y) {
        return static_cast<double>(plane[y * width + x]);
    };
    // The plane a + b x + c y by least squares over the finite samples.
    std::array<double, 9> normal{};
    std::array<double, 3> right_side{};
    std::size_t count = 0;
    for (std::size_t y = top; y < bottom; ++y) {
        for (std::size_t x = left; x < right; ++x) {
            const double v = value(x, y);
            if (!std::isfinite(v)) {
                continue;
            }
            const std::array<double, 3> basis{1.0, static_cast<double>(x), static_cast<double>(y)};
            for (std::size_t i = 0; i < 3; ++i) {
                for (std::size_t j = 0; j < 3; ++j) {
                    normal[i * 3 + j] += basis[i] * basis[j];
                }
                right_side[i] += basis[i] * v;
            }
            ++count;
        }
    }
    if (count < 16) {
        return std::nullopt;
    }
    // Cramer's rule for the 3 x 3 system.
    const auto determinant = [](const std::array<double, 9>& m) {
        return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) +
               m[2] * (m[3] * m[7] - m[4] * m[6]);
    };
    const double whole = determinant(normal);
    std::array<double, 3> coefficients{};
    if (std::abs(whole) > 0.0) {
        for (std::size_t k = 0; k < 3; ++k) {
            std::array<double, 9> replaced = normal;
            for (std::size_t i = 0; i < 3; ++i) {
                replaced[i * 3 + k] = right_side[i];
            }
            coefficients[k] = determinant(replaced) / whole;
        }
    } else {
        coefficients[0] = right_side[0] / static_cast<double>(count);
    }
    double about_plane = 0.0;
    double fine = 0.0;
    std::size_t fine_count = 0;
    for (std::size_t y = top; y < bottom; ++y) {
        for (std::size_t x = left; x < right; ++x) {
            const double v = value(x, y);
            if (!std::isfinite(v)) {
                continue;
            }
            const double residual = v - coefficients[0] - coefficients[1] * static_cast<double>(x) -
                                    coefficients[2] * static_cast<double>(y);
            about_plane += residual * residual;
            if (x == left || y == top || x + 1 >= right || y + 1 >= bottom) {
                continue;
            }
            double sum = 0.0;
            bool complete = true;
            for (int dy = -1; dy <= 1 && complete; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) {
                        continue;
                    }
                    const double n = value(x + static_cast<std::size_t>(dx + 1) - 1,
                                           y + static_cast<std::size_t>(dy + 1) - 1);
                    if (!std::isfinite(n)) {
                        complete = false;
                        break;
                    }
                    sum += n;
                }
            }
            if (complete) {
                const double difference = v - sum / 8.0;
                fine += difference * difference;
                ++fine_count;
            }
        }
    }
    if (fine_count < 16 || !(about_plane > 0.0)) {
        return std::nullopt;
    }
    return std::log10((fine / static_cast<double>(fine_count)) /
                      (about_plane / static_cast<double>(count)));
}

SurveyResolution survey_resolution(const Image& cutout, const SkySurvey& survey,
                                   double pixel_scale) {
    if (cutout.channels() != 1 || !(pixel_scale <= survey.finest / 2.0 * 1.001)) {
        return SurveyResolution::unknown;
    }
    const std::size_t w = cutout.width();
    const std::size_t h = cutout.height();
    const auto whole = fine_variance_share(cutout, 0, 0, w, h);
    if (!whole) {
        return SurveyResolution::unknown;
    }
    if (*whole < fine_share_limit) {
        return SurveyResolution::coarsest;
    }
    for (std::size_t qy = 0; qy < 2; ++qy) {
        for (std::size_t qx = 0; qx < 2; ++qx) {
            const auto quarter = fine_variance_share(cutout, qx * w / 2, qy * h / 2,
                                                     (qx + 1) * w / 2, (qy + 1) * h / 2);
            if (quarter && *quarter < fine_share_limit) {
                return SurveyResolution::mixed;
            }
        }
    }
    return SurveyResolution::finest;
}

void write_beam(ImageMetadata& metadata, double fwhm) {
    std::erase_if(metadata.keywords, [](const HeaderKeyword& keyword) {
        return keyword.name == "BMAJ" || keyword.name == "BMIN" || keyword.name == "BPA";
    });
    metadata.keywords.push_back({"BMAJ", fwhm / 3600.0, "[deg] resolution, FWHM"});
    metadata.keywords.push_back({"BMIN", fwhm / 3600.0, "[deg] resolution, FWHM"});
}

std::optional<double> read_beam(const ImageMetadata& metadata) {
    const auto major = keyword_real(metadata, "BMAJ");
    if (!major || !(*major > 0.0) || !std::isfinite(*major)) {
        return std::nullopt;
    }
    const auto minor = keyword_real(metadata, "BMIN");
    const double fwhm =
        minor && *minor > 0.0 && std::isfinite(*minor) ? std::sqrt(*major * *minor) : *major;
    return fwhm * 3600.0;
}

} // namespace starbench
