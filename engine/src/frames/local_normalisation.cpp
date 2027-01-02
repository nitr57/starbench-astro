// SPDX-License-Identifier: GPL-3.0-or-later

// Local normalisation of registered frames (starbench/local_normalisation.h): the star-signal
// weight, the reference, the model of each frame from the steps of frames/normalisation_model.h,
// and the data files.
//
// Sources. The per-pixel map v' = A (v - C) + B, with B a coarse matrix interpolated by a cubic
// B-spline and A a relative scale from star photometry, is the one the class reference of
// LocalNormalizationData in the PCL documentation of PixInsight describes (Pleiades Astrophoto,
// https://pixinsight.com/developer/pcl/doc/html/classpcl_1_1LocalNormalizationData.html).
// D. M. Bramich et al. (2012), https://arxiv.org/abs/1210.2926, discuss spatial variation in
// photometric scale and sky background. LocalNormalisationOptions defines Starbench's controls
// and defaults. The large-scale backgrounds come from
// the multiscale median transform (J.-L. Starck, F. Murtagh, B. Pirenne and
// M. Albrecht, "Astronomical image compression based on noise suppression", PASP 108 (1996), 446;
// J.-L. Starck, F. Murtagh and J. Fadili, "Sparse Image and Signal Processing", Cambridge
// University Press 2010) on robust cell statistics (E. Bertin and S. Arnouts, A&AS 117 (1996),
// 393); the mean ratio of star fluxes after robust Chauvenet rejection (M. P. Maples et al., ApJS
// 238 (2018), 2); the correction of those ratios for the light outside the aperture, from bright
// single stars measured again in a larger one, is the aperture correction of stellar photometry
// (P. B. Stetson, "On the growth-curve method for calibrating stellar photometry with CCDs", PASP
// 102 (1990), 932); the star-signal weight follows J. Conejero, E. L. Radice and R. Sartori, "New
// Image Weighting Algorithms in PixInsight", PixInsight Reference Documentation, Pleiades
// Astrophoto 2022, https://pixinsight.com/doc/docs/ImageWeighting/ImageWeighting.html.
// See docs/methods/normalisation-model.md for which source each step rests on.

#include "io/format.h"
#include <starbench/local_normalisation.h>

#include "external/json.h"
#include "external/sha256.h"
#include "frames/acquisition.h"
#include "frames/integration_frames.h"
#include "frames/normalisation_model.h"
#include "process/parallel.h"
#include "spectra/star_photometry_detail.h"
#include "text/number_text.h"

#include <starbench/calibration.h>
#include <starbench/history.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/psf_signal.h>
#include <starbench/version.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <numbers>
#include <random>
#include <set>
#include <sstream>
#include <utility>

namespace starbench {

namespace {

constexpr double nan = std::numeric_limits<double>::quiet_NaN();

/// Half the full width at a tenth of the maximum of a Gaussian profile, in FWHMs:
/// sqrt(ln 10 / ln 2) / 2.
const double half_tenth_width = 0.5 * std::sqrt(std::numbers::ln10 / std::numbers::ln2);

/// The stars of the reference and of a frame are paired within this distance in pixels.
constexpr double pairing_radius = 4.0;

/// The background that the star signal compares with is made at this scale.
constexpr std::size_t star_signal_background_scale = 256;

/// The format of the data files: 2.0 adds the slopes of the brightness scale, which a reader of
/// 1.x would leave out; it reads 1.x as a constant scale. 2.1 adds the fingerprint of the frame,
/// which a reader of 2.0 leaves out and a file may lack.
constexpr std::string_view data_format_name = "starbench-local-normalisation";
constexpr int format_major = 2;
constexpr int format_minor = 1;
constexpr int oldest_major = 1;
/// What a file may hold: the most pixels each way, channels, pixels of the scale, nodes per
/// scale and stars.
constexpr std::size_t most_file_pixels = std::size_t{1} << 20U;
constexpr std::size_t most_file_channels = 64;
constexpr std::size_t most_file_scale = 8192;
constexpr std::size_t most_file_samples = 32;
constexpr std::size_t most_file_stars = std::size_t{1} << 30U;

/// k at the corners of the frame of width x height pixels where it is smallest, for k at the
/// middle and the slopes: the bound that every pixel's k stays above.
double lowest_brightness(double brightness, double slope_x, double slope_y, std::size_t width,
                         std::size_t height) {
    const double reach = std::abs(slope_x) * 0.5 * static_cast<double>(width) +
                         std::abs(slope_y) * 0.5 * static_cast<double>(height);
    return brightness - reach;
}

template <typename Value> struct Named {
    Value value;
    std::string_view identifier;
};

constexpr std::array<Named<NormalisationReference>, 3> references{{
    {NormalisationReference::best_frames, "best_frames"},
    {NormalisationReference::best_frame, "best_frame"},
    {NormalisationReference::file, "file"},
}};

constexpr std::array<Named<UnmeasuredScale>, 3> unmeasured{{
    {UnmeasuredScale::skip, "skip"},
    {UnmeasuredScale::mark_invalid, "mark_invalid"},
    {UnmeasuredScale::offsets_only, "offsets_only"},
}};

constexpr std::array<Named<ReferenceCriterion>, 3> criteria{{
    {ReferenceCriterion::star_signal, "star_signal"},
    {ReferenceCriterion::psf_signal_weight, "psf_signal_weight"},
    {ReferenceCriterion::stars, "stars"},
}};

/// What makes a frame the best by a criterion, in words: "the highest star signal".
std::string criterion_text(ReferenceCriterion criterion) {
    switch (criterion) {
    case ReferenceCriterion::psf_signal_weight:
        return "the highest PSF signal weight";
    case ReferenceCriterion::stars:
        return "the most stars";
    case ReferenceCriterion::star_signal:
        break;
    }
    return "the highest star signal";
}

/// The best frames by a criterion, after "frames": "of the highest star signal".
std::string best_frames_text(ReferenceCriterion criterion) {
    return (criterion == ReferenceCriterion::stars ? "with " : "of ") + criterion_text(criterion);
}

template <typename Table, typename Value>
std::string_view name_in(const Table& table, Value value) noexcept {
    for (const auto& entry : table) {
        if (entry.value == value) {
            return entry.identifier;
        }
    }
    return "unknown";
}

template <typename Table>
auto value_in(const Table& table,
              std::string_view text) -> std::optional<decltype(table.front().value)> {
    for (const auto& entry : table) {
        if (entry.identifier == text) {
            return entry.value;
        }
    }
    return std::nullopt;
}

template <typename Table> std::vector<std::string_view> names_in(const Table& table) {
    std::vector<std::string_view> names;
    for (const auto& entry : table) {
        names.push_back(entry.identifier);
    }
    return names;
}

void check_range(const char* name, double value, double lowest, double highest) {
    if (!std::isfinite(value) || value < lowest || value > highest) {
        throw ParameterError(name, detail::shortest_real_text(value) + " is outside " +
                                       detail::shortest_real_text(lowest) + " to " +
                                       detail::shortest_real_text(highest));
    }
}

void check_star_signal_options(const StarSignalOptions& options, const char* prefix = "") {
    const std::string growth = std::string(prefix) + "growth";
    check_range(growth.c_str(), options.growth, 0.55, 2.7);
    const std::string most = std::string(prefix) + "most_stars";
    check_range(most.c_str(), static_cast<double>(options.most_stars), 1.0, 1e6);
    const std::string level = std::string(prefix) + "saturation_level";
    if (!(options.saturation_level > 0.0) || !(options.saturation_level <= 1.0)) {
        throw ParameterError(level, detail::shortest_real_text(options.saturation_level) +
                                        " is not above 0 and at most 1");
    }
}

void check_options(const LocalNormalisationOptions& options) {
    check_range("scale", options.scale, 32.0, 8192.0);
    check_range("samples_per_scale", static_cast<double>(options.samples_per_scale), 1.0, 32.0);
    check_range("frame_threshold", options.frame_threshold, 0.5, 50.0);
    check_range("reference_threshold", options.reference_threshold, 0.5, 50.0);
    check_range("lowest_usable", options.lowest_usable, 0.0, 1.0);
    check_range("highest_usable", options.highest_usable, 0.0, 1.0);
    if (!(options.lowest_usable < options.highest_usable)) {
        throw ParameterError("lowest_usable (" + detail::shortest_real_text(options.lowest_usable) +
                             ") must lie below highest_usable (" +
                             detail::shortest_real_text(options.highest_usable) + ")");
    }
    check_range("hot_pixel_radius", static_cast<double>(options.hot_pixel_radius), 0.0, 4.0);
    check_range("fill_spacing", static_cast<double>(options.fill_spacing), 8.0, 64.0);
    check_range("faintest_star_snr", options.faintest_star_snr, 1.0, 1000.0);
    check_range("rejection_limit", options.rejection_limit, 0.01, 1.0);
    check_star_signal_options(options.stars, "stars.");
    check_range("least_stars", static_cast<double>(options.least_stars), 3.0, 1000.0);
    check_range("reference_frames", static_cast<double>(options.reference_frames), 3.0, 1000.0);
    if (options.reference == NormalisationReference::file && options.reference_file.empty()) {
        throw ParameterError("reference_file", "a reference from a file needs the file");
    }
    if ((options.write_normalised_frames || options.io.receive) &&
        (options.normalised_suffix.empty() ||
         options.normalised_suffix.find_first_of("/\\") != std::string::npos)) {
        throw ParameterError("normalised_suffix",
                             "must not be empty and must not contain a path separator");
    }
}

std::string channel_text(std::size_t channels, std::size_t c) {
    return channels == 1 ? std::string() : " in channel " + std::to_string(c + 1);
}

std::string size_text(std::size_t width, std::size_t height) {
    return std::to_string(width) + " x " + std::to_string(height) + " pixels";
}

/// The photometry of the star signal and the brightness scale for an image.
StarPhotometryOptions photometry_options(const StarSignalOptions& options, const Image& image) {
    StarPhotometryOptions photometry;
    photometry.search_radius = pairing_radius;
    photometry.aperture = options.growth * half_tenth_width;
    photometry.annulus_inner = std::max(3.0, photometry.aperture + 1.0);
    photometry.annulus_outer = photometry.annulus_inner + 2.0;
    if (options.saturation_relative) {
        float highest = 0.0F;
        for (const float sample : image.samples()) {
            if (std::isfinite(sample)) {
                highest = std::max(highest, sample);
            }
        }
        photometry.saturation_level = options.saturation_level * static_cast<double>(highest);
    } else {
        photometry.saturation_level = options.saturation_level;
    }
    return photometry;
}

// --- The model of a plane ---------------------------------------------------------------------

/// The grids of a model: the fine cells (the fill spacing, at most the node spacing) and the
/// nodes, and the median filters on the nodes.
struct ModelGrids {
    detail::CellGrid fine;
    detail::CellGrid nodes;
    std::size_t layers = 0;
};

ModelGrids model_grids(std::size_t width, std::size_t height, std::size_t scale,
                       std::size_t samples_per_scale, std::size_t fill_spacing) {
    const double node_spacing = static_cast<double>(scale) / static_cast<double>(samples_per_scale);
    ModelGrids grids;
    grids.nodes = detail::CellGrid::with_spacing(width, height, node_spacing);
    grids.fine = detail::CellGrid::with_spacing(
        width, height, std::min(static_cast<double>(fill_spacing), node_spacing));
    if (grids.fine.columns < grids.nodes.columns || grids.fine.rows < grids.nodes.rows) {
        grids.fine = grids.nodes;
    }
    grids.layers = detail::median_layers(samples_per_scale);
    return grids;
}

/// The large-scale background of a plane: at the nodes, and at the centre of each fine cell.
struct PlaneModel {
    std::vector<double> nodes;
    std::vector<double> fine;
};

/// Steps 2, 3, 5 and 6 for one plane; nothing if the plane has no usable sample.
std::optional<PlaneModel> model_plane(std::span<const float> plane, const ModelGrids& grids,
                                      const detail::UsableRange& range,
                                      std::span<const std::uint8_t> excluded,
                                      const ExecutionContext& context) {
    detail::CellValues fine = detail::cell_medians(plane, grids.fine, range, excluded,
                                                   detail::least_usable_share, context);
    if (!detail::fill_cells(fine)) {
        return std::nullopt;
    }
    detail::CellValues nodes = detail::gather_nodes(fine, grids.nodes);
    if (!detail::fill_cells(nodes)) {
        return std::nullopt;
    }
    PlaneModel model;
    model.nodes = detail::multiscale_median_background(nodes.values, grids.nodes.columns,
                                                       grids.nodes.rows, grids.layers);
    const detail::BSplineSurface surface(model.nodes, grids.nodes);
    model.fine.resize(grids.fine.count());
    const double sx = grids.fine.spacing_x();
    const double sy = grids.fine.spacing_y();
    for (std::size_t row = 0; row < grids.fine.rows; ++row) {
        for (std::size_t column = 0; column < grids.fine.columns; ++column) {
            model.fine[row * grids.fine.columns + column] = surface.at(
                (static_cast<double>(column) + 0.5) * sx, (static_cast<double>(row) + 0.5) * sy);
        }
    }
    return model;
}

/// What is known of the reference for the frames: its planes, models, noise and stars.
struct ReferenceModel {
    const Image* image = nullptr;
    ModelGrids grids;
    std::vector<PlaneModel> planes;
    std::vector<double> noise;
    std::vector<StarPosition> stars;
    StarPhotometryResult photometry;
    /// The stars measured in the wide aperture of the aperture correction, and the distance from
    /// each to its nearest neighbour in the reference.
    StarPhotometryResult wide;
    std::vector<double> nearest;
};

/// The size of an image as its digests begin with it.
std::string size_prefix(std::size_t width, std::size_t height, std::size_t channels) {
    return std::to_string(width) + "x" + std::to_string(height) + "x" + std::to_string(channels) +
           ":";
}

std::string_view sample_bytes(std::span<const float> samples) {
    return {reinterpret_cast<const char*>(samples.data()), samples.size_bytes()};
}

/// The digest of an image's size and samples that identifies a reference.
std::string image_identity(const Image& image) {
    detail::Sha256 digest;
    digest.add(size_prefix(image.width(), image.height(), image.channels()));
    digest.add(sample_bytes(image.samples()));
    return digest.hex_digest().substr(0, 32);
}

/// The digest of the frame that its data hold (LocalNormalisationData::frame_fingerprint).
std::string frame_fingerprint(const Image& frame) {
    const std::vector<std::size_t> rows =
        detail::integration_statistics_rows(frame.width(), frame.height());
    return detail::local_frame_fingerprint(
        frame.width(), frame.height(), frame.channels(), [&](std::size_t c, std::size_t k) {
            return frame.plane(c).subspan(rows[k] * frame.width(), frame.width());
        });
}

// --- The data file ----------------------------------------------------------------------------

std::string json_string(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\t':
            out += "\\t";
            break;
        case '\r':
            out += "\\r";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20U) {
                static constexpr char hex[] = "0123456789abcdef";
                out += "\\u00";
                out += hex[(static_cast<unsigned char>(c) >> 4U) & 0xFU];
                out += hex[static_cast<unsigned char>(c) & 0xFU];
            } else {
                out += c;
            }
        }
    }
    out += '"';
    return out;
}

