// SPDX-License-Identifier: GPL-3.0-or-later

// The colours of stars without a measured spectrum: black bodies through a camera's curves, the
// temperature that a star's Gaia colour index BP - RP gives, the temperature that a measured
// ratio of two channels gives, the check of Gaia's BP and RP photometry against G, and a relation
// between BP - RP and the expected colours calibrated on the stars of a field that have spectra.
//
// Black bodies. The signal of a black body of temperature T in a channel whose filters multiply
// to F(lambda), on a sensor of quantum efficiency Q(lambda), is the integral of Planck's law
// B(lambda, T) F(lambda) Q(lambda) over wavelength (times lambda / (h c) for a photon-counting
// detector), as synthetic_photometry.h counts it for a spectrum. The curves are straight lines
// between their points; between consecutive points of all of them the integrand is that
// polynomial times Planck's law, which is smooth. Each such piece is cut into parts of at most
// 5 nm and each part integrated with the five-point Gauss-Legendre rule (M. Abramowitz and
// I. A. Stegun, "Handbook of Mathematical Functions", 1964, 25.4.29 and table 25.4), exact for
// polynomials up to degree 9: the error is far below 1e-12 of the signal from 1000 to 100000 K.
// The nodes and weights are computed once, so that a signal is a sum over them.
//
// Temperature from BP - RP. By default Starbench uses Montalto et al. (2021), equation 4,
// with a blue extension and a red endpoint correction to preserve the original range.
// A locally imported colour-temperature table instead interpolates linearly in log T.
// See docs/architecture.md for the valid range and extensions. The observed colour includes
// reddening, so this is a colour temperature, not an extinction-corrected stellar parameter.
//
// Temperature from a ratio. The ratio S_i / S_j of the signals of a black body in two channels
// changes monotonically with its temperature for channels that see different parts of the
// spectrum; the temperature whose black body gives a measured ratio is found by bisection in the
// logarithm of the temperature, bracketed by a table of the ratio from 1000 to 100000 K, and its
// variance follows from the slope of the ratio there.
//
// BP and RP against G. The fluxes of BP and RP of Gaia are those of a window around the source
// and take up light of neighbours and of bright nebulae, which G, from a fit of the image's
// profile, does not. The corrected flux excess of M. Riello et al., "Gaia Early Data Release 3:
// Photometric content and validation", A&A 649 (2021), A3, section 6 and table 2, measures this:
// C = (I_BP + I_RP) / I_G from the fluxes, C* = C - f(BP - RP), and its scatter
// sigma(G) = 0.0059898 + 8.817481e-12 G^7.618399 for well-behaved isolated sources (section 9.4).
// The fluxes follow from the stored magnitudes and the zero points of the VEGAMAG system of
// table 3, G 25.6874, BP 25.3385 and RP 24.7479 (the magnitudes of Gaia DR3 are those of EDR3),
// as I = 10^(-0.4 (m - ZP)); a source with |C*| above 3 sigma has a colour that is not to be
// trusted (the stricter of the two cuts the paper shows).
//
// The field's relation. A black body is not a star: absorption lines, the Balmer jump and
// molecular bands, and reddening, which bends a spectrum otherwise than a cooler black body,
// make the colours of a star through other curves differ from those of the black body whose
// temperature its BP - RP gives. Where a field has stars with spectra, the difference between
// their colours through the camera's curves and those of their black bodies is fitted as a
// smooth function of BP - RP (fit_colour_relation), robustly, and added to the black body's
// colours of the stars without spectra: the relation of that field, its reddening included.
//
//     const starbench::BlackBodyPhotometry black_body({red, green, blue}, sensor);
//     const starbench::ColourTemperature t = starbench::temperature_from_bp_rp(bp - rp);
//     const std::vector<double> signals = black_body.signals(t.temperature);
//     const starbench::RatioTemperature scale(black_body, 0, 1);
//     const starbench::TemperatureEstimate star = scale.temperature(red / green, variance);

#pragma once

#include <starbench/spectral_curves.h>
#include <starbench/synthetic_photometry.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

// --- Black bodies -----------------------------------------------------------------------------

/// The second radiation constant h c / k in nm K, from the exact SI values of h, c and k.
inline constexpr double second_radiation_constant_nm =
    6.62607015e-34 * 299792458.0 / 1.380649e-23 * 1e9;

