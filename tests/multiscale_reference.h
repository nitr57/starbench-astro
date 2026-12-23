// SPDX-License-Identifier: GPL-3.0-or-later

// Reference implementations for the tests of the multiscale decomposition and the processes built
// on it, written independently of the engine's code: the mirror rule by explicit reflection,
// convolutions directly in two dimensions in double precision (normalised over the usable
// samples), the starlet decomposition from those, and plain statistics.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace starbench::test {

/// Width and height of a plane stored row after row.
struct Size {
    std::size_t width = 0;
    std::size_t height = 0;

    [[nodiscard]] std::size_t count() const { return width * height; }
};

/// The mirror rule by explicit reflection at the first and the last sample of a line of n.
std::size_t reflect(std::ptrdiff_t i, std::size_t n);

/// The plane convolved directly in two dimensions with the outer product of a symmetric kernel
/// (weights[0] the centre, weights[k] at +-k spacing), mirror rule, normalised over the usable
/// samples (usable empty: all usable). 0 where no usable sample is in reach.
std::vector<double> direct_convolution(const std::vector<double>& plane, Size size,
                                       const std::vector<double>& weights, std::size_t spacing,
                                       const std::vector<std::uint8_t>& usable);

/// direct_convolution for wide kernels: the same sums, as a pass along the rows followed by one
/// along the columns (the kernel and the mask of the weights are separable), each sum taken term
/// by term in long double, without rounding between the passes.
std::vector<double> separable_convolution(const std::vector<double>& plane, Size size,
                                          const std::vector<double>& weights,
                                          const std::vector<std::uint8_t>& usable);

/// A kernel of any size and centre for general_convolution: width x height weights, row after
/// row, the top row first.
struct GeneralKernel {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t centre_x = 0;
    std::size_t centre_y = 0;
    std::vector<double> weights;
};

/// The plane (NaN and infinities: no value) convolved with the kernel directly in two
/// dimensions, each sum taken term by term in long double: the result at (x, y) adds w(i, j)
/// times the sample at (x - (i - cx), y - (j - cy)) under the mirror rule. A sample without a
/// value keeps it. Around one, a kernel of weights of at least 0 gives the sum over the usable
/// samples divided by the sum of their weights, times scale (the sum of all weights where they
/// were not divided by it, else 1); a kernel with a negative weight counts it as the sample at
/// the centre.
std::vector<long double> general_convolution(const std::vector<double>& plane, Size size,
                                             const GeneralKernel& kernel, long double scale);

/// The B3-spline filter (6, 4, 1) / 16 as centre and outer weights.
const std::vector<double>& b3_weights();

/// Gaussian weights for sigma: exp(-k^2 / (2 sigma^2)) for k = 0 .. ceil(4 sigma), scaled to a
/// sum (centre once, the others twice) of 1.
std::vector<double> gaussian_weights(double sigma);

/// The smoothed planes c_0 (the plane) .. c_layers of the starlet transform, in double
/// precision, by direct convolution.
std::vector<std::vector<double>> starlet_planes(const std::vector<double>& plane, Size size,
                                                std::size_t layers,
                                                const std::vector<std::uint8_t>& usable);

/// The noise factor of layer j (0-based): the root of the sum of squares of the layer's impulse
/// response, from starlet_planes of an impulse on a plane large enough for no border to matter.
double reference_noise_factor(std::size_t layer);

/// The median (mean of the two middle values for an even count).
double median(std::vector<double> values);

/// 1.4826 times the median absolute deviation.
double robust_sigma(const std::vector<double>& values);

/// The first-layer MAD estimate: 1.4826 MAD of the usable first-layer details divided by the
/// noise factor of layer 1 (planes: c_0 and c_1 at least).
double reference_noise(const std::vector<std::vector<double>>& planes,
                       const std::vector<std::uint8_t>& usable);

/// The noise estimate of the engine, from the multiresolution support, written from J.-L. Starck
/// and F. Murtagh, PASP 110 (1998), 193-199, and the description in
/// engine/src/multiscale/noise_estimate.h, in double precision on the planes of starlet_planes:
/// from the seed reference_noise, for J = 4, 3, 2 the sigma at which the standard deviation of
/// w_1 / e_1 over the usable samples with max_j<J |w_j| / e_j < 3 sigma, divided by the
/// narrowing c_J, equals sigma (the plain iteration while it stays within the bracket found so
/// far, bisection of the bracket otherwise and after 40 steps); taken if at least 5 percent of the
/// usable samples (and 64) are kept, else the next J, else the seed. layers receives J (0 for the
/// seed) if not null.
double reference_support_noise(const std::vector<double>& plane, Size size,
                               const std::vector<std::uint8_t>& usable,
                               std::size_t* layers = nullptr);

/// A star: a circular Gaussian of the given peak and standard deviation (pixels) at x, y.
struct Star {
    double x = 0.0;
    double y = 0.0;
    double peak = 0.0;
    double width = 0.0;
};

