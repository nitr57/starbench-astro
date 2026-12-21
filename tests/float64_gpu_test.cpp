// SPDX-License-Identifier: GPL-3.0-or-later

// The 64-bit floating-point arithmetic of the tile kernel prelude in each of its ways
// (engine/src/gpu/float64_way.h): the emulation in 32-bit integers (gpu/float64.glsl) on every
// device, and the native way (gpu/float64_native.glsl), with and without division, on every device
// that offers what it needs, against the CPU's double arithmetic: every operation must give the
// same bits as the CPU (any NaN for NaN). The operands are special values (zeros, subnormal
// numbers, the ends of the exponent range, infinities, NaN) in every pair, sums and products that
// fall exactly halfway between two doubles, operands of nearly equal size whose difference
// cancels, results at the edges of overflow and underflow, values halfway between two floats for
// the conversion to float, and random operands of random bits and of nearby exponents; the sum of
// two floats (f64_add_floats) on special floats and every difference of their exponents; the
// division by three (f64_div_by_three) from guesses near the quotient and far from it, also
// around powers of two. The tests run on every usable device with validation (see
// test_support.h).

#include "test_support.h"

#include "gpu/float64_way.h"
#include "gpu/gpu_common.h"
#include "gpu/tiled_kernel.h"

#include <starbench/gpu.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <random>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using starbench::GpuBuffer;
using starbench::GpuDevice;
using starbench::GpuKernel;
using starbench::test::on_each_device;

namespace {

constexpr std::string_view operations_source = R"(#version 450
layout(local_size_x = 64) in;
layout(std430, set = 0, binding = 0) readonly buffer Operands { uint operands[]; };
layout(std430, set = 0, binding = 1) writeonly buffer Results { uint results[]; };
layout(push_constant) uniform Parameters { uint operation; uint count; } p;

void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= p.count) {
        return;
    }
    uvec2 a = uvec2(operands[4u * i], operands[4u * i + 1u]);
    uvec2 b = uvec2(operands[4u * i + 2u], operands[4u * i + 3u]);
    uvec2 r = uvec2(0u);
    switch (p.operation) {
    case 0u: r = f64_add(a, b); break;
    case 1u: r = f64_sub(a, b); break;
    case 2u: r = f64_mul(a, b); break;
#if F64_DIVISION
    case 3u: r = f64_div(a, b); break;
#endif
    case 4u:
        r.x = (f64_less(a, b) ? 1u : 0u) | (f64_less_equal(a, b) ? 2u : 0u) |
              (f64_equal(a, b) ? 4u : 0u) | (f64_is_nan(a) ? 8u : 0u) |
              (f64_is_finite(a) ? 16u : 0u);
        break;
    case 5u: r = f64_min(a, b); break;
    case 6u: r = f64_max(a, b); break;
    case 7u: r = uvec2(f64_to_float(a), 0u); break;
    case 8u: r = f64_from_float(a.x); break;
    case 9u: r = f64_abs(a); break;
    case 10u: r = f64_negate(a); break;
    case 11u: r = f64_add_floats(a.x, b.x); break;
#if F64_DIVISION
    case 12u: r = f64_div_by_three(a, f64_mul(a, f64_third)); break;
    case 13u: r = f64_div_by_three(a, b); break;
#endif
    }
    results[2u * i] = r.x;
    results[2u * i + 1u] = r.y;
}
)";

enum class Operation : std::uint32_t {
    add,
    subtract,
    multiply,
    divide,
    compare,
    minimum,
    maximum,
    to_float,
    from_float,
    absolute,
    negate,
    add_floats,
    third,
    third_from_guess
};

struct Parameters {
    std::uint32_t operation;
    std::uint32_t count;
};

struct Pair {
    double a;
    double b;
};

std::uint64_t bits_of(double value) { return std::bit_cast<std::uint64_t>(value); }

double from_bits(std::uint64_t bits) { return std::bit_cast<double>(bits); }

/// The float whose bits are the low word of a double's bits.
float float_in_low_word(double value) {
    return std::bit_cast<float>(static_cast<std::uint32_t>(bits_of(value) & 0xFFFFFFFFU));
}