/// The first radiation constant for spectral radiance, 2 h c^2, in W m^-2 sr^-1 nm^4: divided
/// by the fifth power of a wavelength in nm it gives W m^-2 sr^-1 nm^-1.
inline constexpr double first_radiation_constant_nm =
    2.0 * 6.62607015e-34 * 299792458.0 * 299792458.0 * 1e36;

/// Planck's law: the spectral radiance of a black body per unit wavelength,
/// 2 h c^2 / lambda^5 / (exp(h c / (lambda k T)) - 1), in W m^-2 sr^-1 nm^-1 for the wavelength
/// in nm and the temperature in K (both above 0). 0 where the exponential overflows.
[[nodiscard]] double planck_radiance(double wavelength, double temperature) noexcept;

/// The derivative of planck_radiance with respect to the temperature, per K.
[[nodiscard]] double planck_radiance_slope(double wavelength, double temperature) noexcept;

/// The temperatures for which BlackBodyPhotometry gives signals, in K.
inline constexpr double coolest_black_body = 500.0;
inline constexpr double hottest_black_body = 1.0e6;

/// The signals of black bodies through the curves of a camera: one per channel, as
/// SyntheticPhotometry gives them for spectra, and relative to the signals of a white reference.
class BlackBodyPhotometry {
  public:
    /// The channels' filters, the sensor (an empty curve counts as a quantum efficiency of 1),
    /// the detector, and the white reference whose signals relative_signals divides by (empty:
    /// none; its signals are those of synthetic_signal, over the whole curves). The black bodies
    /// are integrated from shortest to longest nm: light of a channel outside is not counted, as
    /// SyntheticPhotometry does not count it for spectra sampled on a grid that ends there.
    /// Throws CurveError for no channels, an empty filter, a channel without response in that
    /// range, and a white reference that gives no signal in a channel.
    BlackBodyPhotometry(std::vector<ChannelResponse> channels, Curve sensor,
                        Detector detector = Detector::photon_counting,
                        const Curve& white_reference = {}, double shortest = 0.0,
                        double longest = std::numeric_limits<double>::infinity());

    [[nodiscard]] std::size_t channel_count() const noexcept { return nodes_.size(); }

    /// The signals of a black body of the temperature (coolest_black_body to hottest_black_body
    /// K, else ParameterError), in the units of synthetic_signal for a spectrum of
    /// planck_radiance: photoelectrons s^-1 m^-2 sr^-1 for a photon-counting detector.
    [[nodiscard]] std::vector<double> signals(double temperature) const;

    /// The derivatives of signals with respect to the temperature, per K.
    [[nodiscard]] std::vector<double> signal_slopes(double temperature) const;

    /// signals divided channel by channel by the signals of the white reference, so that the
    /// white reference itself gives 1 in every channel. Throws CurveError without one.
    [[nodiscard]] std::vector<double> relative_signals(double temperature) const;

    /// The signals of the white reference (empty without one).
    [[nodiscard]] const std::vector<double>& white_signals() const noexcept { return white_; }

  private:
    struct Node {
        double wavelength = 0.0;
        double weight = 0.0;
    };
    std::vector<std::vector<Node>> nodes_;
    std::vector<double> white_;
};

// --- Temperature from BP - RP -----------------------------------------------------------------

/// The colours BP - RP of the relation's ends (B9V and M8V) and their temperatures.
inline constexpr double bluest_bp_rp = -0.120;
inline constexpr double reddest_bp_rp = 4.86;
inline constexpr double hottest_bp_rp_temperature = 10700.0;
inline constexpr double coolest_bp_rp_temperature = 2570.0;

/// Where a colour lies against the range of the relation.
enum class ColourRange {
    inside,
    /// Bluer than bluest_bp_rp: taken as hottest_bp_rp_temperature.
    bluer,
    /// Redder than reddest_bp_rp: taken as coolest_bp_rp_temperature.
    redder,
};

/// The temperature that a colour index gives.
struct ColourTemperature {
    /// In K.
    double temperature = 0.0;
    /// dT / d(BP - RP) in K per magnitude (0 outside the range, where the temperature is held).
    double slope = 0.0;
    ColourRange range = ColourRange::inside;
};

