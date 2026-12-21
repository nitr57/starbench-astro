// SPDX-License-Identifier: GPL-3.0-or-later

// The fit of a solution to pairs of stars, as described in plate_fit.h.

#include "astrometry/plate_fit.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace starbench::detail {

namespace {

constexpr double degree = std::numbers::pi / 180.0;

/// Pairs further off than this many robust standard deviations are left out.
constexpr double rejection_sigmas = 3.5;
/// The median of a Rayleigh distribution in units of its sigma: sqrt(2 ln 2).
constexpr double rayleigh_median = 1.1774100225154747;
/// Rounds of rejection and refitting.
constexpr int rejection_rounds = 8;
/// Limit on fits around a moved reference point.
/// Synthetic 11 by 9 fields, 100 pixels between stars, starting one degree off in each
/// coordinate, needed 171 linear fits at 600 arcsec/pixel (111 degrees across) at the
/// strict tolerance. Allow half as many again, bounding the work near divergence.
constexpr int recentring_rounds = 256;
/// Keep the original stopping test through the sixth fit. At the old stopping point
/// and beyond, allow for rounding in the higher orders. With stars on one side only,
/// fifth-order refits stalled above 1e-9 degrees. Even at 0.01 arcsec/pixel the limit
/// of 36 microarcseconds moves a star at the centre by less than 0.004 pixel.
constexpr double recentred = 1e-12;
constexpr double negligible_move = 1e-8;
/// The grid on which the inverse polynomials are fitted.
constexpr std::size_t inverse_grid = 24;

/// The exponents (p, q) of the terms u^p v^q up to an order, by degree.
std::vector<std::pair<int, int>> terms_of(int order) {
    std::vector<std::pair<int, int>> terms;
    for (int d = 0; d <= order; ++d) {
        for (int p = d; p >= 0; --p) {
            terms.emplace_back(p, d - p);
        }
    }
    return terms;
}

/// The values of the terms at (u, v).
void evaluate_terms(const std::vector<std::pair<int, int>>& terms, int order, double u, double v,
                    std::vector<double>& out) {
    std::array<double, 10> pu{};
    std::array<double, 10> pv{};
    pu[0] = 1.0;
    pv[0] = 1.0;
    for (int k = 1; k <= order; ++k) {
        pu[static_cast<std::size_t>(k)] = pu[static_cast<std::size_t>(k - 1)] * u;
        pv[static_cast<std::size_t>(k)] = pv[static_cast<std::size_t>(k - 1)] * v;
    }
    out.resize(terms.size());
    for (std::size_t t = 0; t < terms.size(); ++t) {
        out[t] = pu[static_cast<std::size_t>(terms[t].first)] *
                 pv[static_cast<std::size_t>(terms[t].second)];
    }
}

/// Solves the normal equations a x = b for two right-hand sides at once (a is n x n, row by
/// row) by Gaussian elimination with partial pivoting; false if a is singular or nearly so.
bool solve_normal(std::vector<double> a, std::size_t n, std::vector<double>& b1,
                  std::vector<double>& b2) {
    double largest = 0.0;
    for (const double value : a) {
        largest = std::max(largest, std::abs(value));
    }
    for (std::size_t k = 0; k < n; ++k) {
        std::size_t pivot = k;
        for (std::size_t r = k + 1; r < n; ++r) {
            if (std::abs(a[r * n + k]) > std::abs(a[pivot * n + k])) {
                pivot = r;
            }
        }
        if (!(std::abs(a[pivot * n + k]) > 1e-13 * largest)) {
            return false;
        }
        if (pivot != k) {
            for (std::size_t c = 0; c < n; ++c) {
                std::swap(a[k * n + c], a[pivot * n + c]);
            }
            std::swap(b1[k], b1[pivot]);
            std::swap(b2[k], b2[pivot]);
        }
        for (std::size_t r = k + 1; r < n; ++r) {
            const double factor = a[r * n + k] / a[k * n + k];
            if (factor == 0.0) {
                continue;
            }
            for (std::size_t c = k; c < n; ++c) {
                a[r * n + c] -= factor * a[k * n + c];
            }
            b1[r] -= factor * b1[k];
            b2[r] -= factor * b2[k];
        }
    }
    for (std::size_t k = n; k-- > 0;) {
        double sum1 = b1[k];
        double sum2 = b2[k];
        for (std::size_t c = k + 1; c < n; ++c) {
            sum1 -= a[k * n + c] * b1[c];
            sum2 -= a[k * n + c] * b2[c];
        }
        b1[k] = sum1 / a[k * n + k];
        b2[k] = sum2 / a[k * n + k];
        if (!std::isfinite(b1[k]) || !std::isfinite(b2[k])) {
            return false;
        }
    }
    return true;
}

/// Least squares of two values over the terms of the order at points (u, v): the coefficients
/// of the first and of the second value; false if they are not determined.
bool fit_polynomials(int order, std::span<const std::array<double, 4>> samples,
                     std::vector<double>& first, std::vector<double>& second) {
    const auto terms = terms_of(order);
    const std::size_t n = terms.size();
    if (samples.size() < n) {
        return false;
    }
    std::vector<double> normal(n * n, 0.0);
    first.assign(n, 0.0);
    second.assign(n, 0.0);
    std::vector<double> row;
    for (const auto& sample : samples) {
        evaluate_terms(terms, order, sample[0], sample[1], row);
        for (std::size_t r = 0; r < n; ++r) {
            for (std::size_t c = 0; c < n; ++c) {
                normal[r * n + c] += row[r] * row[c];
            }
            first[r] += row[r] * sample[2];
            second[r] += row[r] * sample[3];
        }
    }
    return solve_normal(std::move(normal), n, first, second);
}

double evaluate(const std::vector<std::pair<int, int>>& terms, int order,
                const std::vector<double>& coefficients, double u, double v) {
    std::vector<double> row;
    evaluate_terms(terms, order, u, v, row);
    double sum = 0.0;
    for (std::size_t t = 0; t < terms.size(); ++t) {
        sum += coefficients[t] * row[t];
    }
    return sum;
}

/// The length the pixel offsets are divided by.
double normalisation(std::size_t width, std::size_t height) {
    return std::max(1.0, 0.5 * std::hypot(static_cast<double>(width), static_cast<double>(height)));
}

/// One fit with a fixed set of pairs: the polynomials around a reference point moved until their
/// constant terms vanish. Fills the solution and the residuals of all pairs in arcseconds.
bool fit_once(std::span<const FitPair> pairs, const std::vector<std::size_t>& kept,
              const PixelPosition& reference_pixel, SkyPosition& reference, int order, double scale,
              std::vector<double>& xi_coefficients, std::vector<double>& eta_coefficients,
              std::string* recentring_problem) {
    std::vector<std::array<double, 4>> samples;
    samples.reserve(kept.size());
    for (int round = 0; round < recentring_rounds; ++round) {
        samples.clear();
        for (const std::size_t index : kept) {
            const auto plane = tangent_coordinates(reference, pairs[index].sky);
            if (!plane) {
                return false;
            }
            samples.push_back({(pairs[index].pixel.x - reference_pixel.x) / scale,
                               (pairs[index].pixel.y - reference_pixel.y) / scale, (*plane)[0],
                               (*plane)[1]});
        }
        if (!fit_polynomials(std::max(order, 1), samples, xi_coefficients, eta_coefficients)) {
            return false;
        }
        const double xi0 = xi_coefficients[0];
        const double eta0 = eta_coefficients[0];
        const double move = std::hypot(xi0, eta0);
        if (move < recentred || (round + 1 >= 6 && move < negligible_move)) {
            return true;
        }
        reference = from_tangent_coordinates(reference, xi0, eta0);
    }
    if (recentring_problem != nullptr) {
        *recentring_problem = "the plate fit did not converge after " +
                              std::to_string(recentring_rounds) + " rounds of recentring";
    }
    return false;
}

} // namespace

