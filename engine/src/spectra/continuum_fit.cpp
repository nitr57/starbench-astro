// SPDX-License-Identifier: GPL-3.0-or-later

// The measurement of the continuum weights of Continuum Subtraction
// (starbench/continuum.h).
//
// The stars: the brightest stars the narrowband image shows (detail::measure_own_star_fluxes),
// measured by aperture photometry in it and at the same places in every continuum image
// (detail::measure_fluxes_at), each image with the aperture and background ring scaled to its
// own median FWHM, so that every star loses the same share of its light in an image and stars of
// another size in the other image do not change the ratio (docs/methods/aperture-photometry.md
// gives the radii). A star of the narrowband image is found in a continuum image when a star of
// that image lies within the search radius; the median shift of the centres is the alignment check.
//
// The model: a star has no emission line, so its narrowband flux is a sum of its continuum
// fluxes, y = sum_j w_j x_j with w_j >= 0 (one candidate per grey continuum image, one per chosen
// channel of a colour one). The method of the literature with one candidate is the median, or a
// robust mean, of the ratios of matched unsaturated stars: P. A. James et al., A&A 414 (2004) 23,
// section 4.1; E. Schinnerer et al., ApJ 887 (2019) 49, section 2.2; for several candidates the
// weights of a blend, not negative and fitted to the stars, as in Seti Astro Suite Pro (Franklin
// Marek, GPL-3.0), which describes its blend of references in src/setiastro/saspro/docs/
// continuum_subtract.html and computes it by non-negative least squares in
// src/setiastro/saspro/imageops/continuum_calibration.py. No code of it is used. The fit here
// follows the steps of the fit of the colour lines (colour_fit.cpp) in the residual r = ln(y /
// sum_j w_j x_j), which treats faint and bright stars alike as the ratio of fluxes does:
// 1. Start: for each candidate on its own the median ratio y / x_j, and of those the one whose
//    log residuals have the least robust spread; its weight is that median, the others 0. A
//    median is not moved by up to half of the stars being outliers.
// 2. The scatter beyond the measurement errors (detail::intrinsic_scatter), each star's standard
//    deviation t from its fluxes' errors and that scatter, and Tukey's biweight w = (1 - u^2)^2,
//    u = r / (c t), 0 beyond |u| = 1 (Beaton and Tukey 1974; Holland and Welsch 1977, c = 4.685
//    for 95 % efficiency): stars with an emission line (planetary nebulae, Be stars, compact
//    H II regions found as stars), variable stars and wrong matches get no weight.
// 3. Weighted least squares on y = sum_j w_j x_j with the weights b / (t^2 m^2) (m the fitted
//    continuum of the star, so that y - m is the residual r to first order), under w_j >= 0:
//    the non-negative least squares problem of C. L. Lawson and R. J. Hanson, "Solving Least
//    Squares Problems", Prentice-Hall, 1974, chapter 23, solved exactly by trying every set of
//    candidates that may be above 0 (at most nine, so at most 511 small systems) and keeping the
//    best solution whose weights are all at least 0. Then 2 again, until the weights no longer
//    move.
// 4. Standard errors of the weights above 0 from the inverse of the normal matrix of the stars
//    used with the weights 1 / (t^2 m^2); a weight at 0 is held by the bound and has none.
//
// Everything after the photometry runs on one thread in a fixed order, so the result is the same
// with any number of threads.

#include <starbench/continuum.h>

#include "spectra/colour_fit_detail.h"
#include "spectra/star_photometry_detail.h"
#include "text/number_text.h"

#include <starbench/star_photometry.h>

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

const double nan = std::numeric_limits<double>::quiet_NaN();

/// 1 / Phi^-1(3/4): the standard deviation of a Gaussian over its median absolute deviation.
constexpr double mad_scale = 1.482602218505602;

/// sqrt(2 ln 2): the median of the lengths of vectors whose two parts are Gaussian of standard
/// deviation 1 (the median of the Rayleigh distribution).
constexpr double rayleigh_median = 1.1774100225154747;

/// The efficiency of the median relative to the mean for Gaussian data: the standard error of a
/// median is about this times that of a mean (sqrt(pi / 2)).
constexpr double median_error_factor = 1.2533141373155003;

/// A shift of a continuum image above this many pixels is a caution.
constexpr double largest_shift = 0.5;