/// The CPU's result of an operation, as 64 bits (the float's bits in the low word for to_float).
std::uint64_t expected(Operation operation, const Pair& pair) {
    const double a = pair.a;
    const double b = pair.b;
    switch (operation) {
    case Operation::add:
        return bits_of(a + b);
    case Operation::subtract:
        return bits_of(a - b);
    case Operation::multiply:
        return bits_of(a * b);
    case Operation::divide:
        return bits_of(a / b);
    case Operation::compare:
        return (a < b ? 1U : 0U) | (a <= b ? 2U : 0U) | (a == b ? 4U : 0U) |
               (std::isnan(a) ? 8U : 0U) | (std::isfinite(a) ? 16U : 0U);
    case Operation::minimum:
        return bits_of(std::min(a, b));
    case Operation::maximum:
        return bits_of(std::max(a, b));
    case Operation::to_float:
        return std::bit_cast<std::uint32_t>(static_cast<float>(a));
    case Operation::from_float:
        return bits_of(static_cast<double>(float_in_low_word(a)));
    case Operation::absolute:
        return bits_of(std::abs(a));
    case Operation::negate:
        return bits_of(-a);
    case Operation::add_floats:
        return bits_of(static_cast<double>(float_in_low_word(a)) +
                       static_cast<double>(float_in_low_word(b)));
    case Operation::third:
    case Operation::third_from_guess:
        return bits_of(a / 3.0);
    }
    return 0;
}

/// Whether a result of the operation is NaN (any NaN matches any NaN).
bool is_nan_result(Operation operation, std::uint64_t bits) {
    if (operation == Operation::compare) {
        return false;
    }
    if (operation == Operation::to_float) {
        return std::isnan(std::bit_cast<float>(static_cast<std::uint32_t>(bits)));
    }
    return std::isnan(from_bits(bits));
}

std::string hex(std::uint64_t bits) {
    std::ostringstream text;
    text << std::hex << bits;
    return text.str();
}

/// Runs the operation on the device for every pair and checks each result against the CPU.
/// Returns the number of results that differ.
std::size_t check_operation(GpuDevice& device, const GpuKernel& kernel, Operation operation,
                            const std::vector<Pair>& pairs) {
    constexpr std::size_t batch = std::size_t{1} << 18U;
    std::size_t failures = 0;
    for (std::size_t begin = 0; begin < pairs.size(); begin += batch) {
        const std::size_t count = std::min(batch, pairs.size() - begin);
        std::vector<float> words(4 * count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint64_t a = bits_of(pairs[begin + i].a);
            const std::uint64_t b = bits_of(pairs[begin + i].b);
            for (std::size_t k = 0; k < 4; ++k) {
                const std::uint64_t value = k < 2 ? a : b;
                words[4 * i + k] =
                    std::bit_cast<float>(static_cast<std::uint32_t>(value >> (32U * (k % 2))));
            }
        }
        GpuBuffer operands = device.create_buffer(words.size());
        GpuBuffer results = device.create_buffer(2 * count);
        operands.write(0, words);
        const Parameters parameters{static_cast<std::uint32_t>(operation),
                                    static_cast<std::uint32_t>(count)};
        kernel.run({&operands, &results}, starbench::gpu_parameter_bytes(parameters),
                   {starbench::gpu_group_count(count, 64), 1, 1});
        std::vector<float> out(2 * count);
        results.read(0, out);
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint64_t got =
                std::uint64_t{std::bit_cast<std::uint32_t>(out[2 * i])} |
                (std::uint64_t{std::bit_cast<std::uint32_t>(out[2 * i + 1])} << 32U);
            const std::uint64_t want = expected(operation, pairs[begin + i]);
            const bool same =
                is_nan_result(operation, want) ? is_nan_result(operation, got) : got == want;
            if (!same) {
                if (failures < 10) {
                    UNSCOPED_INFO("operation " << static_cast<int>(operation)
                                               << ": a = " << hex(bits_of(pairs[begin + i].a))
                                               << ", b = " << hex(bits_of(pairs[begin + i].b))
                                               << ": got " << hex(got) << ", expected "
                                               << hex(want));
                }
                ++failures;
            }
        }
    }
    return failures;
}

