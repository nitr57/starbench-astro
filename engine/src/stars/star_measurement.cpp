// SPDX-License-Identifier: GPL-3.0-or-later

// Finding and measuring stars (starbench/star_measurement.h).
//
// The stars are those of star_selection (stars/star_detection.h). Each is measured by a
// least-squares fit of an elliptical Gaussian on a constant background to the brightness plane
// in a window around its peak,
//
//     f(x, y) = B + A exp(-(a u^2 + 2 b u v + c v^2) / 2),   u = x - x0,  v = y - y0,
//
// with the Levenberg-Marquardt method (K. Levenberg, Quarterly of Applied Mathematics 2 (1944),
// 164-168; D. W. Marquardt, Journal of the Society for Industrial and Applied Mathematics 11
// (1963), 431-441), as stars are fitted with an analytic profile in P. B. Stetson, "DAOPHOT: a
// computer program for crowded-field stellar photometry", Publications of the Astronomical
// Society of the Pacific 99 (1987), 191-222. docs/methods/star-profiles.md gives the window, the
// treatment of saturated stars and neighbours, and the tests that leave out hot pixels and cosmic
// ray hits.

#include <starbench/star_measurement.h>

#include "frames/acquisition.h"
#include "process/parallel.h"
#include "stars/linear_solve.h"
#include "stars/star_detection.h"
#include "stars/star_fit.h"
#include "statistics_range.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace starbench {

namespace {

/// 2 sqrt(2 ln 2): the full width at half maximum of a Gaussian over its standard deviation.
const double fwhm_per_sigma = 2.0 * std::sqrt(2.0 * std::numbers::ln2);

/// Stars per block of the loop over the candidates.
constexpr std::size_t stars_per_block = 16;

/// The fit: at most this many iterations, and the least number of pixels it needs.
constexpr int most_iterations = 60;
constexpr std::size_t fewest_pixels = 12;

/// A star is saturated when at least saturated_pixels pixels of its region lie within
/// plateau_share of its height of its highest sample, and it stands at least saturated_snr noise
/// widths high. Its pixels above plateau_cut of its height are left out of the fit.
constexpr std::size_t saturated_pixels = 5;
/// A broad star has many pixels near its top without being clipped: a Gaussian of FWHM f has
/// pi f^2 ln(1 / (1 - plateau_share)) / (4 ln 2) = 0.023 f^2 of them. The pixels needed are
/// therefore at least broad_plateau times that number for the start width, which is more than
/// saturated_pixels from a width of 8.5 pixels on.
constexpr double broad_plateau = 3.0;
constexpr double plateau_share = 0.02;
constexpr double saturated_snr = 50.0;
constexpr double plateau_cut = 0.8;

/// A spot whose profile is narrower than detail::narrowest_star_sigma along its shortest axis, or
/// than sharp_share of the median of the stars, is a hot pixel or a cosmic ray hit.
constexpr double narrowest_sigma = detail::narrowest_star_sigma;
constexpr double sharp_share = 0.5;

/// The stars the medians are taken over: at least this signal to noise ratio, and the least
/// count of them before all fitted stars are taken instead.
constexpr double measured_snr = 10.0;
constexpr std::size_t fewest_measured = 5;

/// The fitted centre may lie at most this many pixels from the peak where the star was found.
constexpr double farthest_centre = 2.0;

/// One pixel of a window: its centre and its sample.
struct WindowPixel {
    double x = 0.0;
    double y = 0.0;
    double value = 0.0;
};

/// The parameters of the profile: B, A, x0, y0, a, b, c.
using Parameters = std::array<double, 7>;

/// The normal equations of a fit of N parameters: the sums over the pixels of the products of
/// the derivatives, the matrix J^T J, and of the derivatives times the residual, J^T r. Each sum
/// receives the terms of the pixels in their order, as a loop over the pixels adds them, so the
/// results are the same bits however the work is arranged: the terms of a few pixels are
/// gathered and then added to each sum in turn while it is held in a register, and of the
/// symmetric matrix only the lower triangle is summed.
template <std::size_t N> class NormalEquations {
  public:
    void add(const std::array<double, N>& derivative, double residual) {
        derivatives_[held_] = derivative;
        residuals_[held_] = residual;
        if (++held_ == gathered) {
            add_held<gathered>();
            held_ = 0;
        }
    }

    /// The matrix, row by row, and the vector, from the pixels added so far.
    void result(std::array<double, N * N>& normal, std::array<double, N>& gradient) {
        for (std::size_t k = 0; k < held_; ++k) {
            add_pixel(k);
        }
        held_ = 0;
        std::size_t t = 0;
        for (std::size_t r = 0; r < N; ++r) {
            for (std::size_t c = 0; c <= r; ++c, ++t) {
                normal[r * N + c] = triangle_[t];
                normal[c * N + r] = triangle_[t];
            }
        }
        gradient = gradient_;
    }

  private:
    static constexpr std::size_t gathered = 4;

    template <std::size_t count> void add_held() {
        std::size_t t = 0;
        for (std::size_t r = 0; r < N; ++r) {
            double g = gradient_[r];
            for (std::size_t k = 0; k < count; ++k) {
                g += derivatives_[k][r] * residuals_[k];
            }
            gradient_[r] = g;
            for (std::size_t c = 0; c <= r; ++c, ++t) {
                double sum = triangle_[t];
                for (std::size_t k = 0; k < count; ++k) {
                    sum += derivatives_[k][r] * derivatives_[k][c];
                }
                triangle_[t] = sum;
            }
        }
    }

    void add_pixel(std::size_t k) {
        std::size_t t = 0;
        for (std::size_t r = 0; r < N; ++r) {
            gradient_[r] += derivatives_[k][r] * residuals_[k];
            for (std::size_t c = 0; c <= r; ++c, ++t) {
                triangle_[t] += derivatives_[k][r] * derivatives_[k][c];
            }
        }
    }

    std::array<std::array<double, N>, gathered> derivatives_{};
    std::array<double, gathered> residuals_{};
    std::size_t held_ = 0;
    std::array<double, N*(N + 1) / 2> triangle_{};
    std::array<double, N> gradient_{};
};

/// The sum of the squares of the residuals; with values, also exp(-Q / 2) of each pixel, which
/// the next step of a fit from these parameters takes from there (the same expression on the same
/// numbers, so the same bits).
double sum_of_squares(const std::vector<WindowPixel>& pixels, const Parameters& p,
                      std::vector<double>* values = nullptr) {
    if (values != nullptr) {
        values->resize(pixels.size());
    }
    double sum = 0.0;
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        const WindowPixel& pixel = pixels[i];
        const double u = pixel.x - p[2];
        const double v = pixel.y - p[3];
        const double e = std::exp(-0.5 * (p[4] * u * u + 2.0 * p[5] * u * v + p[6] * v * v));
        if (values != nullptr) {
            (*values)[i] = e;
        }
        const double model = p[0] + p[1] * e;
        const double residual = pixel.value - model;
        sum += residual * residual;
    }
    return sum;
}