std::optional<std::array<double, 2>> tangent_coordinates(const SkyPosition& centre,
                                                         const SkyPosition& position) {
    const double dec0 = centre.dec * degree;
    const double dec = position.dec * degree;
    const double delta_ra = (position.ra - centre.ra) * degree;
    const double cos_c =
        std::sin(dec) * std::sin(dec0) + std::cos(dec) * std::cos(dec0) * std::cos(delta_ra);
    if (!(cos_c > 1e-9)) {
        return std::nullopt;
    }
    const double xi = std::cos(dec) * std::sin(delta_ra) / cos_c;
    const double eta =
        (std::sin(dec) * std::cos(dec0) - std::cos(dec) * std::sin(dec0) * std::cos(delta_ra)) /
        cos_c;
    return std::array<double, 2>{xi / degree, eta / degree};
}

SkyPosition from_tangent_coordinates(const SkyPosition& centre, double xi, double eta) {
    // A solution with the unit matrix gives the inverse projection of world_coordinates.cpp.
    WorldCoordinates plane;
    plane.reference = centre;
    plane.matrix = {1.0, 0.0, 0.0, 1.0};
    return plane.pixel_to_sky({xi, eta});
}

int carried_order(std::size_t pairs, int order) noexcept {
    for (int o = std::max(order, 1); o >= 1; --o) {
        if (pairs >= 3 * polynomial_terms(o) && pairs >= 6) {
            return o == 1 ? 0 : o;
        }
    }
    return -1;
}

