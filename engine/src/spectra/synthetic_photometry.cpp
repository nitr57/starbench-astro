// SPDX-License-Identifier: GPL-3.0-or-later

// Synthetic photometry (starbench/synthetic_photometry.h).

#include <starbench/synthetic_photometry.h>

#include "spectra/curve_pieces.h"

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

/// The wavelengths where all curves are defined; lower >= upper if they do not overlap.
std::pair<double, double> common_range(std::span<const Curve* const> curves) {
    double lower = -std::numeric_limits<double>::infinity();
    double upper = std::numeric_limits<double>::infinity();
    for (const Curve* curve : curves) {
        lower = std::max(lower, curve->first_wavelength());
        upper = std::min(upper, curve->last_wavelength());
    }
    return {lower, upper};
}

/// The integral of the product of the curves, times lambda if photons, from lower to upper.
double integrate(std::span<const Curve* const> curves, double lower, double upper,
                 bool times_wavelength) {
    if (!(lower < upper)) {
        return 0.0;
    }
    const std::vector<double> bounds = detail::piece_bounds(curves, lower, upper);
    double sum = 0.0;
    for (std::size_t piece = 0; piece + 1 < bounds.size(); ++piece) {
        const double u = bounds[piece];
        const double width = bounds[piece + 1] - u;
        double part = 0.0;
        for (std::size_t j = 0; j < detail::gauss_nodes.size(); ++j) {
            const double wavelength = u + width * detail::gauss_nodes[j];
            const double value = detail::product_at(curves, wavelength);
            part += detail::gauss_weights[j] * (times_wavelength ? value * wavelength : value);
        }
        sum += width * part;
    }
    return sum;
}

void check_grid(const SpectrumGrid& grid) {
    if (grid.size() < 2) {
        throw CurveError("a grid of spectra needs at least two wavelengths");
    }
    for (std::size_t i = 0; i < grid.size(); ++i) {
        if (!std::isfinite(grid[i]) || (i > 0 && !(grid[i] > grid[i - 1]))) {
            throw CurveError("the wavelengths of a grid of spectra must be finite and rise");
        }
    }
}

} // namespace

SpectrumGrid gaia_xp_wavelengths() {
    SpectrumGrid grid;
    for (int wavelength = 336; wavelength <= 1020; wavelength += 2) {
        grid.push_back(static_cast<double>(wavelength));
    }
    return grid;
}

double synthetic_signal(const Curve& spectrum, const ChannelResponse& channel, const Curve& sensor,
                        Detector detector, double shortest, double longest) {
    if (spectrum.empty()) {
        throw CurveError("an empty spectrum has no signal");
    }
    std::vector<const Curve*> curves = response_of(channel, sensor);
    curves.push_back(&spectrum);
    const auto [lower, upper] = common_range(curves);
    const bool photons = detector == Detector::photon_counting;
    const double integral =
        integrate(curves, std::max(lower, shortest), std::min(upper, longest), photons);
    return photons ? integral / photon_energy_nm : integral;
}

SyntheticPhotometry::SyntheticPhotometry(SpectrumGrid grid, std::vector<ChannelResponse> channels,
                                         Curve sensor, Detector detector)
    : grid_(std::move(grid)), channels_(std::move(channels)), sensor_(std::move(sensor)),
      detector_(detector) {
    check_grid(grid_);
    if (channels_.empty()) {
        throw CurveError("synthetic photometry needs at least one channel");
    }
    const bool photons = detector_ == Detector::photon_counting;
    for (const ChannelResponse& channel : channels_) {
        const std::vector<const Curve*> curves = response_of(channel, sensor_);
        const auto [lower, upper] = common_range(curves);
        std::vector<double> weights(grid_.size(), 0.0);
        // Each interval of the grid, where the spectrum is the straight line between its two
        // samples: the weights of the two samples are the integrals of the response times the
        // falling and the rising straight line from 1 to 0.
        for (std::size_t k = 0; k + 1 < grid_.size(); ++k) {
            const double from = std::max(grid_[k], lower);
            const double to = std::min(grid_[k + 1], upper);
            if (!(from < to)) {
                continue;
            }
            const double step = grid_[k + 1] - grid_[k];
            const std::vector<double> bounds = detail::piece_bounds(curves, from, to);
            for (std::size_t piece = 0; piece + 1 < bounds.size(); ++piece) {
                const double u = bounds[piece];
                const double width = bounds[piece + 1] - u;
                for (std::size_t j = 0; j < detail::gauss_nodes.size(); ++j) {
                    const double wavelength = u + width * detail::gauss_nodes[j];
                    double value = detail::product_at(curves, wavelength);
                    if (photons) {
                        value *= wavelength;
                    }
                    const double rising = (wavelength - grid_[k]) / step;
                    const double part = width * detail::gauss_weights[j] * value;
                    weights[k] += part * (1.0 - rising);
                    weights[k + 1] += part * rising;
                }
            }
        }
        double sum = 0.0;
        for (double& weight : weights) {
            if (photons) {
                weight /= photon_energy_nm;
            }
            sum += weight;
        }
        if (!(sum > 0.0)) {
            throw CurveError("the channel '" + channel.name + "' has no response from " +
                             std::to_string(static_cast<int>(grid_.front())) + " to " +
                             std::to_string(static_cast<int>(grid_.back())) +
                             " nm, where the spectra are");
        }
        weights_.push_back(std::move(weights));
        const double total = integrate(curves, lower, upper, false);
        const double inside =
            integrate(curves, std::max(lower, grid_.front()), std::min(upper, grid_.back()), false);
        uncovered_.push_back(total > 0.0 ? std::clamp(1.0 - inside / total, 0.0, 1.0) : 0.0);
    }
}

std::span<const double> SyntheticPhotometry::weights(std::size_t channel) const {
    return weights_.at(channel);
}

std::vector<double> SyntheticPhotometry::signals(std::span<const double> fluxes) const {
    if (fluxes.size() != grid_.size()) {
        throw CurveError("a spectrum has " + std::to_string(fluxes.size()) +
                         " values, but the grid " + std::to_string(grid_.size()) + " wavelengths");
    }
    for (const double flux : fluxes) {
        if (!std::isfinite(flux)) {
            throw CurveError("a spectrum has a value that is not finite");
        }
    }
    std::vector<double> result;
    for (const std::vector<double>& weights : weights_) {
        double sum = 0.0;
        for (std::size_t k = 0; k < weights.size(); ++k) {
            sum += weights[k] * fluxes[k];
        }
        result.push_back(sum);
    }
    return result;
}

double SyntheticPhotometry::uncovered_share(std::size_t channel) const {
    return uncovered_.at(channel);
}

std::vector<double> SyntheticPhotometry::curve_signals(const Curve& spectrum) const {
    std::vector<double> result;
    for (const ChannelResponse& channel : channels_) {
        result.push_back(synthetic_signal(spectrum, channel, sensor_, detector_));
    }
    return result;
}

} // namespace starbench
