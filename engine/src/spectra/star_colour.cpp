// SPDX-License-Identifier: GPL-3.0-or-later

// The colours of stars without a measured spectrum (starbench/star_colour.h): black bodies
// through curves, the temperature of a colour index BP - RP and of a ratio of two channels, the
// check of BP and RP against G, and the relation of a field.

#include <starbench/star_colour.h>

#include "spectra/curve_pieces.h"
#include "text/number_text.h"

#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace {

const double nan = std::numeric_limits<double>::quiet_NaN();

/// The five-point Gauss-Legendre rule on (0, 1): its abscissae and weights (summing to 1),
/// from the nodes +-0.9061798459386640, +-0.5384693101056831 and 0 with the weights
/// 0.2369268850561891, 0.4786286704993665 and 0.5688888888888889 on (-1, 1) (Abramowitz and
/// Stegun, table 25.4).
constexpr std::array<double, 5> gauss_nodes{
    0.5 - 0.5 * 0.9061798459386640, 0.5 - 0.5 * 0.5384693101056831, 0.5,
    0.5 + 0.5 * 0.5384693101056831, 0.5 + 0.5 * 0.9061798459386640};
constexpr std::array<double, 5> gauss_weights{0.5 * 0.2369268850561891, 0.5 * 0.4786286704993665,
                                              0.5 * 0.5688888888888889, 0.5 * 0.4786286704993665,
                                              0.5 * 0.2369268850561891};

/// The longest part of a piece that one application of the rule integrates, in nm.
constexpr double longest_part = 5.0;

/// The curves whose product is a channel's response: its filters and the sensor (if any).
std::vector<const Curve*> response_of(const ChannelResponse& channel, const Curve& sensor) {
    std::vector<const Curve*> curves;
    for (const Curve& filter : channel.filters) {
        if (filter.empty()) {
            throw CurveError("the channel '" + channel.name + "' has an empty filter curve");
        }
        curves.push_back(&filter);
    }
    if (!sensor.empty()) {
        curves.push_back(&sensor);
    }
    if (curves.empty()) {
        throw CurveError("the channel '" + channel.name + "' has no filter");
    }
    return curves;
}

std::string number(double value) { return detail::shortest_real_text(value); }

void check_temperature(double temperature) {
    if (!(temperature >= coolest_black_body && temperature <= hottest_black_body)) {
        throw ParameterError("temperature", number(temperature) + " K is outside " +
                                                number(coolest_black_body) + " to " +
                                                number(hottest_black_body) + " K");
    }
}

// Montalto et al. (2021), The all-sky PLATO input catalogue, Eq. 4.
// Published range: 0.5 < BP-RP < 5.
// Evaluate the polynomial and its derivative together by Horner's rule.
constexpr ColourTemperature montalto(double x) {
    double value = -10.5672;
    double slope = 0.0;
    for (double coefficient : {165.635, -1053.09, 3542.16, -6859.40, 9453.14}) {
        slope = slope * x + value;
        value = value * x + coefficient;
    }
    return {value, slope, ColourRange::inside};
}

// Starbench extensions. Both joins preserve the value and first derivative. The blue
// end follows the tangent with a quartic correction towards the hot limit. At the red
// end a quadratic correction reaches the original cool limit. Both slopes stay negative.
ColourTemperature approximate_temperature(double x) {
    constexpr double blue = 0.5;
    constexpr double red = 4.0;
    if (x < blue) {
        constexpr auto join = montalto(blue);
        constexpr double width = bluest_bp_rp - blue;
        constexpr double shift = hottest_bp_rp_temperature - join.temperature - join.slope * width;
        const double u = (x - blue) / width;
        return {join.temperature + join.slope * (x - blue) + shift * u * u * u * u,
                join.slope + 4.0 * shift * u * u * u / width, ColourRange::inside};
    }
    auto result = montalto(x);
    if (x > red) {
        constexpr double width = reddest_bp_rp - red;
        constexpr double shift = coolest_bp_rp_temperature - montalto(reddest_bp_rp).temperature;
        const double u = (x - red) / width;
        result.temperature += shift * u * u;
        result.slope += 2.0 * shift * u / width;
    }
    return result;
}

