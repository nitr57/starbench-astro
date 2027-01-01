// SPDX-License-Identifier: GPL-3.0-or-later

// The PSF signal of a frame (starbench/psf_signal.h).
//
// Per channel: the stars are found and fitted with an elliptical Moffat profile of exponent
// beta = 4 (measure_stars, with g^-4 formed by products). The flux of a star is the sum, over
// the pixels whose centres lie inside the ellipse of the fitted profile at a tenth of its
// maximum, of the samples above the fitted local background less that background; its mean flux
// is the flux over the area of that ellipse, pi r_x r_y, with
// r = (FWHM / 2) sqrt((10^(1/beta) - 1) / (2^(1/beta) - 1)) along each axis, grown by the growth
// factor. Stars with a sample above the saturation level, stars marked saturated by the fit and
// stars at the edge are left out; of the rest, the most_stars brightest are measured. M* is the
// median of the distances below the large-scale background (below_background_distances), N*
// 2.48308 times their median absolute deviation.
//
// The weight c1 (sum f)(sum f / A) / (c2 sigma_n M*) and the ratio c3 (sum f)^2 / (c4 sigma_n^2)
// and their constants are those of the PSF signal weight and the PSF SNR estimator of
// J. Conejero, E. L. Radice, R. Sartori, "New Image Weighting Algorithms in PixInsight"
// (Pleiades Astrophoto, 2022, https://pixinsight.com/doc/docs/ImageWeighting/ImageWeighting.html,
// read 2026-12-11), as are the measurement region at a tenth of the maximum, the growth factor,
// the saturation threshold relative to the highest sample (1, so that it leaves nothing out by
// default), the most stars, the background at 256 pixels and the keywords PSFFLXnn, PSFMFLnn,
// PSFMSTnn, PSFNSTnn, PSFSGNnn and PSFSGTYP. The profile, an elliptical Moffat profile of fixed
// exponent 4, is the default PSF type of J. Conejero, "ImageAnalysis" (PixInsight Reference
// Documentation, Pleiades Astrophoto, 2026, https://pixinsight.com/doc/tools/ImageAnalysis/
// ImageAnalysis.html, read 2026-12-13 in the copy installed with the program), whose other
// types are fixed exponents and a Gaussian, none with the exponent fitted per star. With the
// exponent fitted per star, a faint star whose fit ran wide with a low exponent took in its
// bright neighbours and moved the weight of a synthetic frame by tens of per cent from one noise
// pattern to the next (tests/psf_signal_test.cpp); the fixed exponent does not. That fit, and
// fits of exponent 4 on other fields, had run wide at the Gaussian stage already, beyond the
// window fitted, with the background below the sky, and summed the sky over their wide ellipses;
// measure_stars now fails a fit wider than its window, after one more Gaussian fit in a window
// sized for the width found (star_measurement.cpp). Where Starbench differs: the large-scale
// background is the multiscale median of local normalisation on a grid of cell medians rather
// than a multiscale median transform of the pixels; there is no automatic
// choice among the exponents 2.5, 4, 6 and 10 and a Gaussian; the stars come from
// star_selection; the noise sigma_n is the multiresolution support estimate of the noise
// keywords NOISEnn; and the fluxes are not cleaned by robust Chauvenet rejection (M. P. Maples,
// D. E. Reichart et al., "Robust Chauvenet Outlier Rejection", ApJS 238 (2018), 2). The fluxes
// of a field follow a power law over decades, so a rejection on them cuts the brightest stars,
// which carry most of the light, and where it cuts changes with the noise: on synthetic fields
// of one scene the weight moved by up to 30 % from one noise pattern to the next, and with the
// rejection on the ratio of the measured to the fitted flux it still switched between no star
// and a seventh of the stars, a fifth of the light. Without it the weights of one scene agree
// within 2 %; measure_stars has already left out hot pixels, cosmic ray hits and failed fits.
//
// Sources in a row across the image do not count (stars/source_rows.h). The flashes of an aircraft
// and the pieces of a trail with steep sides are fitted as stars, often as the brightest of the
// frame. Counted, 48 flashes gave one of six frames 6.3 times the weight of the others, and the
// pieces of one trail in a small field 16 times.

#include <starbench/psf_signal.h>

#include "frames/acquisition.h"
#include "frames/frame_memory.h"
#include "frames/normalisation_model.h"
#include "io/header_text.h"
#include "stars/source_rows.h"
#include "stars/star_detection.h"
#include "stars/star_fit.h"
#include "statistics_range.h"