bool valid(const Parameters& p, double largest) {
    const double determinant = p[4] * p[6] - p[5] * p[5];
    if (!(p[1] > 0.0) || !(p[4] > 0.0) || !(p[6] > 0.0) || !(determinant > 0.0)) {
        return false;
    }
    // The widest axis at most the largest star: the smallest eigenvalue of the inverse
    // covariance at least 1 / largest^2. And none narrower than a twentieth of a pixel.
    const double mean = 0.5 * (p[4] + p[6]);
    const double spread = std::sqrt(0.25 * (p[4] - p[6]) * (p[4] - p[6]) + p[5] * p[5]);
    return mean - spread >= 1.0 / (largest * largest) && mean + spread <= 400.0;
}

/// The Levenberg-Marquardt fit from the start values; nothing if those are no valid profile. After
/// most_iterations steps the profile reached is returned, converged or not. fitted_sum receives the
/// sum of squares of the result.
std::optional<Parameters> fit_profile(const std::vector<WindowPixel>& pixels, Parameters p,
                                      double largest, double& fitted_sum) {
    if (!valid(p, largest)) {
        return std::nullopt;
    }
    // exp(-Q / 2) of each pixel for p, and for the step tried.
    std::vector<double> values;
    std::vector<double> tried;
    double current = sum_of_squares(pixels, p, &values);
    // The sum of squares of p itself, which differs from current after an invalid step.
    double fitted = current;
    double lambda = 1e-3;
    bool converged = false;
    for (int iteration = 0; iteration < most_iterations && !converged; ++iteration) {
        NormalEquations<7> equations;
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            const WindowPixel& pixel = pixels[i];
            const double u = pixel.x - p[2];
            const double v = pixel.y - p[3];
            const double e = values[i];
            const double ae = p[1] * e;
            const std::array<double, 7> derivative{
                1.0,
                e,
                ae * (p[4] * u + p[5] * v),
                ae * (p[5] * u + p[6] * v),
                -0.5 * ae * u * u,
                -ae * u * v,
                -0.5 * ae * v * v,
            };
            equations.add(derivative, pixel.value - (p[0] + ae));
        }
        std::array<double, 49> normal{};
        std::array<double, 7> gradient{};
        equations.result(normal, gradient);
        // Up to ten tries with a growing damping for a step that lowers the sum of squares.
        bool improved = false;
        for (int attempt = 0; attempt < 10 && !improved; ++attempt) {
            std::array<double, 49> damped = normal;
            for (std::size_t k = 0; k < 7; ++k) {
                damped[k * 7 + k] += lambda * std::max(normal[k * 7 + k], 1e-300);
            }
            std::array<double, 7> step = gradient;
            if (!detail::solve_linear<7>(damped, step)) {
                lambda *= 10.0;
                continue;
            }
            Parameters next = p;
            for (std::size_t k = 0; k < 7; ++k) {
                next[k] += step[k];
            }
            const bool evaluated = valid(next, largest);
            const double sum = evaluated ? sum_of_squares(pixels, next, &tried)
                                         : std::numeric_limits<double>::infinity();
            if (sum <= current) {
                const double change = current - sum;
                improved = true;
                p = next;
                if (evaluated) {
                    values.swap(tried);
                    fitted = sum;
                } else {
                    // An invalid step taken from an infinite sum: its values are computed here.
                    fitted = sum_of_squares(pixels, p, &values);
                }
                lambda = std::max(lambda / 10.0, 1e-12);
                converged = change <= 1e-12 * current ||
                            (std::abs(step[2]) < 1e-7 && std::abs(step[3]) < 1e-7);
                current = sum;
            } else {
                lambda *= 10.0;
            }
        }
        if (!improved) {
            // No step lowers the sum: the minimum is reached as far as the numbers tell.
            converged = true;
        }
    }
    fitted_sum = fitted;
    return p;
}

// --- The Moffat profile ----------------------------------------------------------------------
//
//     f(x, y) = B + A (1 + a u^2 + 2 b u v + c v^2)^-beta
//
// (A. F. J. Moffat, "A theoretical investigation of focal stellar images in the photographic
// emulsion and application to photographic photometry", Astronomy and Astrophysics 3 (1969),
// 455-461), fitted from the Gaussian fit with the same Levenberg-Marquardt steps. With beta
// fitted the parameters are B, A, x0, y0, a, b, c, beta; with beta fixed the first seven. With
// beta fixed at 4 for the PSF signal (detail::MoffatPower::fourth_power), g^-4 is formed as
// 1 / (g^2)^2 rather than with std::pow.

/// Beta of a fitted Moffat profile stays within these limits: below about 1 the profile holds no
/// finite light, above 20 it is a Gaussian as far as pixels tell.
constexpr double least_fitted_beta = 1.2;
constexpr double most_fitted_beta = 20.0;
/// The window of the Moffat fit reaches this many FWHM from the peak (plus a pixel), so that the
/// wings tell beta.
constexpr double moffat_window = 2.5;

/// The full width at half maximum along an axis of the quadratic form with eigenvalue lambda.
double moffat_width(double lambda, double beta) {
    return 2.0 * std::sqrt((std::exp2(1.0 / beta) - 1.0) / lambda);
}

/// The parameters of a Moffat fit: N = 8 with beta fitted, 7 with beta fixed; Fourth fixes it at
/// 4 and forms g^-4 by products.
template <std::size_t N, bool Fourth = false> struct MoffatFit {
    static_assert(!Fourth || N == 7);
    std::array<double, N> p{};
    double beta = 0.0;

    [[nodiscard]] double exponent() const {
        if constexpr (Fourth) {
            return 4.0;
        } else if constexpr (N == 8) {
            return p[7];
        } else {
            return beta;
        }
    }

    /// g^-beta.
    [[nodiscard]] double power(double g, [[maybe_unused]] double exponent) const {
        if constexpr (Fourth) {
            const double square = g * g;
            return 1.0 / (square * square);
        } else {
            return std::pow(g, -exponent);
        }
    }
};

/// The sum of the squares of the residuals; with values, also g^-beta of each pixel, as
/// sum_of_squares keeps its values.
template <std::size_t N, bool Fourth>
double moffat_sum_of_squares(const std::vector<WindowPixel>& pixels,
                             const MoffatFit<N, Fourth>& fit,
                             std::vector<double>* values = nullptr) {
    const auto& p = fit.p;
    const double beta = fit.exponent();
    if (values != nullptr) {
        values->resize(pixels.size());
    }
    double sum = 0.0;
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        const WindowPixel& pixel = pixels[i];
        const double u = pixel.x - p[2];
        const double v = pixel.y - p[3];
        const double m = fit.power(1.0 + p[4] * u * u + 2.0 * p[5] * u * v + p[6] * v * v, beta);
        if (values != nullptr) {
            (*values)[i] = m;
        }
        const double model = p[0] + p[1] * m;
        const double residual = pixel.value - model;
        sum += residual * residual;
    }
    return sum;
}