/// Special doubles: zeros, subnormal numbers, the ends of the exponent range, infinities, NaN,
/// and values around 1, the float range and its subnormal numbers.
std::vector<double> special_values() {
    constexpr double infinity = std::numeric_limits<double>::infinity();
    const double smallest = std::numeric_limits<double>::denorm_min();
    const double tiniest_normal = std::numeric_limits<double>::min();
    const double largest = std::numeric_limits<double>::max();
    const auto float_max = static_cast<double>(std::numeric_limits<float>::max());
    std::vector<double> values{0.0,
                               smallest,
                               2.0 * smallest,
                               3.0 * smallest,
                               std::nextafter(tiniest_normal, 0.0),
                               tiniest_normal,
                               std::nextafter(tiniest_normal, 1.0),
                               0x1p-1000,
                               1.0,
                               std::nextafter(1.0, 0.0),
                               std::nextafter(1.0, 2.0),
                               1.5,
                               2.0,
                               3.0,
                               1.0 / 3.0,
                               0.1,
                               0x1p-53,
                               0x1p-52,
                               0x1.8p-53,
                               0x1p1000,
                               std::nextafter(largest, 0.0),
                               largest,
                               infinity,
                               std::numeric_limits<double>::quiet_NaN(),
                               from_bits(0x7FF0000000000001ULL),
                               float_max,
                               std::nextafter(float_max, infinity),
                               0x1.ffffffp127,
                               std::nextafter(0x1.ffffffp127, 0.0),
                               0x1p128,
                               static_cast<double>(std::numeric_limits<float>::min()),
                               0x1p-149,
                               0x1p-150,
                               std::nextafter(0x1p-150, 1.0),
                               0x1.8p-149,
                               0x1p-151,
                               0.2126,
                               0.7152,
                               0.0722};
    const std::size_t positive = values.size();
    for (std::size_t i = 0; i < positive; ++i) {
        values.push_back(-values[i]);
    }
    return values;
}

/// Every pair of special values.
std::vector<Pair> special_pairs() {
    const std::vector<double> values = special_values();
    std::vector<Pair> pairs;
    for (const double a : values) {
        for (const double b : values) {
            pairs.push_back({a, b});
        }
    }
    return pairs;
}

/// A double of the given exponent with a random significand and sign.
double random_double(std::mt19937_64& generator, int exponent) {
    const std::uint64_t fraction = generator() & ((std::uint64_t{1} << 52U) - 1U);
    const double significand = 1.0 + std::ldexp(static_cast<double>(fraction), -52);
    const double value = std::ldexp(significand, exponent);
    return (generator() & 1U) != 0 ? -value : value;
}

/// Random operands: random bits, nearby exponents (alignment and cancellation), exact ties,
/// results near overflow and in the subnormal range.
std::vector<Pair> random_pairs(unsigned seed, std::size_t count) {
    std::mt19937_64 generator(seed);
    std::uniform_int_distribution<int> any_exponent(-1074, 1023);
    std::uniform_int_distribution<int> small_exponent(-60, 60);
    std::uniform_int_distribution<int> nearby(-3, 3);
    std::uniform_int_distribution<int> kind(0, 7);
    std::vector<Pair> pairs;
    pairs.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        switch (kind(generator)) {
        case 0:
            pairs.push_back({from_bits(generator()), from_bits(generator())});
            break;
        case 1: {
            const int exponent = small_exponent(generator);
            pairs.push_back({random_double(generator, exponent),
                             random_double(generator, exponent + nearby(generator))});
            break;
        }
        case 2: {
            // a + b exactly halfway between two doubles: b is half a unit of a.
            const double a = std::abs(random_double(generator, small_exponent(generator)));
            int exponent = 0;
            (void)std::frexp(a, &exponent);
            const double half_unit = std::ldexp(1.0, exponent - 54);
            pairs.push_back({a, (generator() & 1U) != 0 ? half_unit : -half_unit});
            break;
        }
        case 3: {
            // Nearly equal: the difference cancels most bits.
            const double a = random_double(generator, small_exponent(generator));
            double b = a;
            for (int k = static_cast<int>(generator() % 4); k > 0; --k) {
                b = std::nextafter(b, (generator() & 1U) != 0 ? 1e300 : -1e300);
            }
            pairs.push_back({a, -b});
            break;
        }
        case 4: {
            // Products and quotients near overflow or deep in the subnormal range.
            const int exponent = any_exponent(generator);
            const int other = (generator() & 1U) != 0 ? 1023 - exponent + nearby(generator)
                                                      : -1074 - exponent + nearby(generator) + 30;
            pairs.push_back({random_double(generator, exponent),
                             random_double(generator, std::clamp(other, -1074, 1023))});
            break;
        }
        case 5:
            pairs.push_back({random_double(generator, any_exponent(generator)),
                             random_double(generator, any_exponent(generator))});
            break;
        case 6: {
            // Subnormal operands.
            const auto a = from_bits(generator() & 0x800FFFFFFFFFFFFFULL);
            const auto b = from_bits(generator() & 0x800FFFFFFFFFFFFFULL);
            pairs.push_back({a, (generator() & 1U) != 0 ? b : random_double(generator, 0)});
            break;
        }
        default:
            // Small whole numbers, whose sums, products and some quotients are exact.
            pairs.push_back({static_cast<double>(static_cast<int>(generator() % 64) - 32),
                             static_cast<double>(static_cast<int>(generator() % 64) - 32)});
            break;
        }
    }
    return pairs;
}

