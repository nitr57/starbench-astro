// SPDX-License-Identifier: GPL-3.0-or-later

#include "gpu/float64_way.h"

#include "gpu/gpu_common.h"
#include "gpu/tiled_kernel.h"

#include "kernels/float64_check.comp.h"

#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <mutex>
#include <optional>
#include <string>

namespace starbench::detail {

namespace {

/// The splitmix64 generator (S. Vigna, public domain, https://prng.di.unimi.it/splitmix64.c):
/// a fixed sequence of 64-bit numbers from a fixed seed, the same on every machine.
class Sequence {
  public:
    std::uint64_t next() {
        std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31U);
    }
    /// A number from 0 to n - 1.
    std::uint64_t below(std::uint64_t n) { return next() % n; }
    /// 0 or the sign bit of a double.
    std::uint64_t sign() { return (next() & 1U) << 63U; }

  private:
    std::uint64_t state_ = 0x9E3779B97F4A7C15ULL;
};

/// A double from its sign bit, biased exponent field and fraction (the low 52 bits of fraction).
std::uint64_t make_double(std::uint64_t sign, std::uint64_t exponent, std::uint64_t fraction) {
    return sign | ((exponent & 0x7FFU) << 52U) | (fraction & 0x000FFFFFFFFFFFFFULL);
}

/// A double of the given biased exponent field with a random sign and fraction.
std::uint64_t random_double(Sequence& sequence, std::uint64_t exponent) {
    const std::uint64_t sign = sequence.sign();
    return make_double(sign, exponent, sequence.next());
}

std::uint64_t bits_of(double value) { return std::bit_cast<std::uint64_t>(value); }

/// One pair of the given class (see float64_way.h for the classes).
std::array<std::uint64_t, 2> check_pair(std::size_t kind, Sequence& sequence) {
    // Zeros, the smallest subnormal numbers, the ends of the normal range, infinities, NaN, and
    // values around 1 and 1/3.
    static constexpr std::array<std::uint64_t, 22> special{
        0x0000000000000000ULL, 0x8000000000000000ULL, 0x7FF0000000000000ULL, 0xFFF0000000000000ULL,
        0x7FF8000000000000ULL, 0x0000000000000001ULL, 0x8000000000000001ULL, 0x000FFFFFFFFFFFFFULL,
        0x0010000000000000ULL, 0x8010000000000000ULL, 0x7FEFFFFFFFFFFFFFULL, 0xFFEFFFFFFFFFFFFFULL,
        0x3FF0000000000000ULL, 0xBFF0000000000000ULL, 0x3FF0000000000001ULL, 0x3FEFFFFFFFFFFFFFULL,
        0x4008000000000000ULL, 0x3FD5555555555555ULL, 0x4000000000000000ULL, 0x3FE0000000000000ULL,
        0x0020000000000000ULL, 0x7FE0000000000000ULL};
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    switch (kind) {
    case 0: // random bits
        a = sequence.next();
        b = sequence.next();
        break;
    case 1: { // nearby exponents: alignment and cancellation
        const std::uint64_t exponent = 1023 - 40 + sequence.below(81);
        a = random_double(sequence, exponent);
        b = random_double(sequence, exponent - 60 + sequence.below(121));
        if (sequence.below(8) == 0) {
            b = (b & ~0xFFFFFULL) | (a & 0xFFFFFULL);
        }
        break;
    }
    case 2: { // the values of images: floats from 0 to 1, some scaled to 65535
        auto x = static_cast<float>(sequence.next() >> 40U) / 16777216.0F;
        auto y = static_cast<float>(sequence.next() >> 40U) / 16777216.0F;
        if (sequence.below(4) == 0) {
            x *= 65535.0F;
        }
        if (sequence.below(4) == 0) {
            y *= 65535.0F;
        }
        a = bits_of(static_cast<double>(x));
        b = bits_of(static_cast<double>(y));
        break;
    }
    case 3: { // operands and results near the subnormal range
        const std::uint64_t which = sequence.below(4);
        a = random_double(sequence, sequence.below(60));
        if (which == 0) {
            b = random_double(sequence, sequence.below(60));
        } else if (which == 1) {
            b = random_double(sequence, 1023 - 60 + sequence.below(121));
        } else {
            a = random_double(sequence, 1023 - 520 + sequence.below(40));
            b = random_double(sequence,
                              (which == 2 ? 1023 - 540 : 1023 + 500) + sequence.below(60));
        }
        break;
    }
    case 4: { // operands and results near overflow
        const std::uint64_t which = sequence.below(3);
        a = random_double(sequence, 2046 - sequence.below(60));
        if (which == 0) {
            b = random_double(sequence, 2046 - sequence.below(60));
        } else if (which == 1) {
            b = random_double(sequence, 1023 - 60 + sequence.below(121));
        } else {
            a = random_double(sequence, 1023 + 500 + sequence.below(30));
            const std::uint64_t base = sequence.below(2) == 0 ? 1023 + 495 : 1023 - 525;
            b = random_double(sequence, base + sequence.below(30));
        }
        break;
    }
    case 5: { // special values, alone, with random bits and slightly changed
        const std::uint64_t which = sequence.below(4);
        a = special[sequence.below(special.size())];
        b = special[sequence.below(special.size())];
        if (which == 1) {
            b = sequence.next();
        } else if (which == 2) {
            a = sequence.next();
        } else if (which == 3) {
            a ^= sequence.next() & 3U;
            b ^= sequence.next() & 3U;
        }
        break;
    }
    case 6: { // doubles near the subnormal floats, and subnormal floats in b's low word
        a = random_double(sequence, 1023 - 155 + sequence.below(32));
        auto low = static_cast<std::uint32_t>(sequence.next()) & 0x807FFFFFU;
        if (sequence.below(8) == 0) {
            low = static_cast<std::uint32_t>(sequence.next());
        }
        b = (sequence.next() << 32U) | low;
        break;
    }
    case 7: { // doubles near the largest float
        const std::uint64_t exponent = 1023 + 124 + sequence.below(6);
        const std::uint64_t sign = sequence.sign();
        std::uint64_t fraction = sequence.next();
        if (sequence.below(4) == 0) {
            fraction = (0xFFFFFFULL << 28U) | (sequence.next() & 0xFFFFFFFULL);
        }
        a = make_double(sign, exponent, fraction);
        b = sequence.next();
        break;
    }
    case 8: { // doubles at and next to the midpoints between floats
        const std::uint64_t exponent = sequence.below(4) == 0 ? 1023 - 150 + sequence.below(30)
                                                              : 1023 - 30 + sequence.below(60);
        std::uint64_t tail = 0x10000000ULL;
        if (sequence.below(2) == 0) {
            tail = sequence.below(2) == 0 ? 0x0FFFFFFFULL : 0x10000001ULL;
        }
        const std::uint64_t sign = sequence.sign();
        a = make_double(sign, exponent, (sequence.next() & ~0x1FFFFFFFULL) | tail);
        b = sequence.next();
        break;
    }
    case 9: { // quotients in or near the subnormal range
        const std::uint64_t exponent = 1 + sequence.below(1000);
        const std::uint64_t below = sequence.below(58);
        a = random_double(sequence, exponent);
        b = random_double(sequence, exponent + 1023 + 54 - below);
        break;
    }
    default: { // subnormal operands
        const auto operand = [&sequence](bool large) {
            std::uint64_t exponent = 0;
            if (sequence.below(3) == 0) {
                exponent = 1 + sequence.below(40);
            } else if (large && sequence.below(2) == 0) {
                exponent = 1000 + sequence.below(47);
            }
            const std::uint64_t sign = sequence.sign();
            const std::uint64_t fraction = sequence.next();
            return make_double(sign, exponent, fraction >> sequence.below(52));
        };
        a = operand(false);
        b = operand(true);
        break;
    }
    }
    return {a, b};
}

double double_of(std::uint64_t bits) { return std::bit_cast<double>(bits); }

/// The float in the low word of a double's bits, as a double.
double low_float(std::uint64_t bits) {
    return static_cast<double>(std::bit_cast<float>(static_cast<std::uint32_t>(bits)));
}

bool is_nan64(std::uint64_t bits) { return (bits & 0x7FFFFFFFFFFFFFFFULL) > 0x7FF0000000000000ULL; }

bool is_nan32(std::uint32_t bits) { return (bits & 0x7FFFFFFFU) > 0x7F800000U; }

/// What the self-test found out for a device: whether each way passed.
struct Verdicts {
    std::optional<bool> without_division;
    std::optional<bool> with_division;
};

std::mutex verdicts_mutex;
std::map<std::string, Verdicts>& verdicts() {
    static std::map<std::string, Verdicts> map;
    return map;
}

/// Runs the self-test of the native way with or without division; returns the note for the log
/// if it fails, nothing if it passes.
std::optional<std::string> self_test(GpuDevice& device, bool division) {
    const Float64Way way = division ? Float64Way::native : Float64Way::native_without_division;
    const std::string start = device.info().name + ": the self-test of the 64-bit floating point " +
                              "of its kernels (" + float64_way_name(way) + ")";
    const std::string consequence = std::string("; the exact kernels that ") +
                                    (division ? "divide" : "do not divide") +
                                    " compute in 32-bit integers on this device instead.";
    try {
        const std::vector<std::uint64_t> operands = float64_check_operands();
        const std::size_t pairs = operands.size() / 2;
        std::vector<float> words(4 * pairs);
        for (std::size_t i = 0; i < 2 * pairs; ++i) {
            words[2 * i] = std::bit_cast<float>(static_cast<std::uint32_t>(operands[i]));
            words[2 * i + 1] = std::bit_cast<float>(static_cast<std::uint32_t>(operands[i] >> 32U));
        }
        const GpuKernel kernel =
            create_kernel(device, "float64_check", tile_kernel_source(kernels::float64_check, way),
                          KernelCompilation{.exact_float_controls = true, .keep = false});
        GpuBuffer input = device.create_buffer(words.size());
        GpuBuffer output = device.create_buffer(float64_check_result_words * pairs);
        input.write(0, words);
        const auto count = static_cast<std::uint32_t>(pairs);
        kernel.run({&input, &output}, gpu_parameter_bytes(count),
                   {gpu_group_count(pairs, 64), 1, 1});
        std::vector<float> read(float64_check_result_words * pairs);
        output.read(0, read);
        std::vector<std::uint32_t> results(read.size());
        for (std::size_t i = 0; i < read.size(); ++i) {
            results[i] = std::bit_cast<std::uint32_t>(read[i]);
        }
        const std::size_t differences = float64_check_differences(operands, results, division);
        if (differences == 0) {
            return std::nullopt;
        }
        const std::size_t total = pairs * (division ? 14 : 12);
        return start + " gave " + std::to_string(differences) + " of " + std::to_string(total) +
               " results that differ from the CPU's" + consequence;
    } catch (const GpuMemoryError&) {
        // A device too full for the test says nothing about its arithmetic: no verdict is kept,
        // the process that asked runs on the CPU (Process::apply), and the next one tests again.
        throw;
    } catch (const GpuError& error) {
        return start + " could not run (" + error.what() + ")" + consequence;
    }
}

} // namespace

