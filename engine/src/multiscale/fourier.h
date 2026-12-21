// SPDX-License-Identifier: GPL-3.0-or-later

// The discrete Fourier transform of complex lines whose length is a power of two, and the
// circular convolution of such lines with a symmetric kernel through it: the wide kernels of
// smooth_plane (plane_filters.h), whose direct sums would take a time that grows with their reach.
//
// Method: the radix-2 transform of J. W. Cooley and J. W. Tukey, "An algorithm for the machine
// calculation of complex Fourier series", Mathematics of Computation 19 (1965), 297-301, with
// decimation in time (the samples in bit-reversed order, then log2 N stages of butterflies), the
// factors exp(-i pi k / h) of each stage computed once with cos and sin and kept in a table. The
// convolution multiplies the transform of the line by that of the kernel and transforms back
// (the convolution theorem of the discrete Fourier transform; for example A. V. Oppenheim and
// R. W. Schafer, "Discrete-Time Signal Processing", 3rd ed., Pearson (2010), section 8.6.5).
// The kernel is symmetric, so its transform is real: the real and the imaginary parts of a line
// are convolved each on its own, two real lines at the price of one complex transform. The
// transform of the kernel is computed once, in long double, and rounded to double.
//
// Error bound. N. J. Higham, "Accuracy and Stability of Numerical Algorithms", 2nd ed., SIAM
// (2002), theorem 24.2: the computed transform y of x of length N = 2^t, with factors within mu
// of the exact ones, satisfies |y - Fx|_2 <= c |Fx|_2, c = t eta / (1 - t eta), eta = mu +
// gamma_4 (sqrt 2 + mu), gamma_4 = 4u / (1 - 4u), with u the unit roundoff: 2^-53 for double. The
// factors are within mu = 6u (the angle pi k / h is rounded once, by at most pi u, and cos and
// sin add at most a unit in the last place to each part). Let c_s be c for the unit roundoff u_s
// of the transform of the kernel (2^-64 where long double has a 64-bit significand, as with the
// x86 compilers; otherwise u_s = u). With |Fv|_2 = sqrt(N) |v|_2, every component of the
// transform of the kernel h at most 1 and |h|_2^2 <= w_max (its weights are positive and sum to 1,
// the largest is w_max; this holds for the truncated and renormalised Gaussian as for any such
// kernel), the steps of a convolution (the transform of the line; the product with the spectrum,
// which is the transform of h rounded to double and divided by N, exactly; the inverse) give a
// result within |x|_2 (3c + 2u + c_s sqrt(N w_max)) (1 + c)^2 g, g = 1 + u + c_s sqrt(N w_max), of
// the exact circular convolution, in the Euclidean norm and so in every sample. With
// |x|_2 <= sqrt(N) max |x| and max |x| at most sqrt 2 times the largest sample A of the two lines
// of a complex line, and for the Gaussians of gaussian_blur above radius 100 (w_max < 4e-3),
// that is below 3.1e5 u A < 3.5e-11 A for N up to 2^17 and below 1.03e6 u A < 1.15e-10 A for N up
// to 2^20 (with u_s = u: below 2.7e6 u A and 2.3e7 u A). The bound is relative to the largest
// sample of the whole line: smooth_plane (plane_filters.cpp) therefore transforms the samples of
// each range of magnitudes on its own and keeps a transform's result only where a sample of its
// range lies within the reach.
//
// Lengths go up to largest_fourier_length (2^32 on 64-bit systems), the positions of the
// bit-reversed order being 32-bit numbers.

#pragma once

#include "multiscale/plane_filters.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace starbench::detail {

/// A complex sample of a line.
struct ComplexSample {
    double re = 0.0;
    double im = 0.0;
};

/// The longest line of a FourierTransform: 2^32, or the largest power of two of std::size_t if
/// that is smaller.
inline constexpr std::size_t largest_fourier_length =
    sizeof(std::size_t) > 4 ? std::size_t{1} << 32U : std::size_t{1} << 31U;

/// The smallest power of two that is at least n (1 for n = 0). Throws std::length_error if that
/// exceeds largest_fourier_length.
[[nodiscard]] std::size_t fourier_length(std::size_t n);

/// The discrete Fourier transform of lines of one length, a power of two.
class FourierTransform {
  public:
    /// Throws std::invalid_argument if length is not a power of two (1 included) of at most
    /// largest_fourier_length.
    explicit FourierTransform(std::size_t length);

    [[nodiscard]] std::size_t length() const noexcept { return length_; }

    /// Replaces the line (of the transform's length) by its transform, in place: sample m becomes
    /// the sum over j of x_j exp(-2 pi i j m / N), or with inverse exp(+2 pi i j m / N), without
    /// the factor 1 / N of the inverse transform.
    void transform(std::span<ComplexSample> line, bool inverse) const;

  private:
    std::size_t length_ = 0;
    /// The position of each sample in bit-reversed order.
    std::vector<std::uint32_t> reversed_;
    /// The factors of the stages: for the stage of half-length h (1, 2, 4, ...), from position
    /// h - 1, exp(-i pi k / h) for k = 0 .. h-1.
    std::vector<ComplexSample> factors_;
};

/// The circular convolution of lines of one length (a power of two) with a symmetric kernel.
class SymmetricConvolution {
  public:
    /// Throws std::invalid_argument if length is not a power of two of at most
    /// largest_fourier_length, the kernel has no weights or a spacing of 0, or 2 reach + 1
    /// exceeds length (the kernel would overlap itself; checked without overflow).
    SymmetricConvolution(const SymmetricKernel& kernel, std::size_t length);

    [[nodiscard]] std::size_t length() const noexcept { return transform_.length(); }

    /// Replaces the line (of the convolution's length) by its circular convolution with the
    /// kernel, the real and the imaginary parts each on their own: sample i becomes the sum over
    /// k of w_|k| x_(i - k spacing mod N), k = -K .. K, within the error bound at the top of this
    /// file.
    void apply(std::span<ComplexSample> line) const;

  private:
    FourierTransform transform_;
    /// The transform of the kernel (real, as the kernel is symmetric), divided by the length.
    std::vector<double> spectrum_;
};

} // namespace starbench::detail