template <std::size_t N, bool Fourth>
bool moffat_valid(const MoffatFit<N, Fourth>& fit, double largest) {
    const auto& p = fit.p;
    const double beta = fit.exponent();
    const double determinant = p[4] * p[6] - p[5] * p[5];
    if (!(p[1] > 0.0) || !(p[4] > 0.0) || !(p[6] > 0.0) || !(determinant > 0.0)) {
        return false;
    }
    if (!(beta >= least_fitted_beta && beta <= most_fitted_beta)) {
        return false;
    }
    // The widths within the limits of the Gaussian fit: the longest at most that of a Gaussian
    // with sigma = largest, the shortest at least that of one with a twentieth of a pixel.
    const double mean = 0.5 * (p[4] + p[6]);
    const double spread = std::sqrt(0.25 * (p[4] - p[6]) * (p[4] - p[6]) + p[5] * p[5]);
    const double longest = moffat_width(mean - spread, beta);
    const double shortest = moffat_width(mean + spread, beta);
    return longest <= fwhm_per_sigma * largest && shortest >= fwhm_per_sigma * 0.05;
}

/// fitted_sum receives the sum of squares of the result.
template <std::size_t N, bool Fourth>
std::optional<MoffatFit<N, Fourth>> fit_moffat(const std::vector<WindowPixel>& pixels,
                                               MoffatFit<N, Fourth> fit, double largest,
                                               double& fitted_sum) {
    if (!moffat_valid(fit, largest)) {
        return std::nullopt;
    }
    // g^-beta of each pixel for fit, and for the step tried.
    std::vector<double> values;
    std::vector<double> tried;
    double current = moffat_sum_of_squares(pixels, fit, &values);
    // The sum of squares of fit itself, which differs from current after an invalid step.
    double fitted = current;
    double lambda = 1e-3;
    bool converged = false;
    for (int iteration = 0; iteration < most_iterations && !converged; ++iteration) {
        NormalEquations<N> equations;
        const auto& p = fit.p;
        const double beta = fit.exponent();
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            const WindowPixel& pixel = pixels[i];
            const double u = pixel.x - p[2];
            const double v = pixel.y - p[3];
            const double g = 1.0 + p[4] * u * u + 2.0 * p[5] * u * v + p[6] * v * v;
            const double m = values[i];
            const double am = p[1] * m;
            // d f / d Q = -A beta g^(-beta - 1).
            const double slope = -beta * am / g;
            std::array<double, N> derivative{};
            derivative[0] = 1.0;
            derivative[1] = m;
            derivative[2] = -2.0 * slope * (p[4] * u + p[5] * v);
            derivative[3] = -2.0 * slope * (p[5] * u + p[6] * v);
            derivative[4] = slope * u * u;
            derivative[5] = 2.0 * slope * u * v;
            derivative[6] = slope * v * v;
            if constexpr (N == 8) {
                derivative[7] = -am * std::log(g);
            }
            equations.add(derivative, pixel.value - (p[0] + am));
        }
        std::array<double, N * N> normal{};
        std::array<double, N> gradient{};
        equations.result(normal, gradient);
        bool improved = false;
        for (int attempt = 0; attempt < 10 && !improved; ++attempt) {
            std::array<double, N * N> damped = normal;
            for (std::size_t k = 0; k < N; ++k) {
                damped[k * N + k] += lambda * std::max(normal[k * N + k], 1e-300);
            }
            std::array<double, N> step = gradient;
            if (!detail::solve_linear<N>(damped, step)) {
                lambda *= 10.0;
                continue;
            }
            MoffatFit<N, Fourth> next = fit;
            for (std::size_t k = 0; k < N; ++k) {
                next.p[k] += step[k];
            }
            const bool evaluated = moffat_valid(next, largest);
            const double sum = evaluated ? moffat_sum_of_squares(pixels, next, &tried)
                                         : std::numeric_limits<double>::infinity();
            if (sum <= current) {
                const double change = current - sum;
                improved = true;
                fit = next;
                if (evaluated) {
                    values.swap(tried);
                    fitted = sum;
                } else {
                    // An invalid step taken from an infinite sum: its values are computed here.
                    fitted = moffat_sum_of_squares(pixels, fit, &values);
                }
                lambda = std::max(lambda / 10.0, 1e-12);
                converged = change <= 1e-12 * current ||
                            (std::abs(step[2]) < 1e-7 && std::abs(step[3]) < 1e-7);
                current = sum;
            } else {
                lambda *= 10.0;
            }
        }
        if (!improved) {
            converged = true;
        }
    }
    fitted_sum = fitted;
    return fit;
}

/// The Moffat profile fitted from a Gaussian one: B, A, x0, y0, a, b, c (of the Gaussian's
/// exp(-Q / 2)), the exponent (0 to fit it, from 3; 4 with power fourth_power) and the
/// residual's sum of squares. Nothing if the fit fails.
struct MoffatResult {
    Parameters p{};
    double beta = 0.0;
    double sum_of_squares = 0.0;
};

/// The fit of the exponent fixed as fit has it.
template <bool Fourth>
std::optional<MoffatResult> fit_fixed_moffat(const std::vector<WindowPixel>& pixels,
                                             const MoffatFit<7, Fourth>& fit, double largest) {
    MoffatResult result;
    const std::optional<MoffatFit<7, Fourth>> fitted =
        fit_moffat(pixels, fit, largest, result.sum_of_squares);
    if (!fitted) {
        return std::nullopt;
    }
    std::copy(fitted->p.begin(), fitted->p.end(), result.p.begin());
    result.beta = fit.exponent();
    return result;
}

std::optional<MoffatResult> fit_moffat_from(const std::vector<WindowPixel>& pixels,
                                            const Parameters& gaussian, double fixed_beta,
                                            detail::MoffatPower power, double largest) {
    const bool fourth = power == detail::MoffatPower::fourth_power;
    if (fourth) {
        fixed_beta = 4.0;
    }
    // The same FWHM: the Gaussian's form a u^2 ... is at half maximum where it is 2 ln 2, the
    // Moffat's where it is 2^(1/beta) - 1.
    const double start_beta = fixed_beta > 0.0 ? fixed_beta : 3.0;
    const double factor = (std::exp2(1.0 / start_beta) - 1.0) / (2.0 * std::numbers::ln2);
    std::array<double, 7> start{gaussian[0],         gaussian[1],          gaussian[2],
                                gaussian[3],         gaussian[4] * factor, gaussian[5] * factor,
                                gaussian[6] * factor};
    if (fourth) {
        MoffatFit<7, true> fit;
        fit.p = start;
        return fit_fixed_moffat(pixels, fit, largest);
    }
    if (fixed_beta > 0.0) {
        MoffatFit<7> fit;
        fit.p = start;
        fit.beta = fixed_beta;
        return fit_fixed_moffat(pixels, fit, largest);
    }
    MoffatResult result;
    MoffatFit<8> fit;
    std::copy(start.begin(), start.end(), fit.p.begin());
    fit.p[7] = start_beta;
    const std::optional<MoffatFit<8>> fitted =
        fit_moffat(pixels, fit, largest, result.sum_of_squares);
    if (!fitted) {
        return std::nullopt;
    }
    std::copy(fitted->p.begin(), fitted->p.begin() + 7, result.p.begin());
    result.beta = fitted->p[7];
    return result;
}

