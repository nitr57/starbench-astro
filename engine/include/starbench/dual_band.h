// SPDX-License-Identifier: GPL-3.0-or-later

// Separating the two emission lines of a colour image taken through a dual-band filter: H-alpha
// and O III, which a colour sensor records mostly in its red and in its green and blue channels,
// each channel seeing some of both because the colour filters overlap.
//
// A channel c of the image, after its background level b_c is taken off, is modelled as
//
//     y_c - b_c = A_cH H + A_cO O + noise,
//
// with H and O the energy fluxes of H-alpha and of [O III] 500.7 nm, and the mixing matrix A
// (three rows red, green, blue; two columns H-alpha, O III) the response of each channel to each
// line: the channel's curve times the filter's curve (and the sensor's quantum efficiency) at the
// line's wavelength, times the wavelength, since the sensor counts photons. The lines of each
// band are those of dual_band_lines(): the H-alpha column holds H-alpha and, where the filter
// passes it, H-beta at H-alpha / Balmer decrement; the O III column holds 500.7 nm and 495.9 nm
// at their fixed ratio. The matrix can also be given as six numbers. It is scaled so that its
// largest entry is 1, so that both results are on one scale (their ratio is that of the lines'
// energy fluxes in front of the filter) and a pixel of pure H-alpha is about as bright in the
// H-alpha result as in the channel that sees it best.
//
// Per pixel, (H, O) is the weighted least-squares solution of the three equations with the
// weights 1 / sigma_c^2 of the channels' measured noise; the solution is a fixed 2 x 3 matrix P
// applied to y - b. docs/architecture.md (section "Dual-band separation") gives the measurement,
// the treatment of continuum light and of other lines, the refusals and the tests.
//
//     const starbench::DualBandSeparation separated = starbench::separate_dual_band(
//         image, "M42", parameters);   // the parameters of the process dual_band_separation
//     save_image(separated.h_alpha, "M42_Ha.fits");
//     save_image(separated.oiii, "M42_OIII.fits");

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/spectral_curves.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The identifier of the process that puts the separated lines into the image as a colour image
/// (H-alpha in red, O III in green and blue).
inline constexpr std::string_view dual_band_identifier = "dual_band_separation";

/// Wavelengths in air, nanometres, as the colour calibration's narrowband filters use them
/// (spectral_curves.h); 0.2 nm to vacuum is far below the width of any filter.
inline constexpr double h_alpha_wavelength = 656.28;
inline constexpr double h_beta_wavelength = 486.13;
inline constexpr double oiii_wavelength = 500.68;
inline constexpr double oiii_weak_wavelength = 495.89;

/// The ratio of the energy fluxes of [O III] 500.7 and 495.9 nm, which share their upper level,
/// so that it is fixed by atomic physics: 2.98 (P. J. Storey and C. J. Zeippen, MNRAS 312, 2000,
/// 813).
inline constexpr double oiii_doublet_ratio = 2.98;

/// The ratio of the energy fluxes of H-alpha and H-beta of an ionised nebula without dust: 2.86
/// (Case B recombination at 10^4 K and 100 electrons per cubic centimetre; D. E. Osterbrock and
/// G. J. Ferland, "Astrophysics of Gaseous Nebulae and Active Galactic Nuclei", 2nd ed., 2006).
/// Dust in front of the nebula raises it.
inline constexpr double default_balmer_decrement = 2.86;

/// To which result the light of a line goes.
enum class LineTreatment {
    /// It is part of the H-alpha column: H-alpha itself, and H-beta at H-alpha / decrement.
    h_alpha,
    /// It is part of the O III column: the two [O III] lines at their fixed ratio.
    oiii,
    /// Its strength is unknown, but it lies so close to H-alpha that the channels see it as they
    /// see H-alpha: its light counts as H-alpha's, scaled by its response relative to
    /// H-alpha's ([N II] beside H-alpha).
    with_h_alpha,
    /// Not in the model: its light goes to whichever result its channel ratios resemble.
    not_separated,
};

/// A nebular emission line the separation knows of.
struct NebularLine {
    std::string_view name;
    /// Nanometres, in air.
    double wavelength = 0.0;
    LineTreatment treatment = LineTreatment::not_separated;
};

/// The lines the separation knows of, by wavelength: H-beta, [O III] 495.9 and 500.7, He I 587.6,
/// [O I] 630.0, [N II] 654.8, H-alpha, [N II] 658.3, [S II] 671.6 and 673.1 nm.
[[nodiscard]] std::span<const NebularLine> dual_band_lines();

/// A line that the filter passes, as the matrix from curves found it.
struct PassedLine {
    NebularLine line;
    /// The filter's transmission at the line.
    double transmission = 0.0;
    /// Its response in red, green and blue per unit energy flux, on the matrix's scale.
    std::array<double, 3> response{};
};

