// SPDX-License-Identifier: GPL-3.0-or-later

// The host side of the GPU implementation of the midtone transfer: the parameters of
// midtone_transfer.comp, computed in double precision and in integers. What they mean and why the
// kernel is arranged as it is are explained at the top of midtone_transfer.comp.

#include "processes/midtone_transfer.h"

#include "gpu/tiled_kernel.h"
#include "kernels/midtone_transfer.comp.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

/// The kernel's own parameters, member for member as in midtone_transfer.comp.
struct KernelParameters {
    std::uint32_t form = 0;
    std::int32_t black_key = 0;
    std::int32_t white_key = 0;
    std::int32_t shift_base = 0;
    std::uint32_t black_low = 0;
    std::uint32_t black_high = 0;
    std::uint32_t white_low = 0;
    std::uint32_t white_high = 0;
    float a = 0.0F;
    float b = 0.0F;
};

/// The kernel's order_key: an integer in the order of the float values, with -0 equal to +0.
std::int32_t order_key(float value) {
    const auto bits = std::bit_cast<std::uint32_t>(value);
    const auto magnitude = static_cast<std::int32_t>(bits & 0x7FFFFFFFU);
    return (bits & 0x80000000U) != 0 ? -magnitude : magnitude;
}

/// The largest float <= value, for 0 <= value <= the largest float.
float float_at_or_below(double value) {
    auto result = static_cast<float>(value);
    if (static_cast<double>(result) > value) {
        result = std::nextafter(result, -std::numeric_limits<float>::infinity());
    }
    return result;
}

/// The smallest float >= value, for 0 <= value <= the largest float.
float float_at_or_above(double value) {
    auto result = static_cast<float>(value);
    if (static_cast<double>(result) < value) {
        result = std::nextafter(result, std::numeric_limits<float>::infinity());
    }
    return result;
}

/// The midtones the kernel's error bound covers (see "Range of the midtone" in
/// midtone_transfer.comp). midtone_stretch offers 0.0001 to 0.9999. The processes that choose
/// the midtone from the image go below the smallest only for images whose background is a billionth
/// of white or less.
constexpr double smallest_kernel_midtone = 1e-9;
constexpr double largest_kernel_midtone = 0.9999;

bool kernel_covers(const MidtoneTransfer& transfer) {
    return transfer.midtone() >= smallest_kernel_midtone &&
           transfer.midtone() <= largest_kernel_midtone;
}

KernelParameters kernel_parameters(const MidtoneTransfer& transfer) {
    const double black = transfer.black();
    const double white = transfer.white();
    const double midtone = transfer.midtone();
    if (!(black >= 0.0 && black < white && white <= 1.0 && kernel_covers(transfer))) {
        throw std::logic_error("midtone transfer on the GPU: the settings are outside the range "
                               "the kernel is made for");
    }
    KernelParameters parameters;
    parameters.black_key = order_key(float_at_or_below(black));
    parameters.white_key = order_key(float_at_or_above(white));

    // 2^(E - 1) <= white < 2^E. The fixed-point unit is 2^(E - 64); a float with biased exponent
    // e and integer significand s has the value s * 2^(e - 150), which is
    // s * 2^(e - 150 - (E - 64)) units.
    int exponent = 0;
    (void)std::frexp(white, &exponent);
    parameters.shift_base = -86 - exponent;
    const int unit_shift = 64 - exponent;
    // white is below 2^E, so white / unit is below 2^64; it is an integer because white has 53
    // significant bits. Scaling by a power of two is exact.
    const auto white_units = static_cast<std::uint64_t>(std::ldexp(white, unit_shift));
    const auto black_units = static_cast<std::uint64_t>(std::floor(std::ldexp(black, unit_shift)));
    parameters.black_low = static_cast<std::uint32_t>(black_units);
    parameters.black_high = static_cast<std::uint32_t>(black_units >> 32U);
    parameters.white_low = static_cast<std::uint32_t>(white_units);
    parameters.white_high = static_cast<std::uint32_t>(white_units >> 32U);

    if (midtone == 0.5 && black == 0.0 && white == 1.0) {
        // The identity: the kernel keeps the bits of the samples between 0 and 1.
        parameters.form = 2;
    } else if (midtone == 0.5) {
        // f(x) = x = p / (w - b): the kernel multiplies by the reciprocal of the range in units.
        parameters.form = 1;
        parameters.a = static_cast<float>(1.0 / static_cast<double>(white_units - black_units));
    } else {
        parameters.a = static_cast<float>(1.0 - midtone);
        parameters.b = static_cast<float>(midtone);
    }
    return parameters;
}

} // namespace

Image apply_transfers_on_gpu(const Image& input, std::span<const MidtoneTransfer> transfers,
                             const ExecutionContext& context) {
    // A midtone outside the range of the kernel's error bound: the reference computes the image,
    // so that the tolerance holds for every image and every setting.
    if (!std::all_of(transfers.begin(), transfers.end(), kernel_covers)) {
        context.report_processor();
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        apply_transfers(input, transfers, output, context);
        return output;
    }
    const auto step = midtone_operation(transfers);
    return run_tile_kernel(input, step.kernel, step.parameters, context);
}

TileOperation midtone_operation(std::span<const MidtoneTransfer> transfers) {
    // One block for all channels when they share the transfer, so that each tile needs one run.
    std::vector<std::vector<std::byte>> blocks;
    bool shared = true;
    for (const MidtoneTransfer& transfer : transfers) {
        shared = shared && transfer == transfers.front();
    }
    for (const MidtoneTransfer& transfer : transfers) {
        blocks.push_back(tile_parameters(kernel_parameters(transfer)));
        if (shared) {
            break;
        }
    }
    const TileKernel kernel{
        .name = "midtone_transfer", .source = kernels::midtone_transfer, .margin = 0};
    return {kernel, std::move(blocks)};
}

} // namespace starbench::detail