double median_of(std::vector<double> values) {
    if (values.empty()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 == 1 ? values[middle] : 0.5 * (values[middle - 1] + values[middle]);
}

} // namespace

namespace detail {

double poor_fit_limit(const std::vector<MeasuredStar>& stars) {
    std::vector<double> excesses;
    std::vector<double> extra_excesses;
    for (const MeasuredStar& star : stars) {
        if (counts_for_poor_fit(star)) {
            (star.extra ? extra_excesses : excesses).push_back(excess_residual(star));
        }
    }
    if (excesses.empty() && extra_excesses.empty()) {
        return poor_fit_floor;
    }
    return std::max(poor_fit_floor,
                    poor_fit_factor * median_of(excesses.empty() ? extra_excesses : excesses));
}

double flat_top_pixels(double fwhm, double share) noexcept {
    return broad_plateau * std::numbers::pi * fwhm * fwhm * std::log(1.0 / (1.0 - share)) /
           (4.0 * std::numbers::ln2);
}

bool wider_than_window(double fwhm_major, std::ptrdiff_t half) noexcept {
    return fwhm_major > static_cast<double>(2 * half + 1);
}

FittedStar fit_star_candidate(const StarCandidates& found, std::size_t label, double largest,
                              StarProfile profile, double moffat_beta, MoffatPower power) {
    const detail::StarCandidate& part = found.parts[label];
    const std::size_t width = found.size.width;
    const std::size_t height = found.size.height;
    const auto& plane = found.brightness;
    const auto usable = [&](std::size_t i) { return found.usable.empty() || found.usable[i] != 0; };
    // Pixels of other stars take no part.
    const auto other_star = [&](std::size_t i) {
        const std::uint32_t owner = found.labels[i];
        return owner != 0 && owner != label && found.parts[owner].star;
    };

    // The brightest usable pixel near the peak where the region was found, other stars' pixels
    // aside.
    const auto px = static_cast<std::ptrdiff_t>(part.peak_index % width);
    const auto py = static_cast<std::ptrdiff_t>(part.peak_index / width);
    std::ptrdiff_t cx = px;
    std::ptrdiff_t cy = py;
    double top = -std::numeric_limits<double>::infinity();
    for (std::ptrdiff_t dy = -1; dy <= 1; ++dy) {
        for (std::ptrdiff_t dx = -1; dx <= 1; ++dx) {
            const std::ptrdiff_t x = px + dx;
            const std::ptrdiff_t y = py + dy;
            if (x < 0 || y < 0 || x >= static_cast<std::ptrdiff_t>(width) ||
                y >= static_cast<std::ptrdiff_t>(height)) {
                continue;
            }
            const std::size_t i = static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x);
            if (usable(i) && !other_star(i) && static_cast<double>(plane[i]) > top) {
                top = plane[i];
                cx = x;
                cy = y;
            }
        }
    }
    // A failed fit returns an empty star.
    if (!std::isfinite(top)) {
        return {};
    }