std::string json_number(double value) {
    // shortest_real_text writes the exponent as E, which JSON reads as e.
    return detail::shortest_real_text(value);
}

std::string data_text(const LocalNormalisationData& data) {
    std::string text = "{\n";
    text += "    \"format\": " + json_string(data_format_name) + ",\n";
    text += "    \"format_version\": \"" + std::to_string(format_major) + "." +
            std::to_string(format_minor) + "\",\n";
    text += "    \"program_version\": " + json_string(data.program_version) + ",\n";
    text += "    \"frame\": {\"name\": " + json_string(data.frame) +
            ", \"width\": " + std::to_string(data.width) +
            ", \"height\": " + std::to_string(data.height) +
            ", \"channels\": " + std::to_string(data.channels);
    if (!data.frame_fingerprint.empty()) {
        text += ", \"fingerprint\": " + json_string(data.frame_fingerprint);
    }
    text += "},\n";
    text += "    \"reference\": {\"description\": " + json_string(data.reference) +
            ", \"identity\": " + json_string(data.reference_identity) + "},\n";
    text += "    \"scale\": " + std::to_string(data.scale) + ",\n";
    text += "    \"samples_per_scale\": " + std::to_string(data.samples_per_scale) + ",\n";
    text += "    \"grid\": {\"columns\": " + std::to_string(data.columns) +
            ", \"rows\": " + std::to_string(data.rows) + "},\n";
    text += std::string("    \"valid\": ") + (data.valid ? "true" : "false") + ",\n";
    if (!data.valid) {
        text += "    \"invalid_reason\": " + json_string(data.invalid_reason) + ",\n";
    }
    text += "    \"channels\": [";
    for (std::size_t c = 0; c < data.channels; ++c) {
        text += c == 0 ? "\n" : ",\n";
        text += "        {\n";
        text += "            \"brightness\": " + json_number(data.brightness[c]) + ",\n";
        text += "            \"brightness_slope\": [" + json_number(data.slope_x(c)) + ", " +
                json_number(data.slope_y(c)) + "],\n";
        text += "            \"bias\": " + json_number(data.bias[c]) + ",\n";
        text += "            \"stars\": " + std::to_string(data.stars[c]) + ",\n";
        text += "            \"offsets\": [";
        const std::vector<double>& offsets = data.offsets[c];
        for (std::size_t row = 0; row < data.rows; ++row) {
            text += row == 0 ? "\n                " : ",\n                ";
            for (std::size_t column = 0; column < data.columns; ++column) {
                if (column > 0) {
                    text += ", ";
                }
                text += json_number(offsets[row * data.columns + column]);
            }
        }
        text += "\n            ]\n        }";
    }
    text += "\n    ]\n}\n";
    return text;
}

[[noreturn]] void bad_file(const std::filesystem::path& path, const std::string& problem) {
    throw ProcessError("the local normalisation file " + detail::path_text(path) + " " + problem);
}

/// The members of a parsed file, with checks that name what is wrong.
struct Reader {
    const std::filesystem::path& path;

    const detail::JsonValue& member(const detail::JsonValue& object, std::string_view name) const {
        const detail::JsonValue* value = object.member(name);
        if (value == nullptr) {
            bad_file(path, "has no \"" + std::string(name) + "\"");
        }
        return *value;
    }
    std::string text(const detail::JsonValue& object, std::string_view name) const {
        const std::string* value = member(object, name).string();
        if (value == nullptr) {
            bad_file(path, "has \"" + std::string(name) + "\" that is no text");
        }
        return *value;
    }
    double number(const detail::JsonValue& value, std::string_view name) const {
        const std::optional<double> number = value.number();
        if (!number || !std::isfinite(*number)) {
            bad_file(path, "has \"" + std::string(name) + "\" that is no number");
        }
        return *number;
    }
    double number(const detail::JsonValue& object, std::string_view name, bool) const {
        return number(member(object, name), name);
    }
    std::size_t count(const detail::JsonValue& object, std::string_view name,
                      std::size_t most) const {
        const double value = number(object, name, true);
        if (value < 0.0 || value > static_cast<double>(most) || value != std::floor(value)) {
            bad_file(path, "has \"" + std::string(name) + "\" " +
                               detail::shortest_real_text(value) +
                               ", which is not a whole number from 0 to " + std::to_string(most));
        }
        return static_cast<std::size_t>(value);
    }
};

// --- Writing ----------------------------------------------------------------------------------

/// What is wrong with data that save_local_normalisation would write, so that
/// load_local_normalisation could not read them back; empty if nothing.
std::string file_problem(const LocalNormalisationData& data) {
    std::string problem = detail::local_data_problem(data);
    if (!problem.empty()) {
        return problem;
    }
    const auto within = [](std::size_t value, std::size_t least, std::size_t most) {
        return value >= least && value <= most;
    };
    if (!within(data.width, 1, most_file_pixels) || !within(data.height, 1, most_file_pixels) ||
        !within(data.channels, 1, most_file_channels)) {
        return "are for a frame of " + size_text(data.width, data.height) + " with " +
               std::to_string(data.channels) + " channel(s), which no file holds";
    }
    if (!within(data.columns, 1, data.width) || !within(data.rows, 1, data.height) ||
        data.scale > most_file_scale || data.samples_per_scale > most_file_samples) {
        return "have a grid of " + std::to_string(data.columns) + " x " +
               std::to_string(data.rows) + " nodes at the scale " + std::to_string(data.scale) +
               " with " + std::to_string(data.samples_per_scale) +
               " node(s) per scale, which no file holds";
    }
    if (data.stars.size() != data.channels ||
        std::any_of(data.stars.begin(), data.stars.end(),
                    [](std::size_t stars) { return stars > most_file_stars; })) {
        return "do not hold one count of stars per channel";
    }
    return {};
}

/// A temporary name in the folder of path.
std::filesystem::path temporary_name(const std::filesystem::path& path) {
    static std::mutex random_mutex;
    std::uint64_t token = 0;
    {
        const std::lock_guard lock(random_mutex);
        static std::random_device device;
        token = (static_cast<std::uint64_t>(device()) << 32U) ^ device();
    }
    std::filesystem::path temporary = path;
    temporary += ".tmp-" + std::to_string(token);
    return temporary;
}

/// Writes the text under a temporary name in the folder of path and returns that name; throws
/// ProcessError, leaving nothing behind, if it cannot.
std::filesystem::path write_temporary_text(const std::filesystem::path& path,
                                           const std::string& text) {
    const std::filesystem::path temporary = temporary_name(path);
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file << text;
    file.close();
    if (!file.good()) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw ProcessError("cannot write " + detail::path_text(path));
    }
    return temporary;
}

/// Publish the completed data, removing the temporary file on failure.
void put_in_place(const std::filesystem::path& temporary, const std::filesystem::path& path,
                  bool replace = true) {
    if (!replace) {
        try {
            detail::rename_without_replacing(temporary, path);
        } catch (const detail::FormatError& failure) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            throw ProcessError("cannot write " + detail::path_text(path) + ": " + failure.what());
        }
        return;
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw ProcessError("cannot write " + detail::path_text(path) + ": " + error.message());
    }
}