// Riello et al. 2021, table 2: f(x) = sum of a_i x^i for x = BP - RP, three pieces.
double expected_excess(double x) {
    if (x < 0.5) {
        return 1.154360 + 0.033772 * x + 0.032277 * x * x;
    }
    if (x < 4.0) {
        return 1.162004 + 0.011464 * x + 0.049255 * x * x - 0.005879 * x * x * x;
    }
    return 1.057572 + 0.140537 * x;
}

/// The flux of a magnitude with a zero point.
double flux_of(double magnitude, double zero_point) {
    return std::pow(10.0, -0.4 * (magnitude - zero_point));
}

constexpr double chi_square_median = 0.45493642311957283;
constexpr double mad_scale = 1.482602218505602;

double median_of(std::vector<double> values) {
    if (values.empty()) {
        return nan;
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 == 1 ? values[middle] : 0.5 * (values[middle - 1] + values[middle]);
}

/// The value at a share (0 to 1) of sorted values, interpolated between neighbours.
double percentile(const std::vector<double>& sorted, double share) {
    const double place = share * static_cast<double>(sorted.size() - 1);
    const auto below = static_cast<std::size_t>(std::floor(place));
    const std::size_t above = std::min(below + 1, sorted.size() - 1);
    const double t = place - static_cast<double>(below);
    return sorted[below] + t * (sorted[above] - sorted[below]);
}

/// Solves the symmetric system of size n (at most 3) by Gaussian elimination with partial
/// pivoting; false when it is singular.
bool solve(std::array<std::array<double, 3>, 3> a, std::array<double, 3> b, int n,
           std::array<double, 3>& x) {
    for (int k = 0; k < n; ++k) {
        int pivot = k;
        for (int i = k + 1; i < n; ++i) {
            if (std::abs(a[static_cast<std::size_t>(i)][static_cast<std::size_t>(k)]) >
                std::abs(a[static_cast<std::size_t>(pivot)][static_cast<std::size_t>(k)])) {
                pivot = i;
            }
        }
        const auto kk = static_cast<std::size_t>(k);
        std::swap(a[kk], a[static_cast<std::size_t>(pivot)]);
        std::swap(b[kk], b[static_cast<std::size_t>(pivot)]);
        if (!(std::abs(a[kk][kk]) > 1e-300)) {
            return false;
        }
        for (int i = k + 1; i < n; ++i) {
            const auto ii = static_cast<std::size_t>(i);
            const double factor = a[ii][kk] / a[kk][kk];
            for (int j = k; j < n; ++j) {
                a[ii][static_cast<std::size_t>(j)] -= factor * a[kk][static_cast<std::size_t>(j)];
            }
            b[ii] -= factor * b[kk];
        }
    }
    for (int k = n - 1; k >= 0; --k) {
        const auto kk = static_cast<std::size_t>(k);
        double sum = b[kk];
        for (int j = k + 1; j < n; ++j) {
            sum -= a[kk][static_cast<std::size_t>(j)] * x[static_cast<std::size_t>(j)];
        }
        x[kk] = sum / a[kk][kk];
    }
    for (int k = n; k < 3; ++k) {
        x[static_cast<std::size_t>(k)] = 0.0;
    }
    return true;
}

double polynomial(const std::array<double, 3>& c, double u) { return c[0] + u * (c[1] + u * c[2]); }

/// The robust fit of one colour of the relation: the coefficients and, per star, the biweight
/// weight (0 for a rejected star).
struct PolynomialFit {
    std::array<double, 3> coefficients{};
    std::vector<double> weight;
    std::vector<double> residual;
};

PolynomialFit fit_polynomial(const std::vector<double>& u, const std::vector<double>& y, int degree,
                             double c) {
    const std::size_t n = u.size();
    PolynomialFit fit;
    // The start: the repeated median line (Siegel 1982), or the median for an offset.
    std::array<double, 3>& p = fit.coefficients;
    p = {median_of(y), 0.0, 0.0};
    if (degree >= 1) {
        std::vector<double> slopes;
        for (std::size_t i = 0; i < n; ++i) {
            std::vector<double> own;
            for (std::size_t j = 0; j < n; ++j) {
                if (u[j] != u[i]) {
                    own.push_back((y[j] - y[i]) / (u[j] - u[i]));
                }
            }
            if (!own.empty()) {
                slopes.push_back(median_of(std::move(own)));
            }
        }
        const double slope = slopes.empty() ? 0.0 : median_of(std::move(slopes));
        std::vector<double> offsets;
        for (std::size_t i = 0; i < n; ++i) {
            offsets.push_back(y[i] - slope * u[i]);
        }
        p = {median_of(std::move(offsets)), slope, 0.0};
    }
    fit.weight.assign(n, 1.0);
    fit.residual.assign(n, 0.0);
    const auto reweight = [&] {
        std::vector<double> absolute;
        for (std::size_t i = 0; i < n; ++i) {
            fit.residual[i] = y[i] - polynomial(p, u[i]);
            absolute.push_back(std::abs(fit.residual[i]));
        }
        // A scale that never reaches 0, so that stars on the relation keep a finite weight.
        const double scale = std::max(mad_scale * median_of(std::move(absolute)), 1e-9);
        for (std::size_t i = 0; i < n; ++i) {
            const double t = fit.residual[i] / (c * scale);
            fit.weight[i] = std::abs(t) < 1.0 ? (1.0 - t * t) * (1.0 - t * t) : 0.0;
        }
    };
    reweight();
    const int terms = degree + 1;
    for (int iteration = 0; iteration < 100; ++iteration) {
        std::array<std::array<double, 3>, 3> a{};
        std::array<double, 3> b{};
        for (std::size_t i = 0; i < n; ++i) {
            const std::array<double, 3> powers{1.0, u[i], u[i] * u[i]};
            for (int r = 0; r < terms; ++r) {
                const auto rr = static_cast<std::size_t>(r);
                b[rr] += fit.weight[i] * powers[rr] * y[i];
                for (int k = 0; k < terms; ++k) {
                    a[rr][static_cast<std::size_t>(k)] +=
                        fit.weight[i] * powers[rr] * powers[static_cast<std::size_t>(k)];
                }
            }
        }
        std::array<double, 3> next{};
        if (!solve(a, b, terms, next)) {
            break;
        }
        const bool settled = std::abs(next[0] - p[0]) <= 1e-12 * (1.0 + std::abs(p[0])) &&
                             std::abs(next[1] - p[1]) <= 1e-12 * (1.0 + std::abs(p[1])) &&
                             std::abs(next[2] - p[2]) <= 1e-12 * (1.0 + std::abs(p[2]));
        p = next;
        reweight();
        if (settled) {
            break;
        }
    }
    return fit;
}

} // namespace