    // The square window of half-width half around the peak.
    const auto window = [&](std::ptrdiff_t half, auto&& visit) {
        for (std::ptrdiff_t y = std::max<std::ptrdiff_t>(0, cy - half);
             y <= std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(height) - 1, cy + half);
             ++y) {
            for (std::ptrdiff_t x = std::max<std::ptrdiff_t>(0, cx - half);
                 x <= std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(width) - 1, cx + half);
                 ++x) {
                const std::size_t i =
                    static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x);
                if (usable(i)) {
                    visit(x, y, i);
                }
            }
        }
    };
    // The median of the border of a window without the pixels of other stars; NaN if none is
    // left.
    const auto border_median = [&](std::ptrdiff_t half) {
        std::vector<double> border;
        window(half, [&](std::ptrdiff_t x, std::ptrdiff_t y, std::size_t i) {
            if ((std::abs(x - cx) == half || std::abs(y - cy) == half) && !other_star(i)) {
                border.push_back(plane[i]);
            }
        });
        return median_of(std::move(border));
    };

    // The start values from a window of a start size from the region: the background from its
    // border, the width at half maximum from the area above half the height, the centre from the
    // centroid above it, and the saturation from the pixels near the top.
    const auto largest_half = static_cast<std::ptrdiff_t>(std::ceil(largest));
    const auto start_half = std::clamp<std::ptrdiff_t>(
        static_cast<std::ptrdiff_t>(
            std::ceil(std::sqrt(static_cast<double>(part.area) / std::numbers::pi))) +
            2,
        3, largest_half);
    const double background = border_median(start_half);
    const double amplitude = top - background;
    if (!(amplitude > 0.0)) {
        return {};
    }
    std::size_t half_area = 0;
    std::size_t near_top = 0;
    double sum_x = 0.0;
    double sum_y = 0.0;
    double sum_w = 0.0;
    window(start_half, [&](std::ptrdiff_t x, std::ptrdiff_t y, std::size_t i) {
        if (other_star(i)) {
            return;
        }
        const double above = static_cast<double>(plane[i]) - background;
        if (above >= 0.5 * amplitude) {
            ++half_area;
            sum_x += above * (static_cast<double>(x) + 0.5);
            sum_y += above * (static_cast<double>(y) + 0.5);
            sum_w += above;
        }
        if (found.labels[i] == label && above >= (1.0 - plateau_share) * amplitude) {
            ++near_top;
        }
    });
    const double noise = found.pixel_noise;
    const double snr = noise > 0.0 ? amplitude / noise : std::numeric_limits<double>::infinity();
    const double start_fwhm =
        std::max(1.0, 2.0 * std::sqrt(static_cast<double>(half_area) / std::numbers::pi));
    const bool saturated =
        static_cast<double>(near_top) >= detail::flat_top_pixels(start_fwhm, plateau_share) &&
        near_top >= saturated_pixels && snr >= saturated_snr;
    const double start_x = sum_w > 0.0 ? sum_x / sum_w : static_cast<double>(cx) + 0.5;
    const double start_y = sum_w > 0.0 ? sum_y / sum_w : static_cast<double>(cy) + 0.5;

    // A fit's window reaches reach times a FWHM from the peak, and a pixel: 3 to largest pixels.
    const auto fit_half = [&](double fwhm, double reach) {
        return std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(std::ceil(reach * fwhm)) + 1,
                                          3, largest_half);
    };
    // The pixels of a window that a fit takes.
    const auto fit_pixels = [&](std::ptrdiff_t half) {
        std::vector<WindowPixel> pixels;
        window(half, [&](std::ptrdiff_t x, std::ptrdiff_t y, std::size_t i) {
            if (other_star(i)) {
                return;
            }
            const double value = plane[i];
            if (saturated && value - background >= plateau_cut * amplitude) {
                return;
            }
            pixels.push_back({static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5, value});
        });
        return pixels;
    };
    const double peak_x = static_cast<double>(cx) + 0.5;
    const double peak_y = static_cast<double>(cy) + 0.5;

    // The Gaussian fit in the window of half-width half from start, its centre within reach of
    // the peak. wider receives the FWHM along the longest axis of a fit that fails for being
    // wider than its window, and 0 for any other outcome.
    struct GaussianFit {
        Parameters p{};
        double fitted_sum = 0.0;
        std::size_t pixels = 0;
        /// The standard deviations along the longest and the shortest axis, and the covariance.
        double major = 0.0;
        double minor = 0.0;
        double sxx = 0.0;
        double syy = 0.0;
        double sxy = 0.0;
    };
    double wider = 0.0;
    const auto fit_gaussian = [&](std::ptrdiff_t half, const Parameters& start,
                                  double reach) -> std::optional<GaussianFit> {
        wider = 0.0;
        const std::vector<WindowPixel> pixels = fit_pixels(half);
        if (pixels.size() < fewest_pixels) {
            return std::nullopt;
        }
        GaussianFit fit;
        const std::optional<Parameters> fitted =
            fit_profile(pixels, start, largest, fit.fitted_sum);
        if (!fitted) {
            return std::nullopt;
        }
        const Parameters& p = *fitted;
        if (std::abs(p[2] - peak_x) > reach || std::abs(p[3] - peak_y) > reach || p[2] < 0.0 ||
            p[3] < 0.0 || p[2] > static_cast<double>(width) || p[3] > static_cast<double>(height)) {
            return std::nullopt;
        }
        // The covariance of the profile is the inverse of [[a, b], [b, c]]; its eigenvalues are
        // the variances along the axes.
        const double determinant = p[4] * p[6] - p[5] * p[5];
        fit.sxx = p[6] / determinant;
        fit.syy = p[4] / determinant;
        fit.sxy = -p[5] / determinant;
        const double mean = 0.5 * (fit.sxx + fit.syy);
        const double spread =
            std::sqrt(0.25 * (fit.sxx - fit.syy) * (fit.sxx - fit.syy) + fit.sxy * fit.sxy);
        fit.major = std::sqrt(mean + spread);
        fit.minor = std::sqrt(std::max(mean - spread, 0.0));
        if (!(fit.minor > 0.0)) {
            return std::nullopt;
        }
        if (wider_than_window(fwhm_per_sigma * fit.major, half)) {
            wider = fwhm_per_sigma * fit.major;
            return std::nullopt;
        }
        fit.p = p;
        fit.pixels = pixels.size();
        return fit;
    };
    // A round Gaussian of a FWHM on a background, at the centre of the start values.
    const auto round_start = [&](double back, double height_above, double fwhm) {
        const double sigma = fwhm / fwhm_per_sigma;
        const double inverse_variance = 1.0 / (sigma * sigma);
        return Parameters{back, height_above,    start_x, start_y, inverse_variance,
                          0.0,  inverse_variance};
    };

    const std::ptrdiff_t first_half = fit_half(start_fwhm, 1.5);
    // The centre may lie at most farthest_centre and a quarter of the first window from the peak.
    const double reach = farthest_centre + static_cast<double>(first_half) / 2.0;
    std::optional<GaussianFit> gaussian =
        fit_gaussian(first_half, round_start(background, amplitude, start_fwhm), reach);
    // A fit wider than its window is tried once more, in the window that the same rule gives for
    // the width found, if that is larger: from a round profile of that width, on the background
    // of the larger window's border, at the centre of the start values. The saturation stays as
    // the start values gave it: seen from the lower background a broad star has many pixels
    // within plateau_share of its top without a flat one. A broad star whose region the
    // detection found only in part, or whose border lay on a neighbour's wings, so that its width
    // was estimated far too small, is measured in it. The centre stays within the reach of the
    // first window, so that the fit does not move off to a neighbour or between two faint stars.
    // If this fit is wider than its window too, or fails otherwise, the star is left out.
    if (!gaussian && wider > 0.0) {
        const std::ptrdiff_t half = fit_half(wider, 1.5);
        if (half <= first_half) {
            return {};
        }
        // A border without a usable pixel gives no background, as for the first fit.
        const double back = border_median(half);
        if (!(top - back > 0.0)) {
            return {};
        }
        gaussian = fit_gaussian(
            half, round_start(back, top - back, std::min(wider, fwhm_per_sigma * largest)), reach);
    }
    if (!gaussian) {
        return {};
    }
    const Parameters& p = gaussian->p;
    const double major = gaussian->major;
    const double minor = gaussian->minor;
    FittedStar result;
    MeasuredStar& star = result.star;
    star.x = p[2];
    star.y = p[3];
    star.amplitude = p[1];
    star.background = p[0];
    star.flux = 2.0 * std::numbers::pi * p[1] * major * minor;
    star.fwhm = fwhm_per_sigma * std::sqrt(major * minor);
    star.elongation = major / minor;
    star.angle = 0.5 * std::atan2(2.0 * gaussian->sxy, gaussian->sxx - gaussian->syy) * 180.0 /
                 std::numbers::pi;
    star.signal_to_noise = noise > 0.0 ? p[1] / noise : std::numeric_limits<double>::infinity();
    star.saturated = saturated;
    star.fwhm_major = fwhm_per_sigma * major;
    star.fwhm_minor = fwhm_per_sigma * minor;
    star.eccentricity = std::sqrt(std::max(0.0, 1.0 - (minor * minor) / (major * major)));
    // A Gaussian holds half its light within the radius of half its height.
    star.hfd = star.fwhm;
    star.residual = std::sqrt(gaussian->fitted_sum / static_cast<double>(gaussian->pixels)) / p[1];
    result.narrow_sigma = minor;
    result.gaussian_fwhm = star.fwhm;
    result.gaussian_signal_to_noise = star.signal_to_noise;
    result.ok = true;
    if (profile != StarProfile::moffat) {
        return result;
    }

    // The Moffat profile from the Gaussian, in a window that reaches into the wings. It is not
    // tried again when it is wider than that window: the window reaches 2.5 times the Gaussian
    // FWHM, so such a fit is more than five times as wide as the Gaussian fit of the same star,
    // which no star's profile is, or the window is at largest already
    // (docs/methods/star-profiles.md).
    const std::ptrdiff_t moffat_half = fit_half(star.fwhm, moffat_window);
    const std::vector<WindowPixel> wide = fit_pixels(moffat_half);
    if (wide.size() < fewest_pixels) {
        return {};
    }
    const std::optional<MoffatResult> moffat =
        fit_moffat_from(wide, p, moffat_beta, power, largest);
    const double moffat_reach = farthest_centre + 0.5 * static_cast<double>(moffat_half);
    if (!moffat || std::abs(moffat->p[2] - peak_x) > moffat_reach ||
        std::abs(moffat->p[3] - peak_y) > moffat_reach) {
        return {};
    }
    const Parameters& q = moffat->p;
    const double beta = moffat->beta;
    const double mean_q = 0.5 * (q[4] + q[6]);
    const double spread_q = std::sqrt(0.25 * (q[4] - q[6]) * (q[4] - q[6]) + q[5] * q[5]);
    const double small = mean_q - spread_q;
    const double large = mean_q + spread_q;
    if (wider_than_window(moffat_width(small, beta), moffat_half)) {
        return {};
    }
    const double root_determinant = std::sqrt(q[4] * q[6] - q[5] * q[5]);
    star.x = q[2];
    star.y = q[3];
    star.amplitude = q[1];
    star.background = q[0];
    // The integral of A (1 + Q)^-beta over the plane: pi A / ((beta - 1) sqrt(det)).
    star.flux = std::numbers::pi * q[1] / ((beta - 1.0) * root_determinant);
    star.fwhm_major = moffat_width(small, beta);
    star.fwhm_minor = moffat_width(large, beta);
    star.fwhm = moffat_width(root_determinant, beta);
    star.elongation = std::sqrt(large / small);
    star.eccentricity = std::sqrt(std::max(0.0, 1.0 - small / large));
    // The covariance-like matrix is the inverse of [[a, b], [b, c]]: its longest axis is that of
    // the smallest eigenvalue of the form.
    star.angle = 0.5 * std::atan2(-2.0 * q[5], q[6] - q[4]) * 180.0 / std::numbers::pi;
    // Half the light of the round profile lies within r^2 = (2^(1/(beta - 1)) - 1) / lambda.
    star.hfd = 2.0 * std::sqrt((std::exp2(1.0 / (beta - 1.0)) - 1.0) / root_determinant);
    star.beta = beta;
    star.residual = std::sqrt(moffat->sum_of_squares / static_cast<double>(wide.size())) / q[1];
    star.signal_to_noise = noise > 0.0 ? q[1] / noise : std::numeric_limits<double>::infinity();
    return result;
}

} // namespace detail