/// The mixing matrix: rows red, green, blue; columns H-alpha, O III.
struct DualBandMatrix {
    /// The response of each channel to each line, scaled so that the largest is 1.
    std::array<std::array<double, 2>, 3> response{};
    /// From curves: the response of each channel to a flat continuum (F_lambda constant) through
    /// the same curves, per nm of it, on the same scale; nothing for a given matrix.
    std::optional<std::array<double, 3>> continuum;
    /// From curves: the lines of dual_band_lines() that the filter passes (transmission above
    /// 1 % of its largest at any of them), by wavelength.
    std::vector<PassedLine> passed;
    /// From curves: the Balmer decrement used for H-beta.
    double balmer_decrement = default_balmer_decrement;
};

/// The curves that give the matrix.
struct DualBandCurves {
    /// The quantum efficiency of the sensor; flat_qe for a colour sensor whose channel curves
    /// include it.
    Curve sensor;
    /// The response of the red, green and blue channels (or pixels) of the colour sensor.
    std::array<Curve, 3> channels;
    /// The dual-band filter, in front of all channels.
    Curve filter;
    /// The protective glass in front of the sensor (or a camera's built-in filter); the empty
    /// curve for a clear window.
    Curve glass = {};
    /// H-alpha / H-beta, for an H-beta that the filter passes.
    double balmer_decrement = default_balmer_decrement;
    /// The factors the image's red, green and blue were multiplied by after the exposure, such
    /// as those of a colour calibration; 1 for an image as it was taken.
    std::array<double, 3> channel_factors{1.0, 1.0, 1.0};
};

/// The matrix of the curves: A_cH = k_c (r_c(656.28) + r_c(486.13) / decrement) and A_cO = k_c
/// (r_c(500.68) + r_c(495.89) / 2.98) with r_c(l) = l x channel_c(l) x filter(l) x sensor(l)
/// (x glass(l) where there is glass) and
/// k_c the channel's factor, scaled so that the largest entry is 1; the continuum and the passed
/// lines with it. Throws CurveError for an empty curve and ProcessError for curves that give no
/// response to either line, a decrement that is not above 0 or a factor that is not.
[[nodiscard]] DualBandMatrix dual_band_matrix(const DualBandCurves& curves);

/// A matrix given as numbers (rows red, green, blue; columns H-alpha, O III), scaled so that the
/// largest is 1. Throws ProcessError for a number that is negative or not finite, or for all 0.
[[nodiscard]] DualBandMatrix
dual_band_matrix(const std::array<std::array<double, 2>, 3>& coefficients);

/// A dual-band filter of two rectangular bands of transmission 1, given by their centres and full
/// widths in nanometres. Throws CurveError unless the O III band lies wholly below the H-alpha
/// band and both have a width above 0.
[[nodiscard]] Curve dual_band_filter(double ha_centre, double ha_width, double oiii_centre,
                                     double oiii_width);

/// The matrix the parameters of the process dual_band_separation describe: from the curves they
/// name (the filter by its bands or as a curve) or the coefficients they give. Throws
/// ParameterError for a set of another process and ProcessError for a curve that is not
/// available, with what to do.
[[nodiscard]] DualBandMatrix dual_band_matrix_of(const ParameterSet& parameters);

/// How an imported curve that the parameters keep stands to the imported curve of its identifier
/// now.
enum class KeptCurveState {
    /// The imported curve has the same points.
    same,
    /// It was imported again with other points.
    differs,
    /// There is no curve of that identifier now.
    gone,
};

/// An imported curve that the parameters of dual_band_separation keep. A document keeps the
/// imported curves a step or an adjustment layer of the process reads with its parameters, in
/// the parameter kept_curves (ProcessDeclaration::settle_files), so that it gives the same
/// result whatever the folder of imported curves comes to hold; a choice set to another curve
/// takes that one from the folder.
struct KeptDualBandCurve {
    /// The choice parameter that names it, such as "filter_curve".
    std::string parameter;
    /// The curve's identifier and name as kept.
    std::string identifier;
    std::string name;
    /// For a channel of a colour sensor (the parameter colour_sensor): "red", "green" or
    /// "blue"; empty otherwise.
    std::string channel;
    KeptCurveState state = KeptCurveState::same;
};

/// The curves the parameters keep, in the order of the parameters, each with how it stands to
/// the imported curve of its identifier now. Throws ParameterError for a set of another process
/// or kept curves that cannot be read.
[[nodiscard]] std::vector<KeptDualBandCurve> kept_dual_band_curves(const ParameterSet& parameters);

/// The parameters without the kept curves that differ from the imported curves of their
/// identifiers now, so that settling them again takes the imported ones; a curve that is gone
/// stays kept. Throws as kept_dual_band_curves.
[[nodiscard]] ParameterSet with_imported_curves(const ParameterSet& parameters);

/// How the backgrounds and the noise are measured, and where the results' background goes.
struct DualBandOptions {
    /// The background of both results is put at this many times the larger of their noises, so
    /// that hardly a background sample falls below 0 (5: about 3 in 10 million).
    double pedestal = 5.0;
    /// The clipping of the background measurement, in noise widths.
    double tolerance = 3.0;
    /// Samples above this never count as background.
    double ceiling = 1.0;
};

