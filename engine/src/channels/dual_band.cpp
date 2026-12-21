// SPDX-License-Identifier: GPL-3.0-or-later

// The separation of H-alpha and O III in a colour image taken through a dual-band filter
// (starbench/dual_band.h): the mixing matrix from curves, the measurement of the backgrounds and
// the noise, the weighted least-squares solution and its application.
//
// The idea of solving the channels of a dual-band image for the two lines with the crosstalk of
// the colour filters comes from the script VeraLux Alchemy for Siril (R. Paterniti, GPL-3.0-or-
// later, https://gitlab.com/free-astro/siril-scripts, folder VeraLux), which solves the green and
// the blue channel each for O III with tabulated coefficients per camera and averages them. This
// file shares no code with it: the matrix comes from the user's curves, the solution is the
// weighted least-squares one of all three channels (C. L. Lawson and R. J. Hanson, "Solving
// Least Squares Problems", Prentice-Hall, 1974, chapter 1), and the weights from noise measured
// on the image.
//
// The background level of a channel is the clipped median of E. Bertin and S. Arnouts,
// "SExtractor: Software for source extraction", A&AS 117 (1996), 393, with the MAD as the width
// (P. J. Rousseeuw and C. Croux, JASA 88, 1993), as neutral_background measures it. The noise
// from which the weights come is that of means of blocks of pixels, from the MAD of the
// differences of neighbouring blocks, which a smooth background does not change; on a debayered
// image the noise of a pixel says little about the light each channel collected, since
// interpolation spreads the noise of one photosite over its neighbours, more for the red and blue
// channels (a quarter of the photosites each) than for green (half of them). The correlations of
// the channels' noise come from the spreads of sums and differences of the standardised
// differences (R. Gnanadesikan and J. R. Kettenring, Biometrics 28, 1972, 81).

#include <starbench/dual_band.h>

#include "process/float_result.h"
#include "process/parallel.h"
#include "statistics_range.h"

#include <starbench/statistics.h>
#include <starbench/synthetic_photometry.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace {

constexpr std::array<NebularLine, 10> lines{{
    {"H-beta 486.1 nm", h_beta_wavelength, LineTreatment::h_alpha},
    {"[O III] 495.9 nm", oiii_weak_wavelength, LineTreatment::oiii},
    {"[O III] 500.7 nm", oiii_wavelength, LineTreatment::oiii},
    {"He I 587.6 nm", 587.56, LineTreatment::not_separated},
    {"[O I] 630.0 nm", 630.03, LineTreatment::not_separated},
    {"[N II] 654.8 nm", 654.80, LineTreatment::with_h_alpha},
    {"H-alpha 656.3 nm", h_alpha_wavelength, LineTreatment::h_alpha},
    {"[N II] 658.3 nm", 658.34, LineTreatment::with_h_alpha},
    {"[S II] 671.6 nm", 671.64, LineTreatment::not_separated},
    {"[S II] 673.1 nm", 673.08, LineTreatment::not_separated},
}};

constexpr std::array<const char*, 3> channel_names{"red", "green", "blue"};

/// A line passes the filter where its transmission is above this share of the largest at any
/// of the lines.
constexpr double passing_share = 0.01;
/// A channel whose largest response is below this (of the matrix's largest, 1) sees neither line.
constexpr double blind_channel = 0.01;
/// From this correlation of two channels' noise on, a warning says that the weights are not the
/// best.
constexpr double correlation_warning = 0.5;
/// Blocks for the noise: about 32 across the shorter side, at most 8 x 8 pixels.
constexpr std::size_t blocks_across = 32;
constexpr std::size_t largest_noise_scale = 8;
/// Fewer pairs of neighbouring background blocks than this, and the weights come from the noise
/// of a pixel.
constexpr std::size_t fewest_pairs = 32;
constexpr std::size_t block_size = std::size_t{1} << 16U;

std::string number(double value, int digits = 4) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(digits) << value;
    return stream.str();
}

std::string fixed(double value, int decimals) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(decimals) << value;
    return stream.str();
}

