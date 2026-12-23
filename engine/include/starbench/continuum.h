// SPDX-License-Identifier: GPL-3.0-or-later

// Continuum Subtraction: takes the continuum (starlight, the light of galaxies and of dust, the
// sky) out of a narrowband image (H-alpha, O III, S II) with one or more broadband images of the
// same field, so that the emission line is left.
//
// A star shines in a continuum and hardly in the line, so the same star gives fluxes in the
// narrowband image N and in a broadband image C whose ratio is the scale of the continuum of N
// against C. measure_continuum finds the stars of N, measures them by aperture photometry at the
// same places in N and in every continuum candidate (a grey continuum image, or a channel of a
// colour one), and fits non-negative weights w_j with N = sum_j w_j C_j robustly in the ratio of
// the fluxes; a candidate that does not help gets 0. The process then computes, per pixel,
//
//     line = b_N + (N - b_N - sum_j w_j (C_j - b_j)) / (1 - f)
//
// with b the clipped median background of each plane, so that the result keeps the background of
// the narrowband image, and f the share of the line that the subtracted continuum carries (the
// line passed by the broadband filter; 0 unless asked for). docs/processes/continuum_subtraction.md
// has the method, its references and what the result with and without stars is.
//
// The weights are always measured on the images with their stars. The subtraction runs on the
// images as they are, or on starless ones: given by the user, or made by a star removal bridge in
// the same step. With stars kept, the result is the starless line image plus the narrowband
// image's own stars (N - N_starless).
//
//     std::vector<starbench::ContinuumReference> references{{.name = "R", .image = red}};
//     const starbench::ContinuumReport report =
//         starbench::measure_continuum(narrowband, references);
//     if (!report.refusal) { /* report.candidates[0].weight ... */ }

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view continuum_subtraction_identifier = "continuum_subtraction";

/// A broadband image whose channels are candidates for the continuum.
struct ContinuumReference {
    /// The name of the image, for messages and labels.
    std::string name;
    /// The image: one channel, or three (red, green, blue), of the narrowband image's size.
    std::shared_ptr<const Image> image;
    /// The channels taken as candidates, rising; empty for all.
    std::vector<std::size_t> channels;
};

/// How the stars are measured and fitted.
struct ContinuumFitOptions {
    /// A star takes part when its signal to noise ratio reaches this in the narrowband image and
    /// in at least one candidate (a red star is faint in blue). From 1 to 1000.
    double faintest_snr = 20.0;
    /// The brightest stars of the narrowband image measured, at most. From 10 to 100000.
    std::size_t most_stars = 500;
    /// Tukey's biweight tuning constant in units of each star's own uncertainty (its measurement
    /// error and the intrinsic scatter of the stars together). From 2 to 10.
    double rejection = 4.685;
    /// The fit refuses with fewer stars used. From 3 to 10000.
    std::size_t fewest_stars = 10;
    /// How far, in pixels, a star of a continuum image may lie from the place of the narrowband
    /// image's star and still count as the same star. From 0.5 to 50.
    double search_radius = 3.0;
};

/// One candidate for the continuum: a grey continuum image or a channel of a colour one.
struct ContinuumCandidate {
    /// The image's name, the index of the image among the references and the channel (0 for a
    /// grey image), and the number of channels of the image.
    std::string image;
    std::size_t reference = 0;
    std::size_t channel = 0;
    std::size_t channels = 1;
    /// The weight w_j and its standard error (0 for a weight at 0, which the bound holds).
    double weight = 0.0;
    double weight_error = 0.0;
    /// The share of the fitted continuum of the stars used that this candidate gives, 0 to 1.
    double share = 0.0;
};

/// The candidate in words: the image's name for a grey image, "green of <name>" for a channel.
[[nodiscard]] std::string continuum_candidate_label(const ContinuumCandidate& candidate);

/// What became of a star of the narrowband image.
enum class ContinuumStarFate {
    /// In the fit.
    used,
    /// Fitted, and given no weight as an outlier: a star with an emission line, a variable star,
    /// a wrong match.
    rejected,
    /// Below the faintest signal to noise ratio in the narrowband image or a candidate.
    faint,
    /// Flat top or clipped in an image.
    saturated,
    /// Another star close by, or two stars found as one.
    blended,
    /// Its aperture or background ring leaves the image or has pixels without a value.
    edge,
    /// No star found at its place in a continuum image.
    not_found,
    /// A flux at or below 0, which has no ratio.
    not_positive,
};

/// A word for the fate, such as "rejected as an outlier"; for messages.
[[nodiscard]] std::string_view continuum_star_fate_text(ContinuumStarFate fate);