// --- Black bodies -----------------------------------------------------------------------------

double planck_radiance(double wavelength, double temperature) noexcept {
    const double x = second_radiation_constant_nm / (wavelength * temperature);
    const double power = wavelength * wavelength * wavelength * wavelength * wavelength;
    // expm1 is exact for small x (the Rayleigh-Jeans side) and infinite for large x, which
    // gives 0.
    return first_radiation_constant_nm / power / std::expm1(x);
}

double planck_radiance_slope(double wavelength, double temperature) noexcept {
    // dB/dT = B x e^x / (T (e^x - 1)) = B x / (T (1 - e^-x)).
    const double x = second_radiation_constant_nm / (wavelength * temperature);
    const double radiance = planck_radiance(wavelength, temperature);
    if (radiance == 0.0) {
        return 0.0;
    }
    return radiance * x / (temperature * -std::expm1(-x));
}

BlackBodyPhotometry::BlackBodyPhotometry(std::vector<ChannelResponse> channels, Curve sensor,
                                         Detector detector, const Curve& white_reference,
                                         double shortest, double longest) {
    if (channels.empty()) {
        throw CurveError("black-body photometry needs at least one channel");
    }
    const bool photons = detector == Detector::photon_counting;
    for (const ChannelResponse& channel : channels) {
        const std::vector<const Curve*> curves = response_of(channel, sensor);
        double lower = shortest;
        double upper = longest;
        for (const Curve* curve : curves) {
            lower = std::max(lower, curve->first_wavelength());
            upper = std::min(upper, curve->last_wavelength());
        }
        std::vector<Node> nodes;
        if (lower < upper) {
            const std::vector<double> bounds = detail::piece_bounds(curves, lower, upper);
            for (std::size_t piece = 0; piece + 1 < bounds.size(); ++piece) {
                const double from = bounds[piece];
                const double width = bounds[piece + 1] - from;
                const auto parts = static_cast<std::size_t>(std::ceil(width / longest_part));
                const double part = width / static_cast<double>(parts);
                for (std::size_t k = 0; k < parts; ++k) {
                    const double start = from + part * static_cast<double>(k);
                    for (std::size_t j = 0; j < gauss_nodes.size(); ++j) {
                        const double wavelength = start + part * gauss_nodes[j];
                        double weight =
                            part * gauss_weights[j] * detail::product_at(curves, wavelength);
                        if (photons) {
                            weight *= wavelength / photon_energy_nm;
                        }
                        if (weight != 0.0) {
                            nodes.push_back(Node{wavelength, weight});
                        }
                    }
                }
            }
        }
        if (nodes.empty()) {
            throw CurveError("the channel '" + channel.name + "' has no response");
        }
        nodes_.push_back(std::move(nodes));
    }
    if (!white_reference.empty()) {
        for (std::size_t c = 0; c < channels.size(); ++c) {
            const double signal =
                synthetic_signal(white_reference, channels[c], sensor, detector, shortest, longest);
            if (!(signal > 0.0)) {
                throw CurveError("the white reference gives no signal in the channel '" +
                                 channels[c].name + "'");
            }
            white_.push_back(signal);
        }
    }
}