/// Doubles for the conversion to float: halfway between neighbouring floats and next to it, at
/// every float exponent including the subnormal range and the edge of overflow, and random ones.
std::vector<Pair> conversion_pairs(unsigned seed, std::size_t count) {
    std::mt19937_64 generator(seed);
    std::uniform_int_distribution<int> exponent(-160, 130);
    std::vector<Pair> pairs;
    for (std::size_t i = 0; i < count; ++i) {
        const auto f = std::bit_cast<float>(static_cast<std::uint32_t>(generator() & 0x7FFFFFFFU));
        if (!std::isfinite(f)) {
            continue;
        }
        const float next = std::nextafter(f, std::numeric_limits<float>::infinity());
        const double middle = std::isfinite(next)
                                  ? (static_cast<double>(f) + static_cast<double>(next)) / 2.0
                                  : 0x1.ffffffp127;
        const double sign = (generator() & 1U) != 0 ? -1.0 : 1.0;
        for (const double value :
             {middle, std::nextafter(middle, 0.0), std::nextafter(middle, 1e300),
              std::ldexp(1.0 + std::ldexp(static_cast<double>(generator() >> 12U), -52),
                         exponent(generator))}) {
            pairs.push_back({sign * value, 0.0});
        }
    }
    return pairs;
}

/// Float bit patterns, carried in the low word of a.
std::vector<Pair> float_pairs(unsigned seed, std::size_t count) {
    std::mt19937_64 generator(seed);
    std::vector<Pair> pairs;
    for (const std::uint32_t bits :
         {0U, 0x80000000U, 1U, 0x80000001U, 0x007FFFFFU, 0x00400000U, 0x00800000U, 0x7F7FFFFFU,
          0x7F800000U, 0xFF800000U, 0x7FC00000U, 0x7F800001U, 0xFFFFFFFFU, 0x3F800000U}) {
        pairs.push_back({from_bits(bits), 0.0});
    }
    for (std::size_t i = 0; i < count; ++i) {
        pairs.push_back({from_bits(generator() & 0xFFFFFFFFU), 0.0});
    }
    return pairs;
}

/// A float with the given exponent field (1 to 254), a random significand and sign.
std::uint32_t random_float_bits(std::mt19937_64& generator, std::uint32_t exponent) {
    return (static_cast<std::uint32_t>(generator()) & 0x807FFFFFU) | (exponent << 23U);
}