/// Gives the file at path a temporary name, from which it can be brought back, and returns that
/// name; empty if there is no file to keep. Throws ProcessError if it cannot.
std::filesystem::path set_aside(const std::filesystem::path& path) {
    std::error_code error;
    const std::filesystem::file_status status = std::filesystem::symlink_status(path, error);
    if (!std::filesystem::exists(status) || std::filesystem::is_directory(status)) {
        return {};
    }
    std::filesystem::path aside = temporary_name(path);
    std::filesystem::rename(path, aside, error);
    if (error) {
        throw ProcessError("cannot replace " + detail::path_text(path) + ": " + error.message());
    }
    return aside;
}

/// The smallest, median and largest of values.
std::array<double, 3> spread_of(std::vector<double> values) {
    if (values.empty()) {
        return {nan, nan, nan};
    }
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    const double median = n % 2 == 1 ? values[n / 2] : 0.5 * (values[n / 2 - 1] + values[n / 2]);
    return {values.front(), median, values.back()};
}

/// Whether a star reaches the signal-to-noise ratio in at least one channel.
bool bright_enough(const StarPhotometry& star, double faintest) {
    return std::any_of(star.signal_to_noise.begin(), star.signal_to_noise.end(),
                       [faintest](double ratio) { return ratio >= faintest; });
}

// --- The aperture correction of the brightness scale ---------------------------------------------

/// A frame of other seeing than the reference's holds another share of each star's light in the
/// aperture of the ratios, even with the aperture a fixed number of its own FWHMs: the FWHM of a
/// fitted Gaussian follows the width of a star only in part (pixels that sample it coarsely,
/// wings), and pixels cut by the edge of the aperture count with the share of their area. So the
/// scale is corrected by the ratio of the shares, measured on single stars in a wide aperture
/// (see docs/developer/recorded-figures.md, "Normalisation, weights and integration", for the
/// measurements behind the numbers): its radius in FWHMs (at least half a FWHM beyond the aperture
/// of the ratios), the least signal to noise ratio of a star in it in the reference, the fewest
/// single stars and the least share of single stars among the stars usable in all four measurements
/// that reach that signal to noise ratio (below it the field is too crowded: the light of
/// neighbours that the star finding does not separate reaches the wide annulus), and the largest
/// correction applied.
constexpr double correction_aperture = 2.5;
constexpr double correction_snr = 40.0;
constexpr std::size_t fewest_correction_stars = 10;
constexpr double least_single_share = 0.2;
/// How a frame's warning starts when its aperture correction could not be measured. From
/// fewest_summarised_frames such frames on, where they are more than half of the frames that
/// did not fail, the run says it once instead of every frame.
constexpr std::string_view unmeasured_correction_text =
    "the share of the stars' light outside the aperture cannot be measured";
constexpr std::size_t fewest_summarised_frames = 3;
constexpr double largest_correction = 1.1;
/// Stars whose ratio lies more than this many robust standard deviations (1.4826 times the
/// median absolute deviation) from the median are left out of the correction.
constexpr double correction_clip = 4.0;
/// A correction within this many of its standard errors of 1 is left at 1, so that the noise of
/// the stars in the wide aperture does not come into a frame whose seeing is the reference's.
constexpr double correction_significance = 3.0;
constexpr double mad_scale = 1.482602218505602;

/// The photometry of the correction: the aperture of correction_aperture FWHMs, the annulus from
/// one to three FWHMs beyond it.
StarPhotometryOptions wide_options(const StarPhotometryOptions& small) {
    StarPhotometryOptions wide = small;
    wide.aperture = std::max(correction_aperture, small.aperture + 0.5);
    wide.annulus_inner = wide.aperture + 1.0;
    wide.annulus_outer = wide.annulus_inner + 2.0;
    return wide;
}

/// For each position, the distance in pixels to the nearest star found in the image other than
/// the one at the position (half a pixel or more away); infinity where there is none.
std::vector<double> nearest_neighbours(std::span<const StarPosition> positions,
                                       const detail::PhotometryStars& found) {
    std::vector<std::array<double, 2>> stars;
    stars.reserve(found.stars.size());
    for (const MeasuredStar& star : found.stars) {
        stars.push_back({star.x, star.y});
    }
    std::sort(stars.begin(), stars.end());
    std::vector<double> nearest(positions.size(), std::numeric_limits<double>::infinity());
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const double x = positions[i].x;
        const double y = positions[i].y;
        double& best = nearest[i];
        const auto visit = [&](const std::array<double, 2>& star) {
            const double distance = std::hypot(star[0] - x, star[1] - y);
            if (distance >= 0.5) {
                best = std::min(best, distance);
            }
        };
        const auto start =
            std::lower_bound(stars.begin(), stars.end(),
                             std::array<double, 2>{x, -std::numeric_limits<double>::infinity()});
        for (auto it = start; it != stars.end() && (*it)[0] - x < best; ++it) {
            visit(*it);
        }
        for (auto it = start; it != stars.begin() && x - (*(it - 1))[0] < best; --it) {
            visit(*(it - 1));
        }
    }
    return nearest;
}

/// The correction of channel c's scale for the share of each star's light that the aperture
/// holds: over the single stars measured in both images in the aperture of the ratios (small)
/// and in the wide one,
///
///     (sum of wide / sum of small in the reference) / (sum of wide / sum of small in the frame),
///
/// sums of the light, so that the brightest stars, measured best, count most. A star counts
/// where it is usable in all four measurements, reaches correction_snr in the reference's wide
/// aperture (chosen by the quiet reference alone, so that the frame's noise does not choose its
/// stars), and no other star the reference shows lies within the outer edge of the wide annulus
/// of the wider of the two images; a star whose own ratio stands out (correction_clip) is left
/// out. NaN with fewer than fewest_correction_stars such stars, or where they are fewer than
/// least_single_share of the stars that could enter: those usable in all four measurements that
/// reach correction_snr, single or not (a crowded field).
struct ApertureCorrection {
    /// The factor k is multiplied by, and its relative standard error.
    double factor = std::numeric_limits<double>::quiet_NaN();
    double error = 0.0;
    /// The stars that enter the correction, those that could, and the share of the first in the
    /// second.
    std::size_t stars = 0;
    std::size_t candidates = 0;
    double single_share = 0.0;
};

ApertureCorrection aperture_correction(const StarPhotometryResult& reference_small,
                                       const StarPhotometryResult& reference_wide,
                                       std::span<const double> nearest,
                                       const StarPhotometryResult& frame_small,
                                       const StarPhotometryResult& frame_wide, std::size_t c) {
    const double reach = std::max(reference_wide.annulus_outer, frame_wide.annulus_outer);
    const std::size_t count =
        std::min({reference_small.stars.size(), reference_wide.stars.size(),
                  frame_small.stars.size(), frame_wide.stars.size(), nearest.size()});
    // Per star the light in the wide and small apertures of the reference and of the frame.
    std::vector<std::array<double, 4>> lights;
    ApertureCorrection correction;
    for (std::size_t i = 0; i < count; ++i) {
        const StarPhotometry& rs = reference_small.stars[i];
        const StarPhotometry& rw = reference_wide.stars[i];
        const StarPhotometry& fs = frame_small.stars[i];
        const StarPhotometry& fw = frame_wide.stars[i];
        if (!rs.usable() || !rw.usable() || !fs.usable() || !fw.usable() ||
            !(rw.signal_to_noise[c] >= correction_snr) || !(rs.flux[c] > 0.0) ||
            !(fs.flux[c] > 0.0) || !(rw.flux[c] > 0.0) || !(fw.flux[c] > 0.0)) {
            continue;
        }
        ++correction.candidates;
        if (!(nearest[i] >= reach)) {
            continue;
        }
        lights.push_back({rw.flux[c], rs.flux[c], fw.flux[c], fs.flux[c]});
    }
    // A star whose own ratio lies more than correction_clip robust standard deviations from the
    // median of the ratios (a neighbour that the star finding merged with it, a cosmic ray in
    // the wide aperture) is left out of the sums, where one bright star would weigh much.
    const auto ratio = [](const std::array<double, 4>& light) {
        return (light[0] / light[1]) / (light[2] / light[3]);
    };
    std::vector<double> ratios;
    for (const std::array<double, 4>& light : lights) {
        ratios.push_back(ratio(light));
    }
    const double centre = spread_of(ratios)[1];
    std::vector<double> deviations;
    for (const double value : ratios) {
        deviations.push_back(std::abs(value - centre));
    }
    const double width = mad_scale * spread_of(std::move(deviations))[1];
    std::vector<std::array<double, 4>> kept;
    std::array<double, 4> sums{0.0, 0.0, 0.0, 0.0};
    for (const std::array<double, 4>& light : lights) {
        if (std::abs(ratio(light) - centre) <= correction_clip * width) {
            for (std::size_t k = 0; k < sums.size(); ++k) {
                sums[k] += light[k];
            }
            kept.push_back(light);
        }
    }
    correction.stars = kept.size();
    // The share of the stars that enter the correction among those that could, the stars the
    // warning counts too.
    correction.single_share =
        correction.candidates > 0
            ? static_cast<double>(kept.size()) / static_cast<double>(correction.candidates)
            : 0.0;
    if (correction.stars < fewest_correction_stars ||
        correction.single_share < least_single_share) {
        return correction;
    }
    // The relative variance of the factor Q = (A / B) / (C / D), A to D the sums of the wide and
    // small lights of the reference and of the frame, linearised in each star's share of the
    // sums: n / (n - 1) times the sum of (a / A - b / B - c / C + d / D)^2. The same star's
    // light in the two images varies alike with where its centre falls on the pixels, which so
    // drops out.
    double squares = 0.0;
    for (const std::array<double, 4>& light : kept) {
        const double influence =
            light[0] / sums[0] - light[1] / sums[1] - light[2] / sums[2] + light[3] / sums[3];
        squares += influence * influence;
    }
    const double n = static_cast<double>(kept.size());
    const double relative_variance = n / (n - 1.0) * squares;
    const double reference_ratio = sums[0] / sums[1];
    const double frame_ratio = sums[2] / sums[3];
    const double factor = reference_ratio / frame_ratio;
    if (std::isfinite(factor) && std::isfinite(relative_variance)) {
        correction.factor = factor;
        correction.error = std::sqrt(relative_variance);
    }
    return correction;
}