/// "+ 0.02 G" or "- 0.02 G" after a first term, "0.02 G" or "-0.02 G" as the first.
std::string term(double factor, char channel, bool first) {
    std::string text;
    if (first) {
        text = number(factor, 4);
    } else {
        text = (factor < 0.0 ? " - " : " + ") + number(std::abs(factor), 4);
    }
    return text + " " + channel;
}

/// The response of a channel at a wavelength per unit energy flux: the wavelength (photons per
/// unit energy) times the channel's, the filter's and the sensor's curve there.
double response_at(const DualBandCurves& curves, std::size_t channel, double wavelength) {
    const double response = curves.channel_factors[channel] * wavelength *
                            curves.channels[channel].value_at(wavelength) *
                            curves.filter.value_at(wavelength) * curves.sensor.value_at(wavelength);
    // The glass last, so that a camera without it gives the numbers it gave before there was
    // glass to choose.
    return curves.glass.empty() ? response : response * curves.glass.value_at(wavelength);
}

/// Refuses a matrix that gives no channel a response to a line.
void check_columns(const std::array<std::array<double, 2>, 3>& response, const char* what) {
    constexpr std::array<const char*, 2> names{"H-alpha", "O III"};
    for (std::size_t k = 0; k < 2; ++k) {
        if (!(std::max({response[0][k], response[1][k], response[2][k]}) > 0.0)) {
            throw ProcessError(std::string("With ") + what + " no channel sees " + names[k] +
                               ", so it cannot be separated: check the filter and the channels' "
                               "curves (or the coefficients).");
        }
    }
}

/// 1.4826 times the MAD of the values (about their median).
double spread(const std::vector<float>& values, const ExecutionContext& context) {
    const detail::RangeStatistics statistics = detail::range_statistics(
        values, -std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), context);
    return statistics.count == 0 ? 0.0 : mad_to_standard_deviation * statistics.mad;
}