/// Immutable for a whole calibration, even if the user imports another table meanwhile.
class TemperatureScale {
  public:
    /// An empty scale uses the default formula.
    TemperatureScale() = default;
    /// Read BP-RP, Teff pairs or the B9V to M8V portion of a dwarf sequence text file.
    /// Throws CurveError for invalid inputs.
    [[nodiscard]] static TemperatureScale parse(std::string_view text);
    [[nodiscard]] ColourTemperature temperature(double bp_rp) const;
    [[nodiscard]] double colour(double temperature) const;
    [[nodiscard]] std::size_t size() const noexcept { return rows_.size(); }
    /// Normalised pairs only, for local persistence.
    [[nodiscard]] std::string text() const;

  private:
    struct Row {
        double bp_rp;
        double temperature;
    };
    std::vector<Row> rows_;
};

/// Get the current scale. A damaged local file gives the formula and a diagnostic.
[[nodiscard]] std::shared_ptr<const TemperatureScale>
temperature_scale(std::string* problem = nullptr);
[[nodiscard]] std::filesystem::path temperature_table_file();
/// Install a validated copy for this user. The source file is never edited.
void import_temperature_table(const std::filesystem::path& file);
/// Return to the formula and discard only Starbench's local copy.
void reset_temperature_table();

/// The temperature for BP - RP on the current scale, held at the ends. Throws ParameterError
/// for a colour that is not finite.
[[nodiscard]] ColourTemperature temperature_from_bp_rp(double bp_rp);

/// The inverse: the colour BP - RP of a star of the temperature, held at the ends (a temperature
/// above hottest_bp_rp_temperature gives bluest_bp_rp). Throws ParameterError for a temperature
/// that is not above 0.
[[nodiscard]] double bp_rp_from_temperature(double temperature);

// --- Temperature from a measured ratio ---------------------------------------------------------

/// Which signals a ratio relates.
enum class SignalScale {
    /// The signals as BlackBodyPhotometry::signals gives them: the ratio a camera measures that
    /// the curves describe.
    absolute,
    /// Relative to the white reference (BlackBodyPhotometry::relative_signals): the ratio in an
    /// image whose colours make the white reference neutral.
    relative_to_white,
};

/// What a ratio says about the temperature.
struct TemperatureEstimate {
    /// In K, from lowest_ratio_temperature to highest_ratio_temperature.
    double temperature = 0.0;
    /// Its variance from that of the ratio, in K^2 (infinite where the ratio does not change).
    double variance = 0.0;
    /// d ln(ratio) / d ln(T) at the temperature.
    double log_slope = 0.0;
    /// The ratio lies beyond what black bodies within the range give: the temperature is held at
    /// the end it lies beyond (bluer: the hot end).
    ColourRange range = ColourRange::inside;
};

/// The temperatures between which RatioTemperature searches.
inline constexpr double lowest_ratio_temperature = 1000.0;
inline constexpr double highest_ratio_temperature = 100000.0;

/// The temperature of the black body whose signals in two channels have a given ratio.
class RatioTemperature {
  public:
    /// The ratio is that of the channel numerator over the channel denominator of the
    /// photometry. Throws ParameterError for channels out of range or equal, CurveError without
    /// a white reference for SignalScale::relative_to_white, and CurveError when the ratio does
    /// not change monotonically with the temperature from lowest_ratio_temperature to
    /// highest_ratio_temperature (channels that see the same light).
    RatioTemperature(BlackBodyPhotometry photometry, std::size_t numerator, std::size_t denominator,
                     SignalScale scale = SignalScale::absolute);

    /// The ratio of a black body of the temperature.
    [[nodiscard]] double ratio(double temperature) const;

    /// The temperature for a measured ratio (above 0, else ParameterError) whose variance is
    /// given (0 or more), within 1e-10 of itself relative.
    [[nodiscard]] TemperatureEstimate temperature(double ratio, double ratio_variance = 0.0) const;

    /// The ratios at the cool and hot ends of the range.
    [[nodiscard]] double cool_ratio() const noexcept { return cool_ratio_; }
    [[nodiscard]] double hot_ratio() const noexcept { return hot_ratio_; }

  private:
    [[nodiscard]] double log_ratio(double log_temperature) const;

    BlackBodyPhotometry photometry_;
    std::size_t numerator_ = 0;
    std::size_t denominator_ = 1;
    SignalScale scale_ = SignalScale::absolute;
    /// ln T and ln(ratio) on a grid, monotonic.
    std::vector<double> log_temperatures_;
    std::vector<double> log_ratios_;
    double cool_ratio_ = 0.0;
    double hot_ratio_ = 0.0;
};