/// A noiseless sky: the background level plus the stars.
std::vector<double> star_field(Size size, double background, const std::vector<Star>& stars);

/// A plane as floats, each value rounded once.
std::vector<float> as_floats(const std::vector<double>& plane);

/// Gaussian noise of standard deviation sigma added to a plane, as floats. The same seed gives the
/// same noise on every system.
std::vector<float> with_noise(const std::vector<double>& plane, double sigma, unsigned seed);

/// Sum of (value - background) within radius of the point.
double aperture_flux(const std::vector<double>& plane, Size size, double x, double y, double radius,
                     double background);

/// The full width at half maximum of a star from the second moment of (value - background)
/// within radius of the point, for a Gaussian profile: 2 sqrt(2 ln 2) sigma.
double moment_fwhm(const std::vector<double>& plane, Size size, double x, double y, double radius,
                   double background);

// Multiscale Detail (engine/src/processes/multiscale_detail.cpp), written from the rule at the
// top of that file and of the building blocks it names, in double precision and by definition:
// medians by sorting every disc, convolutions directly in two dimensions, the noise factors of
// blurred noise from an impulse blurred and decomposed in two dimensions, quantiles and medians
// by sorting. Samples that are not finite take no part and keep their value.

/// The noise of the clipped background (statistics_range.h) by sorting: the median and 1.4826
/// times the MAD of the finite values, then of those within widths noise widths of the median,
/// until the set holds still, the level moves by at most a thousandth of the noise, or ten
/// rounds. {0, 0} without values.
struct ClippedLevel {
    double level = 0.0;
    double noise = 0.0;
};
ClippedLevel reference_clipped(const std::vector<double>& values, double widths = 3.0);

/// One scale of the multiscale median transform of radius r: at a finite sample the mean of the
/// medians of the finite samples of the discs dx^2 + dy^2 <= r^2 and <= r^2 + r, or with one_disc
/// the median of those of the disc 2 (dx^2 + dy^2) <= 2 r^2 + r, the plane reflected with its edge
/// sample repeated; NaN stays NaN.
std::vector<double> reference_median_scale(const std::vector<double>& plane, Size size, long radius,
                                           bool one_disc = false);

/// The planes c_0 .. c_layers of the median-wavelet transform (median_wavelet.h), NaN at the
/// samples that are not finite in plane; one_disc as for reference_median_scale.
std::vector<std::vector<double>> reference_median_wavelet_planes(const std::vector<double>& plane,
                                                                 Size size, std::size_t layers,
                                                                 bool one_disc = false);

/// The areas without noise of neighbour_noise.h, from the rule as its header describes it: 1 for
/// each finite sample of a square of 5 x 5 finite samples of one value, and for each finite
/// sample of that value reached from such a square in one or two steps left, right, up or down
/// over finite samples of that value; 0 elsewhere. Found by testing every square and spreading
/// the marks twice.
std::vector<std::uint8_t> reference_flat_samples(const std::vector<double>& plane, Size size);

/// The noise of one sample and the width of its blur from differences of neighbours
/// (neighbour_noise.h), and the noise of the starlet layers of such noise. A difference takes
/// part where both its samples are finite and neither is marked by reference_flat_samples.
struct ReferenceNoise {
    double sigma = 0.0;
    double blur = 0.0;
    /// The noise of layers 0, 1, ...
    std::vector<double> layers;
};
ReferenceNoise reference_neighbour_noise(const std::vector<double>& plane, Size size,
                                         std::size_t layers);

/// The sky noise of the brightness I1 (brightness_noise in neighbour_noise.h). Up to 32768 pairs
/// of a lag the process takes them all, and its estimate is that of reference_neighbour_noise,
/// whether or not fewer than a quarter of them are left outside the areas without noise and the
/// samples that are not finite (its fall-back to the whole plane measures the same pairs). Of a
/// larger image the process measures a sample of the pairs, which this reference does not model:
/// there it gives the estimate of the whole plane where fewer than a quarter of all pairs of a lag
/// are left, as the process does when that holds of its sample, and throws std::invalid_argument
/// otherwise. A fixture of a large image keeps its share of pairs left well below a quarter, so
/// that the sample of the process and all pairs fall on the same side of it.
double reference_brightness_noise(const std::vector<double>& brightness, Size size);

/// The factor of the noise-level function (noise_level.h) at every sample, 1 where none is
/// fitted and at the samples that are not finite.
std::vector<double> reference_noise_level(const std::vector<double>& plane, Size size);

/// The compact-source model S and the core weight kappa (compact_sources.h); noise holds the
/// noise of the first five starlet layers, factor the noise-level factor of every sample.
struct ReferenceSources {
    std::vector<double> model;
    std::vector<double> core;
    std::size_t sources = 0;
};
ReferenceSources reference_compact_sources(const std::vector<double>& plane, Size size,
                                           const std::vector<double>& noise, double sample_noise,
                                           const std::vector<double>& factor);