std::vector<double> BlackBodyPhotometry::signals(double temperature) const {
    check_temperature(temperature);
    std::vector<double> result;
    for (const std::vector<Node>& nodes : nodes_) {
        double sum = 0.0;
        for (const Node& node : nodes) {
            sum += node.weight * planck_radiance(node.wavelength, temperature);
        }
        result.push_back(sum);
    }
    return result;
}

std::vector<double> BlackBodyPhotometry::signal_slopes(double temperature) const {
    check_temperature(temperature);
    std::vector<double> result;
    for (const std::vector<Node>& nodes : nodes_) {
        double sum = 0.0;
        for (const Node& node : nodes) {
            sum += node.weight * planck_radiance_slope(node.wavelength, temperature);
        }
        result.push_back(sum);
    }
    return result;
}

std::vector<double> BlackBodyPhotometry::relative_signals(double temperature) const {
    if (white_.empty()) {
        throw CurveError("relative signals need a white reference");
    }
    std::vector<double> result = signals(temperature);
    for (std::size_t c = 0; c < result.size(); ++c) {
        result[c] /= white_[c];
    }
    return result;
}

// --- Temperature from BP - RP -----------------------------------------------------------------

ColourTemperature temperature_from_bp_rp(double bp_rp) {
    return temperature_scale()->temperature(bp_rp);
}

ColourTemperature TemperatureScale::temperature(double bp_rp) const {
    if (!std::isfinite(bp_rp)) {
        throw ParameterError("bp_rp", "the colour index must be a finite number");
    }
    if (bp_rp < bluest_bp_rp) {
        return {hottest_bp_rp_temperature, 0.0, ColourRange::bluer};
    }
    if (bp_rp > reddest_bp_rp) {
        return {coolest_bp_rp_temperature, 0.0, ColourRange::redder};
    }
    if (rows_.empty()) {
        return approximate_temperature(bp_rp);
    }
    // The row at or after the colour; the first row itself where it is the colour.
    auto after = std::lower_bound(rows_.begin(), rows_.end(), bp_rp,
                                  [](const Row& row, double colour) { return row.bp_rp < colour; });
    if (after == rows_.begin()) {
        ++after;
    }
    const Row& a = *(after - 1);
    const Row& b = *after;
    const double t = (bp_rp - a.bp_rp) / (b.bp_rp - a.bp_rp);
    const double log_a = std::log(a.temperature);
    const double log_b = std::log(b.temperature);
    const double temperature = std::exp(log_a + t * (log_b - log_a));
    return {temperature, temperature * (log_b - log_a) / (b.bp_rp - a.bp_rp), ColourRange::inside};
}