/// The brightness scale of channel c from the stars that the reference and the frame both show
/// above the faintest signal-to-noise ratio (detail::measure_brightness_scale).
detail::MeasuredScale brightness_scale(const StarPhotometryResult& reference,
                                       const StarPhotometryResult& frame, std::size_t c,
                                       const LocalNormalisationOptions& options, std::size_t width,
                                       std::size_t height) {
    std::vector<detail::StarRatio> placed;
    for (std::size_t i = 0; i < reference.stars.size() && i < frame.stars.size(); ++i) {
        const StarPhotometry& r = reference.stars[i];
        const StarPhotometry& t = frame.stars[i];
        if (!r.usable() || !t.usable()) {
            continue;
        }
        if (!(r.signal_to_noise[c] >= options.faintest_star_snr) ||
            !(t.signal_to_noise[c] >= options.faintest_star_snr)) {
            continue;
        }
        // Only a finite ratio above 0 says something about the scale; an infinite flux does not.
        const double ratio = r.flux[c] / t.flux[c];
        if (!(r.flux[c] > 0.0) || !(t.flux[c] > 0.0) || !std::isfinite(ratio) || !(ratio > 0.0)) {
            continue;
        }
        placed.push_back({r.x, r.y, ratio});
    }
    if (placed.size() < options.least_stars) {
        detail::MeasuredScale scale;
        scale.problem = std::to_string(placed.size()) + " star(s) pair up with the reference's " +
                        "above the faintest signal to noise ratio (" +
                        detail::shortest_real_text(options.faintest_star_snr) + "), fewer than " +
                        std::to_string(options.least_stars);
        return scale;
    }
    return detail::measure_brightness_scale(placed, options.least_stars, options.rejection_limit,
                                            width, height);
}

/// k at the point (x, y) in pixel coordinates (the centre of the top left pixel at (0.5, 0.5)),
/// in the order of LocalNormalisationData::brightness_at.
double scale_at(const LocalNormalisationData& data, std::size_t c, double x, double y) {
    const double row =
        data.brightness[c] + data.slope_y(c) * (y - 0.5 * static_cast<double>(data.height));
    return row + data.slope_x(c) * (x - 0.5 * static_cast<double>(data.width));
}

/// Splits the threads between frames worked on at once (outer) and the threads within each.
struct FrameThreads {
    ExecutionContext outer;
    ExecutionContext inner;
};

FrameThreads frame_threads(const ExecutionContext& context, std::size_t frames,
                           std::size_t at_once) {
    const unsigned threads = std::max(context.thread_count(), 1U);
    const auto outer =
        static_cast<unsigned>(std::clamp<std::size_t>(std::min(frames, at_once), 1, threads));
    FrameThreads split;
    split.outer = context;
    split.outer.thread_limit = outer;
    split.outer.messages = {};
    split.outer.cautions = {};
    split.inner.thread_limit = std::max(threads / outer, 1U);
    split.inner.cancel = context.cancel;
    return split;
}

std::filesystem::path output_folder(const std::filesystem::path& frame,
                                    const LocalNormalisationOptions& options) {
    return options.output_directory.empty() ? frame.parent_path() : options.output_directory;
}

/// The rejection that suits an integration of n frames: none up to 2, min/max up to 5,
/// winsorised sigma clipping from 6. Plain sigma clipping would leave a single outlier among 6 to
/// 9 samples, which widens their standard deviation too far.
IntegrationRejection rejection_for(std::size_t n) {
    if (n <= 2) {
        return IntegrationRejection::none;
    }
    if (n <= 5) {
        return IntegrationRejection::min_max;
    }
    return IntegrationRejection::winsorised_sigma_clipping;
}

} // namespace

std::size_t default_local_normalisation_memory_budget() noexcept {
    return calibration_memory_budget(physical_memory());
}

// --- The star signal ---------------------------------------------------------------------------

namespace {

/// measure_star_signal, with the frame's stars found already if found is not null.
StarSignal star_signal(const Image& frame, const StarSignalOptions& options,
                       const detail::PhotometryStars* found, const ExecutionContext& context) {
    check_star_signal_options(options);
    StarSignal signal;
    const std::size_t channels = frame.channels();
    signal.weight.assign(channels, 0.0);
    signal.flux_sum.assign(channels, 0.0);
    signal.mean_flux_sum.assign(channels, 0.0);
    signal.noise.assign(channels, 0.0);
    signal.background.assign(channels, nan);
    if (frame.empty()) {
        context.report_progress(1.0);
        return signal;
    }
    const StarPhotometryOptions photometry = photometry_options(options, frame);
    const StarPhotometryResult measured =
        found != nullptr ? detail::measure_own_star_fluxes(frame, *found, options.most_stars,
                                                           photometry, context.part(0.0, 0.6))
                         : detail::measure_own_star_fluxes(frame, options.most_stars, photometry,
                                                           context.part(0.0, 0.6));
    const double area = std::numbers::pi * measured.aperture_radius * measured.aperture_radius;
    for (const StarPhotometry& star : measured.stars) {
        if (!star.usable() || !(area > 0.0)) {
            continue;
        }
        ++signal.stars;
        for (std::size_t c = 0; c < channels; ++c) {
            signal.flux_sum[c] += star.flux[c];
            signal.mean_flux_sum[c] += star.flux[c] / area;
        }
    }
    const detail::PlaneSize size{.width = frame.width(), .height = frame.height()};
    const detail::UsableRange all{-std::numeric_limits<double>::infinity(),
                                  std::numeric_limits<double>::infinity()};
    const ModelGrids grids =
        model_grids(size.width, size.height, star_signal_background_scale, 8, 32);
    for (std::size_t c = 0; c < channels; ++c) {
        const ExecutionContext part =
            context.part(0.6 + 0.4 * static_cast<double>(c) / static_cast<double>(channels),
                         0.6 + 0.4 * static_cast<double>(c + 1) / static_cast<double>(channels));
        const std::span<const float> plane = frame.plane(c);
        signal.noise[c] = detail::band_noise(plane, size, all, part.part(0.0, 0.4));
        const std::optional<PlaneModel> model =
            model_plane(plane, grids, all, {}, part.part(0.4, 0.9));
        if (!model) {
            continue;
        }
        // The mean of the samples at or below the background of their cell.
        double sum = 0.0;
        std::size_t count = 0;
        for (std::size_t y = 0; y < size.height; ++y) {
            const std::size_t row = grids.fine.row_of(y) * grids.fine.columns;
            for (std::size_t x = 0; x < size.width; ++x) {
                const float sample = plane[y * size.width + x];
                if (std::isfinite(sample) &&
                    static_cast<double>(sample) <= model->fine[row + grids.fine.column_of(x)]) {
                    sum += static_cast<double>(sample);
                    ++count;
                }
            }
        }
        signal.background[c] = count > 0 ? sum / static_cast<double>(count) : nan;
        const double noise = signal.noise[c];
        const double background =
            std::isfinite(signal.background[c]) ? std::max(signal.background[c], noise) : noise;
        if (noise > 0.0 && signal.stars > 0 && signal.flux_sum[c] > 0.0) {
            signal.weight[c] = signal.flux_sum[c] * signal.mean_flux_sum[c] / (noise * background);
        }
    }
    context.report_progress(1.0);
    return signal;
}

} // namespace

namespace detail {

std::vector<float> below_background_distances(std::span<const float> plane, PlaneSize size,
                                              const ExecutionContext& context) {
    std::vector<float> distances;
    const UsableRange all{-std::numeric_limits<double>::infinity(),
                          std::numeric_limits<double>::infinity()};
    const ModelGrids grids =
        model_grids(size.width, size.height, star_signal_background_scale, 8, 32);
    const std::optional<PlaneModel> model = model_plane(plane, grids, all, {}, context);
    if (!model) {
        return distances;
    }
    // Blocks of rows count their distances, then write them after those of the blocks before
    // them: the order of the samples, in a vector of the exact size.
    constexpr std::size_t rows_per_block = 16;
    ExecutionContext quiet = context;
    quiet.progress = {};
    const auto visit_rows = [&](std::size_t begin, std::size_t end, auto&& take) {
        for (std::size_t y = begin; y < end; ++y) {
            const std::size_t row = grids.fine.row_of(y) * grids.fine.columns;
            for (std::size_t x = 0; x < size.width; ++x) {
                const auto sample = static_cast<double>(plane[y * size.width + x]);
                const double background = model->fine[row + grids.fine.column_of(x)];
                if (sample > 0.0 && sample < background) {
                    take(static_cast<float>(background - sample));
                }
            }
        }
    };
    const std::size_t blocks = (size.height + rows_per_block - 1) / rows_per_block;
    std::vector<std::size_t> offsets(blocks + 1, 0);
    parallel_for(size.height, rows_per_block, quiet, [&](std::size_t begin, std::size_t end) {
        std::size_t counted = 0;
        visit_rows(begin, end, [&](float) { ++counted; });
        offsets[begin / rows_per_block + 1] = counted;
    });
    for (std::size_t block = 0; block < blocks; ++block) {
        offsets[block + 1] += offsets[block];
    }
    distances.resize(offsets[blocks]);
    parallel_for(size.height, rows_per_block, quiet, [&](std::size_t begin, std::size_t end) {
        std::size_t out = offsets[begin / rows_per_block];
        visit_rows(begin, end, [&](float distance) { distances[out++] = distance; });
    });
    return distances;
}

std::string local_data_problem(const LocalNormalisationData& data) {
    const std::size_t channels = data.channels;
    if (data.brightness.size() != channels || data.bias.size() != channels ||
        data.offsets.size() != channels) {
        return "do not hold one value per channel";
    }
    const auto slopes_fit = [channels](const std::vector<double>& slopes) {
        return slopes.empty() || slopes.size() == channels;
    };
    if (!slopes_fit(data.brightness_slope_x) || !slopes_fit(data.brightness_slope_y)) {
        return "do not hold one slope of the brightness scale per channel each way, nor none";
    }
    for (const std::vector<double>& offsets : data.offsets) {
        if (offsets.size() != data.columns * data.rows) {
            return "do not hold one offset per node";
        }
    }
    const auto finite = [](double value) { return std::isfinite(value); };
    for (std::size_t c = 0; c < channels; ++c) {
        if (!std::isfinite(data.brightness[c]) || !std::isfinite(data.slope_x(c)) ||
            !std::isfinite(data.slope_y(c)) || !std::isfinite(data.bias[c]) ||
            !std::all_of(data.offsets[c].begin(), data.offsets[c].end(), finite)) {
            return "hold a value that is not a finite number" + channel_text(channels, c);
        }
        if (!(lowest_brightness(data.brightness[c], data.slope_x(c), data.slope_y(c), data.width,
                                data.height) > 0.0)) {
            return "have a brightness scale that is not above 0 everywhere in the frame" +
                   channel_text(channels, c);
        }
    }
    return {};
}

std::string local_frame_fingerprint(
    std::size_t width, std::size_t height, std::size_t channels,
    const std::function<std::span<const float>(std::size_t c, std::size_t k)>& row) {
    Sha256 digest;
    digest.add(size_prefix(width, height, channels));
    const std::size_t rows = integration_statistics_rows(width, height).size();
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t k = 0; k < rows; ++k) {
            digest.add(sample_bytes(row(c, k)));
        }
    }
    return digest.hex_digest().substr(0, 32);
}

} // namespace detail

StarSignal measure_star_signal(const Image& frame, const StarSignalOptions& options,
                               const ExecutionContext& context) {
    return star_signal(frame, options, nullptr, context);
}

// --- The data ----------------------------------------------------------------------------------