// --- BP and RP against G -----------------------------------------------------------------------

/// The zero points of Gaia's VEGAMAG system (Riello et al. 2021, table 3).
inline constexpr double gaia_g_zero_point = 25.6874;
inline constexpr double gaia_bp_zero_point = 25.3385;
inline constexpr double gaia_rp_zero_point = 24.7479;

/// |C*| above this many sigma marks a colour that is not to be trusted.
inline constexpr double bp_rp_excess_limit = 3.0;

/// The check of BP and RP against G of one source.
struct BpRpExcess {
    /// C = (I_BP + I_RP) / I_G and the corrected excess C* = C - f(BP - RP).
    double excess = 0.0;
    double corrected = 0.0;
    /// The scatter of C* of well-behaved sources of the G magnitude.
    double sigma = 0.0;
    /// Whether the colour may be trusted: |C*| <= bp_rp_excess_limit sigma, and the magnitudes
    /// finite. Sources of G = 4 and brighter, which Riello et al. leave out for saturation, are
    /// not checked and count as trusted.
    bool reliable = false;
};

/// The check of a source of the magnitudes G, BP and RP (NaN where Gaia has none, which is not
/// reliable).
[[nodiscard]] BpRpExcess bp_rp_excess(double g, double bp, double rp) noexcept;

/// The magnitudes BP and RP of a source of the magnitude G and the colour BP - RP whose
/// corrected flux excess is 0, as a source with good photometry has it (for tests and examples).
[[nodiscard]] std::array<double, 2> consistent_bp_rp(double g, double bp_rp);

// --- The field's relation ----------------------------------------------------------------------

/// One star with a spectrum and a trusted colour index for the relation: its BP - RP and, per
/// colour of the calibration, the difference between the natural logarithm of the colour its
/// spectrum gives and that of its black body.
struct ColourRelationStar {
    double bp_rp = 0.0;
    std::vector<double> difference;
};

/// When a relation is fitted, and how.
struct ColourRelationOptions {
    /// Fewer stars give no relation.
    std::size_t fewest_stars = 20;
    /// The spread of the stars' colours (from the 10th to the 90th percentile of BP - RP) from
    /// which the relation has a slope; below, it is a constant offset.
    double sloped_span = 0.3;
    /// The spread and the number of stars from which it is a parabola.
    double curved_span = 0.6;
    std::size_t curved_stars = 40;
    /// Tukey's biweight tuning constant in robust standard deviations.
    double rejection = 4.685;
};

/// A relation between BP - RP and the difference between the colours of the field's stars and
/// those of their black bodies.
struct ColourRelation {
    /// Whether there is one; without, why not (for the user).
    bool fitted = false;
    std::string reason;
    /// 0 (an offset), 1 (a line) or 2 (a parabola) in u = BP - RP - centre.
    int degree = 0;
    double centre = 0.0;
    /// Per colour, the coefficients of 1, u and u^2.
    std::vector<std::array<double, 3>> coefficients;
    /// The colours of the stars used; outside, the relation is held at its value at the nearer
    /// end.
    double lowest = 0.0;
    double highest = 0.0;
    /// Per colour, the robust standard deviation (1.4826 times the median absolute residual) of
    /// the stars used around the relation: how far a star's colour may lie from it.
    std::vector<double> scatter;
    /// Per colour, the robust root mean square of the differences themselves (the square root of
    /// their median square over that of a unit Gaussian, 0.45494): how far a star's colour may
    /// lie from that of its black body.
    std::vector<double> black_body_scatter;
    /// The stars given and those the relation used (not rejected in any colour).
    std::size_t stars = 0;
    std::size_t used = 0;

    /// The difference for a star of the colour, in the colour (0 without a relation).
    [[nodiscard]] double difference(std::size_t colour, double bp_rp) const;
};

/// Fits the relation robustly: a start that outliers cannot move (the repeated median line of
/// A. F. Siegel, Biometrika 69 (1982), 242), then iteratively reweighted least squares with
/// Tukey's biweight (as fit_colour does), each colour on its own. black_body_scatter is filled
/// whenever there are stars. Deterministic; the order of the stars does not matter.
[[nodiscard]] ColourRelation fit_colour_relation(std::span<const ColourRelationStar> stars,
                                                 const ColourRelationOptions& options = {});

} // namespace starbench