/// Pairs of floats, carried in the low words of a and b, for f64_add_floats: every pair of
/// special floats, and random floats with every difference of exponents from 0 to 40 (the fast
/// way covers differences up to 29), among them sums that cancel and exponents at both ends of
/// the normal range, and pairs of random bits.
std::vector<Pair> float_sum_pairs(unsigned seed, std::size_t per_difference) {
    std::mt19937_64 generator(seed);
    const std::vector<std::uint32_t> special{
        0U,          0x80000000U, 1U,          0x80000001U, 0x007FFFFFU, 0x807FFFFFU,
        0x00800000U, 0x80800000U, 0x00800001U, 0x7F7FFFFFU, 0xFF7FFFFFU, 0x7F000000U,
        0x7F800000U, 0xFF800000U, 0x7FC00000U, 0x7F800001U, 0xFFFFFFFFU, 0x3F800000U,
        0xBF800000U, 0x3F800001U, 0xBF7FFFFFU, 0x33800000U, 0x0D800000U, 0x0D000000U};
    std::vector<Pair> pairs;
    for (const std::uint32_t a : special) {
        for (const std::uint32_t b : special) {
            pairs.push_back({from_bits(a), from_bits(b)});
        }
    }
    std::uniform_int_distribution<std::uint32_t> exponent(1, 254);
    for (std::uint32_t difference = 0; difference <= 40; ++difference) {
        for (std::size_t i = 0; i < per_difference; ++i) {
            std::uint32_t larger = exponent(generator);
            if (i % 8 == 0) {
                larger = i % 16 == 0 ? 254U : std::min(254U, difference + 1U);
            }
            if (larger <= difference) {
                larger = difference + 1;
            }
            const std::uint32_t a = random_float_bits(generator, larger);
            std::uint32_t b = random_float_bits(generator, larger - difference);
            if (difference == 0 && i % 4 == 1) {
                // The same magnitude or a neighbour of it, with the opposite sign: the sum
                // cancels to 0 or to a few units.
                b = ((a ^ 0x80000000U) + static_cast<std::uint32_t>(generator() % 3));
            }
            pairs.push_back({from_bits(a), from_bits(b)});
            pairs.push_back({from_bits(b), from_bits(a)});
        }
    }
    for (std::size_t i = 0; i < 25 * per_difference; ++i) {
        pairs.push_back(
            {from_bits(generator() & 0xFFFFFFFFU), from_bits(generator() & 0xFFFFFFFFU)});
    }
    return pairs;
}

/// Dividends for the division by three, each with a guess of its quotient in b: the special
/// values, random ones, and dividends whose quotients lie at and next to powers of two (3 2^e and
/// its neighbours) and halfway between doubles; the guesses are the quotient, moved by up to three
/// and by 2^20 units in the last place, of the other sign, or random bits.
std::vector<Pair> third_pairs(unsigned seed, std::size_t count) {
    std::mt19937_64 generator(seed);
    std::vector<double> dividends = special_values();
    std::uniform_int_distribution<int> exponent(-1070, 1020);
    for (std::size_t i = 0; i < count; ++i) {
        const int e = exponent(generator);
        double power = std::ldexp(3.0, e);
        for (int k = static_cast<int>(generator() % 4); k > 0; --k) {
            power = std::nextafter(power, (generator() & 1U) != 0 ? 0.0 : 1e308);
        }
        dividends.push_back(power);
        dividends.push_back(random_double(generator, e));
        dividends.push_back(from_bits(generator()));
        // The double nearest to 3 times a midpoint between two doubles: its quotient lies close
        // to that midpoint, on either side.
        dividends.push_back(3.0 *
                            (1.0 + std::ldexp(static_cast<double>(generator() >> 12U) + 0.5, -52)));
    }
    std::vector<Pair> pairs;
    for (const double a : dividends) {
        const std::uint64_t quotient = bits_of(a / 3.0);
        for (const std::int64_t offset : {0, 1, -1, 2, -2, 3, -3, 1 << 20, -(1 << 20)}) {
            pairs.push_back({a, from_bits(quotient + static_cast<std::uint64_t>(offset))});
        }
        pairs.push_back({a, -from_bits(quotient)});
        pairs.push_back({a, from_bits(generator())});
    }
    return pairs;
}

using starbench::detail::Float64Way;

