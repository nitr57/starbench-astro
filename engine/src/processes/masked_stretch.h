// SPDX-License-Identifier: GPL-3.0-or-later

// The arithmetic of masked_stretch, shared by the process (masked_stretch.cpp), its GPU kernels
// (masked_stretch.comp, which repeats it operation for operation, and the fast variant
// masked_stretch_fast.comp) and the tests. The method and
// its sources are described at the top of masked_stretch.cpp. The parts that the published
// descriptions leave open are kept in the small functions here, so that they can be changed
// on their own once measurements decide them: the protection of a pixel (protection), the mix
// of one step (masked_step), the midtone of the steps (step_midtone_for) and the rank of the
// black point (black_point_rank).

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace starbench::detail {

/// What protects a pixel from each step: how its channels give one weight from 0 to 1.
enum class StretchProtection {
    /// The mean of its channels.
    mean,
    /// Its brightest channel.
    brightest,
};

/// Most channels the GPU kernel holds per pixel; images with more run on the CPU.
inline constexpr std::size_t masked_stretch_gpu_channels = 4;

/// The settings of the chain of masked steps, the same for every pixel.
struct MaskedChain {
    /// The black point: samples at or below it become 0 before the steps.
    double black = 0.0;
    /// 1 / (1 - black), which spreads black..1 over 0..1.
    double scale = 1.0;
    /// The midtone m of the transfer function of every step, 0 < m <= 1/2.
    double midtone = 0.5;
    /// m - 1 and 2m - 1, the factors of the transfer function.
    double numerator_factor = -0.5;
    double denominator_factor = 0.0;
    /// The number of steps, at least 1.
    std::size_t steps = 1;
    StretchProtection protection = StretchProtection::mean;

    /// The chain for a black point from 0 to below 1, a midtone above 0 and at most 1/2 and at
    /// least one step.
    [[nodiscard]] static MaskedChain make(double black, double midtone, std::size_t steps,
                                          StretchProtection protection);
};

/// A value spread from black..1 to 0..1: 0 at or below the black point, 1 at or above 1, NaN
/// for NaN, (v - black) * scale between them (at most 1). As MidtoneTransfer normalises.
[[nodiscard]] inline double masked_normalised(const MaskedChain& chain, double value) {
    if (value >= 1.0) {
        return 1.0;
    }
    if (!(value <= chain.black)) {
        const double x = (value - chain.black) * chain.scale;
        return x > 1.0 ? 1.0 : x; // NaN stays NaN
    }
    return 0.0;
}

/// The weight with which the pixel keeps its value in a step: the mean (sum / count, the sum
/// taken in channel order) or the largest of its values that are not NaN. Requires at least one
/// such value. The values lie from 0 to 1, and so does the weight.
[[nodiscard]] double protection(const MaskedChain& chain, std::span<const double> values);

/// One masked step on the values of one pixel, in place: with k the pixel's protection before
/// the step, each value x that is not NaN becomes
///
///     t = ((m - 1) x) / ((2m - 1) x - m),    x' = t + k (x - t),
///
/// the transfer function of the midtone m mixed with the value as it was, by the weight k: a
/// dark pixel takes nearly the whole stretch, a bright one keeps nearly its value. NaN stays.
void masked_step(const MaskedChain& chain, std::span<double> values);

/// All steps of the chain on the values of one pixel, in place.
void masked_steps(const MaskedChain& chain, std::span<double> values);

/// The ways the CPU can compute the steps: every pixel on its own (scalar), or several side by side
/// in the vector registers of the processor (masked_steps_vector.h), two per register in the
/// instructions every processor of the architecture has, four with AVX2, eight with AVX-512F. All
/// give the same bits.
enum class MaskedStepsPath {
    scalar,
    lanes2,
    avx2,
    avx512,
};

/// The paths this build offers on this processor: scalar first, then the others in the order
/// above, the fastest last.
[[nodiscard]] std::vector<MaskedStepsPath> masked_steps_paths();

/// The path of the process's steps on the CPU: the fastest of masked_steps_paths(), or the one set
/// by use_masked_steps_path.
[[nodiscard]] MaskedStepsPath masked_steps_path();

/// For tests: while path is set, the process computes its steps on the CPU along it (one of
/// masked_steps_paths()); nothing returns to the fastest. Not for use while the process runs.
void use_masked_steps_path(std::optional<MaskedStepsPath> path) noexcept;

/// The name of a path, for messages and tests.
[[nodiscard]] std::string_view masked_steps_path_name(MaskedStepsPath path);

/// The pixels begin to end of input through masked_normalised, masked_steps and the rounding to
/// float, written to the same pixels of output (of the input's size): NaN samples keep their bits.
/// The path must be one of masked_steps_paths(); images of more than
/// masked_steps_vector_channels channels take the scalar path whatever it is. For tests,
/// values_after, if not empty, receives the doubles of those pixels after the last step, planar as
/// the samples (NaN for NaN samples); it must hold as many values as the image has samples.
void masked_steps_pixels(const MaskedChain& chain, const Image& input, Image& output,
                         std::size_t begin, std::size_t end, MaskedStepsPath path,
                         std::span<double> values_after = {});

/// The midtone with which chain_steps steps take a pixel of the given values (the background's
/// level in each channel, spread to 0..1, none of them NaN) to a mean of target over its channels,
/// for a mean of the values below target and 0 < target < 1. Found by bisection on the midtone
/// between the smallest midtone (smallest_step_midtone) and 1/2, where the pixel stays as it
/// is; nothing if even the smallest midtone does not reach the target.
[[nodiscard]] std::optional<double> step_midtone_for(std::span<const double> background,
                                                     double target, std::size_t steps,
                                                     StretchProtection protection);

/// The smallest midtone the search tries: a step that brightens a dark pixel almost to white.
inline constexpr double smallest_step_midtone = 1e-12;

/// The rank (0 for the smallest) of the black point among count finite samples when the share
/// given lies below it: floor(share * count), at most count - 1. Requires count >= 1 and
/// 0 <= share <= 1.
[[nodiscard]] std::size_t black_point_rank(double share, std::size_t count);

/// The steps of the chain, with the spreading before them, on the GPU device of the context
/// (which must not be null), for an image of at most masked_stretch_gpu_channels channels, with
/// the kernel masked_stretch.comp. The result is that of masked_steps on the CPU, rounded to
/// float, bit for bit. The last two arguments are for tests and may not change the result:
/// steps_per_pass above 0 sets how many steps each kernel run of a tile computes (0 chooses it
/// from the work of a run); output_word 1 or 2 returns instead of the result the low or the high
/// 32 bits of the doubles after the last step, as the bits of floats (those of a quiet NaN for NaN
/// samples), so that they can be compared with the CPU's before they are rounded to float.
[[nodiscard]] Image masked_steps_on_device(const Image& input, const MaskedChain& chain,
                                           const ExecutionContext& context,
                                           std::size_t steps_per_pass = 0,
                                           std::uint32_t output_word = 0);

/// The tolerance of the fast variant (ProcessDeclaration::fast_gpu), derived in
/// masked_stretch_fast.comp.
inline constexpr double fast_masked_tolerance = 1e-4;

/// The largest error bound of a pixel that the fast kernel keeps; the host computes the pixels
/// with a larger bound exactly (masked_stretch_fast.comp).
inline constexpr double fast_masked_marked_bound = 8e-5;

/// What masked_steps_fast_on_device computed.
struct FastMaskedSteps {
    /// The steps of every pixel, rounded to float: within fast_masked_tolerance of masked_steps
    /// for every sample, NaN samples keeping their bits.
    Image result;
    /// How many pixels the kernel marked, which were computed exactly (masked_steps_pixels).
    std::size_t exact_pixels = 0;
};

/// The steps of the chain, with the spreading before them, in the 32-bit floating point of the
/// GPU device of the context (which must not be null), for an image of at most
/// masked_stretch_gpu_channels channels (masked_stretch_fast.comp): every pixel within
/// fast_masked_tolerance of masked_steps, the pixels whose error bound the kernel cannot keep
/// below fast_masked_marked_bound computed exactly on the CPU. The last two arguments are for
/// tests: steps_per_pass as for masked_steps_on_device; with output_bound, the result holds
/// instead the bound of the error of every sample after the last step (the input bits for NaN
/// samples), and no pixel is computed again.
[[nodiscard]] FastMaskedSteps masked_steps_fast_on_device(const Image& input,
                                                          const MaskedChain& chain,
                                                          const ExecutionContext& context,
                                                          std::size_t steps_per_pass = 0,
                                                          bool output_bound = false);

} // namespace starbench::detail