/// The noise of block means of the image's background and the correlations, as DualBandSolution
/// holds them; false if there are too few pairs of background blocks. A block is background
/// when its mean in every channel lies within the tolerance of the clipped median of all block
/// means, in units of their own spread: far tighter than the pixels' noise, so that the faint
/// wings of nebulae and stars, whose differences from block to block would count as noise, are
/// left out.
bool block_noise(const Image& image, double tolerance, double ceiling,
                 const ExecutionContext& context, std::size_t& scale, std::array<double, 3>& noise,
                 std::array<double, 3>& correlation) {
    scale = std::clamp<std::size_t>(std::min(image.width(), image.height()) / blocks_across,
                                    std::size_t{1}, largest_noise_scale);
    const std::size_t across = image.width() / scale;
    const std::size_t down = image.height() / scale;
    if (across < 2 || down < 1) {
        return false;
    }
    // The block means; NaN for a block with a sample that is not finite.
    std::array<std::vector<float>, 3> means;
    for (auto& plane : means) {
        plane.resize(across * down);
    }
    const double area = static_cast<double>(scale * scale);
    detail::parallel_for(down, 1, context.part(0.0, 0.4), [&](std::size_t begin, std::size_t end) {
        for (std::size_t by = begin; by < end; ++by) {
            for (std::size_t bx = 0; bx < across; ++bx) {
                for (std::size_t c = 0; c < 3; ++c) {
                    const std::span<const float> plane = image.plane(c);
                    double sum = 0.0;
                    for (std::size_t y = by * scale; y < (by + 1) * scale; ++y) {
                        for (std::size_t x = bx * scale; x < (bx + 1) * scale; ++x) {
                            sum += static_cast<double>(plane[y * image.width() + x]);
                        }
                    }
                    const double mean = sum / area;
                    means[c][by * across + bx] = std::isfinite(mean)
                                                     ? static_cast<float>(mean)
                                                     : std::numeric_limits<float>::quiet_NaN();
                }
            }
        }
    });
    std::array<detail::ClippedBackground, 3> levels{};
    for (std::size_t c = 0; c < 3; ++c) {
        const double step = 0.03 * static_cast<double>(c);
        const std::optional<detail::ClippedBackground> found = detail::clipped_background(
            means[c], tolerance, ceiling, context.part(0.4 + step, 0.43 + step));
        if (!found) {
            return false;
        }
        levels[c] = *found;
    }
    const auto usable = [&](std::size_t index) {
        for (std::size_t c = 0; c < 3; ++c) {
            const double mean = means[c][index];
            if (!(std::abs(mean - levels[c].level) <= tolerance * levels[c].noise)) {
                return false;
            }
        }
        return true;
    };
    // The differences of horizontally neighbouring background blocks in every channel.
    std::array<std::vector<float>, 3> differences;
    for (std::size_t by = 0; by < down; ++by) {
        for (std::size_t bx = 0; bx + 1 < across; ++bx) {
            const std::size_t index = by * across + bx;
            if (usable(index) && usable(index + 1)) {
                for (std::size_t c = 0; c < 3; ++c) {
                    differences[c].push_back(means[c][index + 1] - means[c][index]);
                }
            }
        }
    }
    if (differences[0].size() < fewest_pairs) {
        return false;
    }
    std::array<double, 3> spreads{};
    for (std::size_t c = 0; c < 3; ++c) {
        const double step = 0.05 * static_cast<double>(c);
        spreads[c] = spread(differences[c], context.part(0.5 + step, 0.55 + step));
        // A difference of two block means has twice the variance of one; a block mean of n
        // pixels of white noise has 1 / n of a pixel's.
        noise[c] = spreads[c] / std::sqrt(2.0) * static_cast<double>(scale);
    }
    constexpr std::array<std::array<std::size_t, 2>, 3> pairs{{{0, 1}, {0, 2}, {1, 2}}};
    for (std::size_t p = 0; p < 3; ++p) {
        const std::size_t a = pairs[p][0];
        const std::size_t b = pairs[p][1];
        if (!(spreads[a] > 0.0) || !(spreads[b] > 0.0)) {
            correlation[p] = 0.0;
            continue;
        }
        std::vector<float> sums(differences[a].size());
        std::vector<float> gaps(differences[a].size());
        for (std::size_t i = 0; i < sums.size(); ++i) {
            const double u = differences[a][i] / spreads[a];
            const double v = differences[b][i] / spreads[b];
            sums[i] = static_cast<float>(u + v);
            gaps[i] = static_cast<float>(u - v);
        }
        const double step = 0.1 * static_cast<double>(p);
        const double plus = spread(sums, context.part(0.65 + step, 0.7 + step));
        const double minus = spread(gaps, context.part(0.7 + step, 0.75 + step));
        const double total = plus * plus + minus * minus;
        correlation[p] = total > 0.0 ? (plus * plus - minus * minus) / total : 0.0;
    }
    context.report_progress(1.0);
    return true;
}

/// The inverse of a symmetric 3 x 3 matrix by cofactors; nothing where it is singular to the
/// precision of its diagonal.
std::optional<std::array<std::array<double, 3>, 3>>
inverse3(const std::array<std::array<double, 3>, 3>& m) {
    std::array<std::array<double, 3>, 3> c{};
    for (std::size_t i = 0; i < 3; ++i) {
        for (std::size_t j = 0; j < 3; ++j) {
            const std::size_t i1 = (i + 1) % 3;
            const std::size_t i2 = (i + 2) % 3;
            const std::size_t j1 = (j + 1) % 3;
            const std::size_t j2 = (j + 2) % 3;
            c[j][i] = m[i1][j1] * m[i2][j2] - m[i1][j2] * m[i2][j1];
        }
    }
    const double det = m[0][0] * c[0][0] + m[0][1] * c[1][0] + m[0][2] * c[2][0];
    if (!(std::abs(det) > 1e-14 * std::abs(m[0][0] * m[1][1] * m[2][2]))) {
        return std::nullopt;
    }
    for (auto& row : c) {
        for (double& value : row) {
            value /= det;
        }
    }
    return c;
}