/// Runs the body on every device with the operations kernel in each way of the prelude the device
/// offers the features of (GpuDeviceInfo): the emulation always, the native way with division
/// with float controls and the fused multiply-add, and without division with float controls.
/// The self-test of the device does not decide here; its verdict is checked by the test of
/// float64_way below. division tells the body whether the kernel has the divisions.
void on_each_prelude(
    const std::function<void(GpuDevice& device, const GpuKernel& kernel, bool division)>& body) {
    on_each_device([&](GpuDevice& device) {
        const starbench::GpuDeviceInfo& info = device.info();
        std::vector<Float64Way> ways{Float64Way::emulation};
        if (info.float64 && info.float64_float_controls) {
            if (info.float64_fma) {
                ways.push_back(Float64Way::native);
            }
            ways.push_back(Float64Way::native_without_division);
        }
        for (const Float64Way way : ways) {
            INFO("the prelude's way: " << starbench::detail::float64_way_name(way));
            const GpuKernel kernel = starbench::detail::create_kernel(
                device, "float64_operations",
                starbench::detail::tile_kernel_source(operations_source, way),
                starbench::detail::KernelCompilation{.exact_float_controls =
                                                         way != Float64Way::emulation});
            body(device, kernel, way != Float64Way::native_without_division);
        }
    });
}

} // namespace

TEST_CASE("64-bit arithmetic agrees with the CPU on special values", "[gpu][float64]") {
    on_each_prelude([](GpuDevice& device, const GpuKernel& kernel, bool division) {
        const std::vector<Pair> pairs = special_pairs();
        for (const Operation operation :
             {Operation::add, Operation::subtract, Operation::multiply, Operation::divide,
              Operation::compare, Operation::minimum, Operation::maximum, Operation::to_float,
              Operation::absolute, Operation::negate}) {
            if (operation == Operation::divide && !division) {
                continue;
            }
            CAPTURE(static_cast<int>(operation));
            CHECK(check_operation(device, kernel, operation, pairs) == 0);
        }
    });
}

TEST_CASE("64-bit arithmetic agrees with the CPU on random operands", "[gpu][float64]") {
    on_each_prelude([](GpuDevice& device, const GpuKernel& kernel, bool division) {
        const std::vector<Pair> pairs = random_pairs(7, 200000);
        for (const Operation operation :
             {Operation::add, Operation::subtract, Operation::multiply, Operation::divide,
              Operation::compare, Operation::minimum, Operation::maximum}) {
            if (operation == Operation::divide && !division) {
                continue;
            }
            CAPTURE(static_cast<int>(operation));
            CHECK(check_operation(device, kernel, operation, pairs) == 0);
        }
    });
}

TEST_CASE("64-bit conversions between floats and doubles agree with the CPU", "[gpu][float64]") {
    on_each_prelude([](GpuDevice& device, const GpuKernel& kernel, bool /*division*/) {
        CHECK(check_operation(device, kernel, Operation::to_float, conversion_pairs(11, 100000)) ==
              0);
        CHECK(check_operation(device, kernel, Operation::to_float, random_pairs(12, 100000)) == 0);
        CHECK(check_operation(device, kernel, Operation::from_float, float_pairs(13, 200000)) == 0);
    });
}

TEST_CASE("the 64-bit sum of two floats agrees with the CPU", "[gpu][float64]") {
    on_each_prelude([](GpuDevice& device, const GpuKernel& kernel, bool /*division*/) {
        CHECK(check_operation(device, kernel, Operation::add_floats, float_sum_pairs(17, 4000)) ==
              0);
    });
}

TEST_CASE("the 64-bit division by three from a guess agrees with the CPU", "[gpu][float64]") {
    on_each_prelude([](GpuDevice& device, const GpuKernel& kernel, bool division) {
        if (!division) {
            return;
        }
        const std::vector<Pair> pairs = third_pairs(19, 20000);
        // The guess of masked_stretch.comp, the product with the double nearest to 1/3, and
        // guesses near the quotient and far from it.
        CHECK(check_operation(device, kernel, Operation::third, pairs) == 0);
        CHECK(check_operation(device, kernel, Operation::third_from_guess, pairs) == 0);
    });
}