double LocalNormalisationData::offset_at(std::size_t c, std::size_t x, std::size_t y) const {
    const detail::CellGrid grid{width, height, columns, rows};
    const detail::BSplineSurface surface(offsets.at(c), grid);
    return surface.at(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
}

double LocalNormalisationData::slope_x(std::size_t c) const {
    return brightness_slope_x.empty() ? 0.0 : brightness_slope_x.at(c);
}

double LocalNormalisationData::slope_y(std::size_t c) const {
    return brightness_slope_y.empty() ? 0.0 : brightness_slope_y.at(c);
}

double LocalNormalisationData::brightness_at(std::size_t c, std::size_t x, std::size_t y) const {
    const double row = brightness.at(c) + slope_y(c) * detail::from_middle(y, height);
    return row + slope_x(c) * detail::from_middle(x, width);
}

double LocalNormalisationData::brightness_change(std::size_t c) const {
    return (std::abs(slope_x(c)) * static_cast<double>(width) +
            std::abs(slope_y(c)) * static_cast<double>(height)) /
           brightness.at(c);
}

double LocalNormalisationData::normalise(std::size_t c, std::size_t x, std::size_t y,
                                         double v) const {
    return brightness_at(c, x, y) * (v - bias.at(c)) + offset_at(c, x, y);
}

std::filesystem::path normalised_path(const std::filesystem::path& frame,
                                      const LocalNormalisationOptions& options) {
    std::filesystem::path name = frame.stem();
    // The suffix is UTF-8 text.
    name += std::filesystem::path(
        std::u8string(options.normalised_suffix.begin(), options.normalised_suffix.end()));
    name += detail::is_raw_file(frame) ? std::filesystem::path(".fits") : frame.extension();
    return output_folder(frame, options) / name;
}

std::filesystem::path local_normalisation_path(const std::filesystem::path& frame,
                                               const std::filesystem::path& folder) {
    std::filesystem::path name = frame.stem();
    name += std::string(local_normalisation_extension);
    return (folder.empty() ? frame.parent_path() : folder) / name;
}

void save_local_normalisation(const LocalNormalisationData& data,
                              const std::filesystem::path& path) {
    detail::check_destination(path);
    if (const std::string problem = file_problem(data); !problem.empty()) {
        throw ProcessError("the local normalisation data for " + data.frame + " " + problem);
    }
    put_in_place(write_temporary_text(path, data_text(data)), path);
}

LocalNormalisationData load_local_normalisation(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        bad_file(path, "cannot be opened");
    }
    std::ostringstream contents;
    contents << file.rdbuf();
    if (!file.good() && !file.eof()) {
        bad_file(path, "cannot be read");
    }
    const std::optional<detail::JsonValue> parsed = detail::parse_json(contents.str());
    if (!parsed || parsed->object() == nullptr) {
        bad_file(path, "is not a JSON object");
    }
    const Reader read{path};
    const detail::JsonValue& root = *parsed;
    if (read.text(root, "format") != data_format_name) {
        bad_file(path, "is not of the format " + std::string(data_format_name));
    }
    const std::string version = read.text(root, "format_version");
    // Two whole numbers of digits alone, a dot between them: "2.0", "2.7"; not "2.", "2.x",
    // "2.0.1" or "+2.0".
    const std::size_t dot = version.find('.');
    const auto digits = [](std::string_view text) {
        return !text.empty() && std::all_of(text.begin(), text.end(), detail::is_digit);
    };
    const std::optional<std::int64_t> major =
        dot == std::string::npos || !digits(std::string_view(version).substr(0, dot)) ||
                !digits(std::string_view(version).substr(dot + 1))
            ? std::nullopt
            : detail::parse_integer(std::string_view(version).substr(0, dot));
    if (!major) {
        bad_file(path, "has the format version \"" + version + "\", which is not <major>.<minor>");
    }
    if (*major < oldest_major || *major > format_major) {
        bad_file(path, "has the format version " + version +
                           ", which this version of Starbench "
                           "does not read (it reads " +
                           std::to_string(oldest_major) + ".x to " + std::to_string(format_major) +
                           ".x)");
    }
    LocalNormalisationData data;
    if (const detail::JsonValue* program = root.member("program_version");
        program != nullptr && program->string() != nullptr) {
        data.program_version = *program->string();
    }
    const detail::JsonValue& frame = read.member(root, "frame");
    data.frame = read.text(frame, "name");
    data.width = read.count(frame, "width", most_file_pixels);
    data.height = read.count(frame, "height", most_file_pixels);
    data.channels = read.count(frame, "channels", most_file_channels);
    if (data.width == 0 || data.height == 0 || data.channels == 0) {
        bad_file(path, "names a frame without pixels");
    }
    if (frame.member("fingerprint") != nullptr) {
        data.frame_fingerprint = read.text(frame, "fingerprint");
    }
    const detail::JsonValue& reference = read.member(root, "reference");
    data.reference = read.text(reference, "description");
    data.reference_identity = read.text(reference, "identity");
    data.scale = read.count(root, "scale", most_file_scale);
    data.samples_per_scale = read.count(root, "samples_per_scale", most_file_samples);
    const detail::JsonValue& grid = read.member(root, "grid");
    data.columns = read.count(grid, "columns", data.width);
    data.rows = read.count(grid, "rows", data.height);
    if (data.columns == 0 || data.rows == 0) {
        bad_file(path, "has a grid without nodes");
    }
    const std::optional<bool> valid = read.member(root, "valid").boolean();
    if (!valid) {
        bad_file(path, "has \"valid\" that is neither true nor false");
    }
    data.valid = *valid;
    if (!data.valid) {
        if (const detail::JsonValue* reason = root.member("invalid_reason");
            reason != nullptr && reason->string() != nullptr) {
            data.invalid_reason = *reason->string();
        }
    }
    const detail::JsonValue::Array* channels = read.member(root, "channels").array();
    if (channels == nullptr || channels->size() != data.channels) {
        bad_file(path, "does not have one entry in \"channels\" per channel of the frame (" +
                           std::to_string(data.channels) + ")");
    }
    for (const detail::JsonValue& channel : *channels) {
        if (channel.object() == nullptr) {
            bad_file(path, "has a channel that is no object");
        }
        const double brightness = read.number(channel, "brightness", true);
        if (!(brightness > 0.0)) {
            bad_file(path, "has a brightness scale that is not above 0");
        }
        data.brightness.push_back(brightness);
        // Format 1 has no slopes: k is the same everywhere.
        double slope_x = 0.0;
        double slope_y = 0.0;
        if (*major >= 2) {
            const detail::JsonValue::Array* slope =
                read.member(channel, "brightness_slope").array();
            if (slope == nullptr || slope->size() != 2) {
                bad_file(path, "has a \"brightness_slope\" that is not two numbers");
            }
            slope_x = read.number((*slope)[0], "brightness_slope");
            slope_y = read.number((*slope)[1], "brightness_slope");
        }
        data.brightness_slope_x.push_back(slope_x);
        data.brightness_slope_y.push_back(slope_y);
        // k at the corners of the frame, where it is largest and smallest.
        if (!(lowest_brightness(brightness, slope_x, slope_y, data.width, data.height) > 0.0)) {
            bad_file(path, "has a brightness scale that is not above 0 everywhere in the frame");
        }
        data.bias.push_back(read.number(channel, "bias", true));
        data.stars.push_back(read.count(channel, "stars", most_file_stars));
        const detail::JsonValue::Array* offsets = read.member(channel, "offsets").array();
        if (offsets == nullptr || offsets->size() != data.columns * data.rows) {
            bad_file(path, "does not have one offset per node (" +
                               std::to_string(data.columns * data.rows) + ") in each channel");
        }
        std::vector<double> values;
        values.reserve(offsets->size());
        for (const detail::JsonValue& offset : *offsets) {
            values.push_back(read.number(offset, "offsets"));
        }
        data.offsets.push_back(std::move(values));
    }
    return data;
}

std::vector<std::shared_ptr<const LocalNormalisationData>>
find_local_normalisation(std::span<const std::filesystem::path> frames,
                         const std::filesystem::path& folder) {
    std::vector<std::shared_ptr<const LocalNormalisationData>> found;
    for (const std::filesystem::path& frame : frames) {
        const std::filesystem::path path = local_normalisation_path(frame, folder);
        std::error_code error;
        if (std::filesystem::is_regular_file(path, error)) {
            found.push_back(
                std::make_shared<const LocalNormalisationData>(load_local_normalisation(path)));
        } else {
            found.push_back(nullptr);
        }
    }
    return found;
}

Image apply_local_normalisation(const Image& frame, const LocalNormalisationData& data,
                                bool truncate, const ExecutionContext& context) {
    if (const std::string problem = detail::local_data_problem(data); !problem.empty()) {
        throw ProcessError("the local normalisation data for " + data.frame + " " + problem);
    }
    if (frame.width() != data.width || frame.height() != data.height ||
        frame.channels() != data.channels) {
        throw ProcessError("the frame has " + size_text(frame.width(), frame.height()) + " with " +
                           std::to_string(frame.channels()) +
                           " channel(s), but its local normalisation data are for " +
                           size_text(data.width, data.height) + " with " +
                           std::to_string(data.channels));
    }
    Image result = Image::uninitialized(frame.width(), frame.height(), frame.channels());
    result.metadata() = frame.metadata();
    const detail::CellGrid grid{data.width, data.height, data.columns, data.rows};
    for (std::size_t c = 0; c < data.channels; ++c) {
        const detail::BSplineSurface surface(data.offsets[c], grid);
        std::vector<detail::BSplineSurface::Taps> columns(data.width);
        for (std::size_t x = 0; x < data.width; ++x) {
            columns[x] = surface.column_taps(x);
        }
        const std::span<const float> source = frame.plane(c);
        const std::span<float> target = result.plane(c);
        const double bias = data.bias[c];
        const double slope_x = data.slope_x(c);
        const double slope_y = data.slope_y(c);
        std::vector<double> from_middle(data.width);
        for (std::size_t x = 0; x < data.width; ++x) {
            from_middle[x] = detail::from_middle(x, data.width);
        }
        constexpr std::size_t rows_per_block = 16;
        detail::parallel_for(
            data.height, rows_per_block,
            context.part(static_cast<double>(c) / static_cast<double>(data.channels),
                         static_cast<double>(c + 1) / static_cast<double>(data.channels)),
            [&](std::size_t begin, std::size_t end) {
                std::vector<double> row(surface.row_length());
                for (std::size_t y = begin; y < end; ++y) {
                    surface.row_coefficients(surface.row_taps(y), row);
                    // k(x, y) as LocalNormalisationData::brightness_at gives it.
                    const double row_scale =
                        data.brightness[c] + slope_y * detail::from_middle(y, data.height);
                    for (std::size_t x = 0; x < data.width; ++x) {
                        const std::size_t index = y * data.width + x;
                        const float sample = source[index];
                        if (!std::isfinite(sample) || sample == 0.0F) {
                            target[index] = sample;
                            continue;
                        }
                        const double k = row_scale + slope_x * from_middle[x];
                        double value = k * (static_cast<double>(sample) - bias) +
                                       detail::BSplineSurface::evaluate(row, columns[x]);
                        if (truncate) {
                            value = std::clamp(value, 0.0, 1.0);
                        }
                        target[index] = static_cast<float>(value);
                    }
                }
            });
    }
    result.metadata().keywords.push_back({"HISTORY", std::monostate{},
                                          "Starbench local normalisation: scale " +
                                              std::to_string(data.scale) + ", reference " +
                                              data.reference});
    return result;
}