/// A continuum image in which fewer than this share of the narrowband image's stars are found
/// within the search radius is not registered onto it: those few lie there by chance. A
/// broadband image shows nearly every star of a narrowband image of the same field.
constexpr double least_matched_share = 1.0 / 3.0;

/// A ratio of the brighter to the fainter half of the stars that differs from 1 by more than this
/// (in natural logarithms, and by more than three standard errors) is a caution: about 10 %,
/// Starbench's choice.
constexpr double brightness_trend = 0.1;
constexpr std::size_t fewest_for_trend = 10;

constexpr int most_iterations = 100;

/// The smallest standard deviation of a star in natural logarithms, so that data without noise
/// still have finite weights.
constexpr double least_sigma = 1e-9;

/// Most candidates: three images of three channels.
constexpr std::size_t most_candidates = 9;

double median_of(std::vector<double> values) {
    if (values.empty()) {
        return nan;
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 == 1 ? values[middle] : 0.5 * (values[middle - 1] + values[middle]);
}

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

void check_range(const char* name, double value, double lowest, double highest) {
    if (!(value >= lowest && value <= highest)) {
        throw ParameterError(name, detail::shortest_real_text(value) +
                                       " is outside the allowed range " +
                                       detail::shortest_real_text(lowest) + " to " +
                                       detail::shortest_real_text(highest));
    }
}

void check_options(const ContinuumFitOptions& options) {
    check_range("faintest_snr", options.faintest_snr, 1.0, 1000.0);
    check_range("most_stars", static_cast<double>(options.most_stars), 10.0, 100000.0);
    check_range("rejection", options.rejection, 2.0, 10.0);
    check_range("fewest_stars", static_cast<double>(options.fewest_stars), 3.0, 10000.0);
    check_range("search_radius", options.search_radius, 0.5, 50.0);
}

std::string size_text(const Image& image) {
    return std::to_string(image.width()) + " x " + std::to_string(image.height()) + " pixels";
}

/// The solution of the symmetric positive definite system a x = b of size n (row-major), by
/// Cholesky's factorisation; nothing if a is not positive definite.
std::optional<std::vector<double>> solve(std::vector<double> a, std::vector<double> b,
                                         std::size_t n) {
    for (std::size_t j = 0; j < n; ++j) {
        double d = a[j * n + j];
        for (std::size_t k = 0; k < j; ++k) {
            d -= a[j * n + k] * a[j * n + k];
        }
        if (!(d > 0.0)) {
            return std::nullopt;
        }
        const double root = std::sqrt(d);
        a[j * n + j] = root;
        for (std::size_t i = j + 1; i < n; ++i) {
            double s = a[i * n + j];
            for (std::size_t k = 0; k < j; ++k) {
                s -= a[i * n + k] * a[j * n + k];
            }
            a[i * n + j] = s / root;
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        double s = b[i];
        for (std::size_t k = 0; k < i; ++k) {
            s -= a[i * n + k] * b[k];
        }
        b[i] = s / a[i * n + i];
    }
    for (std::size_t i = n; i-- > 0;) {
        double s = b[i];
        for (std::size_t k = i + 1; k < n; ++k) {
            s -= a[k * n + i] * b[k];
        }
        b[i] = s / a[i * n + i];
    }
    return b;
}

/// The normal equations of a weighted least-squares problem: a = X^T W X, b = X^T W y, and
/// y^T W y.
struct Normal {
    std::vector<double> a;
    std::vector<double> b;
    double yy = 0.0;
};

/// The non-negative least squares solution of the normal equations over j candidates (step 3):
/// the best of the solutions with every set of free candidates whose weights are all at least
/// 0. Nothing if no set has a solution (no star with weight).
std::optional<std::vector<double>> non_negative(const Normal& normal, std::size_t j) {
    std::optional<std::vector<double>> best;
    double best_value = std::numeric_limits<double>::infinity();
    const std::size_t sets = std::size_t{1} << j;
    for (std::size_t set = 1; set < sets; ++set) {
        std::vector<std::size_t> free;
        for (std::size_t k = 0; k < j; ++k) {
            if ((set >> k) & 1U) {
                free.push_back(k);
            }
        }
        const std::size_t n = free.size();
        std::vector<double> a(n * n);
        std::vector<double> b(n);
        for (std::size_t r = 0; r < n; ++r) {
            b[r] = normal.b[free[r]];
            for (std::size_t c = 0; c < n; ++c) {
                a[r * n + c] = normal.a[free[r] * j + free[c]];
            }
        }
        const auto solved = solve(a, b, n);
        if (!solved || std::any_of(solved->begin(), solved->end(),
                                   [](double value) { return !(value >= 0.0); })) {
            continue;
        }
        std::vector<double> weights(j, 0.0);
        for (std::size_t r = 0; r < n; ++r) {
            weights[free[r]] = (*solved)[r];
        }
        // The weighted sum of squares, y^T W y - 2 w^T b + w^T a w.
        double value = normal.yy;
        for (std::size_t r = 0; r < j; ++r) {
            value -= 2.0 * weights[r] * normal.b[r];
            for (std::size_t c = 0; c < j; ++c) {
                value += weights[r] * normal.a[r * j + c] * weights[c];
            }
        }
        if (value < best_value) {
            best_value = value;
            best = std::move(weights);
        }
    }
    return best;
}

/// The fit of the usable stars.
struct Fit {
    std::vector<double> weights;
    std::vector<double> errors;
    std::vector<double> fitted;
    std::vector<double> residual;
    std::vector<double> biweight;
    double intrinsic_scatter = 0.0;
};

/// Steps 1 to 4 of the file's comment. y and its errors per star; x and its errors per star and
/// candidate.
Fit fit_weights(const std::vector<double>& y, const std::vector<double>& y_error,
                const std::vector<std::vector<double>>& x,
                const std::vector<std::vector<double>>& x_error, std::size_t j, double c) {
    const std::size_t n = y.size();
    Fit fit;
    fit.weights.assign(j, 0.0);
    fit.errors.assign(j, 0.0);
    fit.fitted.assign(n, nan);
    fit.residual.assign(n, nan);
    fit.biweight.assign(n, 0.0);
    if (n == 0) {
        return fit;
    }

    // 1. The best single candidate by its median ratio.
    double best_spread = std::numeric_limits<double>::infinity();
    for (std::size_t k = 0; k < j; ++k) {
        std::vector<double> ratios;
        for (std::size_t i = 0; i < n; ++i) {
            if (x[i][k] > 0.0) {
                ratios.push_back(y[i] / x[i][k]);
            }
        }
        if (ratios.size() < n / 2 + 1) {
            continue;
        }
        const double ratio = median_of(ratios);
        std::vector<double> deviations;
        for (const double value : ratios) {
            deviations.push_back(std::abs(std::log(value / ratio)));
        }
        const double spread = median_of(std::move(deviations));
        if (ratio > 0.0 && spread < best_spread) {
            best_spread = spread;
            fit.weights.assign(j, 0.0);
            fit.weights[k] = ratio;
        }
    }
    if (!std::isfinite(best_spread)) {
        return fit;
    }

    std::vector<double> sigma(n, 0.0);
    std::vector<double> total(n, 0.0);
    const auto residuals = [&] {
        std::vector<double> finite_residuals;
        std::vector<double> finite_sigma;
        for (std::size_t i = 0; i < n; ++i) {
            double m = 0.0;
            double variance = 0.0;
            for (std::size_t k = 0; k < j; ++k) {
                m += fit.weights[k] * x[i][k];
                variance += fit.weights[k] * fit.weights[k] * x_error[i][k] * x_error[i][k];
            }
            fit.fitted[i] = m;
            if (m > 0.0) {
                fit.residual[i] = std::log(y[i] / m);
                sigma[i] = std::max(
                    std::sqrt((y_error[i] / y[i]) * (y_error[i] / y[i]) + variance / (m * m)),
                    least_sigma);
                finite_residuals.push_back(fit.residual[i]);
                finite_sigma.push_back(sigma[i]);
            } else {
                fit.residual[i] = nan;
            }
        }
        fit.intrinsic_scatter = finite_residuals.empty()
                                    ? 0.0
                                    : detail::intrinsic_scatter(finite_residuals, finite_sigma);
        for (std::size_t i = 0; i < n; ++i) {
            if (!std::isfinite(fit.residual[i])) {
                fit.biweight[i] = 0.0;
                continue;
            }
            total[i] =
                std::sqrt(sigma[i] * sigma[i] + fit.intrinsic_scatter * fit.intrinsic_scatter);
            const double u = fit.residual[i] / (c * total[i]);
            fit.biweight[i] = std::abs(u) < 1.0 ? (1.0 - u * u) * (1.0 - u * u) : 0.0;
        }
    };
    // The normal equations with the weights b / (t^2 m^2), with b the biweight or 1 for every
    // star used.
    const auto normal_equations = [&](bool robust) {
        Normal normal;
        normal.a.assign(j * j, 0.0);
        normal.b.assign(j, 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            if (!(fit.biweight[i] > 0.0)) {
                continue;
            }
            const double m = fit.fitted[i];
            const double w = (robust ? fit.biweight[i] : 1.0) / (total[i] * total[i] * m * m);
            for (std::size_t r = 0; r < j; ++r) {
                normal.b[r] += w * x[i][r] * y[i];
                for (std::size_t k = 0; k < j; ++k) {
                    normal.a[r * j + k] += w * x[i][r] * x[i][k];
                }
            }
            normal.yy += w * y[i] * y[i];
        }
        return normal;
    };

    residuals();
    for (int iteration = 0; iteration < most_iterations; ++iteration) {
        const auto next = non_negative(normal_equations(true), j);
        if (!next) {
            break;
        }
        double sum = 0.0;
        double change = 0.0;
        for (std::size_t k = 0; k < j; ++k) {
            sum += std::abs((*next)[k]);
            change = std::max(change, std::abs((*next)[k] - fit.weights[k]));
        }
        fit.weights = *next;
        residuals();
        if (change <= 1e-12 * sum) {
            break;
        }
    }

    // 4. The errors of the weights above 0.
    const Normal normal = normal_equations(false);
    std::vector<std::size_t> free;
    for (std::size_t k = 0; k < j; ++k) {
        if (fit.weights[k] > 0.0) {
            free.push_back(k);
        }
    }
    const std::size_t m = free.size();
    for (std::size_t r = 0; r < m; ++r) {
        // Column r of the inverse of the free part of the normal matrix.
        std::vector<double> a(m * m);
        std::vector<double> unit(m, 0.0);
        unit[r] = 1.0;
        for (std::size_t p = 0; p < m; ++p) {
            for (std::size_t q = 0; q < m; ++q) {
                a[p * m + q] = normal.a[free[p] * j + free[q]];
            }
        }
        if (const auto column = solve(a, unit, m); column && (*column)[r] > 0.0) {
            fit.errors[free[r]] = std::sqrt((*column)[r]);
        } else {
            fit.errors[free[r]] = nan;
        }
    }
    return fit;
}

} // namespace

std::string continuum_candidate_label(const ContinuumCandidate& candidate) {
    if (candidate.channels == 1) {
        return candidate.image;
    }
    constexpr std::array<const char*, 3> colours{"red", "green", "blue"};
    return std::string(candidate.channel < 3 ? colours[candidate.channel] : "channel") + " of " +
           candidate.image;
}

std::string_view continuum_star_fate_text(ContinuumStarFate fate) {
    switch (fate) {
    case ContinuumStarFate::used:
        return "used";
    case ContinuumStarFate::rejected:
        return "rejected as an outlier";
    case ContinuumStarFate::faint:
        return "too faint";
    case ContinuumStarFate::saturated:
        return "saturated";
    case ContinuumStarFate::blended:
        return "blended";
    case ContinuumStarFate::edge:
        return "at the edge";
    case ContinuumStarFate::not_found:
        return "not found in a continuum image";
    case ContinuumStarFate::not_positive:
        return "without a positive flux";
    }
    return "";
}

ContinuumReport measure_continuum(const Image& narrowband,
                                  std::span<const ContinuumReference> references,
                                  const ContinuumFitOptions& options,
                                  const ExecutionContext& context) {
    check_options(options);
    if (narrowband.empty() || narrowband.channels() != 1) {
        throw ProcessError("Continuum Subtraction: the narrowband image must have one channel; "
                           "this one has " +
                           std::to_string(narrowband.channels()) +
                           ". Extract the channel of the line first.");
    }
    if (references.empty()) {
        throw ProcessError("Continuum Subtraction: there is no continuum image to measure.");
    }
    ContinuumReport report;
    for (std::size_t r = 0; r < references.size(); ++r) {
        const ContinuumReference& reference = references[r];
        if (reference.image == nullptr || reference.image->empty()) {
            throw ProcessError("Continuum Subtraction: the continuum image " + reference.name +
                               " is empty.");
        }
        const Image& image = *reference.image;
        if (image.width() != narrowband.width() || image.height() != narrowband.height()) {
            throw ProcessError("Continuum Subtraction: the continuum image " + reference.name +
                               " is " + size_text(image) + " and the narrowband image " +
                               size_text(narrowband) +
                               ". Register them onto each other first, so that they have the "
                               "same size and the same field.");
        }
        if (image.channels() != 1 && image.channels() != 3) {
            throw ProcessError("Continuum Subtraction: the continuum image " + reference.name +
                               " has " + std::to_string(image.channels()) +
                               " channels; a continuum image has one, or three (red, green "
                               "and blue).");
        }
        std::vector<std::size_t> channels = reference.channels;
        if (channels.empty()) {
            for (std::size_t c = 0; c < image.channels(); ++c) {
                channels.push_back(c);
            }
        }
        for (std::size_t k = 0; k < channels.size(); ++k) {
            if (channels[k] >= image.channels() || (k > 0 && channels[k] <= channels[k - 1])) {
                throw ParameterError("channels", "the channels of " + reference.name +
                                                     " must be distinct, rising and below " +
                                                     std::to_string(image.channels()));
            }
            report.candidates.push_back(ContinuumCandidate{.image = reference.name,
                                                           .reference = r,
                                                           .channel = channels[k],
                                                           .channels = image.channels()});
        }
    }
    if (report.candidates.size() > most_candidates) {
        throw ParameterError("references", "at most " + std::to_string(most_candidates) +
                                               " candidates for the continuum");
    }
    const std::size_t j = report.candidates.size();

    // The stars of the narrowband image, and the same places in every continuum image.
    StarPhotometryOptions photometry;
    photometry.search_radius = options.search_radius;
    const double image_share = 0.8 / static_cast<double>(references.size() + 1);
    const StarPhotometryResult own = detail::measure_own_star_fluxes(
        narrowband, options.most_stars, photometry, context.part(0.0, image_share));
    report.narrowband_fwhm = own.fwhm;
    std::vector<StarPosition> positions;
    for (const StarPhotometry& star : own.stars) {
        positions.push_back(StarPosition{.x = star.x, .y = star.y});
    }
    std::vector<StarPhotometryResult> measured;
    for (std::size_t r = 0; r < references.size(); ++r) {
        const auto begin = image_share * static_cast<double>(r + 1);
        measured.push_back(detail::measure_fluxes_at(*references[r].image, positions, photometry,
                                                     context.part(begin, begin + image_share)));
    }

    // The alignment of every continuum image.
    for (std::size_t r = 0; r < references.size(); ++r) {
        ContinuumAlignment alignment{.image = references[r].name};
        alignment.fwhm = measured[r].fwhm;
        std::vector<double> dx;
        std::vector<double> dy;
        for (std::size_t i = 0; i < own.stars.size(); ++i) {
            const StarPhotometry& star = measured[r].stars[i];
            if (own.stars[i].found && star.found) {
                dx.push_back(star.x - own.stars[i].x);
                dy.push_back(star.y - own.stars[i].y);
            }
        }
        alignment.matched = dx.size();
        if (!dx.empty()) {
            alignment.shift_x = median_of(dx);
            alignment.shift_y = median_of(dy);
            std::vector<double> distances;
            for (std::size_t i = 0; i < dx.size(); ++i) {
                distances.push_back(
                    std::hypot(dx[i] - alignment.shift_x, dy[i] - alignment.shift_y));
            }
            alignment.spread = median_of(std::move(distances)) / rayleigh_median;
        }
        report.alignment.push_back(alignment);
    }

    // The stars and their fates before the fit.
    std::vector<std::size_t> usable;
    std::vector<double> y;
    std::vector<double> y_error;
    std::vector<std::vector<double>> x;
    std::vector<std::vector<double>> x_error;
    for (std::size_t i = 0; i < own.stars.size(); ++i) {
        const StarPhotometry& own_star = own.stars[i];
        ContinuumStar star;
        star.x = own_star.x;
        star.y = own_star.y;
        star.narrowband = own_star.flux.empty() ? nan : own_star.flux[0];
        star.narrowband_error = own_star.uncertainty.empty() ? nan : own_star.uncertainty[0];
        star.continuum.assign(j, nan);
        star.fitted = nan;
        star.residual = nan;
        std::vector<double> errors(j, nan);
        bool found = own_star.found;
        bool saturated = own_star.saturated;
        bool blended = own_star.blended;
        bool edge = own_star.edge || !std::isfinite(star.narrowband) ||
                    !std::isfinite(star.narrowband_error);
        double brightest_snr = 0.0;
        bool any_positive = false;
        for (std::size_t k = 0; k < j; ++k) {
            const ContinuumCandidate& candidate = report.candidates[k];
            const StarPhotometry& other = measured[candidate.reference].stars[i];
            found = found && other.found;
            saturated = saturated || other.saturated;
            blended = blended || other.blended;
            const double flux = other.flux.empty() ? nan : other.flux[candidate.channel];
            const double error =
                other.uncertainty.empty() ? nan : other.uncertainty[candidate.channel];
            edge = edge || other.edge || !std::isfinite(flux) || !std::isfinite(error);
            star.continuum[k] = flux;
            errors[k] = error;
            if (flux > 0.0) {
                any_positive = true;
            }
            if (!other.signal_to_noise.empty() &&
                std::isfinite(other.signal_to_noise[candidate.channel])) {
                brightest_snr = std::max(brightest_snr, other.signal_to_noise[candidate.channel]);
            }
        }
        const double narrowband_snr =
            own_star.signal_to_noise.empty() ? 0.0 : own_star.signal_to_noise[0];
        if (!found) {
            star.fate = ContinuumStarFate::not_found;
            ++report.not_found;
        } else if (saturated) {
            star.fate = ContinuumStarFate::saturated;
            ++report.saturated;
        } else if (blended) {
            star.fate = ContinuumStarFate::blended;
            ++report.blended;
        } else if (edge) {
            star.fate = ContinuumStarFate::edge;
            ++report.edge;
        } else if (!(star.narrowband > 0.0) || !any_positive) {
            star.fate = ContinuumStarFate::not_positive;
            ++report.not_positive;
        } else if (!(narrowband_snr >= options.faintest_snr) ||
                   !(brightest_snr >= options.faintest_snr)) {
            star.fate = ContinuumStarFate::faint;
            ++report.faint;
        } else {
            usable.push_back(report.stars.size());
            y.push_back(star.narrowband);
            y_error.push_back(star.narrowband_error);
            x.push_back(star.continuum);
            x_error.push_back(errors);
        }
        report.stars.push_back(std::move(star));
    }

    // The fit.
    const Fit fit = fit_weights(y, y_error, x, x_error, j, options.rejection);
    std::vector<double> used_residuals;
    std::vector<std::pair<double, double>> by_brightness;
    std::vector<double> continuum_sums(j, 0.0);
    double fitted_sum = 0.0;
    for (std::size_t u = 0; u < usable.size(); ++u) {
        ContinuumStar& star = report.stars[usable[u]];
        star.fitted = fit.fitted[u];
        star.residual = fit.residual[u];
        star.weight = fit.biweight[u];
        if (fit.biweight[u] > 0.0) {
            star.fate = ContinuumStarFate::used;
            ++report.used;
            used_residuals.push_back(std::abs(star.residual));
            by_brightness.emplace_back(star.fitted, star.narrowband / star.fitted);
            fitted_sum += star.fitted;
            for (std::size_t k = 0; k < j; ++k) {
                continuum_sums[k] += fit.weights[k] * star.continuum[k];
            }
        } else {
            star.fate = ContinuumStarFate::rejected;
            ++report.rejected;
        }
    }
    for (std::size_t k = 0; k < j; ++k) {
        report.candidates[k].weight = fit.weights[k];
        report.candidates[k].weight_error = fit.errors[k];
        report.candidates[k].share = fitted_sum > 0.0 ? continuum_sums[k] / fitted_sum : 0.0;
    }
    report.scatter = used_residuals.empty() ? nan : mad_scale * median_of(used_residuals);
    report.intrinsic_scatter = fit.intrinsic_scatter;

    // The ratio of the fainter and the brighter half.
    report.fainter_ratio = nan;
    report.brighter_ratio = nan;
    if (by_brightness.size() >= fewest_for_trend) {
        std::sort(by_brightness.begin(), by_brightness.end());
        const std::size_t half = by_brightness.size() / 2;
        std::vector<double> fainter;
        std::vector<double> brighter;
        for (std::size_t i = 0; i < by_brightness.size(); ++i) {
            (i < half ? fainter : brighter).push_back(by_brightness[i].second);
        }
        report.fainter_ratio = median_of(fainter);
        report.brighter_ratio = median_of(brighter);
        const double difference = std::log(report.brighter_ratio / report.fainter_ratio);
        const double error = median_error_factor * report.scatter *
                             std::sqrt(1.0 / static_cast<double>(fainter.size()) +
                                       1.0 / static_cast<double>(brighter.size()));
        if (std::abs(difference) > std::max(brightness_trend, 3.0 * error)) {
            report.cautions.push_back(
                "The brighter stars give a ratio of the narrowband to the fitted continuum of " +
                number(report.brighter_ratio) + ", the fainter ones " +
                number(report.fainter_ratio) +
                ": the ratio changes with brightness, which linear images do not do. The images "
                "may be stretched, or the brightest stars nearly saturated; continuum "
                "subtraction needs linear images.");
        }
    }

    // Cautions and refusals.
    const auto left_out = [&report] {
        std::string text;
        const auto add = [&text](std::size_t count, ContinuumStarFate fate) {
            if (count > 0) {
                text += (text.empty() ? "" : ", ") + std::to_string(count) + " " +
                        std::string(continuum_star_fate_text(fate));
            }
        };
        add(report.faint, ContinuumStarFate::faint);
        add(report.saturated, ContinuumStarFate::saturated);
        add(report.blended, ContinuumStarFate::blended);
        add(report.edge, ContinuumStarFate::edge);
        add(report.not_found, ContinuumStarFate::not_found);
        add(report.not_positive, ContinuumStarFate::not_positive);
        add(report.rejected, ContinuumStarFate::rejected);
        return text.empty() ? std::string() : " (left out: " + text + ")";
    };
    for (const ContinuumAlignment& alignment : report.alignment) {
        const double matched = static_cast<double>(alignment.matched);
        if (alignment.matched < options.fewest_stars ||
            matched < least_matched_share * static_cast<double>(own.stars.size())) {
            report.refusal =
                "Continuum Subtraction: only " + std::to_string(alignment.matched) + " of the " +
                std::to_string(own.stars.size()) +
                " stars of the narrowband image were found within " +
                number(options.search_radius) + " pixels in the continuum image " +
                alignment.image +
                (alignment.matched < options.fewest_stars
                     ? ", fewer than " + std::to_string(options.fewest_stars)
                     : std::string(", fewer than a third")) +
                ". Register the images onto each other (Star Alignment), and check that they "
                "show the same field.";
            break;
        }
        const double shift = std::hypot(alignment.shift_x, alignment.shift_y);
        if (shift > largest_shift) {
            report.cautions.push_back(
                "The stars of " + alignment.image + " lie " + fixed(shift, 2) +
                " pixels from those of the narrowband image (" + fixed(alignment.shift_x, 2) +
                " across, " + fixed(alignment.shift_y, 2) +
                " down): the stars leave pairs of dark and bright residuals. Register the "
                "images onto each other again.");
        } else if (alignment.spread > largest_shift) {
            report.cautions.push_back(
                "The stars of " + alignment.image + " lie up to about " +
                fixed(alignment.spread, 2) +
                " pixels from those of the narrowband image in different directions: the "
                "images are not registered onto each other over the whole field (rotation, "
                "scale or distortion).");
        }
    }
    if (!report.refusal) {
        if (report.used < options.fewest_stars) {
            report.refusal =
                "Continuum Subtraction: " + std::to_string(report.used) + " star" +
                (report.used == 1 ? "" : "s") + " of the " + std::to_string(report.stars.size()) +
                " measured could be used, fewer than " + std::to_string(options.fewest_stars) +
                left_out() + ". Lower Faintest star, or give the scale yourself.";
        } else if (std::all_of(fit.weights.begin(), fit.weights.end(),
                               [](double weight) { return !(weight > 0.0); })) {
            report.refusal = "Continuum Subtraction: the stars give no continuum weight above "
                             "0. Check that the continuum images show the same field.";
        }
    }
    context.report_progress(1.0);
    return report;
}

} // namespace starbench