namespace {

/// A star whose centre lies closer than this many times the larger FWHM of the two to another's
/// is crowded.
constexpr double crowded_distance = 2.0;
/// A star whose centre lies closer to the edge than edge_widths x its FWHM + edge_pixels is at
/// the edge.
constexpr double edge_widths = 1.5;
constexpr double edge_pixels = 2.0;

/// Marks the crowded stars and those at the edge: a sweep over the stars sorted by x, so that
/// only pairs closer in x than the widest reach are compared.
void mark_neighbours(StarMeasurement& measurement) {
    std::vector<MeasuredStar>& stars = measurement.stars;
    const auto width = static_cast<double>(measurement.width);
    const auto height = static_cast<double>(measurement.height);
    double widest = 0.0;
    for (MeasuredStar& star : stars) {
        const double margin = edge_widths * star.fwhm + edge_pixels;
        star.edge = star.x < margin || star.y < margin || width - star.x < margin ||
                    height - star.y < margin;
        widest = std::max(widest, star.fwhm);
    }
    std::vector<std::size_t> order(stars.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return stars[a].x != stars[b].x ? stars[a].x < stars[b].x : a < b;
    });
    const double reach = crowded_distance * widest;
    for (std::size_t k = 0; k < order.size(); ++k) {
        MeasuredStar& star = stars[order[k]];
        for (std::size_t l = k + 1; l < order.size(); ++l) {
            MeasuredStar& other = stars[order[l]];
            if (other.x - star.x > reach) {
                break;
            }
            const double limit = crowded_distance * std::max(star.fwhm, other.fwhm);
            const double dx = other.x - star.x;
            const double dy = other.y - star.y;
            if (dx * dx + dy * dy < limit * limit) {
                star.crowded = true;
                other.crowded = true;
            }
        }
    }
}

/// The cells along the longer side of the image over which StarDetectionOptions::sample_stars
/// spreads its sample, the least sample, the fits wanted of the brightest stars that are likely
/// used (twice the 20 of frame_star_weight, since a wider neighbour can crowd a star and the fit
/// of some is poor, which only the other stars tell) and the stars fitted at a time while
/// looking for them.
constexpr std::size_t sample_cells = 8;
constexpr std::size_t fewest_sampled = 16;
constexpr std::size_t brightest_usable = 40;
constexpr std::size_t brightest_batch = 64;

/// The candidates by brightness: the light of the detection over the candidate's pixels (closer
/// to the flux of the fit than the peak, which ranks a blend of two stars or a wide star below a
/// sharp one of less light), brightest first, equal light by label.
std::vector<std::size_t> by_light(const detail::StarCandidates& found,
                                  std::vector<std::size_t> labels) {
    std::sort(labels.begin(), labels.end(), [&](std::size_t a, std::size_t b) {
        const double la = found.parts[a].all;
        const double lb = found.parts[b].all;
        return la != lb ? la > lb : a < b;
    });
    return labels;
}