/// The normal matrix A^T W A of the weighted least squares, its inverse and the amplification
/// of the noise of each line, sqrt(N^-1_kk N_kk); none where it is singular.
struct Normal {
    std::array<std::array<double, 2>, 2> inverse{};
    std::array<double, 2> amplification{};
};

std::optional<Normal> normal_equations(const std::array<std::array<double, 2>, 3>& a,
                                       const std::array<double, 3>& weights) {
    std::array<std::array<double, 2>, 2> normal{};
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < 2; ++i) {
            for (std::size_t j = 0; j < 2; ++j) {
                normal[i][j] += weights[c] * a[c][i] * a[c][j];
            }
        }
    }
    const double determinant = normal[0][0] * normal[1][1] - normal[0][1] * normal[1][0];
    const double diagonal = normal[0][0] * normal[1][1];
    if (!(diagonal > 0.0) || !(determinant > 1e-12 * diagonal)) {
        return std::nullopt;
    }
    Normal result;
    result.inverse = {{{normal[1][1] / determinant, -normal[0][1] / determinant},
                       {-normal[1][0] / determinant, normal[0][0] / determinant}}};
    for (std::size_t k = 0; k < 2; ++k) {
        result.amplification[k] = std::sqrt(result.inverse[k][k] * normal[k][k]);
    }
    return result;
}

std::string channel_word(std::size_t c) { return channel_names[c]; }

} // namespace

std::span<const NebularLine> dual_band_lines() { return lines; }

DualBandMatrix dual_band_matrix(const DualBandCurves& curves) {
    if (curves.sensor.empty() || curves.filter.empty() ||
        std::any_of(curves.channels.begin(), curves.channels.end(),
                    [](const Curve& curve) { return curve.empty(); })) {
        throw CurveError("the dual-band matrix needs a sensor curve, three channel curves and "
                         "a filter curve");
    }
    if (!(curves.balmer_decrement > 0.0) || !std::isfinite(curves.balmer_decrement)) {
        throw ProcessError("The Balmer decrement must be a number above 0.");
    }
    for (const double factor : curves.channel_factors) {
        if (!(factor > 0.0) || !std::isfinite(factor)) {
            throw ProcessError("The factors of the channels must be numbers above 0.");
        }
    }
    std::array<std::array<double, 2>, 3> raw{};
    for (std::size_t c = 0; c < 3; ++c) {
        raw[c][0] = response_at(curves, c, h_alpha_wavelength) +
                    response_at(curves, c, h_beta_wavelength) / curves.balmer_decrement;
        raw[c][1] = response_at(curves, c, oiii_wavelength) +
                    response_at(curves, c, oiii_weak_wavelength) / oiii_doublet_ratio;
    }
    check_columns(raw, "these curves");
    double largest = 0.0;
    for (const auto& row : raw) {
        largest = std::max({largest, row[0], row[1]});
    }
    DualBandMatrix matrix;
    matrix.balmer_decrement = curves.balmer_decrement;
    for (std::size_t c = 0; c < 3; ++c) {
        matrix.response[c] = {raw[c][0] / largest, raw[c][1] / largest};
    }
    // A flat continuum through the same curves: the integral of the channel's response times
    // the wavelength, per nm of a spectrum of constant energy per unit wavelength.
    const Curve flat = flat_spectrum(FlatSpectrum::energy);
    std::array<double, 3> continuum{};
    for (std::size_t c = 0; c < 3; ++c) {
        ChannelResponse channel{.name = channel_word(c),
                                .filters = {curves.channels[c], curves.filter}};
        if (!curves.glass.empty()) {
            channel.filters.push_back(curves.glass);
        }
        continuum[c] = curves.channel_factors[c] * synthetic_signal(flat, channel, curves.sensor) *
                       photon_energy_nm / largest;
    }
    matrix.continuum = continuum;
    double brightest = 0.0;
    for (const NebularLine& line : lines) {
        brightest = std::max(brightest, curves.filter.value_at(line.wavelength));
    }
    for (const NebularLine& line : lines) {
        const double transmission = curves.filter.value_at(line.wavelength);
        if (!(transmission > passing_share * brightest)) {
            continue;
        }
        PassedLine passed{.line = line, .transmission = transmission, .response = {}};
        for (std::size_t c = 0; c < 3; ++c) {
            passed.response[c] = response_at(curves, c, line.wavelength) / largest;
        }
        matrix.passed.push_back(passed);
    }
    return matrix;
}

