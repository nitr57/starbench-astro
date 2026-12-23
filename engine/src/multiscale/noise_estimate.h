// SPDX-License-Identifier: GPL-3.0-or-later

// The noise of a plane from its multiresolution support: the estimate behind the noise figure of
// Statistics, the NOISE keywords, the noise weights of integration and the thresholds of the
// wavelet processes.
//
// Source: J.-L. Starck and F. Murtagh, "Automatic noise estimation from the multiresolution
// support", Publications of the Astronomical Society of the Pacific 110 (1998), 193-199, section
// 3. The multiresolution support marks the starlet coefficients that are significant, |w_j| >=
// k sigma e_j (J.-L. Starck, F. Murtagh and A. Bijaoui, Graphical Models and Image Processing 57
// (1995), 420-431); the noise is the standard deviation of the samples where no layer is
// significant, and since the support depends on the noise, the two are found together by
// iteration. No code was taken from anywhere.
//
// What is computed, for a plane with sigma the noise of one sample:
//
// 1. The seed sigma_0: 1.4826 times the median absolute deviation of the first detail layer w_1
//    over its noise factor e_0 (estimate_noise in starlet.h; D. L. Donoho and I. M. Johnstone,
//    Biometrika 81 (1994), 425-455), the starting value the paper's authors give for it (J.-L.
//    Starck and F. Murtagh, "Handbook of Astronomical Data Analysis", Springer (2002), section
//    2.3.3). Planes of at most noise_seed_samples usable samples use every sample; larger ones a
//    regular lattice of about noise_lattice_samples (every s-th sample of every s-th row), whose
//    MAD is within a fraction of a percent of that of all samples and which only places the start
//    of the search. If the lattice holds fewer than 1024 usable samples or its MAD is 0, the seed
//    is the MAD of all samples; if that is 0 too, the plane shows no noise and the result is 0.
//
// 2. The significance of each sample in J layers: m_J = max over j < J of |w_j| / e_j, with e_j
//    the factor by which the starlet transform carries white noise into layer j
//    (starlet_noise_factor). A sample is outside the support when m_J < k sigma, k = 3 (the
//    paper's usual choice).
//
// 3. f_J(sigma) = the standard deviation (about their mean) of w_1 / e_0 over the usable samples
//    outside the support, divided by c_J. c_J corrects for the noise that the cut removes with
//    the structure: a sample of pure noise whose w_1 is large is more often significant, so the
//    kept samples are narrower than the noise. For white Gaussian noise, c_J is the root of
//    E[z_1^2 | max_j |z_j| < k] for the correlated unit normals z_j = w_j / (sigma e_j) at one
//    sample (their correlations follow from the filter): 0.9852885, 0.9852975 and 0.9852979 for
//    J = 2, 3 and 4, computed by quadrature (z_1 by Gauss-Legendre, the box of the others by the
//    multivariate normal integral of A. Genz) and confirmed by 10^9 Monte Carlo samples;
//    tests/make_noise_narrowing_reference.py computes them again. (The paper divides by an
//    experimental 0.974; that factor belongs to its variant, which takes the standard deviation
//    of the plane minus its last smoothed plane rather than of w_1.) The standard deviation,
//    unlike the MAD, measures any noise that is independent from sample to sample, also uniform
//    or quantised noise; the support takes stars, nebulae, hot pixels and their surroundings out
//    of the measurement.
//
// 4. The estimate for J layers is the sigma at which f_J crosses the identity (f_J(sigma) =
//    sigma), searched from the seed: the iteration sigma <- f_J(sigma) of the paper while it
//    approaches the crossing, bisection of the bracket it has found when it does not (on a finite
//    image f_J is a step function, and the plain iteration can cycle between two values), until
//    the bracket is narrower than noise_search_tolerance times sigma. The search stays below
//    16/3 times the seed (a cut at 16 seed widths).
//
// 5. J = 4 is tried first, then 3, then 2: an estimate is taken when the crossing exists and at
//    least noise_minimum_kept of the usable samples (and 64) are outside the support there. On a
//    field crowded with stars or nebulae the support of four layers covers nearly everything,
//    and fewer layers leave more of the plane to measure. If no J qualifies, the result is the
//    first-layer MAD over all samples (estimate_noise).
//
// How it is computed, without holding planes. The plane is taken in tiles of 256 x 256 samples
// with a margin of 30 (the reach of four layers); in each tile the four layers are computed in
// single precision on the tile alone, from the plane extended by the mirror rule (which is the
// same as mirroring every smoothed plane, as the decomposition of starlet.h does, because the
// B3 filter is symmetric) and, where samples are unusable, by normalised convolution as in
// plane_filters.h. Each sample gives t = m_J / sigma_0 for J = 2, 3, 4 and q = w_1 / e_0 in
// units of sigma_0 / 1024, rounded to an integer. A sample counts as outside the support when
// t < 3 sigma / sigma_0.
//
// - Planes of at most noise_exact_samples usable samples (the exact search): for each J tried,
//   the pairs (t, q) of all usable samples are sorted by t, and the search runs on their running
//   sums, sample by sample.
// - Larger planes (the search on bins): one pass counts, for each J, the samples in 128 bins per
//   seed width of t (up to 16 seed widths) with the sums of q and q^2; the search runs on these
//   sums, counting the bin at the cut in proportion to where the cut falls in it. That places the
//   cut to within 1/128 of a seed width with the samples of one bin spread across it, which moves
//   the estimate by a few 1e-5 of itself (measured against the exact search on planes of a
//   million samples of white noise and of a star field: within 3e-5).
//
// All sums are of integers, so neither the tiles nor the threads change the result.
//
// Accuracy of the arithmetic. The smoothing in single precision differs from that in double
// precision by a few units in the last place of the samples' magnitude, 1e-7 of it; for samples
// near 1 and noise of 0.01 that is 1e-5 of a detail, and it moves the cut and so the estimate by
// as much. The rounding of q to 1/1024 of the seed adds 1/12 of its square to the variance:
// 1e-7 relative.
//
// Memory: per thread four buffers of a tile with its margin (with unusable samples seven), about
// 1.6 MB (2.8 MB); the bins; for the exact search 8 bytes per usable sample (at most 0.5 MB).
// The seed from all samples and the fallback take two planes, as estimate_noise does; planes
// large enough to need the bins take a lattice of 2^18 samples for the seed. A caller that
// estimates the noise of many planes one after the other hands in a NoiseWorkspace, which keeps
// the tiles' buffers and the lattice from one estimate to the next.
//
// Known limit: noise that is correlated from sample to sample (after interpolation:
// demosaicing, registration, resampling) has less power in w_1 than white noise of the same
// standard deviation, and reads low; so does every estimator from the finest scale.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace starbench::detail {