/// The sample of StarDetectionOptions::sample_stars over the cells (see there), from the
/// candidates brightest first; in the order of their labels.
std::vector<std::size_t> spread_sample(const detail::StarCandidates& found,
                                       const std::vector<std::size_t>& brightest_first,
                                       std::size_t most) {
    const std::size_t width = std::max<std::size_t>(1, found.size.width);
    const std::size_t height = std::max<std::size_t>(1, found.size.height);
    const std::size_t longer = std::max(width, height);
    const auto cells_along = [longer](std::size_t side) {
        return std::max<std::size_t>(1, (sample_cells * side + longer / 2) / longer);
    };
    const std::size_t columns = cells_along(width);
    const std::size_t rows = cells_along(height);
    std::vector<std::vector<std::size_t>> cells(columns * rows);
    for (const std::size_t label : brightest_first) {
        const std::size_t peak = found.parts[label].peak_index;
        const std::size_t column = std::min(columns - 1, (peak % width) * columns / width);
        const std::size_t row = std::min(rows - 1, (peak / width) * rows / height);
        cells[row * columns + column].push_back(label);
    }
    // Each cell's share by its share of the stars (largest remainders, ties by the cell's place),
    // and within a cell evenly over the ranks of brightness.
    const std::size_t all = brightest_first.size();
    std::vector<std::size_t> quota(cells.size());
    std::vector<std::pair<std::size_t, std::size_t>> remainders;
    std::size_t given = 0;
    for (std::size_t cell = 0; cell < cells.size(); ++cell) {
        const std::size_t share = most * cells[cell].size();
        quota[cell] = share / all;
        given += quota[cell];
        remainders.emplace_back(share % all, cell);
    }
    std::sort(remainders.begin(), remainders.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    for (std::size_t k = 0; given < most && k < remainders.size(); ++k) {
        const std::size_t cell = remainders[k].second;
        if (quota[cell] < cells[cell].size()) {
            ++quota[cell];
            ++given;
        }
    }
    std::vector<std::size_t> chosen;
    for (std::size_t cell = 0; cell < cells.size(); ++cell) {
        const std::size_t n = cells[cell].size();
        const std::size_t q = std::min(quota[cell], n);
        for (std::size_t k = 0; k < q; ++k) {
            chosen.push_back(cells[cell][(2 * k + 1) * n / (2 * q)]);
        }
    }
    std::sort(chosen.begin(), chosen.end());
    return chosen;
}

/// measure_stars, with the background level of the image or without it (NaN).
StarMeasurement measure(const Image& image, const StarDetectionOptions& options,
                        const ExecutionContext& context, bool with_background,
                        detail::MoffatPower power) {
    if (!(options.faintest >= 2.0 && options.faintest <= 100.0)) {
        throw ParameterError("faintest", detail::number_text(options.faintest) +
                                             " is outside the allowed range 2 to 100");
    }
    if (!(options.largest >= 4.0 && options.largest <= 128.0)) {
        throw ParameterError("largest", detail::number_text(options.largest) +
                                            " is outside the allowed range 4 to 128");
    }
    if (options.profile == StarProfile::moffat && options.moffat_beta != 0.0 &&
        !(options.moffat_beta >= 1.5 && options.moffat_beta <= 10.0)) {
        throw ParameterError("moffat_beta",
                             detail::number_text(options.moffat_beta) +
                                 " is outside the allowed range 1.5 to 10 (0 fits it per star)");
    }
    if (options.sample_stars > 1000000) {
        throw ParameterError("sample_stars", std::to_string(options.sample_stars) +
                                                 " is outside the allowed range 0 to 1000000");
    }
    StarMeasurement measurement;
    measurement.width = image.width();
    measurement.height = image.height();
    if (image.width() == 0 || image.height() == 0 || image.channels() == 0) {
        measurement.median_fwhm = std::numeric_limits<double>::quiet_NaN();
        measurement.median_elongation = std::numeric_limits<double>::quiet_NaN();
        measurement.median_eccentricity = std::numeric_limits<double>::quiet_NaN();
        measurement.background = std::numeric_limits<double>::quiet_NaN();
        return measurement;
    }

    const detail::StarDetectionSettings settings{
        .faintest = options.faintest, .largest = options.largest, .compactness = 0.3};
    const detail::StarCandidates found =
        detail::find_star_candidates(image, settings, context.part(0.0, 1.0));
    measurement.noise = found.pixel_noise;
    measurement.background =
        with_background
            ? detail::range_median(found.brightness, -std::numeric_limits<float>::max(),
                                   std::numeric_limits<float>::max(), context.part(0.68, 0.7))
                  .median
            : std::numeric_limits<double>::quiet_NaN();

    // Every star but the spike pieces taken with their stars, fitted one by one.
    std::vector<std::size_t> labels;
    for (std::size_t label = 1; label < found.parts.size(); ++label) {
        if (found.parts[label].star && !found.parts[label].attached) {
            labels.push_back(label);
        }
    }
    measurement.candidates = labels.size();
    std::vector<detail::FittedStar> fits;
    const auto fit_all = [&](const std::vector<std::size_t>& which, double from, double to) {
        const std::size_t first = fits.size();
        fits.resize(first + which.size());
        detail::parallel_for(which.size(), stars_per_block, context.part(from, to),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t k = begin; k < end; ++k) {
                                     fits[first + k] = detail::fit_star_candidate(
                                         found, which[k], options.largest, options.profile,
                                         options.moffat_beta, power);
                                 }
                             });
    };
    const std::size_t sample =
        options.sample_stars == 0 ? 0 : std::max(options.sample_stars, fewest_sampled);
    // The places of the stars found but not fitted, for marking the crowded ones.
    std::vector<std::size_t> unfitted;
    // The fits of the sample come first; those after them are extra (MeasuredStar::extra).
    std::size_t in_sample = 0;
    // Spots as sharp as a pixel: narrower than an absolute limit, or than a share of the median
    // of the stars that are clearly stars. The Gaussian fit decides, whichever profile is chosen,
    // so that every profile measures the same stars. The median of the sample's stars, as every
    // median here.
    const auto sharpest = [&] {
        std::vector<double> sigmas;
        for (std::size_t k = 0; k < in_sample; ++k) {
            const detail::FittedStar& fit = fits[k];
            if (fit.ok && !fit.star.saturated && fit.gaussian_signal_to_noise >= measured_snr &&
                fit.narrow_sigma >= narrowest_sigma) {
                sigmas.push_back(fit.gaussian_fwhm / fwhm_per_sigma);
            }
        }
        return std::max(narrowest_sigma, sigmas.empty() ? 0.0 : sharp_share * median_of(sigmas));
    };
    if (sample == 0 || labels.size() <= sample) {
        fit_all(labels, 0.7, 0.98);
        in_sample = fits.size();
    } else {
        // The sample, then the brightest from the top down in batches until enough of them are
        // fitted unsaturated (see StarDetectionOptions::sample_stars).
        const std::vector<std::size_t> brightest_first = by_light(found, labels);
        const std::vector<std::size_t> sampled = spread_sample(found, brightest_first, sample);
        fit_all(sampled, 0.7, 0.9);
        in_sample = fits.size();
        constexpr std::size_t none = std::numeric_limits<std::size_t>::max();
        std::vector<std::size_t> fit_of(found.parts.size(), none);
        for (std::size_t k = 0; k < sampled.size(); ++k) {
            fit_of[sampled[k]] = k;
        }
        const std::size_t plane_width = std::max<std::size_t>(1, found.size.width);
        const auto place_of = [&](std::size_t label) {
            const std::size_t peak = found.parts[label].peak_index;
            return std::pair<double, double>{static_cast<double>(peak % plane_width),
                                             static_cast<double>(peak / plane_width)};
        };
        // Every star found by its place (the centre of its peak pixel), for telling whether a
        // bright star fitted is likely used: as summarise_star_field would use it, but for its
        // fit's residual and the width of its neighbours, which only the other fits tell.
        std::vector<std::tuple<double, double, std::size_t>> places;
        places.reserve(labels.size());
        for (const std::size_t label : labels) {
            const auto [x, y] = place_of(label);
            places.emplace_back(x + 0.5, y + 0.5, label);
        }
        std::sort(places.begin(), places.end());
        const auto width = static_cast<double>(measurement.width);
        const auto height = static_cast<double>(measurement.height);
        // A star fitted at the edge or crowded, as mark_neighbours marks it, but by its own width
        // (that of its neighbours only their fits tell).
        const auto placed = [&](std::size_t label, const MeasuredStar& fitted) {
            MeasuredStar star = fitted;
            star.extra = false;
            const double margin = edge_widths * star.fwhm + edge_pixels;
            star.edge = star.x < margin || star.y < margin || width - star.x < margin ||
                        height - star.y < margin;
            star.crowded = false;
            const double reach = crowded_distance * star.fwhm;
            for (auto at = std::lower_bound(
                     places.begin(), places.end(),
                     std::tuple<double, double, std::size_t>{star.x - reach, -1.0, 0});
                 at != places.end() && std::get<0>(*at) <= star.x + reach; ++at) {
                const double dx = std::get<0>(*at) - star.x;
                const double dy = std::get<1>(*at) - star.y;
                if (std::get<2>(*at) != label && dx * dx + dy * dy < reach * reach) {
                    star.crowded = true;
                    break;
                }
            }
            return star;
        };
        // What the stars fitted meet after the search, by the measure of the sample: the spots
        // as sharp as a pixel are left out, and summarise_star_field takes the poor fits out
        // (detail::poor_fit_limit, of the sample's stars that are left and count, crowded and
        // edge stars left out first), so that only stars that stay count.
        const double narrowest = sharpest();
        std::vector<MeasuredStar> sample_stars;
        for (std::size_t k = 0; k < in_sample; ++k) {
            const detail::FittedStar& fit = fits[k];
            if (fit.ok && fit.narrow_sigma >= narrowest) {
                sample_stars.push_back(placed(sampled[k], fit.star));
            }
        }
        const double poor_fit = detail::poor_fit_limit(sample_stars);
        const auto likely_used = [&](std::size_t label, const detail::FittedStar& fit) {
            if (!fit.ok || fit.narrow_sigma < narrowest) {
                return false;
            }
            const MeasuredStar star = placed(label, fit.star);
            return detail::counts_for_poor_fit(star) && detail::excess_residual(star) <= poor_fit;
        };
        std::size_t usable = 0;
        std::size_t next = 0;
        while (usable < brightest_usable && next < brightest_first.size()) {
            const std::size_t last = std::min(brightest_first.size(), next + brightest_batch);
            std::vector<std::size_t> batch;
            for (std::size_t k = next; k < last; ++k) {
                if (fit_of[brightest_first[k]] == none) {
                    batch.push_back(brightest_first[k]);
                }
            }
            const std::size_t first = fits.size();
            fit_all(batch, 0.9, 0.9);
            for (std::size_t k = 0; k < batch.size(); ++k) {
                fit_of[batch[k]] = first + k;
            }
            for (std::size_t k = next; k < last; ++k) {
                const std::size_t label = brightest_first[k];
                usable += likely_used(label, fits[fit_of[label]]) ? 1U : 0U;
            }
            next = last;
        }
        // The neighbours of the brightest stars, fitted as well: whether a bright star is crowded
        // depends on the width of its neighbours, which only a fit tells.
        std::vector<std::pair<double, double>> bright(next);
        for (std::size_t k = 0; k < next; ++k) {
            bright[k] = place_of(brightest_first[k]);
        }
        std::sort(bright.begin(), bright.end());
        const double reach = crowded_distance * options.largest + 1.0;
        std::vector<std::size_t> neighbours;
        for (const std::size_t label : labels) {
            if (fit_of[label] != none) {
                continue;
            }
            const auto [x, y] = place_of(label);
            for (auto at = std::lower_bound(bright.begin(), bright.end(),
                                            std::pair<double, double>{x - reach, -1.0});
                 at != bright.end() && at->first <= x + reach; ++at) {
                if (std::abs(at->second - y) <= reach) {
                    neighbours.push_back(label);
                    break;
                }
            }
        }
        const std::size_t first = fits.size();
        fit_all(neighbours, 0.9, 0.95);
        for (std::size_t k = 0; k < neighbours.size(); ++k) {
            fit_of[neighbours[k]] = first + k;
        }
        for (const std::size_t label : labels) {
            if (fit_of[label] == none) {
                unfitted.push_back(found.parts[label].peak_index);
            }
        }
        context.report_progress(0.98);
    }

    const double narrowest = sharpest();
    for (std::size_t k = 0; k < fits.size(); ++k) {
        const detail::FittedStar& fit = fits[k];
        if (!fit.ok || fit.narrow_sigma < narrowest) {
            ++measurement.rejected;
            continue;
        }
        measurement.stars.push_back(fit.star);
        measurement.stars.back().extra = k >= in_sample;
        measurement.saturated += fit.star.saturated ? 1U : 0U;
    }
    std::sort(measurement.stars.begin(), measurement.stars.end(),
              [](const MeasuredStar& a, const MeasuredStar& b) {
                  if (a.flux != b.flux) {
                      return a.flux > b.flux;
                  }
                  return a.y != b.y ? a.y < b.y : a.x < b.x;
              });

    if (unfitted.empty()) {
        mark_neighbours(measurement);
    } else {
        // A star fitted is crowded by its neighbours whether or not they are fitted: those not
        // fitted take part at the centres of their peak pixels with the median FWHM, and leave
        // again.
        std::vector<double> fitted_widths;
        for (const MeasuredStar& star : measurement.stars) {
            if (!star.extra) {
                fitted_widths.push_back(star.fwhm);
            }
        }
        const double typical = fitted_widths.empty() ? 0.0 : median_of(fitted_widths);
        const std::size_t fitted = measurement.stars.size();
        const std::size_t plane_width = std::max<std::size_t>(1, found.size.width);
        for (const std::size_t peak : unfitted) {
            MeasuredStar place;
            place.x = static_cast<double>(peak % plane_width) + 0.5;
            place.y = static_cast<double>(peak / plane_width) + 0.5;
            place.fwhm = typical;
            measurement.stars.push_back(place);
        }
        mark_neighbours(measurement);
        measurement.stars.resize(fitted);
    }

    // The medians of the sample's stars; of the extra ones only where the sample has none.
    const bool sample_fitted = std::any_of(measurement.stars.begin(), measurement.stars.end(),
                                           [](const MeasuredStar& star) { return !star.extra; });
    std::vector<double> widths;
    std::vector<double> elongations;
    std::vector<double> eccentricities;
    for (const MeasuredStar& star : measurement.stars) {
        if ((!star.extra || !sample_fitted) && !star.saturated &&
            star.signal_to_noise >= measured_snr) {
            widths.push_back(star.fwhm);
            elongations.push_back(star.elongation);
            eccentricities.push_back(star.eccentricity);
        }
    }
    if (widths.size() < fewest_measured) {
        widths.clear();
        elongations.clear();
        eccentricities.clear();
        for (const MeasuredStar& star : measurement.stars) {
            if (!star.extra || !sample_fitted) {
                widths.push_back(star.fwhm);
                elongations.push_back(star.elongation);
                eccentricities.push_back(star.eccentricity);
            }
        }
    }
    measurement.measured = widths.size();
    measurement.median_fwhm = median_of(widths);
    measurement.median_elongation = median_of(elongations);
    measurement.median_eccentricity = median_of(eccentricities);
    context.report_progress(1.0);
    return measurement;
}

} // namespace

StarMeasurement measure_stars(const Image& image, const StarDetectionOptions& options,
                              const ExecutionContext& context) {
    return measure(image, options, context, true, detail::MoffatPower::general);
}

namespace detail {

StarMeasurement measure_stars_without_background(const Image& image,
                                                 const StarDetectionOptions& options,
                                                 const ExecutionContext& context,
                                                 MoffatPower power) {
    return measure(image, options, context, false, power);
}

} // namespace detail

} // namespace starbench