const char* float64_way_name(Float64Way way) noexcept {
    switch (way) {
    case Float64Way::emulation:
        return "emulation";
    case Float64Way::native_without_division:
        return "native without division";
    case Float64Way::native:
        return "native";
    }
    return "emulation";
}

std::vector<std::uint64_t> float64_check_operands() {
    Sequence sequence;
    std::vector<std::uint64_t> operands;
    operands.reserve(2 * float64_check_classes * float64_check_pairs_per_class);
    for (std::size_t kind = 0; kind < float64_check_classes; ++kind) {
        for (std::size_t i = 0; i < float64_check_pairs_per_class; ++i) {
            const auto [a, b] = check_pair(kind, sequence);
            operands.push_back(a);
            operands.push_back(b);
        }
    }
    return operands;
}

std::size_t float64_check_differences(std::span<const std::uint64_t> operands,
                                      std::span<const std::uint32_t> results, bool division) {
    const std::size_t pairs = operands.size() / 2;
    if (results.size() < float64_check_result_words * pairs) {
        return pairs * float64_check_result_words;
    }
    std::size_t differences = 0;
    const auto compare64 = [&](std::uint64_t expected, std::size_t at) {
        const std::uint64_t got =
            std::uint64_t{results[at]} | (std::uint64_t{results[at + 1]} << 32U);
        if (is_nan64(expected) ? !is_nan64(got) : got != expected) {
            ++differences;
        }
    };
    for (std::size_t i = 0; i < pairs; ++i) {
        const double a = double_of(operands[2 * i]);
        const double b = double_of(operands[2 * i + 1]);
        const std::size_t at = float64_check_result_words * i;
        const double larger = a < b ? b : a;
        const double product = a * b;
        compare64(bits_of(a + b), at);
        compare64(bits_of(a - b), at + 2);
        compare64(bits_of(product), at + 4);
        compare64(bits_of(b < a ? b : a), at + 6);
        compare64(bits_of(larger), at + 8);
        compare64(bits_of(1.0 < larger ? 1.0 : larger), at + 10);
        const std::uint32_t flags = (a < b ? 1U : 0U) | (a <= b ? 2U : 0U) | (a == b ? 4U : 0U) |
                                    (std::isnan(a) ? 8U : 0U) | (std::isfinite(a) ? 16U : 0U);
        differences += results[at + 12] != flags ? 1U : 0U;
        const auto rounded = std::bit_cast<std::uint32_t>(static_cast<float>(a));
        differences +=
            (is_nan32(rounded) ? !is_nan32(results[at + 13]) : results[at + 13] != rounded) ? 1U
                                                                                            : 0U;
        compare64(bits_of(low_float(operands[2 * i + 1])), at + 14);
        compare64(bits_of(static_cast<double>(static_cast<float>(a))), at + 16);
        compare64(bits_of(product + a), at + 18);
        compare64(bits_of(low_float(operands[2 * i]) + low_float(operands[2 * i + 1])), at + 20);
        if (division) {
            compare64(bits_of(a / b), at + 22);
            compare64(bits_of(a / 3.0), at + 24);
        }
    }
    return differences;
}

Float64Way float64_way(GpuDevice& device, Float64Arithmetic arithmetic) {
    if (arithmetic == Float64Arithmetic::none || float64_emulation_forced(device)) {
        return Float64Way::emulation;
    }
    const GpuDeviceInfo& info = device.info();
    const bool division = arithmetic == Float64Arithmetic::with_division;
    if (!info.float64 || !info.float64_float_controls || (division && !info.float64_fma)) {
        return Float64Way::emulation;
    }
    const Float64Way native = division ? Float64Way::native : Float64Way::native_without_division;
    // One self-test at a time, in the whole process; it takes a few milliseconds on a graphics
    // card.
    const std::lock_guard lock(verdicts_mutex);
    Verdicts& known = verdicts()[device_identity(device)];
    std::optional<bool>& verdict = division ? known.with_division : known.without_division;
    if (!verdict) {
        const std::optional<std::string> failure = self_test(device, division);
        verdict = !failure;
        if (failure) {
            note_device(device, *failure);
        }
    }
    return *verdict ? native : Float64Way::emulation;
}

} // namespace starbench::detail