/// The options the parameters of the process give.
[[nodiscard]] DualBandOptions dual_band_options_of(const ParameterSet& parameters);

/// How the separation solves an image: what it measured and the solution.
struct DualBandSolution {
    DualBandMatrix matrix;
    /// Per channel (red, green, blue): the background level (clipped median), the noise of a
    /// pixel of the background (1.4826 times the clipped MAD), and the noise from which the
    /// weights come: that of means of blocks of noise_scale x noise_scale pixels, as the
    /// standard deviation of a pixel of white noise with that noise (see the architecture
    /// document: a debayered image has its noise spread over neighbouring pixels).
    std::array<double, 3> background{};
    std::array<double, 3> pixel_noise{};
    std::array<double, 3> noise{};
    std::size_t noise_scale = 1;
    /// The correlations of the channels' noise at that scale: red and green, red and blue,
    /// green and blue (robust: from the spreads of sums and differences).
    std::array<double, 3> correlation{};
    /// The weights 1 / noise^2, scaled so that the largest is 1.
    std::array<double, 3> weights{};
    /// The solution: H-alpha and O III as P (y - background) + pedestal; rows H-alpha, O III,
    /// columns red, green, blue.
    std::array<std::array<double, 3>, 2> solve{};
    /// The noise of a pixel of each result, from the pixel noise of the channels through P (the
    /// channels taken as independent).
    std::array<double, 2> result_noise{};
    /// How much noisier each result is than it would be if the other line were known to be 0:
    /// sqrt((A^T W A)^-1_kk (A^T W A)_kk), 1 where the channels tell the lines apart perfectly.
    std::array<double, 2> amplification{};
    /// For a matrix from curves: the same for a flat continuum solved for as a third unknown;
    /// infinite where the curves cannot tell it from the lines at all.
    std::optional<double> continuum_amplification;
    /// The background level of both results.
    double pedestal = 0.0;
    /// What the user should know: an amplification above 2, a channel that sees neither line,
    /// strongly correlated noise, lines passed that are not separated.
    std::vector<std::string> warnings;
};

/// Above this amplification the separation is refused: the channels do not tell the lines apart.
inline constexpr double largest_dual_band_amplification = 10.0;
/// From this amplification on it is a warning.
inline constexpr double dual_band_amplification_warning = 2.0;

/// The amplification of the noise of H-alpha and O III (DualBandSolution::amplification) that
/// the matrix gives with these weights of red, green and blue; infinite where the weighted
/// channels do not tell the lines apart at all.
[[nodiscard]] std::array<double, 2> dual_band_amplification(const DualBandMatrix& matrix,
                                                            const std::array<double, 3>& weights = {
                                                                1.0, 1.0, 1.0});

/// Measures the backgrounds and the noise of a colour image and solves the matrix for it. Throws
/// ProcessError, with what to do, for an image without three channels, a channel without a
/// background sample, and a matrix whose columns the weighted channels do not tell apart (an
/// amplification of largest_dual_band_amplification or more); ProcessCancelled. The result is
/// the same with any number of threads.
[[nodiscard]] DualBandSolution solve_dual_band(const Image& image, const DualBandMatrix& matrix,
                                               const DualBandOptions& options = {},
                                               const ExecutionContext& context = {});

/// The separated lines of a solved image, H-alpha and O III, as one-channel images with the
/// image's metadata: H = float(sum over c of P_Hc (y_c - b_c) + pedestal), likewise O, in double
/// precision. A pixel with a sample that is not finite in any channel is NaN in both. Nothing is
/// clipped. Throws ProcessError for an image without three channels; ProcessCancelled.
[[nodiscard]] std::array<Image, 2> apply_dual_band(const Image& image,
                                                   const DualBandSolution& solution,
                                                   const ExecutionContext& context = {});

/// The sentences that say what the separation did, for a log and the command line: the matrix,
/// the backgrounds and noise, the solution, the noise of the results and its amplification, the
/// pedestal, what a continuum would cost, the lines the filter passes and the warnings.
[[nodiscard]] std::vector<std::string> dual_band_report(const DualBandSolution& solution);

/// What separate_dual_band gives.
struct DualBandSeparation {
    /// The lines as one-channel images with the colour image's header keywords (its astrometric
    /// solution too: the pixels stay where they are), FILTER set to "Ha" and "OIII" so that
    /// Combine Channels finds them by their filters, and a HISTORY entry that names the source.
    Image h_alpha;
    Image oiii;
    DualBandSolution solution;
};

/// Separates the two lines of a colour image, named name (for the HISTORY entries), with the
/// parameters of the process dual_band_separation. Throws as dual_band_matrix_of and
/// solve_dual_band; ParameterError for parameters the process's check refuses.
[[nodiscard]] DualBandSeparation separate_dual_band(const Image& colour, std::string_view name,
                                                    const ParameterSet& parameters,
                                                    const ExecutionContext& context = {});

} // namespace starbench