double bp_rp_from_temperature(double temperature) {
    return temperature_scale()->colour(temperature);
}

double TemperatureScale::colour(double temperature) const {
    if (!(temperature > 0.0) || !std::isfinite(temperature)) {
        throw ParameterError("temperature", "must be a finite number above 0");
    }
    if (temperature >= hottest_bp_rp_temperature) {
        return bluest_bp_rp;
    }
    if (temperature <= coolest_bp_rp_temperature) {
        return reddest_bp_rp;
    }
    if (rows_.empty()) {
        // Strictly decreasing over the full range, including the two extensions.
        double low = bluest_bp_rp;
        double high = reddest_bp_rp;
        for (int step = 0; step < 56; ++step) {
            const double mid = (low + high) * 0.5;
            if (approximate_temperature(mid).temperature > temperature) {
                low = mid;
            } else {
                high = mid;
            }
        }
        return (low + high) * 0.5;
    }
    // The first row cooler than the temperature, and the one before it.
    const auto after = std::find_if(rows_.begin(), rows_.end(),
                                    [&](const Row& row) { return row.temperature < temperature; });
    const Row& a = *(after - 1);
    const Row& b = *after;
    const double t = (std::log(temperature) - std::log(a.temperature)) /
                     (std::log(b.temperature) - std::log(a.temperature));
    return a.bp_rp + t * (b.bp_rp - a.bp_rp);
}

// --- Temperature from a measured ratio ---------------------------------------------------------

namespace {

/// The points of the table of RatioTemperature, evenly in ln T.
constexpr std::size_t ratio_table_points = 241;

} // namespace

RatioTemperature::RatioTemperature(BlackBodyPhotometry photometry, std::size_t numerator,
                                   std::size_t denominator, SignalScale scale)
    : photometry_(std::move(photometry)), numerator_(numerator), denominator_(denominator),
      scale_(scale) {
    if (numerator_ >= photometry_.channel_count() || denominator_ >= photometry_.channel_count() ||
        numerator_ == denominator_) {
        throw ParameterError("channels", "the ratio needs two different channels of the "
                                         "photometry");
    }
    if (scale_ == SignalScale::relative_to_white && photometry_.white_signals().empty()) {
        throw CurveError("a ratio relative to the white reference needs a white reference");
    }
    const double from = std::log(lowest_ratio_temperature);
    const double to = std::log(highest_ratio_temperature);
    for (std::size_t k = 0; k < ratio_table_points; ++k) {
        const double log_temperature = k + 1 == ratio_table_points
                                           ? to
                                           : from + (to - from) * static_cast<double>(k) /
                                                        static_cast<double>(ratio_table_points - 1);
        log_temperatures_.push_back(log_temperature);
        log_ratios_.push_back(log_ratio(log_temperature));
    }
    const double first_step = log_ratios_[1] - log_ratios_[0];
    for (std::size_t k = 0; k + 1 < log_ratios_.size(); ++k) {
        const double step = log_ratios_[k + 1] - log_ratios_[k];
        if (!std::isfinite(log_ratios_[k]) || !(step * first_step > 0.0)) {
            throw CurveError("the ratio of the two channels does not change steadily with the "
                             "temperature of a black body from " +
                             number(lowest_ratio_temperature) + " to " +
                             number(highest_ratio_temperature) +
                             " K: the channels see too much of the same light");
        }
    }
    cool_ratio_ = std::exp(log_ratios_.front());
    hot_ratio_ = std::exp(log_ratios_.back());
}

double RatioTemperature::log_ratio(double log_temperature) const {
    const double temperature = std::exp(log_temperature);
    const std::vector<double> signals = scale_ == SignalScale::relative_to_white
                                            ? photometry_.relative_signals(temperature)
                                            : photometry_.signals(temperature);
    return std::log(signals[numerator_] / signals[denominator_]);
}

double RatioTemperature::ratio(double temperature) const {
    return std::exp(log_ratio(std::log(temperature)));
}

