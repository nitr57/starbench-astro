// SPDX-License-Identifier: GPL-3.0-or-later

// Curves over wavelength (starbench/spectral_curves.h): their rules, values, integrals and
// products, the curves made from formulas and the built-in collection (with the measured white
// references of measured_spectra.h).

#include <starbench/spectral_curves.h>

#include "spectra/curve_pieces.h"
#include "spectra/measured_spectra.h"
#include "text/number_text.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace {

/// The second radiation constant h c / k in nm K (CODATA 2018 exact values of h, c and k).
constexpr double second_radiation_constant = 6.62607015e-34 * 299792458.0 / 1.380649e-23 * 1e9;

/// The wavelengths of generated spectra: 200 to 2500 nm every 2 nm.
constexpr double spectrum_start = 200.0;
constexpr double spectrum_end = 2500.0;
constexpr double spectrum_step = 2.0;

/// The wavelength at which generated spectra are 1.
constexpr double reference_wavelength = 550.0;

std::string number(double value) { return detail::shortest_real_text(value); }

bool valid_identifier(std::string_view identifier) {
    if (identifier.empty() || identifier.size() > 64) {
        return false;
    }
    return std::all_of(identifier.begin(), identifier.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}

/// The index i of the segment from point i to point i + 1 that contains a wavelength strictly
/// between two points of the curve, with points[i].wavelength < points[i + 1].wavelength.
std::size_t segment_of(std::span<const CurvePoint> points, double wavelength) {
    const auto after =
        std::upper_bound(points.begin(), points.end(), wavelength,
                         [](double w, const CurvePoint& point) { return w < point.wavelength; });
    return static_cast<std::size_t>(after - points.begin()) - 1;
}

/// The straight line of segment i at a wavelength (which may be one of its ends).
double line_value(std::span<const CurvePoint> points, std::size_t i, double wavelength) {
    const CurvePoint& a = points[i];
    const CurvePoint& b = points[i + 1];
    const double t = (wavelength - a.wavelength) / (b.wavelength - a.wavelength);
    return a.value + t * (b.value - a.value);
}

std::vector<double> spectrum_wavelengths() {
    std::vector<double> wavelengths;
    const auto count =
        static_cast<std::size_t>(std::lround((spectrum_end - spectrum_start) / spectrum_step)) + 1;
    for (std::size_t i = 0; i < count; ++i) {
        wavelengths.push_back(spectrum_start + spectrum_step * static_cast<double>(i));
    }
    return wavelengths;
}

/// A spectrum from a function of the wavelength, scaled to 1 at reference_wavelength.
template <typename Function> Curve generated_spectrum(CurveInfo info, const Function& function) {
    const double reference = function(reference_wavelength);
    std::vector<CurvePoint> points;
    for (const double wavelength : spectrum_wavelengths()) {
        points.push_back({wavelength, function(wavelength) / reference});
    }
    return Curve(std::move(info), std::move(points));
}

} // namespace

CurveError::CurveError(const std::string& message, std::size_t line)
    : std::invalid_argument(line == 0
                                ? message
                                : "line " + detail::integer_text(static_cast<std::int64_t>(line)) +
                                      ": " + message),
      line_(line) {}

std::string_view curve_kind_identifier(CurveKind kind) {
    switch (kind) {
    case CurveKind::filter:
        return "filter";
    case CurveKind::sensor:
        return "sensor";
    case CurveKind::white_reference:
        break;
    }
    return "white_reference";
}

std::optional<CurveKind> curve_kind_from_identifier(std::string_view identifier) {
    for (const CurveKind kind :
         {CurveKind::filter, CurveKind::sensor, CurveKind::white_reference}) {
        if (curve_kind_identifier(kind) == identifier) {
            return kind;
        }
    }
    return std::nullopt;
}

std::string_view curve_response_identifier(CurveResponse response) {
    return response == CurveResponse::colour_sensor ? "colour_sensor" : "filter";
}

std::optional<CurveResponse> curve_response_from_identifier(std::string_view identifier) {
    for (const CurveResponse response : {CurveResponse::filter, CurveResponse::colour_sensor}) {
        if (curve_response_identifier(response) == identifier) {
            return response;
        }
    }
    return std::nullopt;
}

bool colour_sensor_channel(const Curve& curve) {
    const std::optional<CollectionEntry>& entry = curve.info().collection;
    return entry ? entry->type == CollectionCurveType::colour_sensor
                 : curve.info().response == CurveResponse::colour_sensor;
}

