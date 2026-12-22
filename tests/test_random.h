// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <stdexcept>

namespace starbench::test {

/// Distributions used by fixtures with reference hashes or measured noise limits. The sequence
/// of mt19937 is specified, but the standard distributions differ between standard libraries.
/// Keep the draws and rounding of the original reference images.
class TestRandom {
  public:
    explicit TestRandom(unsigned seed) : engine_(seed) {}

    /// Uniform in [0, count) by multiply-high with rejection of the incomplete interval.
    std::size_t index(std::size_t count) {
        constexpr std::uint64_t range = 1ULL << 32;
        if (count == 0) {
            throw std::invalid_argument("cannot draw an index from an empty range");
        }
        if (count > range) {
            return std::uniform_int_distribution<std::size_t>(0, count - 1)(engine_);
        }
        const auto threshold = range % count;
        for (;;) {
            const std::uint64_t product = static_cast<std::uint64_t>(engine_()) * count;
            if (static_cast<std::uint32_t>(product) >= threshold) {
                return static_cast<std::size_t>(product >> 32);
            }
        }
    }

    float unit_float() {
        const float value = static_cast<float>(engine_()) * 0x1p-32F;
        return value < 1.0F ? value : std::nextafter(1.0F, 0.0F);
    }

    double unit() {
        const double low = static_cast<double>(engine_()) * 0x1p-32;
        const double value = (static_cast<double>(engine_()) + low) * 0x1p-32;
        return value < 1.0 ? value : std::nextafter(1.0, 0.0);
    }

    /// Two independent standard normal samples per accepted point in the unit disc.
    double normal() {
        if (spare_) {
            const double value = *spare_;
            spare_.reset();
            return value;
        }
        for (;;) {
            const double x = 2.0 * unit() - 1.0;
            const double y = 2.0 * unit() - 1.0;
            const double r2 = x * x + y * y;
            if (r2 > 0.0 && r2 <= 1.0) {
                const double scale = std::sqrt(-2.0 * std::log(r2) / r2);
                spare_ = x * scale;
                return y * scale;
            }
        }
    }

  private:
    std::mt19937 engine_;
    std::optional<double> spare_;
};

} // namespace starbench::test