TemperatureEstimate RatioTemperature::temperature(double ratio, double ratio_variance) const {
    if (!(ratio > 0.0) || !std::isfinite(ratio)) {
        throw ParameterError("ratio", "must be a finite number above 0");
    }
    if (!(ratio_variance >= 0.0)) {
        throw ParameterError("ratio_variance", "must be 0 or more");
    }
    const double target = std::log(ratio);
    // Rising: the ratio grows with the temperature (the numerator is the bluer channel).
    const bool rising = log_ratios_.back() > log_ratios_.front();
    // Below: on the cool side of the target.
    const auto below = [&](double value) { return rising ? value < target : value > target; };
    TemperatureEstimate estimate;
    double log_temperature = 0.0;
    if (below(log_ratios_.back())) {
        // Even the hottest black body is cooler than the target.
        log_temperature = log_temperatures_.back();
        estimate.range = ColourRange::bluer;
    } else if (below(log_ratios_.front())) {
        estimate.range = ColourRange::inside;
        // The first table point that is not below the target, and bisection before it.
        std::size_t k = 1;
        while (below(log_ratios_[k])) {
            ++k;
        }
        double low = log_temperatures_[k - 1];
        double high = log_temperatures_[k];
        for (int step = 0; step < 200 && high - low > 1e-12; ++step) {
            const double middle = 0.5 * (low + high);
            if (below(log_ratio(middle))) {
                low = middle;
            } else {
                high = middle;
            }
        }
        log_temperature = 0.5 * (low + high);
    } else {
        log_temperature = log_temperatures_.front();
        estimate.range = log_ratios_.front() == target ? ColourRange::inside : ColourRange::redder;
    }
    estimate.temperature = std::exp(log_temperature);
    // d ln r / d ln T = T (S_n' / S_n - S_d' / S_d).
    const std::vector<double> signals = photometry_.signals(estimate.temperature);
    const std::vector<double> slopes = photometry_.signal_slopes(estimate.temperature);
    estimate.log_slope = estimate.temperature * (slopes[numerator_] / signals[numerator_] -
                                                 slopes[denominator_] / signals[denominator_]);
    // var(ln r) = var(r) / r^2; var(T) = T^2 var(ln r) / (d ln r / d ln T)^2.
    const double log_variance = ratio_variance / (ratio * ratio);
    estimate.variance = estimate.log_slope == 0.0
                            ? std::numeric_limits<double>::infinity()
                            : estimate.temperature * estimate.temperature * log_variance /
                                  (estimate.log_slope * estimate.log_slope);
    return estimate;
}

// --- BP and RP against G -----------------------------------------------------------------------

BpRpExcess bp_rp_excess(double g, double bp, double rp) noexcept {
    BpRpExcess result;
    if (!std::isfinite(g) || !std::isfinite(bp) || !std::isfinite(rp)) {
        result.excess = result.corrected = result.sigma = nan;
        return result;
    }
    result.excess = (flux_of(bp, gaia_bp_zero_point) + flux_of(rp, gaia_rp_zero_point)) /
                    flux_of(g, gaia_g_zero_point);
    result.corrected = result.excess - expected_excess(bp - rp);
    result.sigma = 0.0059898 + 8.817481e-12 * std::pow(std::max(g, 0.0), 7.618399);
    result.reliable = g <= 4.0 || std::abs(result.corrected) <= bp_rp_excess_limit * result.sigma;
    return result;
}

std::array<double, 2> consistent_bp_rp(double g, double bp_rp) {
    if (!std::isfinite(g) || !std::isfinite(bp_rp)) {
        throw ParameterError("magnitudes", "G and BP - RP must be finite numbers");
    }
    // I_BP + I_RP = f(BP - RP) I_G with I_BP / I_RP = 10^(-0.4 (BP - RP - (ZP_BP - ZP_RP))).
    const double ratio = std::pow(10.0, -0.4 * (bp_rp - (gaia_bp_zero_point - gaia_rp_zero_point)));
    const double rp_flux = expected_excess(bp_rp) * flux_of(g, gaia_g_zero_point) / (1.0 + ratio);
    const double rp = gaia_rp_zero_point - 2.5 * std::log10(rp_flux);
    return {rp + bp_rp, rp};
}