/// Three channels of an image with a border of black, for the guard of the brightness modes.
/// The small one (14 x 6): eight columns of black, then a checkerboard of (0.75, 0.375, 0) where
/// x + y is even and (0.25, 0.125, 0) elsewhere. The black area holds most first-neighbour pairs,
/// all with difference 0: a measurement that took them would find no noise.
inline constexpr Size small_border_size{.width = 14, .height = 6};
std::vector<std::vector<float>> small_border_image();

/// The large one (200 x 120, more than 32768 pairs of each lag): 170 columns of black, then 30 of
/// coloured noise whose brightness lies at a few widths of its noise above black. Fewer than a
/// sixth of the pairs of a lag lie outside the black: the brightness is measured on the whole
/// plane (reference_brightness_noise).
inline constexpr Size large_border_size{.width = 200, .height = 120};
std::vector<std::vector<float>> large_border_image();

/// The settings of one scale and of the process.
struct DetailScale {
    double amount = 0.0;
    double threshold = 0.0;
    double reduction = 0.0;
};
enum class DetailColour { each_channel, brightness, colour };
struct DetailSettings {
    /// The scales of 1, 2, 4, ... pixels; those not given are left as they are.
    std::vector<DetailScale> scales;
    bool median_wavelet = true;
    bool protect_stars = false;
    DetailColour colour = DetailColour::each_channel;
    bool details = false;
    /// Blend Hard light in place of Add.
    bool hard_light = false;
};

/// The change sum_s change_s of one plane (0 where a sample is not finite). With signed_sources
/// (the colour planes) the model of the compact sources is that of the plane minus that of its
/// negative, and the core weight the larger of their two. With boosts the terms of the amounts
/// above 0 go there instead, their sum limited to -1 to 1. Stars receives the protected model.
std::vector<double> reference_detail_change(const std::vector<double>& plane, Size size,
                                            const DetailSettings& settings,
                                            bool signed_sources = false,
                                            std::vector<double>* boosts = nullptr,
                                            std::vector<double>* stars = nullptr);

/// Hard light of the layer 1/2 + d/2 over the sample b, by the formula of the specification for
/// samples of 0 to 1: b times twice the layer up to a layer of 1/2, the screen of b and twice the
/// layer less 1 above. A sample outside 0 to 1 changes as the nearest end of the range does.
double reference_hard_light(double b, double d);

/// Hard light of the detail d of the brightness over the channels of a colour pixel, sigma the sky
/// noise of the brightness. Set the protected star aside in proportion to each channel.
std::array<double, 3> reference_hard_light_brightness(const std::array<double, 3>& channels,
                                                      double d, double sigma, double star);

/// The channels of a pixel after its brightness I1 = (R + G + B) / 3 changes from i1 to changed
/// in the brightness modes of sharpening, written out from the rule as
/// multiscale/opponent_colour.h describes it, without the engine's code. With the sky noise
/// sigma of I1 the limits are 2 sigma and 6 sigma. Where i1 is above the lower limit and
/// changed above 0, each channel is multiplied by changed / i1 from the upper limit on, and
/// between the limits channel c becomes c + d ((1 - q) + q c / i1), d = changed - i1, with the
/// smooth step q = t^2 (3 - 2 t) of t = (i1 - low) / (high - low), until q reaches 1; everywhere
/// else d is added to each channel. The operations are those of the description in the order it
/// gives them, so that a computation that follows it gives these values bit for bit. Multiscale
/// Detail also adds d wherever the brightness of the plane it decomposed (I1 rounded to a float),
/// before or after the change, is not above 0: positive_plane false.
std::array<double, 3> reference_guarded_brightness(const std::array<double, 3>& channels, double i1,
                                                   double changed, double sigma,
                                                   bool positive_plane = true);

/// Which of the three parts of reference_guarded_brightness a pixel takes.
enum class GuardBranch { addition, blend, ratio };
GuardBranch reference_guard_branch(double i1, double changed, double sigma,
                                   bool positive_plane = true);

/// How the channels of an image after a brightness mode agree with the guard: for each pixel whose
/// three channels are finite before and after, reference_guarded_brightness of the channels
/// before, their brightness and the brightness of the channels after (the mean of three, which
/// every part of the guard keeps), with the sky noise sigma; largest is the largest difference of
/// a channel after from it, over max(1, its magnitude). other is the same with other_sigma in its
/// place, so that a test shows its fixture tells the two apart, and changed counts the pixels
/// whose brightness changed by more than 1e-4.
struct GuardAgreement {
    double largest = 0.0;
    double other = 0.0;
    std::size_t changed = 0;
};
GuardAgreement reference_guard_agreement(const std::vector<std::vector<float>>& before,
                                         const std::vector<std::vector<float>>& after, double sigma,
                                         double other_sigma);

/// The result of the process on the channels of an image.
std::vector<std::vector<double>>
reference_multiscale_detail(const std::vector<std::vector<float>>& channels, Size size,
                            const DetailSettings& settings);

} // namespace starbench::test