Curve::Curve(CurveInfo info, std::vector<CurvePoint> points)
    : info_(std::move(info)), points_(std::move(points)) {
    if (!valid_identifier(info_.identifier)) {
        throw CurveError("the identifier '" + info_.identifier +
                         "' is not 1 to 64 characters of a-z, 0-9, '_', '-' and '.'");
    }
    if (info_.name.empty() || info_.name.find_first_of("\r\n") != std::string::npos) {
        throw CurveError("the name of the curve '" + info_.identifier +
                         "' is empty or has more than one line");
    }
    const std::string what = "the curve '" + info_.identifier + "'";
    if (points_.size() < 2) {
        throw CurveError(what + " has fewer than two points");
    }
    const bool fractions = info_.kind != CurveKind::white_reference;
    bool positive = false;
    for (std::size_t i = 0; i < points_.size(); ++i) {
        const CurvePoint& point = points_[i];
        if (!std::isfinite(point.wavelength) || !std::isfinite(point.value)) {
            throw CurveError(what + " has a number that is not finite");
        }
        if (point.wavelength < shortest_curve_wavelength ||
            point.wavelength > longest_curve_wavelength) {
            throw CurveError(what + " has the wavelength " + number(point.wavelength) +
                             " nm, outside " + number(shortest_curve_wavelength) + " to " +
                             number(longest_curve_wavelength) + " nm");
        }
        if (i > 0 && point.wavelength < points_[i - 1].wavelength) {
            throw CurveError(what + ": the wavelength " + number(point.wavelength) +
                             " nm comes after " + number(points_[i - 1].wavelength) + " nm");
        }
        if (i > 1 && point.wavelength == points_[i - 2].wavelength) {
            throw CurveError(what + " has more than two points at " + number(point.wavelength) +
                             " nm");
        }
        if (point.value < 0.0) {
            throw CurveError(what + " has the value " + number(point.value) + " at " +
                             number(point.wavelength) + " nm, below 0");
        }
        if (fractions && point.value > 1.0) {
            throw CurveError(what + " has the value " + number(point.value) + " at " +
                             number(point.wavelength) + " nm, above 1 (100 %)");
        }
        positive = positive || point.value > 0.0;
    }
    if (points_.front().wavelength == points_.back().wavelength) {
        throw CurveError(what + " spans no wavelengths");
    }
    if (!positive) {
        throw CurveError(what + " is 0 everywhere");
    }
}

double Curve::first_wavelength() const noexcept {
    return points_.empty() ? 0.0 : points_.front().wavelength;
}

double Curve::last_wavelength() const noexcept {
    return points_.empty() ? 0.0 : points_.back().wavelength;
}

double Curve::value_at(double wavelength) const noexcept {
    if (points_.empty() || !(wavelength >= points_.front().wavelength) ||
        wavelength > points_.back().wavelength) {
        return 0.0;
    }
    if (wavelength == points_.back().wavelength) {
        return points_.back().value;
    }
    // The last point at or before the wavelength: at a step, the second of its two points.
    return line_value(points_, segment_of(points_, wavelength), wavelength);
}

double Curve::peak() const noexcept {
    double peak = 0.0;
    for (const CurvePoint& point : points_) {
        peak = std::max(peak, point.value);
    }
    return peak;
}

double Curve::integral() const noexcept {
    double sum = 0.0;
    for (std::size_t i = 1; i < points_.size(); ++i) {
        sum += 0.5 * (points_[i - 1].value + points_[i].value) *
               (points_[i].wavelength - points_[i - 1].wavelength);
    }
    return sum;
}

Curve Curve::resampled(std::span<const double> grid) const {
    if (empty()) {
        throw CurveError("an empty curve cannot be resampled");
    }
    if (grid.size() < 2) {
        throw CurveError("a grid needs at least two wavelengths");
    }
    std::vector<CurvePoint> points;
    for (std::size_t i = 0; i < grid.size(); ++i) {
        if (i > 0 && !(grid[i] > grid[i - 1])) {
            throw CurveError("the wavelengths of a grid must rise");
        }
        points.push_back({grid[i], value_at(grid[i])});
    }
    return Curve(info_, std::move(points));
}

namespace detail {

std::vector<double> piece_bounds(std::span<const Curve* const> curves, double lower, double upper) {
    std::vector<double> bounds{lower, upper};
    for (const Curve* curve : curves) {
        if (curve == nullptr) {
            continue;
        }
        for (const CurvePoint& point : curve->points()) {
            if (point.wavelength > lower && point.wavelength < upper) {
                bounds.push_back(point.wavelength);
            }
        }
    }
    std::sort(bounds.begin(), bounds.end());
    bounds.erase(std::unique(bounds.begin(), bounds.end()), bounds.end());
    return bounds;
}

double product_at(std::span<const Curve* const> curves, double wavelength) {
    double product = 1.0;
    for (const Curve* curve : curves) {
        if (curve != nullptr) {
            product *= curve->value_at(wavelength);
        }
    }
    return product;
}

} // namespace detail

