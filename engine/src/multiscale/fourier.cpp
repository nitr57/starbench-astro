// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/fourier.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

bool power_of_two(std::size_t n) noexcept { return n != 0 && (n & (n - 1)) == 0; }

/// A complex sample of the transform of the kernel, in long double.
struct LongComplex {
    long double re = 0.0L;
    long double im = 0.0L;
};

/// The radix-2 transform of the line in place (data already in bit-reversed order), with the
/// factors computed on the way in the precision of Real: for the transform of the kernel, once.
template <typename Sample, typename Real>
void butterflies(Sample* data, std::size_t length, bool inverse) {
    const Real sign = inverse ? Real{1} : Real{-1};
    for (std::size_t h = 1; h < length; h *= 2) {
        for (std::size_t k = 0; k < h; ++k) {
            const Real angle =
                std::numbers::pi_v<Real> * static_cast<Real>(k) / static_cast<Real>(h);
            const Real fr = std::cos(angle);
            const Real fi = sign * std::sin(angle);
            for (std::size_t start = 0; start < length; start += 2 * h) {
                Sample& first = data[start + k];
                Sample& second = data[start + k + h];
                const Real br = second.re * fr - second.im * fi;
                const Real bi = second.re * fi + second.im * fr;
                const Real ar = first.re;
                const Real ai = first.im;
                first.re = ar + br;
                first.im = ai + bi;
                second.re = ar - br;
                second.im = ai - bi;
            }
        }
    }
}

} // namespace

std::size_t fourier_length(std::size_t n) {
    if (n > largest_fourier_length) {
        throw std::length_error("fourier_length: a line of " + std::to_string(n) +
                                " samples is longer than a transform can be");
    }
    std::size_t length = 1;
    while (length < n) {
        length *= 2;
    }
    return length;
}

FourierTransform::FourierTransform(std::size_t length) : length_(length) {
    if (!power_of_two(length) || length > largest_fourier_length) {
        throw std::invalid_argument(
            "FourierTransform: the length must be a power of two of at most 2^32");
    }
    std::size_t bits = 0;
    while ((std::size_t{1} << bits) < length) {
        ++bits;
    }
    reversed_.resize(length);
    for (std::size_t i = 0; i < length; ++i) {
        std::size_t r = 0;
        for (std::size_t b = 0; b < bits; ++b) {
            r |= ((i >> b) & 1U) << (bits - 1 - b);
        }
        // At most length - 1 <= 2^32 - 1.
        reversed_[i] = static_cast<std::uint32_t>(r);
    }
    factors_.resize(length > 1 ? length - 1 : 0);
    for (std::size_t h = 1; h < length; h *= 2) {
        for (std::size_t k = 0; k < h; ++k) {
            const double angle = std::numbers::pi * static_cast<double>(k) / static_cast<double>(h);
            factors_[h - 1 + k] = ComplexSample{.re = std::cos(angle), .im = -std::sin(angle)};
        }
    }
}

void FourierTransform::transform(std::span<ComplexSample> line, bool inverse) const {
    if (line.size() != length_) {
        throw std::invalid_argument("FourierTransform: the line has another length");
    }
    ComplexSample* data = line.data();
    for (std::size_t i = 0; i < length_; ++i) {
        const std::size_t r = reversed_[i];
        if (i < r) {
            const ComplexSample swap = data[i];
            data[i] = data[r];
            data[r] = swap;
        }
    }
    // The conjugate factors for the inverse transform.
    const double sign = inverse ? -1.0 : 1.0;
    for (std::size_t h = 1; h < length_; h *= 2) {
        const ComplexSample* factors = factors_.data() + (h - 1);
        for (std::size_t start = 0; start < length_; start += 2 * h) {
            ComplexSample* first = data + start;
            ComplexSample* second = first + h;
            for (std::size_t k = 0; k < h; ++k) {
                const double fr = factors[k].re;
                const double fi = sign * factors[k].im;
                const double br = second[k].re * fr - second[k].im * fi;
                const double bi = second[k].re * fi + second[k].im * fr;
                const double ar = first[k].re;
                const double ai = first[k].im;
                first[k] = ComplexSample{.re = ar + br, .im = ai + bi};
                second[k] = ComplexSample{.re = ar - br, .im = ai - bi};
            }
        }
    }
}

SymmetricConvolution::SymmetricConvolution(const SymmetricKernel& kernel, std::size_t length)
    : transform_(length) {
    // 2 K spacing + 1 <= length, written so that nothing overflows: K spacing <= (length - 1) / 2.
    const std::size_t taps = kernel.weights.empty() ? 0 : kernel.weights.size() - 1;
    if (kernel.weights.empty() || kernel.spacing == 0 ||
        (taps > 0 && kernel.spacing > (length - 1) / 2 / taps)) {
        throw std::invalid_argument("SymmetricConvolution: the kernel does not fit the length");
    }
    // The kernel wrapped onto the line: weight k at positions k spacing and N - k spacing,
    // transformed in long double.
    std::vector<LongComplex> wrapped(length);
    wrapped[0].re = kernel.weights[0];
    for (std::size_t k = 1; k < kernel.weights.size(); ++k) {
        wrapped[k * kernel.spacing].re = kernel.weights[k];
        wrapped[length - k * kernel.spacing].re = kernel.weights[k];
    }
    std::size_t bits = 0;
    while ((std::size_t{1} << bits) < length) {
        ++bits;
    }
    for (std::size_t i = 0; i < length; ++i) {
        std::size_t r = 0;
        for (std::size_t b = 0; b < bits; ++b) {
            r |= ((i >> b) & 1U) << (bits - 1 - b);
        }
        if (i < r) {
            std::swap(wrapped[i], wrapped[r]);
        }
    }
    butterflies<LongComplex, long double>(wrapped.data(), length, false);
    // The transform of a real symmetric line is real; the imaginary parts are rounding errors.
    // Dividing by the length, a power of two, is exact.
    spectrum_.resize(length);
    const double scale = 1.0 / static_cast<double>(length);
    for (std::size_t m = 0; m < length; ++m) {
        spectrum_[m] = static_cast<double>(wrapped[m].re) * scale;
    }
}

void SymmetricConvolution::apply(std::span<ComplexSample> line) const {
    transform_.transform(line, false);
    for (std::size_t m = 0; m < line.size(); ++m) {
        line[m].re *= spectrum_[m];
        line[m].im *= spectrum_[m];
    }
    transform_.transform(line, true);
}

} // namespace starbench::detail
