// SPDX-License-Identifier: GPL-3.0-or-later

// Synthetic photometry: the signal that a source of known spectrum gives in a channel of a
// camera, from the curves of the channel's filters and of the sensor (spectral_curves.h).
//
// For a photon-counting detector (a CCD or CMOS sensor) the signal of a channel is
//
//     S = 1 / (h c) * integral of F(lambda) T(lambda) Q(lambda) lambda d lambda
//
// with F the spectral flux density per unit wavelength, T the product of the channel's filter
// curves and Q the quantum efficiency: the number of photoelectrons per second and square metre
// of aperture. With F in W m^-2 nm^-1 and lambda in nm, S is in electrons s^-1 m^-2 (the factor
// 1e-9 / (h c) turns nm into m). An energy-integrating detector would measure the integral of
// F T Q without the factor lambda / (h c), in W m^-2; M. S. Bessell and S. Murphy,
// "Spectrophotometric libraries, revised photonic passbands, and zero points for UBVRI,
// Hipparcos, and Tycho photometry", Publications of the Astronomical Society of the Pacific 124
// (2012), 140-157, section 2, explain the difference. Only ratios of signals are used by the
// calibration, so the constants and the aperture drop out.
//
// The integrals are exact for the curves and spectra as defined (straight lines between their
// points): the product is integrated piece by piece between all their points with the
// three-point Gauss-Legendre rule, which is exact for polynomials up to degree 5, the degree of
// the product of a spectrum, two filters, the sensor and lambda on one piece (with more filters
// the error is that of the rule, of order h^7 per piece of width h).
// docs/methods/synthetic-photometry.md gives the error of the straight-line interpretation of a
// spectrum sampled every 2 nm.
//
//     const starbench::SpectrumGrid grid = starbench::gaia_xp_wavelengths();
//     const starbench::SyntheticPhotometry photometry(grid, {red, green, blue}, sensor);
//     const std::vector<double> signals = photometry.signals(star_fluxes);   // R, G, B

#pragma once

#include <starbench/spectral_curves.h>

#include <cstddef>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace starbench {

/// How a detector responds to light.
enum class Detector {
    /// Counts photons (CCD and CMOS sensors): the integral has the factor lambda / (h c).
    photon_counting,
    /// Measures energy (bolometers): the integral has no factor lambda.
    energy_integrating,
};

/// The response of one channel of a camera: the product of the transmissions of its filters
/// (a filter in front of a mono sensor, or the colour filter of one channel of a colour sensor,
/// and any filter in front of all channels, such as an infrared cut filter).
struct ChannelResponse {
    std::string name;
    std::vector<Curve> filters;
};

/// Wavelengths in nanometres at which spectra are sampled: rising, at least two.
using SpectrumGrid = std::vector<double>;

/// The wavelengths of the sampled mean BP/RP spectra of Gaia DR3: 336 to 1020 nm every 2 nm
/// (343 points).
[[nodiscard]] SpectrumGrid gaia_xp_wavelengths();

/// h c / (1 nm), in joules: the energy of a photon of 1 nm. A signal in W m^-2 nm^-1 times nm
/// times nm, divided by this and by 1 nm, counts photons per second and square metre.
inline constexpr double photon_energy_nm = 6.62607015e-34 * 299792458.0 / 1e-9;

/// The signal of a source whose spectrum is a curve (a white reference) in a channel with the
/// sensor sensor (an empty curve counts as a quantum efficiency of 1). Photon counting: electrons
/// s^-1 m^-2 for F in W m^-2 nm^-1; energy integrating: W m^-2. Throws CurveError for an empty
/// filter.
/// Optional limits in nm restrict the integral to the range of the stellar spectra.
[[nodiscard]] double synthetic_signal(const Curve& spectrum, const ChannelResponse& channel,
                                      const Curve& sensor,
                                      Detector detector = Detector::photon_counting,
                                      double shortest = 0.0,
                                      double longest = std::numeric_limits<double>::infinity());

/// The synthetic photometry of many spectra sampled on one grid. The signal of a channel is a
/// weighted sum of the samples of a spectrum, S = sum over k of w_k F_k, whose weights are the
/// integrals of the channel's response times the straight-line interpolation function of each
/// sample (1 at its wavelength, falling to 0 at its neighbours); the weights are computed once.
/// Light of the channel outside the grid is not seen: uncovered_share tells how much of it there
/// is.
class SyntheticPhotometry {
  public:
    /// Throws CurveError for a grid of fewer than two wavelengths or not rising, no channels or
    /// an empty filter, and for a channel that has no response on the grid.
    SyntheticPhotometry(SpectrumGrid grid, std::vector<ChannelResponse> channels, Curve sensor,
                        Detector detector = Detector::photon_counting);

    [[nodiscard]] const SpectrumGrid& grid() const noexcept { return grid_; }
    [[nodiscard]] std::size_t channel_count() const noexcept { return weights_.size(); }

    /// The weights of a channel, one per wavelength of the grid.
    [[nodiscard]] std::span<const double> weights(std::size_t channel) const;

    /// The signals of a spectrum sampled on the grid (fluxes in the order of the grid, F_lambda;
    /// negative and zero values are taken as they are), one per channel, in the units of
    /// synthetic_signal. Throws CurveError for a wrong number of fluxes or a value that is not
    /// finite.
    [[nodiscard]] std::vector<double> signals(std::span<const double> fluxes) const;

    /// The share of a channel's response (filters times sensor, for a spectrum flat in photons)
    /// that lies outside the grid, from 0 to 1. A spectrum that ends before the channel does
    /// gives too little signal in it.
    [[nodiscard]] double uncovered_share(std::size_t channel) const;

    /// The signals of a source whose spectrum is a curve, with this photometry's channels, sensor
    /// and detector (over the whole curve, not only the grid).
    [[nodiscard]] std::vector<double> curve_signals(const Curve& spectrum) const;

  private:
    SpectrumGrid grid_;
    std::vector<ChannelResponse> channels_;
    Curve sensor_;
    Detector detector_ = Detector::photon_counting;
    std::vector<std::vector<double>> weights_;
    std::vector<double> uncovered_;
};

} // namespace starbench