Curve curve_product(std::span<const Curve> curves, CurveInfo info, double step) {
    if (curves.empty()) {
        throw CurveError("a product needs at least one curve");
    }
    if (!(step > 0.0) || !std::isfinite(step)) {
        throw CurveError("the step of a product must be above 0");
    }
    double lower = -std::numeric_limits<double>::infinity();
    double upper = std::numeric_limits<double>::infinity();
    std::vector<const Curve*> factors;
    for (const Curve& curve : curves) {
        if (curve.empty()) {
            throw CurveError("a product cannot take an empty curve");
        }
        lower = std::max(lower, curve.first_wavelength());
        upper = std::min(upper, curve.last_wavelength());
        factors.push_back(&curve);
    }
    if (!(lower < upper)) {
        throw CurveError("the curves of the product do not overlap");
    }
    const std::vector<double> bounds = detail::piece_bounds(factors, lower, upper);
    std::vector<CurvePoint> points;
    const auto add = [&](double wavelength, double value) {
        if (!points.empty() && points.back().wavelength == wavelength &&
            points.back().value == value) {
            return;
        }
        points.push_back({wavelength, value});
    };
    for (std::size_t piece = 0; piece + 1 < bounds.size(); ++piece) {
        const double u = bounds[piece];
        const double v = bounds[piece + 1];
        const double middle = 0.5 * (u + v);
        // On the piece every curve is one straight line, which gives the values at its ends as
        // limits from inside (a step at an end belongs to the neighbouring piece).
        std::vector<std::size_t> segments;
        for (const Curve* curve : factors) {
            segments.push_back(segment_of(curve->points(), middle));
        }
        const auto product = [&](double wavelength) {
            double value = 1.0;
            for (std::size_t k = 0; k < factors.size(); ++k) {
                value *= line_value(factors[k]->points(), segments[k], wavelength);
            }
            return std::max(value, 0.0);
        };
        const auto parts = static_cast<std::size_t>(std::max(1.0, std::ceil((v - u) / step)));
        for (std::size_t k = 0; k < parts; ++k) {
            const double wavelength =
                k == 0 ? u : u + (v - u) * static_cast<double>(k) / static_cast<double>(parts);
            add(wavelength, product(wavelength));
        }
        add(v, product(v));
    }
    return Curve(std::move(info), std::move(points));
}

Curve band_pass(double lower, double upper, std::string identifier, std::string name) {
    if (!(lower < upper)) {
        throw CurveError("the band from " + number(lower) + " to " + number(upper) +
                         " nm is empty");
    }
    if (identifier.empty()) {
        identifier = "band_" + number(lower) + "_" + number(upper);
    }
    if (name.empty()) {
        name = "Band " + number(lower) + " to " + number(upper) + " nm";
    }
    CurveInfo info{.identifier = std::move(identifier),
                   .name = std::move(name),
                   .kind = CurveKind::filter,
                   .source = "Formula: transmission 1 from " + number(lower) + " to " +
                             number(upper) + " nm, 0 outside."};
    return Curve(std::move(info), {{lower, 1.0}, {upper, 1.0}});
}

Curve narrowband_filter(double centre, double width, std::string identifier, std::string name) {
    if (!(width > 0.0) || !std::isfinite(centre) || !std::isfinite(width)) {
        throw CurveError("a narrowband filter needs a width above 0");
    }
    if (identifier.empty()) {
        identifier = "narrowband_" + number(centre) + "_" + number(width);
    }
    if (name.empty()) {
        name = "Narrowband " + number(centre) + " nm, " + number(width) + " nm wide";
    }
    const double lower = centre - 0.5 * width;
    const double upper = centre + 0.5 * width;
    CurveInfo info{.identifier = std::move(identifier),
                   .name = std::move(name),
                   .kind = CurveKind::filter,
                   .source = "Formula: transmission 1 over " + number(width) + " nm around " +
                             number(centre) + " nm, 0 outside."};
    return Curve(std::move(info), {{lower, 1.0}, {upper, 1.0}});
}

Curve flat_quantum_efficiency() {
    CurveInfo info{.identifier = "flat_qe",
                   .name = "Flat quantum efficiency 300 to 1100 nm",
                   .kind = CurveKind::sensor,
                   .source = "Formula: quantum efficiency 1 from 300 to 1100 nm, 0 outside; for "
                             "a sensor whose curve is not known."};
    return Curve(std::move(info), {{300.0, 1.0}, {1100.0, 1.0}});
}