// --- Identifiers ---------------------------------------------------------------------------------

std::string_view identifier(NormalisationReference value) noexcept {
    return name_in(references, value);
}
std::string_view identifier(UnmeasuredScale value) noexcept { return name_in(unmeasured, value); }
std::optional<NormalisationReference> normalisation_reference_from(std::string_view text) {
    return value_in(references, text);
}
std::optional<UnmeasuredScale> unmeasured_scale_from(std::string_view text) {
    return value_in(unmeasured, text);
}
std::vector<std::string_view> normalisation_reference_identifiers() { return names_in(references); }
std::vector<std::string_view> unmeasured_scale_identifiers() { return names_in(unmeasured); }
std::string_view identifier(ReferenceCriterion value) noexcept { return name_in(criteria, value); }
std::optional<ReferenceCriterion> reference_criterion_from(std::string_view text) {
    return value_in(criteria, text);
}
std::vector<std::string_view> reference_criterion_identifiers() { return names_in(criteria); }

std::vector<std::size_t> local_normalisation_scales() {
    const std::span<const std::size_t> scales = detail::normalisation_scales();
    return {scales.begin(), scales.end()};
}

std::size_t snapped_local_normalisation_scale(double requested) {
    return detail::snap_normalisation_scale(requested);
}

std::size_t local_normalisation_frame_memory(std::size_t width, std::size_t height,
                                             std::size_t channels) {
    // The star detection's planes, the outlier mask and the normalised frame.
    constexpr std::size_t bytes_per_pixel = 40;
    return width * height * (bytes_per_pixel + channels * sizeof(float));
}

// --- The run -------------------------------------------------------------------------------------