std::optional<PlateFit> fit_plate(std::span<const FitPair> pairs,
                                  const PixelPosition& reference_pixel, const SkyPosition& start,
                                  int order, std::size_t width, std::size_t height,
                                  std::string* recentring_problem) {
    const double scale = normalisation(width, height);
    std::vector<std::size_t> kept(pairs.size());
    for (std::size_t i = 0; i < kept.size(); ++i) {
        kept[i] = i;
    }
    SkyPosition reference = start;
    std::vector<double> xi_coefficients;
    std::vector<double> eta_coefficients;
    int used = carried_order(kept.size(), order);
    for (int round = 0;; ++round) {
        used = carried_order(kept.size(), order);
        if (used < 0) {
            return std::nullopt;
        }
        const int fitted = std::max(used, 1);
        if (!fit_once(pairs, kept, reference_pixel, reference, fitted, scale, xi_coefficients,
                      eta_coefficients, recentring_problem)) {
            return std::nullopt;
        }
        if (round == rejection_rounds) {
            break;
        }
        // Residuals in the tangent plane at the reference point, in degrees.
        const auto terms = terms_of(fitted);
        std::vector<double> residuals;
        residuals.reserve(kept.size());
        for (const std::size_t index : kept) {
            const auto plane = tangent_coordinates(reference, pairs[index].sky);
            const double u = (pairs[index].pixel.x - reference_pixel.x) / scale;
            const double v = (pairs[index].pixel.y - reference_pixel.y) / scale;
            residuals.push_back(
                std::hypot((*plane)[0] - evaluate(terms, fitted, xi_coefficients, u, v),
                           (*plane)[1] - evaluate(terms, fitted, eta_coefficients, u, v)));
        }
        std::vector<double> sorted = residuals;
        std::nth_element(sorted.begin(),
                         sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2),
                         sorted.end());
        const double sigma = sorted[sorted.size() / 2] / rayleigh_median;
        // A floor far below any measurable error keeps exact synthetic pairs from being cut.
        const double threshold = std::max(rejection_sigmas * sigma, 1e-10);
        std::vector<std::size_t> remaining;
        for (std::size_t k = 0; k < kept.size(); ++k) {
            if (residuals[k] <= threshold) {
                remaining.push_back(kept[k]);
            }
        }
        if (remaining.size() == kept.size()) {
            break;
        }
        kept = std::move(remaining);
    }

    // The coefficients of the normalised offsets as those of pixel offsets.
    const int fitted = std::max(used, 1);
    const auto terms = terms_of(fitted);
    std::vector<double> xi_pixel(terms.size());
    std::vector<double> eta_pixel(terms.size());
    for (std::size_t t = 0; t < terms.size(); ++t) {
        const double factor = std::pow(scale, -(terms[t].first + terms[t].second));
        xi_pixel[t] = xi_coefficients[t] * factor;
        eta_pixel[t] = eta_coefficients[t] * factor;
    }
    // Terms 1 and 2 are u and v.
    WorldCoordinates coordinates;
    coordinates.reference = reference;
    coordinates.reference_pixel = reference_pixel;
    coordinates.matrix = {xi_pixel[1], xi_pixel[2], eta_pixel[1], eta_pixel[2]};
    const double det = coordinates.matrix[0] * coordinates.matrix[3] -
                       coordinates.matrix[1] * coordinates.matrix[2];
    if (!std::isfinite(det) || det == 0.0) {
        return std::nullopt;
    }
    if (used >= 2) {
        const std::array<double, 4> inverse{
            coordinates.matrix[3] / det, -coordinates.matrix[1] / det, -coordinates.matrix[2] / det,
            coordinates.matrix[0] / det};
        SipPolynomial a(used);
        SipPolynomial b(used);
        for (std::size_t t = 3; t < terms.size(); ++t) {
            const auto [p, q] = terms[t];
            a.set_coefficient(p, q, inverse[0] * xi_pixel[t] + inverse[1] * eta_pixel[t]);
            b.set_coefficient(p, q, inverse[2] * xi_pixel[t] + inverse[3] * eta_pixel[t]);
        }
        coordinates.distortion.a = std::move(a);
        coordinates.distortion.b = std::move(b);
        fit_inverse_distortion(coordinates, width, height);
    }
    if (!coordinates.valid()) {
        return std::nullopt;
    }
    return PlateFit{std::move(coordinates), used, std::move(kept)};
}