Curve black_body(double temperature, std::string identifier, std::string name) {
    if (!(temperature >= 1000.0 && temperature <= 100000.0)) {
        throw CurveError("the temperature " + number(temperature) +
                         " K is outside 1000 to 100000 K");
    }
    if (identifier.empty()) {
        identifier = "black_body_" + number(temperature);
    }
    if (name.empty()) {
        name = "Black body " + number(temperature) + " K";
    }
    CurveInfo info{.identifier = std::move(identifier),
                   .name = std::move(name),
                   .kind = CurveKind::white_reference,
                   .source = "Formula: Planck's law for the spectral radiance per unit wavelength "
                             "of a black body of " +
                             number(temperature) +
                             " K, F_lambda proportional to lambda^-5 / (exp(h c / (lambda k T)) "
                             "- 1), scaled to 1 at 550 nm."};
    return generated_spectrum(std::move(info), [temperature](double wavelength) {
        const double x = second_radiation_constant / (wavelength * temperature);
        return std::pow(wavelength / reference_wavelength, -5.0) / std::expm1(x);
    });
}

Curve flat_spectrum(FlatSpectrum flat) {
    switch (flat) {
    case FlatSpectrum::energy:
        return generated_spectrum(
            {.identifier = "flat_energy",
             .name = "Flat spectrum (equal energy per wavelength)",
             .kind = CurveKind::white_reference,
             .source = "Formula: F_lambda constant, the equal-energy spectrum."},
            [](double /*wavelength*/) { return 1.0; });
    case FlatSpectrum::photons:
        return generated_spectrum(
            {.identifier = "flat_photons",
             .name = "Flat spectrum (equal photons per wavelength)",
             .kind = CurveKind::white_reference,
             .source = "Formula: a constant number of photons per unit wavelength, F_lambda "
                       "proportional to 1 / lambda."},
            [](double wavelength) { return 1.0 / wavelength; });
    case FlatSpectrum::frequency:
        break;
    }
    return generated_spectrum(
        {.identifier = "flat_frequency",
         .name = "Flat spectrum (equal energy per frequency, AB colour 0)",
         .kind = CurveKind::white_reference,
         .source = "Formula: F_nu constant, F_lambda proportional to 1 / lambda^2: the spectrum "
                   "of colour 0 in the AB magnitude system (J. B. Oke and J. E. Gunn, "
                   "Astrophysical Journal 266 (1983), 713-717)."},
        [](double wavelength) { return 1.0 / (wavelength * wavelength); });
}

const std::vector<Curve>& builtin_curves() {
    static const std::vector<Curve> curves = [] {
        std::vector<Curve> list;
        list.push_back(band_pass(600.0, 700.0, "ideal_red", "Ideal red 600 to 700 nm"));
        list.push_back(band_pass(500.0, 600.0, "ideal_green", "Ideal green 500 to 600 nm"));
        list.push_back(band_pass(400.0, 500.0, "ideal_blue", "Ideal blue 400 to 500 nm"));
        list.push_back(band_pass(400.0, 700.0, "ideal_luminance",
                                 "Ideal luminance (UV and IR cut) 400 to 700 nm"));
        // The common emission lines of narrowband imaging at their wavelengths in air
        // (the sulphur filter is centred between the two lines of the doublet, which a 3 nm band
        // holds both of), each 3 and 7 nm wide.
        struct Line {
            const char* identifier;
            const char* name;
            double centre;
        };
        for (const Line& line : {Line{"ha", "H-alpha", 656.28}, Line{"oiii", "[O III]", 500.68},
                                 Line{"sii", "[S II]", 672.4}}) {
            for (const double width : {3.0, 7.0}) {
                list.push_back(narrowband_filter(
                    line.centre, width,
                    std::string("narrowband_") + line.identifier + "_" + number(width) + "nm",
                    std::string("Ideal ") + line.name + " " + number(width) + " nm"));
            }
        }
        list.push_back(flat_quantum_efficiency());
        list.push_back(black_body(5000.0));
        // The nominal effective temperature of the Sun (IAU 2015 Resolution B3). The Sun's
        // spectrum has absorption lines and the Balmer jump, which a black body has not; its
        // broad-band colours are close, not equal.
        list.push_back(black_body(5772.0, {}, "Black body 5772 K (the Sun's temperature)"));
        list.push_back(black_body(6500.0));
        list.push_back(flat_spectrum(FlatSpectrum::energy));
        list.push_back(flat_spectrum(FlatSpectrum::photons));
        list.push_back(flat_spectrum(FlatSpectrum::frequency));
        for (const detail::MeasuredSpectrum& spectrum : detail::measured_white_references()) {
            std::vector<CurvePoint> points;
            points.reserve(spectrum.values.size());
            for (std::size_t i = 0; i < spectrum.values.size(); ++i) {
                points.push_back(
                    {spectrum.first_wavelength + spectrum.step * static_cast<double>(i),
                     spectrum.values[i]});
            }
            list.emplace_back(CurveInfo{.identifier = std::string(spectrum.identifier),
                                        .name = std::string(spectrum.name),
                                        .kind = CurveKind::white_reference,
                                        .source = std::string(spectrum.source)},
                              std::move(points));
        }
        return list;
    }();
    return curves;
}

} // namespace starbench