LocalNormalisationReport compute_local_normalisation(std::span<const std::filesystem::path> paths,
                                                     const LocalNormalisationOptions& options,
                                                     const ExecutionContext& context) {
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    check_options(options);
    if (paths.empty()) {
        throw ProcessError("there are no frames to normalise");
    }
    LocalNormalisationReport report;
    const FrameIO& io = options.io;
    io.check_destination();
    if (io.write_files && options.output_directory.empty() &&
        std::any_of(paths.begin(), paths.end(), [&](const auto& path) {
            return io.images.contains(path);
        })) {
        throw ProcessError("choose a folder for the local normalisation data");
    }
    report.options = options;
    report.options.io = {};
    report.scale = detail::snap_normalisation_scale(options.scale);
    const std::size_t count = paths.size();
    report.frames.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        NormalisedFrame& frame = report.frames[i];
        frame.path = paths[i];
        frame.weight = nan;
        if (!io.write_files) {
            continue;
        }
        frame.data_file = local_normalisation_path(paths[i], options.output_directory);
        if (options.write_normalised_frames) {
            frame.normalised_file = normalised_path(paths[i], options);
        }
    }
    // Two frames must not write the same files, nor a file be one of the frames or the file of
    // the reference.
    // Compared with links resolved, since a folder can have several names.
    const auto place = [](const std::filesystem::path& path) {
        std::error_code error;
        std::filesystem::path resolved =
            std::filesystem::weakly_canonical(std::filesystem::absolute(path), error);
        return error ? std::filesystem::absolute(path).lexically_normal() : resolved;
    };
    std::set<std::filesystem::path> inputs;
    {
        std::map<std::filesystem::path, std::size_t> outputs;
        for (const std::filesystem::path& path : paths) {
            inputs.insert(place(path));
        }
        std::optional<std::filesystem::path> reference_input;
        if (options.reference == NormalisationReference::file &&
            !io.images.contains(options.reference_file)) {
            reference_input = place(options.reference_file);
        }
        const std::string over_reference = " would replace the file the reference is read from";
        for (std::size_t i = 0; i < count; ++i) {
            for (const std::filesystem::path* file :
                 {&report.frames[i].data_file, &report.frames[i].normalised_file}) {
                if (file->empty()) {
                    continue;
                }
                const std::filesystem::path key = place(*file);
                if (inputs.contains(key)) {
                    throw ParameterError("the file " + detail::path_text(*file) + " of the frame " +
                                         detail::path_text(paths[i]) + " would replace a frame");
                }
                if (reference_input && key == *reference_input) {
                    throw ParameterError("the file " + detail::path_text(*file) + " of the frame " +
                                         detail::path_text(paths[i]) + over_reference);
                }
                const auto [at, added] = outputs.emplace(key, i);
                if (!added && at->second != i) {
                    throw ParameterError("the frames " + detail::path_text(paths[at->second]) +
                                         " and " + detail::path_text(paths[i]) +
                                         " would both write " + detail::path_text(*file));
                }
            }
        }
        if (io.write_files && !options.reference_output.empty()) {
            // Its name is free, so it may also be a hard link to an input.
            const auto is_output = [&](const std::filesystem::path& path) {
                std::error_code error;
                return std::filesystem::equivalent(path, options.reference_output, error) && !error;
            };
            const std::filesystem::path key = place(options.reference_output);
            if (inputs.contains(key) || std::any_of(paths.begin(), paths.end(), is_output)) {
                throw ParameterError("the file " + detail::path_text(options.reference_output) +
                                     " of the reference would replace a frame");
            }
            if (reference_input && (key == *reference_input || is_output(options.reference_file))) {
                throw ParameterError("the file " + detail::path_text(options.reference_output) +
                                     " of the reference" + over_reference);
            }
            if (const auto at = outputs.find(key); at != outputs.end()) {
                throw ParameterError("the reference and the frame " +
                                     detail::path_text(paths[at->second]) + " would both write " +
                                     detail::path_text(options.reference_output));
            }
        }
    }
    if (io.write_files && !options.output_directory.empty()) {
        std::error_code error;
        std::filesystem::create_directories(options.output_directory, error);
        if (error) {
            throw ProcessError("cannot make the folder " +
                               detail::path_text(options.output_directory) + ": " +
                               error.message());
        }
    }

    // The frames' size from the first that can be read.
    std::vector<std::optional<ImageFileInfo>> infos(count);
    std::optional<std::size_t> first_readable;
    for (std::size_t i = 0; i < count; ++i) {
        try {
            infos[i] = io.inspect(paths[i]);
            if (!first_readable) {
                first_readable = i;
            }
        } catch (const ImageIoError& error) {
            report.frames[i].message = error.what();
        }
    }
    if (!first_readable) {
        throw ProcessError("none of the frames can be read: " + report.frames.front().message);
    }
    const std::size_t width = infos[*first_readable]->width;
    const std::size_t height = infos[*first_readable]->height;
    const std::size_t channels = infos[*first_readable]->channels;
    for (std::size_t i = 0; i < count; ++i) {
        if (infos[i] && (infos[i]->width != width || infos[i]->height != height ||
                         infos[i]->channels != channels)) {
            report.frames[i].message =
                "the frame has " + size_text(infos[i]->width, infos[i]->height) + " with " +
                std::to_string(infos[i]->channels) + " channel(s), the first frame " +
                size_text(width, height) + " with " + std::to_string(channels);
            infos[i].reset();
        }
    }
    if (width < 2 * report.scale || height < 2 * report.scale) {
        std::size_t fitting = 0;
        for (const std::size_t scale : detail::normalisation_scales()) {
            if (2 * scale <= std::min(width, height)) {
                fitting = scale;
            }
        }
        throw ProcessError("the frames of " + size_text(width, height) +
                           " are too small for the normalisation scale " +
                           std::to_string(report.scale) +
                           ": they must be at least twice the scale each way" +
                           (fitting > 0 ? "; choose a scale of at most " + std::to_string(fitting)
                                        : std::string()));
    }
    const std::size_t frame_bytes = width * height * channels * sizeof(float);
    const std::size_t per_frame =
        frame_bytes + local_normalisation_frame_memory(width, height, channels);

    // Progress: the star signal of the frames, the reference, its model, the frames.
    const bool ranked = options.reference != NormalisationReference::file;
    const double signal_end = ranked ? 0.3 : 0.0;
    const double reference_end =
        options.reference == NormalisationReference::best_frames ? 0.42 : signal_end + 0.02;
    const double model_end = reference_end + 0.05;

    // The stars each frame shows, found while its star signal is measured, are kept for its
    // brightness scale as far as a quarter of the memory budget holds them; the others are found
    // again (with the same result).
    std::vector<std::shared_ptr<const detail::PhotometryStars>> found_stars(count);
    std::atomic<std::size_t> found_bytes{0};
    const std::size_t found_limit = options.memory_budget / 4;

    // The measure of every frame by the reference criterion, for the best frames.
    std::vector<std::size_t> ranking;
    if (ranked) {
        std::vector<std::vector<double>> weights(count);
        const bool psf = options.reference_criterion == ReferenceCriterion::psf_signal_weight;
        // The PSF signal measures a frame with a plane per channel and four of scratch.
        const std::size_t ranking_bytes =
            per_frame + (psf ? width * height * (channels + 4) * sizeof(float) : 0);
        const FrameThreads threads =
            frame_threads(context.part(0.0, signal_end), count,
                          std::max<std::size_t>(
                              options.memory_budget / std::max<std::size_t>(ranking_bytes, 1), 1));
        detail::parallel_for(count, 1, threads.outer, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                if (!infos[i]) {
                    continue;
                }
                try {
                    const Image frame = io.load(paths[i], threads.inner);
                    auto found = std::make_shared<const detail::PhotometryStars>(
                        detail::find_photometry_stars(
                            frame, photometry_options(options.stars, frame), threads.inner));
                    const StarSignal signal =
                        star_signal(frame, options.stars, found.get(), threads.inner);
                    switch (options.reference_criterion) {
                    case ReferenceCriterion::star_signal:
                        weights[i] = signal.weight;
                        break;
                    case ReferenceCriterion::stars:
                        weights[i].assign(channels, static_cast<double>(signal.stars));
                        break;
                    case ReferenceCriterion::psf_signal_weight: {
                        const PsfSignal measured = measure_psf_signal(frame, {}, threads.inner);
                        weights[i].assign(channels, 0.0);
                        for (std::size_t c = 0; c < channels; ++c) {
                            weights[i][c] =
                                psf_signal_weight(measured.channels[c], signal.noise[c]);
                        }
                        break;
                    }
                    }
                    const std::size_t bytes = found->stars.size() * sizeof(MeasuredStar);
                    if (options.match_brightness &&
                        found_bytes.fetch_add(bytes) + bytes <= found_limit) {
                        found_stars[i] = std::move(found);
                    } else if (options.match_brightness) {
                        found_bytes.fetch_sub(bytes);
                    }
                } catch (const ProcessCancelled&) {
                    throw;
                } catch (const std::exception& error) {
                    report.frames[i].message = error.what();
                    infos[i].reset();
                }
            }
        });
        // Each frame's weight against the highest of each channel, averaged over the channels.
        std::vector<double> highest(channels, 0.0);
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t c = 0; c < weights[i].size(); ++c) {
                highest[c] = std::max(highest[c], weights[i][c]);
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (!infos[i]) {
                continue;
            }
            double sum = 0.0;
            for (std::size_t c = 0; c < channels; ++c) {
                sum += highest[c] > 0.0 ? weights[i][c] / highest[c] : 0.0;
            }
            report.frames[i].weight = sum / static_cast<double>(channels);
            ranking.push_back(i);
        }
        std::stable_sort(ranking.begin(), ranking.end(), [&](std::size_t a, std::size_t b) {
            return report.frames[a].weight > report.frames[b].weight;
        });
        if (ranking.empty()) {
            throw ProcessError("none of the frames can be read: " + report.frames.front().message);
        }
    }

    // The reference.
    Image reference;
    if (options.reference == NormalisationReference::file) {
        try {
            reference = io.load(options.reference_file, detail::reading_context(context));
            name_cfa_pattern_as_loaded(reference, io.inspect(options.reference_file));
        } catch (const ImageIoError& error) {
            throw ProcessError(std::string("the reference cannot be read: ") + error.what());
        }
        report.reference = "the file " + detail::path_text(options.reference_file.filename());
        report.reference_file = options.reference_file;
    } else if (options.reference == NormalisationReference::best_frame || ranking.size() == 1) {
        reference = io.load(paths[ranking.front()], detail::reading_context(context));
        name_cfa_pattern_as_loaded(reference, *infos[ranking.front()]);
        report.reference_frames = {ranking.front()};
        report.reference = "the frame " + detail::path_text(paths[ranking.front()].filename()) +
                           " (" + criterion_text(options.reference_criterion) + ")";
    } else {
        const std::size_t n =
            std::min(ranking.size(), std::clamp<std::size_t>((ranking.size() + 2) / 3, 3,
                                                             options.reference_frames));
        report.reference_frames.assign(ranking.begin(),
                                       ranking.begin() + static_cast<std::ptrdiff_t>(n));
        std::vector<std::filesystem::path> best;
        for (const std::size_t i : report.reference_frames) {
            best.push_back(paths[i]);
        }
        // Offsets only: the scale of a frame as the integration measures it (the spread of its
        // samples) follows its noise as much as its brightness, and would carry the noise of
        // the frames into the brightness of the reference's stars.
        IntegrationOptions integration;
        integration.io.images = io.images;
        integration.output_normalisation = IntegrationNormalisation::additive;
        integration.rejection_normalisation = IntegrationNormalisation::additive;
        integration.rejection = rejection_for(n);
        integration.reference_frame = 0;
        integration.rejection_maps = false;
        integration.evaluate_noise = false;
        integration.memory_budget = options.memory_budget;
        integration.temporary_directory = options.temporary_directory;
        Integration made =
            integrate_frames(best, integration, context.part(signal_end, reference_end));
        reference = std::move(made.image);
        report.device = std::move(made.report.device);
        report.device_rows = made.report.device_rows;
        report.device_cpu_pixels = made.report.device_cpu_pixels;
        report.device_note = std::move(made.report.device_note);
        report.reference = "an integration of the " + std::to_string(n) + " frames " +
                           best_frames_text(options.reference_criterion);
    }
    if (reference.width() != width || reference.height() != height ||
        reference.channels() != channels) {
        throw ProcessError("the reference has " + size_text(reference.width(), reference.height()) +
                           " with " + std::to_string(reference.channels()) +
                           " channel(s), the frames " + size_text(width, height) + " with " +
                           std::to_string(channels));
    }
    report.reference_identity = image_identity(reference);
    report.reference_height = reference.height();
    if (io.write_files && !options.reference_output.empty()) {
        std::error_code error;
        if (!options.overwrite && std::filesystem::exists(options.reference_output, error)) {
            throw ProcessError("the reference's file " +
                               detail::path_text(options.reference_output) +
                               " exists; allow replacing files to write it again");
        }
        Image written = reference;
        written.metadata().keywords.push_back(
            {"HISTORY", std::monostate{},
             "Starbench local normalisation reference: " + report.reference});
        SaveOptions save;
        save.replace_existing = options.overwrite;
        detail::save_frame(options.before_publish, written, options.reference_output, save);
        report.reference_file = options.reference_output;
    }
    context.report_message("Local normalisation: the reference is " + report.reference + ".");

    // The reference's model and stars.
    const detail::PlaneSize size{.width = width, .height = height};
    const detail::UsableRange range{options.lowest_usable, options.highest_usable};
    ReferenceModel model;
    model.image = &reference;
    model.grids =
        model_grids(width, height, report.scale, options.samples_per_scale, options.fill_spacing);
    report.columns = model.grids.nodes.columns;
    report.rows = model.grids.nodes.rows;
    {
        const ExecutionContext part = context.part(reference_end, model_end);
        for (std::size_t c = 0; c < channels; ++c) {
            const std::span<const float> plane = reference.plane(c);
            model.noise.push_back(detail::band_noise(plane, size, range, part.part(0.0, 0.1)));
            std::optional<PlaneModel> plane_model =
                model_plane(plane, model.grids, range, {}, part.part(0.1, 0.4));
            if (!plane_model) {
                throw ProcessError("the reference has no usable samples" +
                                   channel_text(channels, c) +
                                   " between the lowest and the "
                                   "highest usable value");
            }
            model.planes.push_back(std::move(*plane_model));
        }
        if (options.match_brightness) {
            // The reference's stars, and among them those bright enough to measure the scale
            // from, measured again on their own: the aperture follows the median FWHM of the
            // stars measured, which faint stars, fitted less well, would pull one way in a
            // quiet reference and another in a noisy frame.
            const StarPhotometryOptions photometry = photometry_options(options.stars, reference);
            std::shared_ptr<const detail::PhotometryStars> found =
                report.reference_frames.size() == 1 ? found_stars[report.reference_frames.front()]
                                                    : nullptr;
            if (!found) {
                found = std::make_shared<const detail::PhotometryStars>(
                    detail::find_photometry_stars(reference, photometry, part.part(0.4, 0.8)));
            }
            const StarPhotometryResult own = detail::measure_own_star_fluxes(
                reference, *found, options.stars.most_stars, photometry, part.part(0.8, 0.9));
            for (const StarPhotometry& star : own.stars) {
                if (star.usable() && bright_enough(star, options.faintest_star_snr)) {
                    model.stars.push_back({star.x, star.y});
                }
            }
            model.photometry = detail::measure_fluxes_at(reference, *found, model.stars, photometry,
                                                         part.part(0.9, 0.95));
            model.wide = detail::measure_fluxes_at(reference, *found, model.stars,
                                                   wide_options(photometry), part.part(0.95, 1.0));
            model.nearest = nearest_neighbours(model.stars, *found);
            for (const StarPhotometry& star : model.photometry.stars) {
                report.reference_stars += star.usable() ? 1U : 0U;
            }
            if (report.reference_stars < options.least_stars) {
                report.warnings.push_back(
                    "the reference shows " + std::to_string(report.reference_stars) +
                    " usable star(s), fewer than the " + std::to_string(options.least_stars) +
                    " the brightness scale needs");
            }
        }
    }

    // The frames, as many at once as the budget holds besides the reference.
    const std::size_t held =
        frame_bytes + model.grids.fine.count() * channels * 16 + found_bytes.load();
    const std::size_t room = options.memory_budget > held ? options.memory_budget - held : 0;
    const FrameThreads threads = frame_threads(context.part(model_end, 1.0), count,
                                               std::max<std::size_t>(room / per_frame, 1));
    std::mutex report_mutex;
    detail::parallel_for(count, 1, threads.outer, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            NormalisedFrame& out = report.frames[i];
            if (!infos[i]) {
                out.status = NormalisationStatus::failed;
                continue;
            }
            bool image_written = false;
            try {
                std::error_code error;
                for (const std::filesystem::path* file : {&out.data_file, &out.normalised_file}) {
                    if (!file->empty() && !options.overwrite &&
                        std::filesystem::exists(*file, error)) {
                        throw ProcessError("its file " + detail::path_text(*file) +
                                           " exists; allow replacing files to write it again");
                    }
                }
                Image frame = io.load(paths[i], threads.inner);
                // The normalised frame of raw data names the pattern of its pixels.
                name_cfa_pattern_as_loaded(frame, *infos[i]);
                if (frame.width() != width || frame.height() != height ||
                    frame.channels() != channels) {
                    throw ProcessError("the frame has another size than the first frame");
                }
                auto data = std::make_shared<LocalNormalisationData>();
                data->frame = detail::path_text(paths[i].filename());
                data->width = width;
                data->height = height;
                data->channels = channels;
                data->frame_fingerprint = frame_fingerprint(frame);
                data->reference = report.reference;
                data->reference_identity = report.reference_identity;
                data->scale = report.scale;
                data->samples_per_scale = options.samples_per_scale;
                data->columns = model.grids.nodes.columns;
                data->rows = model.grids.nodes.rows;
                data->program_version = std::string(version());
                data->brightness.assign(channels, 1.0);
                data->bias.assign(channels, 0.0);
                data->stars.assign(channels, 0);
                data->brightness_slope_x.assign(channels, 0.0);
                data->brightness_slope_y.assign(channels, 0.0);

                // The brightness scale from the stars.
                std::string unmeasured_reason;
                if (options.match_brightness) {
                    const StarPhotometryOptions photometry =
                        photometry_options(options.stars, frame);
                    std::shared_ptr<const detail::PhotometryStars> found =
                        std::move(found_stars[i]);
                    if (!found) {
                        found = std::make_shared<const detail::PhotometryStars>(
                            detail::find_photometry_stars(frame, photometry, threads.inner));
                    }
                    const StarPhotometryResult stars = detail::measure_fluxes_at(
                        frame, *found, model.stars, photometry, threads.inner);
                    const StarPhotometryResult wide = detail::measure_fluxes_at(
                        frame, *found, model.stars, wide_options(photometry), threads.inner);
                    found.reset();
                    out.aperture_correction.assign(channels,
                                                   std::numeric_limits<double>::quiet_NaN());
                    out.aperture_correction_error.assign(channels, 0.0);
                    out.aperture_corrected.assign(channels, false);
                    for (std::size_t c = 0; c < channels; ++c) {
                        detail::MeasuredScale scale =
                            brightness_scale(model.photometry, stars, c, options, width, height);
                        if (!std::isnan(scale.value)) {
                            const ApertureCorrection correction = aperture_correction(
                                model.photometry, model.wide, model.nearest, stars, wide, c);
                            out.aperture_correction[c] = correction.factor;
                            out.aperture_correction_error[c] = correction.error;
                            if (std::isnan(correction.factor)) {
                                out.warnings.push_back(
                                    std::string(unmeasured_correction_text) +
                                    channel_text(channels, c) + " (" +
                                    std::to_string(correction.stars) + " single star(s), " +
                                    std::to_string(std::lround(100.0 * correction.single_share)) +
                                    " % of the " + std::to_string(correction.candidates) +
                                    " bright enough; at least " +
                                    std::to_string(fewest_correction_stars) + " and " +
                                    std::to_string(std::lround(100.0 * least_single_share)) +
                                    " % are needed); its brightness scale is not corrected for it");
                            } else if (correction.factor > largest_correction ||
                                       correction.factor < 1.0 / largest_correction) {
                                out.warnings.push_back(
                                    "the share of the stars' light outside the aperture differs "
                                    "from the reference's by a factor of " +
                                    detail::shortest_real_text(correction.factor) +
                                    channel_text(channels, c) +
                                    ", more than the stars' profiles allow; its brightness scale "
                                    "is not corrected for it");
                            } else if (std::abs(correction.factor - 1.0) > correction_significance *
                                                                               correction.error *
                                                                               correction.factor) {
                                scale.value *= correction.factor;
                                scale.slope_x *= correction.factor;
                                scale.slope_y *= correction.factor;
                                out.aperture_corrected[c] = true;
                            }
                        }
                        if (std::isnan(scale.value)) {
                            if (unmeasured_reason.empty()) {
                                unmeasured_reason = "its brightness scale cannot be measured" +
                                                    channel_text(channels, c) + ": " +
                                                    scale.problem;
                            }
                            continue;
                        }
                        data->brightness[c] = scale.value;
                        data->brightness_slope_x[c] = scale.slope_x;
                        data->brightness_slope_y[c] = scale.slope_y;
                        data->stars[c] = scale.stars;
                    }
                }
                if (!unmeasured_reason.empty()) {
                    switch (options.unmeasured_scale) {
                    case UnmeasuredScale::skip:
                        throw ProcessError(unmeasured_reason);
                    case UnmeasuredScale::mark_invalid:
                        data->valid = false;
                        data->invalid_reason = unmeasured_reason;
                        break;
                    case UnmeasuredScale::offsets_only:
                        data->brightness.assign(channels, 1.0);
                        data->brightness_slope_x.assign(channels, 0.0);
                        data->brightness_slope_y.assign(channels, 0.0);
                        data->stars.assign(channels, 0);
                        // No channel's scale holds an aperture correction any more; what was
                        // measured stays.
                        out.aperture_corrected.assign(channels, false);
                        out.warnings.push_back(unmeasured_reason + "; it is normalised with the "
                                                                   "scale 1 (offsets only)");
                        break;
                    }
                }

                // The offsets from the backgrounds.
                for (std::size_t c = 0; c < channels; ++c) {
                    const std::span<const float> plane = frame.plane(c);
                    const double noise = detail::band_noise(plane, size, range, threads.inner);
                    std::optional<PlaneModel> background =
                        model_plane(plane, model.grids, range, {}, threads.inner);
                    if (!background) {
                        throw ProcessError("the frame has no usable samples" +
                                           channel_text(channels, c) +
                                           " between the lowest and the highest usable value");
                    }
                    std::size_t outliers = 0;
                    if (options.outlier_rejection) {
                        const detail::OutlierPlanes planes{.frame = plane,
                                                           .reference = reference.plane(c),
                                                           .size = size,
                                                           .cells = model.grids.fine,
                                                           .frame_background = background->fine,
                                                           .reference_background =
                                                               model.planes[c].fine,
                                                           .frame_noise = noise,
                                                           .reference_noise = model.noise[c]};
                        const detail::OutlierTest test{options.frame_threshold,
                                                       options.reference_threshold,
                                                       options.hot_pixel_radius};
                        const std::vector<std::uint8_t> mask =
                            detail::outlier_mask(planes, test, range, outliers, threads.inner);
                        if (outliers > 0) {
                            background =
                                model_plane(plane, model.grids, range, mask, threads.inner);
                            if (!background) {
                                throw ProcessError("the frame has no usable samples" +
                                                   channel_text(channels, c) +
                                                   " outside its outliers");
                            }
                        }
                    }
                    out.outliers.push_back(static_cast<double>(outliers) /
                                           static_cast<double>(size.count()));
                    // The offsets with the frame's background times k at each node: the scale
                    // comes from the stars first, the offsets take what is left.
                    std::vector<double> node_scales(model.grids.nodes.count());
                    for (std::size_t row = 0; row < model.grids.nodes.rows; ++row) {
                        for (std::size_t column = 0; column < model.grids.nodes.columns; ++column) {
                            node_scales[row * model.grids.nodes.columns + column] = scale_at(
                                *data, c,
                                (static_cast<double>(column) + 0.5) * model.grids.nodes.spacing_x(),
                                (static_cast<double>(row) + 0.5) * model.grids.nodes.spacing_y());
                        }
                    }
                    data->offsets.push_back(detail::offset_nodes(model.planes[c].nodes,
                                                                 background->nodes, node_scales));
                    const auto [low, median, high] = spread_of(data->offsets.back());
                    out.offset_low.push_back(low);
                    out.offset_median.push_back(median);
                    out.offset_high.push_back(high);
                }
                out.brightness = data->brightness;
                for (std::size_t c = 0; c < channels; ++c) {
                    out.brightness_change.push_back(data->brightness_change(c));
                }
                out.stars = data->stars;
                // The data file is written under a temporary name and replaces an earlier one
                // only once the normalised frame is written too: a frame that fails keeps the
                // data of an earlier run, which match its normalised frame.
                if (const std::string problem = file_problem(*data); !problem.empty()) {
                    throw ProcessError("its local normalisation data " + problem);
                }
                Image normalised;
                if (data->valid && (io.receive || (io.write_files && options.write_normalised_frames))) {
                    normalised = apply_local_normalisation(frame, *data, options.truncate,
                                                           threads.inner);
                }
                const std::filesystem::path pending =
                    io.write_files ? write_temporary_text(out.data_file, data_text(*data))
                                   : std::filesystem::path();
                // The normalised frame of an earlier run, under a temporary name from the moment
                // this run's takes its place until the data file is in place too.
                std::filesystem::path earlier;
                const auto restore_earlier = [&] {
                    if (earlier.empty()) {
                        return;
                    }
                    std::error_code failed;
                    std::filesystem::rename(earlier, out.normalised_file, failed);
                    if (failed) {
                        throw ProcessError("the normalised frame of an earlier run cannot be "
                                           "brought back to " +
                                           detail::path_text(out.normalised_file) + " and is now " +
                                           detail::path_text(earlier) + ": " + failed.message());
                    }
                    image_written = false;
                };
                try {
                    if (io.write_files && data->valid && options.write_normalised_frames) {
                        SaveOptions save;
                        save.replace_existing = options.overwrite;
                        const BeforePublish keep_earlier = [&](const auto& temporary,
                                                               const auto& file) {
                            if (options.before_publish) {
                                options.before_publish(temporary, file);
                            }
                            if (options.overwrite) {
                                earlier = set_aside(file);
                            }
                        };
                        detail::save_frame(keep_earlier, normalised, out.normalised_file, save);
                        image_written = true;
                    } else {
                        out.normalised_file.clear();
                    }
                } catch (...) {
                    std::error_code ignored;
                    std::filesystem::remove(pending, ignored);
                    restore_earlier();
                    throw;
                }
                try {
                    if (io.write_files) {
                        if (options.before_publish) {
                            options.before_publish(pending, out.data_file);
                        }
                        put_in_place(pending, out.data_file, options.overwrite);
                    }
                } catch (...) {
                    std::error_code cleanup;
                    std::filesystem::remove(pending, cleanup);
                    // The normalised frame written in this run goes again, so that none is left
                    // without the data it was normalised with, and an earlier one it replaced
                    // comes back. One that cannot be removed stays, and the report names it.
                    restore_earlier();
                    if (image_written) {
                        std::error_code ignored;
                        image_written = !std::filesystem::remove(out.normalised_file, ignored) &&
                                        std::filesystem::exists(out.normalised_file, ignored);
                    }
                    throw;
                }
                if (!earlier.empty()) {
                    std::error_code ignored;
                    std::filesystem::remove(earlier, ignored);
                }
                if (io.receive && data->valid) {
                    io.receive(i, normalised_path(paths[i], options), std::move(normalised));
                }
                out.status =
                    data->valid ? NormalisationStatus::normalised : NormalisationStatus::invalid;
                out.message = data->valid ? std::string() : data->invalid_reason;
                out.data = std::move(data);
            } catch (const ProcessCancelled&) {
                throw;
            } catch (const std::exception& error) {
                const std::lock_guard lock(report_mutex);
                out.status = NormalisationStatus::failed;
                out.message = error.what();
                out.data_file.clear();
                // Without a normalised frame of this run, nothing of the frame is normalised and
                // no scale holds an aperture correction. One that could not be removed after the
                // data file could not be put in place stays named, with what its scale holds.
                if (!image_written) {
                    out.normalised_file.clear();
                    std::fill(out.aperture_corrected.begin(), out.aperture_corrected.end(), false);
                }
            }
        }
    });
    for (const NormalisedFrame& frame : report.frames) {
        switch (frame.status) {
        case NormalisationStatus::normalised:
            ++report.normalised;
            break;
        case NormalisationStatus::invalid:
            ++report.invalid;
            break;
        case NormalisationStatus::failed:
            ++report.failed;
            break;
        }
    }
    // A normalised frame of an earlier run beside the data written now can be out of date. It is
    // named and left alone: nothing tells safely that nobody has worked on it since.
    if (io.write_files && !options.normalised_suffix.empty()) {
        std::set<std::filesystem::path> known = inputs;
        if (!options.reference_output.empty()) {
            known.insert(place(options.reference_output));
        }
        for (const NormalisedFrame& frame : report.frames) {
            if (frame.status == NormalisationStatus::failed || !frame.normalised_file.empty()) {
                continue;
            }
            const std::filesystem::path beside = normalised_path(frame.path, options);
            std::error_code error;
            if (std::filesystem::is_regular_file(beside, error) && !known.contains(place(beside))) {
                report.warnings.push_back("the file " + detail::path_text(beside) +
                                          " was not written by this run and may not match the new "
                                          "data of its frame; it can be a normalised frame of an "
                                          "earlier run, and is left as it is");
            }
        }
    }
    // A field too crowded for the aperture correction is so in every frame: said once.
    const auto is_unmeasured = [](const std::string& warning) {
        return warning.starts_with(unmeasured_correction_text);
    };
    std::size_t uncorrected = 0;
    for (const NormalisedFrame& frame : report.frames) {
        if (frame.status != NormalisationStatus::failed &&
            std::any_of(frame.warnings.begin(), frame.warnings.end(), is_unmeasured)) {
            ++uncorrected;
        }
    }
    if (uncorrected >= fewest_summarised_frames &&
        2 * uncorrected > report.normalised + report.invalid) {
        for (NormalisedFrame& frame : report.frames) {
            if (frame.status != NormalisationStatus::failed) {
                std::erase_if(frame.warnings, is_unmeasured);
            }
        }
        report.warnings.push_back(
            "the brightness scales of " + std::to_string(uncorrected) + " of " +
            std::to_string(report.normalised + report.invalid) +
            " frame(s) are not corrected for the share of the stars' light outside the "
            "aperture: too few of the stars stand alone to measure it (at least " +
            std::to_string(fewest_correction_stars) + " and " +
            std::to_string(std::lround(100.0 * least_single_share)) +
            " % of those bright enough are needed)");
    }
    context.report_message("Local normalisation: " + std::to_string(report.normalised) + " of " +
                           std::to_string(count) + " frame(s) normalised.");
    context.report_progress(1.0);
    return report;
}

} // namespace starbench