/// Usable samples up to which the seed uses every sample, and about how many a lattice holds
/// above that.
inline constexpr std::size_t noise_seed_samples = std::size_t{1} << 18U;
inline constexpr std::size_t noise_lattice_samples = std::size_t{1} << 18U;

/// Usable samples up to which the search ends exactly; above, it ends on the bins.
inline constexpr std::size_t noise_exact_samples = std::size_t{1} << 16U;

/// Share of the usable samples that must be outside the support.
inline constexpr double noise_minimum_kept = 0.05;

/// Relative width of the bracket at which the search stops.
inline constexpr double noise_search_tolerance = 1e-6;

/// The estimate and how it was found.
struct NoiseEstimate {
    /// The standard deviation of the noise of one sample; 0 if the plane shows no noise.
    double sigma = 0.0;
    /// Layers of the support the estimate came from: 4, 3 or 2; 0 if it is the first-layer MAD
    /// (no number of layers qualified) or if there was nothing to measure.
    std::size_t layers = 0;
    /// Usable samples outside the support at the estimate (0 for the MAD), and usable samples.
    std::size_t kept = 0;
    std::size_t usable = 0;
};

/// Working memory of estimate_noise_support that is kept from one estimate to the next: the
/// buffers of the tiles of each thread and the lattice of the seed. For one estimate at a time;
/// it holds what the largest estimate needed until it is destroyed.
class NoiseWorkspace {
  public:
    NoiseWorkspace();
    ~NoiseWorkspace();
    NoiseWorkspace(NoiseWorkspace&&) noexcept;
    NoiseWorkspace& operator=(NoiseWorkspace&&) noexcept;
    NoiseWorkspace(const NoiseWorkspace&) = delete;
    NoiseWorkspace& operator=(const NoiseWorkspace&) = delete;

    /// The working memory it holds, in bytes.
    [[nodiscard]] std::size_t bytes() const noexcept;

    struct Parts;
    [[nodiscard]] Parts& parts() noexcept { return *parts_; }

  private:
    std::unique_ptr<Parts> parts_;
};

/// The noise of a plane from its multiresolution support (the top of this file). usable marks
/// the samples that take part (plane_filters.h): empty if all do; every NaN and infinite sample
/// must be marked unusable. The result does not depend on the number of threads. The context's
/// thread limit, cancellation and progress are honoured.
/// workspace, if not null, provides the working memory that it keeps; the result is the same.
[[nodiscard]] NoiseEstimate estimate_noise_support(std::span<const float> plane, PlaneSize size,
                                                   std::span<const std::uint8_t> usable,
                                                   const ExecutionContext& context,
                                                   std::size_t exact_up_to = noise_exact_samples,
                                                   NoiseWorkspace* workspace = nullptr);

/// The most working memory estimate_noise_support holds for a plane of the size on threads
/// threads, in bytes, with a workspace that holds the buffers of an estimate of a plane as large:
/// the buffers of the tiles and the bins of each thread, the lattice of the seed, and the planes
/// of a seed from all samples or of the first-layer MAD (two, with unusable samples three), which
/// few planes need but which are counted. masked: some samples are unusable.
[[nodiscard]] std::size_t noise_support_memory(PlaneSize size, bool masked,
                                               unsigned threads) noexcept;

/// estimate_noise_support(...).sigma.
[[nodiscard]] double noise_sigma(std::span<const float> plane, PlaneSize size,
                                 std::span<const std::uint8_t> usable,
                                 const ExecutionContext& context,
                                 NoiseWorkspace* workspace = nullptr);

} // namespace starbench::detail