DualBandMatrix dual_band_matrix(const std::array<std::array<double, 2>, 3>& coefficients) {
    double largest = 0.0;
    for (const auto& row : coefficients) {
        for (const double value : row) {
            if (!std::isfinite(value) || value < 0.0) {
                throw ProcessError("The coefficients of the mixing matrix must be numbers of 0 "
                                   "or more.");
            }
            largest = std::max(largest, value);
        }
    }
    check_columns(coefficients, "these coefficients");
    DualBandMatrix matrix;
    for (std::size_t c = 0; c < 3; ++c) {
        matrix.response[c] = {coefficients[c][0] / largest, coefficients[c][1] / largest};
    }
    return matrix;
}

Curve dual_band_filter(double ha_centre, double ha_width, double oiii_centre, double oiii_width) {
    if (!(ha_width > 0.0) || !(oiii_width > 0.0) || !std::isfinite(ha_centre) ||
        !std::isfinite(oiii_centre) || !std::isfinite(ha_width) || !std::isfinite(oiii_width)) {
        throw CurveError("the bands of a dual-band filter need a centre and a width above 0");
    }
    const double oiii_low = oiii_centre - 0.5 * oiii_width;
    const double oiii_high = oiii_centre + 0.5 * oiii_width;
    const double ha_low = ha_centre - 0.5 * ha_width;
    const double ha_high = ha_centre + 0.5 * ha_width;
    if (!(oiii_high < ha_low)) {
        throw CurveError("the O III band of a dual-band filter (" + number(oiii_low, 6) + " to " +
                         number(oiii_high, 6) + " nm) must lie below its H-alpha band (" +
                         number(ha_low, 6) + " to " + number(ha_high, 6) + " nm)");
    }
    CurveInfo info{.identifier = "dual_band_" + number(ha_centre, 6) + "_" + number(ha_width, 6) +
                                 "_" + number(oiii_centre, 6) + "_" + number(oiii_width, 6),
                   .name = "Dual band: H-alpha " + number(ha_centre, 6) + " nm, " +
                           number(ha_width, 6) + " nm wide; O III " + number(oiii_centre, 6) +
                           " nm, " + number(oiii_width, 6) + " nm wide",
                   .kind = CurveKind::filter,
                   .source = "Formula: transmission 1 in the two bands, 0 outside."};
    return Curve(std::move(info), {{oiii_low, 0.0},
                                   {oiii_low, 1.0},
                                   {oiii_high, 1.0},
                                   {oiii_high, 0.0},
                                   {ha_low, 0.0},
                                   {ha_low, 1.0},
                                   {ha_high, 1.0},
                                   {ha_high, 0.0}});
}