TEST_CASE("the self-test of the native way passes on a device that offers what it needs, and "
          "the software device and a forced device take the emulation",
          "[gpu][float64]") {
    using starbench::detail::float64_way;
    using starbench::detail::Float64Arithmetic;
    on_each_device([](GpuDevice& device) {
        const starbench::GpuDeviceInfo& info = device.info();
        CAPTURE(info.float64, info.float64_float_controls, info.float64_fma);
        const Float64Way with = float64_way(device, Float64Arithmetic::with_division);
        const Float64Way without = float64_way(device, Float64Arithmetic::without_division);
        CHECK(float64_way(device, Float64Arithmetic::none) == Float64Way::emulation);
        const bool native = info.float64 && info.float64_float_controls;
        CHECK(without == (native ? Float64Way::native_without_division : Float64Way::emulation));
        CHECK(with == (native && info.float64_fma ? Float64Way::native : Float64Way::emulation));
        if (info.kind == starbench::GpuDeviceKind::software) {
            // The software device offers neither the float controls nor the fused multiply-add
            // that the native way needs.
            CHECK(with == Float64Way::emulation);
            CHECK(without == Float64Way::emulation);
        }
        starbench::detail::force_float64_emulation(device, true);
        CHECK(float64_way(device, Float64Arithmetic::with_division) == Float64Way::emulation);
        CHECK(float64_way(device, Float64Arithmetic::without_division) == Float64Way::emulation);
        starbench::detail::force_float64_emulation(device, false);
        CHECK(float64_way(device, Float64Arithmetic::with_division) == with);
    });
}

TEST_CASE("the self-test of the native way finds a single wrong bit", "[float64]") {
    // The CPU's results of the self-test, as gpu/float64_check.comp writes them, from
    // float64_check_differences' own reference: none differ; each changed word is found.
    using starbench::detail::float64_check_differences;
    using starbench::detail::float64_check_operands;
    using starbench::detail::float64_check_result_words;
    const std::vector<std::uint64_t> operands = float64_check_operands();
    REQUIRE(operands.size() == 2 * starbench::detail::float64_check_classes *
                                   starbench::detail::float64_check_pairs_per_class);
    const std::size_t pairs = operands.size() / 2;
    std::vector<std::uint32_t> results(float64_check_result_words * pairs);
    const auto put = [&results](std::size_t at, double value) {
        const auto bits = std::bit_cast<std::uint64_t>(value);
        results[at] = static_cast<std::uint32_t>(bits);
        results[at + 1] = static_cast<std::uint32_t>(bits >> 32U);
    };
    const auto low_float = [](std::uint64_t bits) {
        return static_cast<double>(std::bit_cast<float>(static_cast<std::uint32_t>(bits)));
    };
    for (std::size_t i = 0; i < pairs; ++i) {
        const double a = std::bit_cast<double>(operands[2 * i]);
        const double b = std::bit_cast<double>(operands[2 * i + 1]);
        const std::size_t at = float64_check_result_words * i;
        const double larger = std::max(a, b);
        put(at, a + b);
        put(at + 2, a - b);
        put(at + 4, a * b);
        put(at + 6, std::min(a, b));
        put(at + 8, larger);
        put(at + 10, std::min(larger, 1.0));
        results[at + 12] = (a < b ? 1U : 0U) | (a <= b ? 2U : 0U) | (a == b ? 4U : 0U) |
                           (std::isnan(a) ? 8U : 0U) | (std::isfinite(a) ? 16U : 0U);
        results[at + 13] = std::bit_cast<std::uint32_t>(static_cast<float>(a));
        put(at + 14, low_float(operands[2 * i + 1]));
        put(at + 16, static_cast<double>(static_cast<float>(a)));
        put(at + 18, a * b + a);
        put(at + 20, low_float(operands[2 * i]) + low_float(operands[2 * i + 1]));
        put(at + 22, a / b);
        put(at + 24, a / 3.0);
    }
    CHECK(float64_check_differences(operands, results, true) == 0);
    // A changed bit in any result of a pair of the values of images (class 2), whose results are
    // finite and none NaN, is one difference; the quotients count only with division.
    std::size_t pair = 2 * starbench::detail::float64_check_pairs_per_class;
    while (operands[2 * pair] == 0 || operands[2 * pair + 1] == 0) {
        ++pair;
    }
    for (std::size_t word = 0; word < float64_check_result_words; ++word) {
        CAPTURE(word);
        std::vector<std::uint32_t> changed = results;
        changed[float64_check_result_words * pair + word] ^= word == 12 ? 4U : 1U;
        const bool quotient = word >= 22;
        CHECK(float64_check_differences(operands, changed, true) == 1);
        CHECK(float64_check_differences(operands, changed, false) == (quotient ? 0U : 1U));
    }
    // Results missing are all different.
    CHECK(float64_check_differences(operands, std::span(results).first(results.size() - 1), true) >
          0);
}