/// One star of the narrowband image.
struct ContinuumStar {
    /// Its centre in the narrowband image (the centre of the top left pixel at 0.5, 0.5).
    double x = 0.0;
    double y = 0.0;
    /// Its flux in the narrowband image and the standard deviation; NaN where not measured.
    double narrowband = 0.0;
    double narrowband_error = 0.0;
    /// Its flux in each candidate, in the order of ContinuumReport::candidates; NaN where not
    /// measured.
    std::vector<double> continuum;
    /// The fitted continuum sum_j w_j C_j, and ln(narrowband / fitted); NaN for a star that is
    /// not fitted.
    double fitted = 0.0;
    double residual = 0.0;
    /// The final biweight weight, 0 to 1.
    double weight = 0.0;
    ContinuumStarFate fate = ContinuumStarFate::used;
};

/// How a continuum image lies on the narrowband image, from the stars both show.
struct ContinuumAlignment {
    std::string image;
    /// Stars of the narrowband image found in it, and the median shift of their centres from
    /// the narrowband image's to this image's, in pixels, with the scatter of the shifts along
    /// one axis (the median of their distances from it over sqrt(2 ln 2)).
    std::size_t matched = 0;
    double shift_x = 0.0;
    double shift_y = 0.0;
    double spread = 0.0;
    /// The median FWHM of its stars, in pixels; 0 where none were found.
    double fwhm = 0.0;
};

/// What measure_continuum found.
struct ContinuumReport {
    std::vector<ContinuumCandidate> candidates;
    /// The brightest stars of the narrowband image, brightest first.
    std::vector<ContinuumStar> stars;
    /// Stars used and rejected by the fit, and left out before it per fate.
    std::size_t used = 0;
    std::size_t rejected = 0;
    std::size_t faint = 0;
    std::size_t saturated = 0;
    std::size_t blended = 0;
    std::size_t edge = 0;
    std::size_t not_found = 0;
    std::size_t not_positive = 0;
    /// The robust standard deviation of ln(narrowband / fitted) of the stars used (1.4826 times
    /// their median absolute residual): the quality of the fit, about a fraction. And the scatter
    /// beyond the stars' measurement errors.
    double scatter = 0.0;
    double intrinsic_scatter = 0.0;
    /// The median FWHM of the narrowband image's stars, in pixels.
    double narrowband_fwhm = 0.0;
    /// Per continuum image, in the order of the references.
    std::vector<ContinuumAlignment> alignment;
    /// The median ratio narrowband / fitted of the fainter and the brighter half of the stars
    /// used, which a linear pair of images keeps equal (NaN with fewer than 10 stars used).
    double fainter_ratio = 0.0;
    double brighter_ratio = 0.0;
    /// What the user should not miss although the weights may be used: a shift between the
    /// images, a ratio that changes with brightness.
    std::vector<std::string> cautions;
    /// Why the weights must not be used; nothing when they may.
    std::optional<std::string> refusal;
};

/// Measures the stars of the narrowband image (one channel) and of the references, and fits the
/// weights; see the top of this file. References must have the narrowband image's width and
/// height and one or three channels. Throws ParameterError for options outside their ranges or
/// channels a reference does not have, ProcessError for references that do not fit the
/// narrowband image, and ProcessCancelled. A fit that cannot be trusted (too few stars, a
/// continuum image that is not on the narrowband image) is not thrown but said in refusal. The
/// result is the same with any number of threads.
[[nodiscard]] ContinuumReport measure_continuum(const Image& narrowband,
                                                std::span<const ContinuumReference> references,
                                                const ContinuumFitOptions& options = {},
                                                const ExecutionContext& context = {});

/// The findings of the process (ExecutionContext::findings, as a
/// std::shared_ptr<const ContinuumSubtraction>), reported where it measures the weights: when a
/// document settles its step (Process::settle), or by an apply with the weights measured. An
/// apply with given weights reports none, so that what a document shows stays the measurement.
struct ContinuumSubtraction {
    /// The measurement, with the weights that are applied.
    ContinuumReport report;
    /// The star removal: "none", "given", or the identifier of the bridge that ran
    /// ("starnet_star_removal", "rc_astro_star_removal").
    std::string star_removal;
    /// Whether the result keeps the narrowband image's stars.
    bool with_stars = true;
    /// The share f of the line in the subtracted continuum by which the result was divided
    /// (1 - f); 0 for none.
    double line_share = 0.0;
    /// The standard deviation of the Gaussian, in pixels, that matched the star sizes of the
    /// narrowband image and of each continuum image (0 for none).
    double narrowband_blur = 0.0;
    std::vector<double> blur;
};

} // namespace starbench