std::array<double, 2> dual_band_amplification(const DualBandMatrix& matrix,
                                              const std::array<double, 3>& weights) {
    const std::optional<Normal> normal = normal_equations(matrix.response, weights);
    if (!normal) {
        return {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
    }
    return normal->amplification;
}

DualBandSolution solve_dual_band(const Image& image, const DualBandMatrix& matrix,
                                 const DualBandOptions& options, const ExecutionContext& context) {
    if (image.channels() != 3) {
        throw ProcessError("Dual-band separation needs a colour image of three channels (red, "
                           "green, blue) from a colour camera; this image has " +
                           std::to_string(image.channels()) +
                           (image.channels() == 1 ? " channel." : " channels."));
    }
    DualBandSolution solution;
    solution.matrix = matrix;

    // The backgrounds.
    for (std::size_t c = 0; c < 3; ++c) {
        const std::optional<detail::ClippedBackground> found =
            detail::clipped_background(image.plane(c), options.tolerance, options.ceiling,
                                       context.part(0.3 * static_cast<double>(c) / 3.0,
                                                    0.3 * static_cast<double>(c + 1) / 3.0));
        if (!found) {
            throw ProcessError(
                "The " + channel_word(c) + " channel has no sample at or below the ceiling (" +
                number(options.ceiling, 6) + ") to measure its background on: raise Ceiling.");
        }
        solution.background[c] = found->level;
        solution.pixel_noise[c] = found->noise;
    }

    // The noise the weights come from.
    std::array<double, 3> noise = solution.pixel_noise;
    std::size_t scale = 1;
    std::array<double, 3> correlation{};
    if (!block_noise(image, options.tolerance, options.ceiling, context.part(0.3, 0.9), scale,
                     noise, correlation)) {
        scale = 1;
        noise = solution.pixel_noise;
        correlation = {};
    }
    solution.noise_scale = scale;
    solution.correlation = correlation;
    // A channel without measurable noise (a synthetic or constant one) is weighted as the least
    // noisy one a million times over; without any, all alike.
    const auto floored = [](std::array<double, 3> values) {
        const double largest = std::max({values[0], values[1], values[2]});
        for (double& value : values) {
            value = largest > 0.0 ? std::max(value, 1e-6 * largest) : 1.0;
        }
        return values;
    };
    solution.noise = floored(noise);
    std::array<double, 3> weights{};
    for (std::size_t c = 0; c < 3; ++c) {
        weights[c] = 1.0 / (solution.noise[c] * solution.noise[c]);
    }
    const double heaviest = std::max({weights[0], weights[1], weights[2]});
    for (std::size_t c = 0; c < 3; ++c) {
        solution.weights[c] = weights[c] / heaviest;
    }

    // The normal equations of the weighted least squares, A^T W A, and their inverse.
    const auto& a = matrix.response;
    const auto refusal = [](const std::string& how) {
        return ProcessError("The channels do not tell H-alpha and O III apart: " + how +
                            " Check the sensor's and the filter's curves (or the "
                            "coefficients); the matrix and the measured noise are those of "
                            "the image's red, green and blue channels.");
    };
    const std::optional<Normal> normal = normal_equations(a, solution.weights);
    if (!normal) {
        throw refusal("every channel that counts sees the two lines in the same ratio.");
    }
    for (std::size_t k = 0; k < 2; ++k) {
        solution.amplification[k] = normal->amplification[k];
        for (std::size_t c = 0; c < 3; ++c) {
            solution.solve[k][c] =
                (normal->inverse[k][0] * a[c][0] + normal->inverse[k][1] * a[c][1]) *
                solution.weights[c];
        }
    }
    const double worst = std::max(solution.amplification[0], solution.amplification[1]);
    if (worst >= largest_dual_band_amplification) {
        throw refusal("the channels see the two lines in nearly the same ratio, so that the "
                      "noise of a result would be " +
                      fixed(worst, 1) + " times what it would be with one line alone.");
    }
    const std::array<double, 3> pixel = floored(solution.pixel_noise);
    for (std::size_t k = 0; k < 2; ++k) {
        double variance = 0.0;
        for (std::size_t c = 0; c < 3; ++c) {
            variance += solution.solve[k][c] * solution.solve[k][c] * pixel[c] * pixel[c];
        }
        solution.result_noise[k] = std::max({solution.pixel_noise[0], solution.pixel_noise[1],
                                             solution.pixel_noise[2]}) > 0.0
                                       ? std::sqrt(variance)
                                       : 0.0;
    }
    solution.pedestal =
        options.pedestal * std::max(solution.result_noise[0], solution.result_noise[1]);

    // A flat continuum as a third unknown: what it would cost.
    if (matrix.continuum) {
        std::array<std::array<double, 3>, 3> normal3{};
        for (std::size_t c = 0; c < 3; ++c) {
            const std::array<double, 3> row{a[c][0], a[c][1], (*matrix.continuum)[c]};
            for (std::size_t i = 0; i < 3; ++i) {
                for (std::size_t j = 0; j < 3; ++j) {
                    normal3[i][j] += solution.weights[c] * row[i] * row[j];
                }
            }
        }
        const auto inverse3x3 = inverse3(normal3);
        solution.continuum_amplification = inverse3x3 && (*inverse3x3)[2][2] > 0.0
                                               ? std::sqrt((*inverse3x3)[2][2] * normal3[2][2])
                                               : std::numeric_limits<double>::infinity();
    }

    // What the user should know.
    for (std::size_t c = 0; c < 3; ++c) {
        if (std::max(a[c][0], a[c][1]) < blind_channel) {
            solution.warnings.push_back(
                "The " + channel_word(c) +
                " channel sees neither line (its response is below 1 % of the largest), so it "
                "takes no part: check its curve.");
        }
    }
    constexpr std::array<const char*, 2> results{"H-alpha", "O III"};
    for (std::size_t k = 0; k < 2; ++k) {
        if (solution.amplification[k] >= dual_band_amplification_warning) {
            solution.warnings.push_back(
                std::string("The channels tell the lines apart poorly: the noise of ") +
                results[k] + " is " + fixed(solution.amplification[k], 1) +
                " times what it would be with one line alone.");
        }
    }
    constexpr std::array<const char*, 3> pair_names{"red and green", "red and blue",
                                                    "green and blue"};
    for (std::size_t p = 0; p < 3; ++p) {
        if (std::abs(solution.correlation[p]) > correlation_warning) {
            solution.warnings.push_back(
                std::string("The noise of the ") + pair_names[p] +
                " channels is strongly correlated (" + fixed(solution.correlation[p], 2) +
                "): the image was probably debayered by a method that interpolates across the "
                "channels, such as RCD or VNG. The weights take the channels as independent, so "
                "they are not the best and the stated noise is too low; Debayer's methods "
                "superpixel and bilinear keep the channels' noise apart.");
        }
    }
    for (const PassedLine& passed : matrix.passed) {
        if (passed.line.treatment != LineTreatment::not_separated) {
            continue;
        }
        std::array<double, 2> share{};
        for (std::size_t k = 0; k < 2; ++k) {
            for (std::size_t c = 0; c < 3; ++c) {
                share[k] += solution.solve[k][c] * passed.response[c];
            }
        }
        solution.warnings.push_back(
            std::string(passed.line.name) + " passes the filter (transmission " +
            fixed(passed.transmission, 2) + ") but is not separated: a unit of it counts as " +
            number(share[0], 3) + " of H-alpha and " + number(share[1], 3) + " of O III.");
    }
    context.report_progress(1.0);
    return solution;
}

std::array<Image, 2> apply_dual_band(const Image& image, const DualBandSolution& solution,
                                     const ExecutionContext& context) {
    if (image.channels() != 3) {
        throw ProcessError("Dual-band separation needs a colour image of three channels.");
    }
    std::array<Image, 2> results{Image::uninitialized(image.width(), image.height(), 1),
                                 Image::uninitialized(image.width(), image.height(), 1)};
    const std::span<const float> red = image.plane(0);
    const std::span<const float> green = image.plane(1);
    const std::span<const float> blue = image.plane(2);
    const std::span<float> h_alpha = results[0].plane(0);
    const std::span<float> oiii = results[1].plane(0);
    const auto& p = solution.solve;
    const auto& b = solution.background;
    const double pedestal = solution.pedestal;
    detail::parallel_for(red.size(), block_size, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            const float r = red[i];
            const float g = green[i];
            const float u = blue[i];
            if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(u)) {
                h_alpha[i] = std::numeric_limits<float>::quiet_NaN();
                oiii[i] = std::numeric_limits<float>::quiet_NaN();
                continue;
            }
            const double dr = static_cast<double>(r) - b[0];
            const double dg = static_cast<double>(g) - b[1];
            const double db = static_cast<double>(u) - b[2];
            h_alpha[i] =
                detail::float_result(p[0][0] * dr + p[0][1] * dg + p[0][2] * db + pedestal);
            oiii[i] = detail::float_result(p[1][0] * dr + p[1][1] * dg + p[1][2] * db + pedestal);
        }
    });
    results[0].metadata() = image.metadata();
    results[1].metadata() = image.metadata();
    return results;
}