#include <starbench/star_measurement.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace starbench {

namespace {

constexpr double weight_numerator = 8.0832e-6;
constexpr double weight_denominator = 9.0e6;
constexpr double snr_numerator = 1.350e-7;
constexpr double snr_denominator = 4.987e6;
/// N* over the median absolute deviation of the distances below the background.
constexpr double noise_per_deviation = 2.48308;

/// The exponent of the Moffat profile fitted.
constexpr double moffat_beta = 4.0;

/// Sources in a row lie within half the median FWHM of their line, or this many pixels if that is
/// more.
constexpr double least_row_distance = 1.5;

/// The semi-axis of the ellipse at a tenth of the maximum over half the FWHM, for a Moffat
/// profile of exponent beta.
double tenth_per_half_maximum(double beta) {
    return std::sqrt((std::pow(10.0, 1.0 / beta) - 1.0) / (std::pow(2.0, 1.0 / beta) - 1.0));
}

/// The middle value, or the mean of the two middle values; 0 for none.
double median_of(std::vector<float>& values) {
    if (values.empty()) {
        return 0.0;
    }
    const std::size_t n = values.size();
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(n / 2);
    std::nth_element(values.begin(), middle, values.end());
    const auto upper = static_cast<double>(*middle);
    if (n % 2 == 1) {
        return upper;
    }
    const auto lower = static_cast<double>(*std::max_element(values.begin(), middle));
    return 0.5 * (lower + upper);
}

std::string two_digits(std::size_t value) {
    return (value < 10 ? "0" : "") + std::to_string(value);
}

void check_options(const PsfSignalOptions& options) {
    if (options.most_stars < 1 || options.most_stars > 1000000) {
        throw ParameterError("most_stars", std::to_string(options.most_stars) +
                                               " is outside the allowed range 1 to 1000000");
    }
    if (!(options.saturation_level > 0.0 && options.saturation_level <= 1.0)) {
        throw ParameterError("saturation_level",
                             detail::number_text(options.saturation_level) +
                                 " is outside the allowed range 0 (exclusive) to 1");
    }
    if (!(options.growth >= 0.5 && options.growth <= 4.0)) {
        throw ParameterError("growth", detail::number_text(options.growth) +
                                           " is outside the allowed range 0.5 to 4");
    }
}

/// The PSF signal of one plane.
PsfSignalChannel channel_signal(const Image& plane, const PsfSignalOptions& options,
                                const ExecutionContext& context) {
    PsfSignalChannel channel;
    const std::size_t width = plane.width();
    const std::size_t height = plane.height();
    const std::span<const float> samples = plane.plane(0);
    StarDetectionOptions detection;
    detection.profile = StarProfile::moffat;
    detection.moffat_beta = moffat_beta;
    const StarMeasurement found = detail::measure_stars_without_background(
        plane, detection, context.part(0.0, 0.7), detail::MoffatPower::fourth_power);
    const double factor = options.growth * tenth_per_half_maximum(moffat_beta) / 2.0;

    // A level relative to the highest sample: at 1, no finite sample lies above it.
    double level = options.saturation_level;
    if (options.saturation_relative && level == 1.0) {
        level = std::numeric_limits<double>::infinity();
    } else if (options.saturation_relative) {
        float highest = -std::numeric_limits<float>::infinity();
        for (const float sample : samples) {
            if (std::isfinite(sample)) {
                highest = std::max(highest, sample);
            }
        }
        level *= static_cast<double>(highest);
    }

    // The light of the stars measured, the brightest first, and where they lie.
    struct Light {
        double flux = 0.0;
        double mean_flux = 0.0;
    };
    std::vector<Light> lights;
    std::vector<float> widths;
    std::vector<detail::SourcePlace> places;
    for (const MeasuredStar& star : found.stars) {
        if (lights.size() >= options.most_stars) {
            break;
        }
        if (star.saturated || star.edge) {
            continue;
        }
        const double major = factor * star.fwhm_major;
        const double minor = factor * star.fwhm_minor;
        if (!(major > 0.0) || !(minor > 0.0)) {
            continue;
        }
        const double angle = star.angle * std::numbers::pi / 180.0;
        const double cosine = std::cos(angle);
        const double sine = std::sin(angle);
        const auto first_x = static_cast<std::ptrdiff_t>(std::floor(star.x - major));
        const auto last_x = static_cast<std::ptrdiff_t>(std::ceil(star.x + major));
        const auto first_y = static_cast<std::ptrdiff_t>(std::floor(star.y - major));
        const auto last_y = static_cast<std::ptrdiff_t>(std::ceil(star.y + major));
        double flux = 0.0;
        bool saturated = false;
        for (std::ptrdiff_t y = std::max<std::ptrdiff_t>(first_y, 0);
             y <= std::min<std::ptrdiff_t>(last_y, static_cast<std::ptrdiff_t>(height) - 1); ++y) {
            for (std::ptrdiff_t x = std::max<std::ptrdiff_t>(first_x, 0);
                 x <= std::min<std::ptrdiff_t>(last_x, static_cast<std::ptrdiff_t>(width) - 1);
                 ++x) {
                const double dx = static_cast<double>(x) + 0.5 - star.x;
                const double dy = static_cast<double>(y) + 0.5 - star.y;
                const double u = (dx * cosine + dy * sine) / major;
                const double v = (dy * cosine - dx * sine) / minor;
                if (u * u + v * v > 1.0) {
                    continue;
                }
                const float sample =
                    samples[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
                if (!std::isfinite(sample)) {
                    continue;
                }
                const auto value = static_cast<double>(sample);
                if (value > level) {
                    saturated = true;
                }
                if (value > star.background) {
                    flux += value - star.background;
                }
            }
        }
        if (saturated || !(flux > 0.0)) {
            continue;
        }
        lights.push_back({flux, flux / (std::numbers::pi * major * minor)});
        widths.push_back(static_cast<float>(star.fwhm));
        places.push_back({star.x, star.y});
    }
    // The blinking lights of an aircraft and the pieces of a trail are no stars.
    const std::vector<char> in_row =
        detail::sources_in_rows(places, static_cast<double>(width), static_cast<double>(height),
                                std::max(least_row_distance, 0.5 * median_of(widths)));
    for (std::size_t n = 0; n < lights.size(); ++n) {
        if (in_row[n] == 0) {
            ++channel.stars;
            channel.flux += lights[n].flux;
            channel.mean_flux += lights[n].mean_flux;
        }
    }

    const std::vector<float> distances = detail::below_background_distances(
        samples, detail::PlaneSize{.width = width, .height = height}, context.part(0.7, 0.9));
    const ExecutionContext rest = context.part(0.9, 0.98);
    if (detail::finite_count(distances, rest) == distances.size()) {
        // The median of the distances and that of their deviations from it, each deviation
        // rounded to float, as median_of gives them, by selection on the threads.
        if (!distances.empty()) {
            const detail::RangeStatistics spread =
                detail::rounded_deviation_statistics(distances, distances.size(), rest);
            channel.background = spread.median;
            channel.background_noise = noise_per_deviation * spread.mad;
        }
    } else {
        // An infinite background: the infinite distances take part.
        std::vector<float> values = distances;
        channel.background = median_of(values);
        if (!std::isfinite(channel.background)) {
            // No distance has a deviation from an infinite median.
            channel.background_noise = channel.background;
        } else {
            for (float& value : values) {
                value =
                    static_cast<float>(std::abs(static_cast<double>(value) - channel.background));
            }
            channel.background_noise = noise_per_deviation * median_of(values);
        }
    }
    context.report_progress(1.0);
    return channel;
}

std::optional<double> finite_keyword(const ImageMetadata& metadata, const std::string& name) {
    const std::optional<double> value = detail::numeric_keyword(metadata, name);
    if (!value || !std::isfinite(*value) || *value < 0.0) {
        return std::nullopt;
    }
    return value;
}

} // namespace

PsfSignal measure_psf_signal(const Image& frame, const PsfSignalOptions& options,
                             const ExecutionContext& context) {
    check_options(options);
    PsfSignal signal;
    const std::size_t channels = frame.channels();
    signal.channels.resize(channels);
    if (frame.width() == 0 || frame.height() == 0) {
        context.report_progress(1.0);
        return signal;
    }
    for (std::size_t c = 0; c < channels; ++c) {
        const ExecutionContext part =
            context.part(static_cast<double>(c) / static_cast<double>(channels),
                         static_cast<double>(c + 1) / static_cast<double>(channels));
        if (channels == 1) {
            signal.channels[c] = channel_signal(frame, options, part);
            continue;
        }
        Image plane = Image::uninitialized(frame.width(), frame.height(), 1);
        std::copy(frame.plane(c).begin(), frame.plane(c).end(), plane.plane(0).begin());
        signal.channels[c] = channel_signal(plane, options, part);
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    context.report_progress(1.0);
    return signal;
}

namespace detail {

std::size_t psf_signal_memory(std::size_t width, std::size_t height, std::size_t channels,
                              bool masked, unsigned threads) noexcept {
    const PlaneSize size{.width = width, .height = height};
    // channel_signal measures a plane as an image of one channel.
    return (channels > 1 ? size.count() * sizeof(float) : 0) +
           star_candidates_memory(size, 1, masked, threads);
}

} // namespace detail

double psf_signal_weight(const PsfSignalChannel& channel, double noise) {
    if (!(channel.flux > 0.0) || !(channel.mean_flux > 0.0) || !(noise > 0.0) ||
        !(channel.background > 0.0) || !std::isfinite(noise)) {
        return 0.0;
    }
    return (weight_numerator * channel.flux * channel.mean_flux) /
           (weight_denominator * noise * channel.background);
}

double psf_snr(const PsfSignalChannel& channel, double noise) {
    if (!(channel.flux > 0.0) || !(noise > 0.0) || !std::isfinite(noise)) {
        return 0.0;
    }
    return (snr_numerator * channel.flux * channel.flux) / (snr_denominator * noise * noise);
}

std::vector<HeaderKeyword> psf_signal_keywords(const PsfSignal& signal) {
    std::vector<HeaderKeyword> keywords;
    for (std::size_t c = 0; c < signal.channels.size(); ++c) {
        const PsfSignalChannel& channel = signal.channels[c];
        const std::string nn = two_digits(c);
        const std::string of = " of channel " + std::to_string(c);
        keywords.push_back({"PSFFLX" + nn, channel.flux, "sum of PSF fluxes" + of});
        keywords.push_back({"PSFMFL" + nn, channel.mean_flux, "sum of mean PSF fluxes" + of});
        keywords.push_back({"PSFMST" + nn, channel.background, "M* background distance" + of});
        keywords.push_back({"PSFNST" + nn, channel.background_noise, "N* noise estimate" + of});
        keywords.push_back({"PSFSGN" + nn, static_cast<std::int64_t>(channel.stars),
                            "stars of the PSF signal" + of});
    }
    if (!signal.profile.empty()) {
        keywords.push_back({"PSFSGTYP", signal.profile, "PSF fitted for the PSF signal"});
    }
    return keywords;
}

namespace {

/// A keyword's name in capitals: XISF keeps the spelling of a name, and the numbers of the PSF
/// signal are found whatever it is, so its profile and its removal must be too.
std::string in_capitals(std::string_view name) {
    std::string text(name);
    for (char& c : text) {
        if (c >= 'a' && c <= 'z') {
            c = static_cast<char>(c - 'a' + 'A');
        }
    }
    return text;
}

} // namespace

bool is_psf_signal_keyword(const std::string& given) {
    const std::string name = in_capitals(given);
    if (name == "PSFSGTYP") {
        return true;
    }
    if (name.size() != 8 || std::isdigit(static_cast<unsigned char>(name[6])) == 0 ||
        std::isdigit(static_cast<unsigned char>(name[7])) == 0) {
        return false;
    }
    const std::string stem = name.substr(0, 6);
    return stem == "PSFFLX" || stem == "PSFMFL" || stem == "PSFMST" || stem == "PSFNST" ||
           stem == "PSFSGN";
}

std::optional<PsfSignal> read_psf_signal(const ImageMetadata& metadata, std::size_t channels) {
    PsfSignal signal;
    signal.channels.resize(channels);
    for (std::size_t c = 0; c < channels; ++c) {
        const std::string nn = two_digits(c);
        const auto flux = finite_keyword(metadata, "PSFFLX" + nn);
        const auto mean_flux = finite_keyword(metadata, "PSFMFL" + nn);
        const auto background = finite_keyword(metadata, "PSFMST" + nn);
        const auto stars = finite_keyword(metadata, "PSFSGN" + nn);
        if (!flux || !mean_flux || !background || !stars) {
            return std::nullopt;
        }
        PsfSignalChannel& channel = signal.channels[c];
        channel.flux = *flux;
        channel.mean_flux = *mean_flux;
        channel.background = *background;
        channel.stars = static_cast<std::size_t>(*stars);
        channel.background_noise = finite_keyword(metadata, "PSFNST" + nn).value_or(0.0);
    }
    signal.profile.clear();
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (in_capitals(keyword.name) == "PSFSGTYP") {
            if (const auto* text = std::get_if<std::string>(&keyword.value)) {
                signal.profile = std::string(detail::trim(*text));
            }
            break;
        }
    }
    return signal;
}

} // namespace starbench