// --- The field's relation ----------------------------------------------------------------------

double ColourRelation::difference(std::size_t colour, double bp_rp) const {
    if (!fitted || colour >= coefficients.size()) {
        return 0.0;
    }
    const double u = std::clamp(bp_rp, lowest, highest) - centre;
    return polynomial(coefficients[colour], u);
}

ColourRelation fit_colour_relation(std::span<const ColourRelationStar> stars,
                                   const ColourRelationOptions& options) {
    ColourRelation relation;
    relation.stars = stars.size();
    if (stars.empty()) {
        relation.reason = "no star with a spectrum has a colour index that can be trusted";
        return relation;
    }
    const std::size_t colours = stars.front().difference.size();
    for (const ColourRelationStar& star : stars) {
        if (star.difference.size() != colours || !std::isfinite(star.bp_rp)) {
            throw ParameterError("stars", "every star needs a finite colour index and a "
                                          "difference per colour");
        }
    }
    // Sorted by colour, then by the differences, so that the order given does not matter.
    std::vector<ColourRelationStar> sorted(stars.begin(), stars.end());
    std::sort(sorted.begin(), sorted.end(),
              [](const ColourRelationStar& a, const ColourRelationStar& b) {
                  return a.bp_rp != b.bp_rp ? a.bp_rp < b.bp_rp : a.difference < b.difference;
              });
    std::vector<double> bp_rp;
    for (const ColourRelationStar& star : sorted) {
        bp_rp.push_back(star.bp_rp);
    }
    relation.black_body_scatter.assign(colours, 0.0);
    for (std::size_t colour = 0; colour < colours; ++colour) {
        std::vector<double> squares;
        for (const ColourRelationStar& star : sorted) {
            squares.push_back(star.difference[colour] * star.difference[colour]);
        }
        relation.black_body_scatter[colour] =
            std::sqrt(median_of(std::move(squares)) / chi_square_median);
    }
    if (sorted.size() < options.fewest_stars) {
        relation.reason = detail::integer_text(static_cast<std::int64_t>(sorted.size())) +
                          " stars with a spectrum have a colour index that can be trusted, and "
                          "the field's relation needs " +
                          detail::integer_text(static_cast<std::int64_t>(options.fewest_stars));
        return relation;
    }
    const double span = percentile(bp_rp, 0.9) - percentile(bp_rp, 0.1);
    relation.degree = span < options.sloped_span                                           ? 0
                      : span < options.curved_span || sorted.size() < options.curved_stars ? 1
                                                                                           : 2;
    relation.centre = median_of(bp_rp);
    std::vector<double> u;
    for (const double colour : bp_rp) {
        u.push_back(colour - relation.centre);
    }
    std::vector<bool> used(sorted.size(), true);
    for (std::size_t colour = 0; colour < colours; ++colour) {
        std::vector<double> y;
        for (const ColourRelationStar& star : sorted) {
            y.push_back(star.difference[colour]);
        }
        const PolynomialFit fit = fit_polynomial(u, y, relation.degree, options.rejection);
        relation.coefficients.push_back(fit.coefficients);
        std::vector<double> absolute;
        for (std::size_t i = 0; i < sorted.size(); ++i) {
            if (fit.weight[i] > 0.0) {
                absolute.push_back(std::abs(fit.residual[i]));
            } else {
                used[i] = false;
            }
        }
        relation.scatter.push_back(mad_scale * median_of(std::move(absolute)));
    }
    relation.lowest = std::numeric_limits<double>::infinity();
    relation.highest = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < sorted.size(); ++i) {
        if (used[i]) {
            ++relation.used;
            relation.lowest = std::min(relation.lowest, bp_rp[i]);
            relation.highest = std::max(relation.highest, bp_rp[i]);
        }
    }
    if (relation.used < options.fewest_stars) {
        relation.reason = "too few stars with a spectrum agree on a relation between their "
                          "colour index and their colours";
        relation.coefficients.clear();
        relation.scatter.clear();
        return relation;
    }
    relation.fitted = true;
    return relation;
}

} // namespace starbench