std::vector<std::string> dual_band_report(const DualBandSolution& solution) {
    std::vector<std::string> sentences;
    const auto& a = solution.matrix.response;
    sentences.push_back("Mixing matrix (response to H-alpha, to O III): red " + number(a[0][0]) +
                        ", " + number(a[0][1]) + "; green " + number(a[1][0]) + ", " +
                        number(a[1][1]) + "; blue " + number(a[2][0]) + ", " + number(a[2][1]) +
                        ".");
    sentences.push_back(
        "Backgrounds: red " + number(solution.background[0], 5) + ", green " +
        number(solution.background[1], 5) + ", blue " + number(solution.background[2], 5) +
        "; noise of a pixel: " + number(solution.pixel_noise[0], 3) + ", " +
        number(solution.pixel_noise[1], 3) + ", " + number(solution.pixel_noise[2], 3) +
        (solution.noise_scale > 1
             ? "; weights from the noise of blocks of " + std::to_string(solution.noise_scale) +
                   " x " + std::to_string(solution.noise_scale) + " pixels: "
             : std::string("; weights from the noise of a pixel: ")) +
        fixed(solution.weights[0], 3) + ", " + fixed(solution.weights[1], 3) + ", " +
        fixed(solution.weights[2], 3) + ".");
    const auto& p = solution.solve;
    sentences.push_back("H-alpha = " + term(p[0][0], 'R', true) + term(p[0][1], 'G', false) +
                        term(p[0][2], 'B', false) + ", O III = " + term(p[1][0], 'R', true) +
                        term(p[1][1], 'G', false) + term(p[1][2], 'B', false) +
                        ", each channel less its background.");
    sentences.push_back("Noise of the results: H-alpha " + number(solution.result_noise[0], 3) +
                        " (" + fixed(solution.amplification[0], 2) +
                        " times what it would be without O III to separate), O III " +
                        number(solution.result_noise[1], 3) + " (" +
                        fixed(solution.amplification[1], 2) +
                        " times what it would be without H-alpha).");
    sentences.push_back("Both results have their background at " + number(solution.pedestal, 3) +
                        ", so that their background noise stays above 0; nothing is clipped.");
    if (solution.continuum_amplification) {
        const double cost = *solution.continuum_amplification;
        sentences.push_back(
            "Continuous light (stars, reflection nebulae) passes the same two bands and counts "
            "in the band it passes, as a mono camera with filters of those bands would record "
            "it; " +
            (std::isfinite(cost)
                 ? "solving for a flat continuum as a third unknown would leave it " +
                       number(cost, 3) +
                       " times as noisy as it would be alone, so it is not "
                       "solved for."
                 : std::string("these curves cannot tell a flat continuum from the lines at "
                               "all.")));
    }
    for (const PassedLine& passed : solution.matrix.passed) {
        if (passed.line.treatment == LineTreatment::with_h_alpha) {
            sentences.push_back(std::string(passed.line.name) +
                                " passes the filter (transmission " +
                                fixed(passed.transmission, 2) + ") and counts as H-alpha, at " +
                                number(a[0][0] > 0.0 ? passed.response[0] / a[0][0] : 0.0, 3) +
                                " of its light (its response in red relative to H-alpha's).");
        } else if (passed.line.wavelength == h_beta_wavelength) {
            sentences.push_back("H-beta passes the filter (transmission " +
                                fixed(passed.transmission, 2) +
                                ") and counts as H-alpha at a Balmer decrement of " +
                                number(solution.matrix.balmer_decrement, 3) + ".");
        }
    }
    sentences.insert(sentences.end(), solution.warnings.begin(), solution.warnings.end());
    return sentences;
}

} // namespace starbench