void fit_inverse_distortion(WorldCoordinates& coordinates, std::size_t width, std::size_t height) {
    const int order = coordinates.distortion.a.order();
    if (coordinates.distortion.empty() || order < 1) {
        coordinates.distortion.ap = {};
        coordinates.distortion.bp = {};
        return;
    }
    const double scale = normalisation(width, height);
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    // Samples: the distorted offsets (normalised) and the corrections back to the undistorted.
    std::vector<std::array<double, 4>> samples;
    samples.reserve(inverse_grid * inverse_grid);
    for (std::size_t j = 0; j < inverse_grid; ++j) {
        for (std::size_t i = 0; i < inverse_grid; ++i) {
            const double x = w * static_cast<double>(i) / static_cast<double>(inverse_grid - 1);
            const double y = h * static_cast<double>(j) / static_cast<double>(inverse_grid - 1);
            const double u = x - coordinates.reference_pixel.x;
            const double v = y - coordinates.reference_pixel.y;
            const double du = coordinates.distortion.a(u, v);
            const double dv = coordinates.distortion.b(u, v);
            samples.push_back({(u + du) / scale, (v + dv) / scale, -du / scale, -dv / scale});
        }
    }
    std::vector<double> first;
    std::vector<double> second;
    if (!fit_polynomials(order, samples, first, second)) {
        coordinates.distortion.ap = {};
        coordinates.distortion.bp = {};
        return;
    }
    const auto terms = terms_of(order);
    SipPolynomial ap(order);
    SipPolynomial bp(order);
    for (std::size_t t = 0; t < terms.size(); ++t) {
        const auto [p, q] = terms[t];
        // The corrections were divided by the scale too: one power less in the conversion.
        const double factor = std::pow(scale, 1 - (p + q));
        ap.set_coefficient(p, q, first[t] * factor);
        bp.set_coefficient(p, q, second[t] * factor);
    }
    coordinates.distortion.ap = std::move(ap);
    coordinates.distortion.bp = std::move(bp);
}

} // namespace starbench::detail
