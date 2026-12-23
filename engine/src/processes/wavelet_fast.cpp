// SPDX-License-Identifier: GPL-3.0-or-later

// The host side of the fast wavelet variants: the noise of each plane, measured on the CPU, and
// the program of passes that wavelet_fast.comp runs over each tile.
//
// The noise. Both processes set their thresholds from the noise of each plane, which the
// reference measures from its multiresolution support (multiscale/noise_estimate.h). The variants
// measure it with the same function, on the CPU, so that their thresholds are the reference's,
// rounded to float. The noise depends on the image alone, not on the settings, so the measurements
// of the latest images are kept (MeasurementCache below): while a preview follows the controls,
// only the first update measures.
//
// (Source of the rounding rules: Vulkan specification, appendix "Vulkan Environment for SPIR-V",
// "Precision and Operation of SPIR-V Instructions".)
// Error bound, for input samples from 0 to 1 and the planes the processes treat (the channels,
// or I1 from 0 to 1 and I2, I3 from -1/2 to 1/2), all within M = 1. u = 2^-24; Vulkan rounds
// addition, subtraction and multiplication correctly (to nearest or towards zero), so each has a
// relative error below 2u, and division is within 2.5 ULP; `precise` forbids rearranging.
// - The plane: a channel is exact; I1, I2 and I3 computed in float are within 7u of the
//   reference's, which rounds them once.
// - Smoothing: of the five B3 terms, only the one with weight 3/8 is rounded (the others are
//   multiplied by powers of two), and four additions of partial sums of at most M follow: a pass
//   is within 9u M of the exact sum, both passes within 18u M, and the division of the
//   normalised convolution (sums of weights exact) adds 5u. The reference rounds each pass to
//   float (0.5u each). A smoothing is a weighted mean, so the error of its input passes through
//   it unchanged: c_j differs from the reference's by e_j <= 7u + 24u j.
// - Details: w_j = c_j - c_j+1 (|w| <= M) is within e_j + e_j+1 + 2u <= 41u + 48u j.
// - wavelet_noise_reduction removes at each sample amount' clamp(w_j, -t_j, t_j) (1 - near_j) keep
//   for each layer, |amount'| <= 1, each part at most min(t_j, |w_j|) <= M. Without decisions that
//   go the other way (below), clamp passes the error of w_j (at most 966u over six layers); near_j
//   is one smoothing of the same 0/1 plane (24u, times the part: 144u); the products round 8u of
//   each part (48u); keep = 1 - smooth_step(u) has slope at most 3 / (protection sigma) in c_1,
//   whose error 31u then changes a part of at most k_j sigma e_j by at most 9.3u k_j e_j, k_j up to
//   strength 10 times colour strength 4, over the noise factors e_j of starlet.h (sum 1.25): 465u;
//   the sum of six parts and the subtraction from the plane add 86u. A plane is within 1710u; the
//   inverse colour transform, whose rows sum to at most 2.67 in absolute value, and the colour
//   transform computed again, give 2.67 * 1710u + 28u < 2.75e-4. Declared: 3e-4.
// - wavelet_sharpening adds g_j sign(w_j) max(|w_j| - t_j, 0) for each layer, which passes the
//   error of w_j times g_j. With the sum of the gains G = sum of g_j at most fast_gain_limit (20)
//   the mean index j weighted by gain is at most 98/31 < 3.2 (five layers and the largest
//   falloff, 2). The change is within G (41u + 48u * 3.2) = 3892u plus 240u for the products
//   and sums. The floor (c_2 within 55u, local minimum exact, J smoothings 120u) and the
//   texture (c_1, 31u) move the deringing bound by at most 210u. Deringing mixes value and
//   bound with weights that sum to 1, rounding values up to 21 (84u): within 4300u in all.
//   In brightness mode c / I1 <= 3. As in (13) of unsharp_mask_fast.comp, each end passes at
//   most 3 times this error. The scaled and shifted channels are at most 63 in magnitude,
//   so allow 63 * 22u for I1, division, product, blend and rounding. The ends differ by
//   |c / I1 - 1| times a change of at most 20, so the 39u error of the blend weight adds at
//   most 40 * 39u. The total (3 * 4300 + 63 * 22 + 40 * 39) u is below the declared 1e-3.
//   Settings with G above fast_gain_limit are computed by the reference.
// The bounds are far above what the variants do in practice: on the test images and on two
// images of 20 and 26 million pixels the largest differences were 9e-5 (noise reduction) and
// 6e-6 (sharpening).
//
// Decisions at a threshold. The noise reduction decides for each coefficient whether it is
// significant (|w| above the level) and, with hard thresholding, whether it is kept. A
// coefficient within the error bound of the level can be decided the other way than by the
// reference; a different significance changes the dilated and smoothed weight around it, up to
// 6 * 2^j pixels away, and there the removed part changes by up to amount' t_j; a different hard
// decision changes the sample by up to t_j. The sharpening of the brightness decides between
// scaling the channels and shifting them where the sharpened I1 crosses 0. These samples are the
// outliers of FastGpuImplementation: on a stacked image of 26 million pixels 57 samples (2e-6)
// were beyond 3e-6, on the test images 6 of 9.5 million; the tests allow fast_..._outliers.

#include "processes/wavelet_fast.h"

#include "gpu/tiled_kernel.h"
#include "kernels/wavelet_fast.comp.h"
#include "multiscale/neighbour_noise.h"
#include "multiscale/noise_estimate.h"
#include "multiscale/opponent_colour.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "statistics_range.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

/// Operations of the program, as in wavelet_fast.comp.
enum class Operation : std::uint32_t {
    load = 0,
    rows = 1,
    columns = 2,
    min_rows = 3,
    min_columns = 4,
    copy = 5,
    keep = 6,
    significant = 7,
    remove = 8,
    enhance = 9,
    final_noise = 10,
    final_sharpen = 11,
    spread_rows = 12,
    spread_columns = 13,
};

/// Planes of the scratch buffer per channel. 2 and 3 are the temporary planes of the passes.
constexpr std::uint32_t plane_a = 0;
constexpr std::uint32_t plane_b = 1;
constexpr std::uint32_t row_sums = 2;
constexpr std::uint32_t row_weights = 3;
constexpr std::uint32_t plane_fourth = 4;
constexpr std::uint32_t plane_fifth = 5;
constexpr std::uint32_t plane_sixth = 6;

/// Entries of a channel's table, as in wavelet_fast.comp.
constexpr std::size_t table_words = 32;
constexpr std::size_t entry_threshold = 0;
constexpr std::size_t entry_layer = 8;
constexpr std::size_t entry_background = 16;
constexpr std::size_t entry_full = 17;
constexpr std::size_t entry_amount = 18;
constexpr std::size_t entry_texture = 19;
constexpr std::size_t entry_low = 20;
constexpr std::size_t entry_high = 21;

/// The kernel's own parameters, member for member as in wavelet_fast.comp.
struct KernelParameters {
    std::uint32_t process = 0;
    std::uint32_t joint = 0;
    std::uint32_t masked = 0;
    std::uint32_t table = 0;
    std::uint32_t hard = 0;
    std::uint32_t protection = 0;
    float deringing = 0.0F;
};

/// Share of the progress range for measuring the noise on the CPU.
constexpr double measuring_share = 0.3;

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = std::size_t{1} << 16U;

/// The program of passes and the tables of the channels, as the constant buffer holds them.
class Program {
  public:
    void add(Operation operation, std::initializer_list<std::uint32_t> arguments = {}) {
        if (arguments.size() > 7) {
            throw std::logic_error("wavelet program: too many arguments");
        }
        words_.push_back(static_cast<std::uint32_t>(operation));
        words_.insert(words_.end(), arguments.begin(), arguments.end());
        words_.resize(words_.size() + 7 - arguments.size(), 0);
        ++passes_;
    }

    /// Appends the tables (32 words per channel); returns the word offset of the first.
    std::uint32_t add_tables(std::span<const std::array<float, table_words>> tables) {
        const auto offset = static_cast<std::uint32_t>(words_.size());
        for (const auto& table : tables) {
            for (const float value : table) {
                words_.push_back(std::bit_cast<std::uint32_t>(value));
            }
        }
        return offset;
    }

    [[nodiscard]] std::size_t passes() const noexcept { return passes_; }
    [[nodiscard]] const std::vector<std::uint32_t>& words() const noexcept { return words_; }

  private:
    std::vector<std::uint32_t> words_;
    std::size_t passes_ = 0;
};

/// Adds the local minimum of a plane over a square of 2 radius + 1 samples (clipped to the
/// image), in place; with below_zero the result is 1 where the minimum is below 0 and 0 elsewhere.
/// The inner window is about the root of the radius, which reads the fewest samples (see
/// wavelet_fast.comp).
void add_local_minimum(Program& program, std::uint32_t plane, std::size_t radius, bool below_zero) {
    std::size_t inner = 0;
    while ((inner + 1) * (inner + 1) * 2 <= radius) {
        ++inner;
    }
    inner = std::max<std::size_t>(inner, 1);
    inner = std::min(inner, radius);
    const auto r = static_cast<std::uint32_t>(radius);
    const auto a = static_cast<std::uint32_t>(inner);
    program.add(Operation::min_rows, {plane, row_sums, a});
    program.add(Operation::spread_rows, {row_sums, row_weights, r, a});
    program.add(Operation::min_columns, {row_weights, row_sums, a});
    program.add(Operation::spread_columns, {row_sums, plane, r, a, below_zero ? 1U : 0U});
}

/// The usable samples of the planes the process treats: of each channel, or of the pixels whose
/// three channels are all finite in the joint modes. Empty if all are.
std::vector<std::vector<std::uint8_t>> usable_masks(const Image& input, bool joint,
                                                    const ExecutionContext& context) {
    std::vector<std::vector<std::uint8_t>> masks;
    if (joint) {
        const std::array<std::span<const float>, 3> planes{input.plane(0), input.plane(1),
                                                           input.plane(2)};
        masks.push_back(finite_mask(planes, context));
        return masks;
    }
    for (std::size_t c = 0; c < input.channels(); ++c) {
        const auto plane = input.plane(c);
        masks.push_back(finite_mask(std::span<const std::span<const float>>(&plane, 1), context));
    }
    return masks;
}

/// The noise of a plane, as the reference measures it (multiscale/noise_estimate.h), and with
/// background, the median of its finite samples.
struct PlaneNoise {
    double sigma = 0.0;
    double background = 0.0;
};

/// Measures plane k: channel k, or the plane I_(k+1) of the joint modes, rounded to float as the
/// references hold it.
PlaneNoise measure(const Image& input, std::size_t k, bool joint,
                   std::span<const std::uint8_t> usable, bool background,
                   std::optional<double> known_sigma, const ExecutionContext& context) {
    const PlaneSize size{.width = input.width(), .height = input.height()};
    PlaneBuffer converted;
    std::span<const float> plane = input.plane(joint ? 0 : k);
    if (joint) {
        converted.resize(size.count());
        const auto r = input.plane(0);
        const auto g = input.plane(1);
        const auto b = input.plane(2);
        parallel_for(size.count(), samples_per_block, context.part(0.0, 0.0),
                     [&](std::size_t begin, std::size_t end) {
                         for (std::size_t i = begin; i < end; ++i) {
                             const Opponent o = to_opponent(r[i], g[i], b[i]);
                             converted[i] = float_result(k == 0 ? o.i1 : (k == 1 ? o.i2 : o.i3));
                         }
                     });
        plane = converted;
    }
    PlaneNoise result;
    if (!usable.empty() && std::find(usable.begin(), usable.end(), 1) == usable.end()) {
        return result;
    }
    if (background) {
        const RangeStatistics statistics =
            range_statistics(plane, -std::numeric_limits<float>::max(),
                             std::numeric_limits<float>::max(), context.part(0.0, 0.2));
        result.background = statistics.count == 0 ? 0.0 : statistics.median;
    }
    result.sigma =
        known_sigma ? *known_sigma : noise_sigma(plane, size, usable, context.part(0.2, 1.0));
    return result;
}

/// A fingerprint of the samples and the size of an image: a 64-bit hash of every sample's bits,
/// taken in blocks on the threads of the context and combined in the order of the blocks, so
/// that it does not depend on the number of threads.
std::uint64_t fingerprint(const Image& image, const ExecutionContext& context) {
    const auto samples = image.samples();
    const std::size_t blocks = (samples.size() + samples_per_block - 1) / samples_per_block;
    std::vector<std::uint64_t> hashes(blocks);
    ExecutionContext quiet = context;
    quiet.progress = {};
    parallel_for(samples.size(), samples_per_block, quiet, [&](std::size_t begin, std::size_t end) {
        // FNV-1a over 32-bit words, with a final mix.
        std::uint64_t hash = 0xCBF29CE484222325ULL;
        for (std::size_t i = begin; i < end; ++i) {
            hash = (hash ^ std::bit_cast<std::uint32_t>(samples[i])) * 0x100000001B3ULL;
        }
        hash ^= hash >> 29U;
        hashes[begin / samples_per_block] = hash * 0xBF58476D1CE4E5B9ULL;
    });
    std::uint64_t result = (image.width() * 0x9E3779B97F4A7C15ULL) ^
                           (image.height() * 0xC2B2AE3D27D4EB4FULL) ^ image.channels();
    for (const std::uint64_t hash : hashes) {
        result = (result ^ hash) * 0x100000001B3ULL;
        result ^= result >> 31U;
    }
    return result;
}

// A weak owner identifies the immutable original even though the document gives each
// computation a fresh working copy. Standalone mutable images have no such guarantee.
// Keep the full fingerprint path for them. Never use an address after its owner expires.
struct Key {
    std::weak_ptr<const Image> version;
    bool joint;
    std::optional<std::uint64_t> fingerprint;
    std::size_t width;
    std::size_t height;
    std::size_t channels;

    bool operator==(const Key& other) const {
        return joint == other.joint && width == other.width && height == other.height &&
               channels == other.channels && fingerprint == other.fingerprint &&
               !version.owner_before(other.version) && !other.version.owner_before(version) &&
               version.lock() == other.version.lock();
    }
};

class MeasurementCache {
  public:
    WaveletMeasurements find(const Key& key) {
        const std::lock_guard lock(mutex_);
        for (const auto& entry : entries_) {
            if (entry.first == key) {
                return entry.second;
            }
        }
        WaveletMeasurements empty;
        empty.sigma.resize(key.channels);
        empty.background.resize(key.channels);
        return empty;
    }

    void store(const Key& key, const WaveletMeasurements& values) {
        const std::lock_guard lock(mutex_);
        // Concurrent previews can fill different planes or request protection independently.
        for (auto& [stored, result] : entries_) {
            if (stored == key) {
                result.masked |= values.masked;
                if (values.guard_sigma) {
                    result.guard_sigma = values.guard_sigma;
                }
                for (std::size_t i = 0; i < key.channels; ++i) {
                    if (values.sigma[i]) {
                        result.sigma[i] = values.sigma[i];
                    }
                    if (values.background[i]) {
                        result.background[i] = values.background[i];
                    }
                }
                return;
            }
        }
        entries_.insert(entries_.begin(), {key, values});
        if (entries_.size() > 8) {
            entries_.pop_back();
        }
    }

  private:
    std::mutex mutex_;
    std::vector<std::pair<Key, WaveletMeasurements>> entries_;
};

MeasurementCache& measurement_cache() {
    static MeasurementCache cache;
    return cache;
}

} // namespace

WaveletMeasurementRun::WaveletMeasurementRun(const Image& input, bool joint,
                                             const ExecutionContext& context)
    : version_(context.immutable_input), joint_(joint), width_(input.width()),
      height_(input.height()) {
    if (version_.expired()) {
        version_.reset();
        fingerprint_ = fingerprint(input, context);
    }
    values = measurement_cache().find(
        {version_, joint_, fingerprint_, width_, height_, input.channels()});
}

void WaveletMeasurementRun::store() const {
    measurement_cache().store(
        {version_, joint_, fingerprint_, width_, height_, values.sigma.size()}, values);
}

namespace {

/// The measurements of planes 0 .. planes-1 of the image, with the background of the planes for
/// which background says so, from the cache or measured (and cached).
WaveletMeasurements measurements(const Image& input, bool joint, std::size_t planes,
                                 const std::vector<bool>& background,
                                 const ExecutionContext& context) {
    WaveletMeasurementRun run(input, joint, context);
    auto& result = run.values;
    std::vector<std::vector<std::uint8_t>> masks;
    bool have_masks = false;
    bool changed = false;
    // Only sharpening treats I1 alone. Noise reduction treats all three opponent planes.
    if (joint && planes == 1 && !result.guard_sigma) {
        result.guard_sigma = brightness_noise(input, context.part(0.0, 0.1));
        changed = true;
    }
    for (std::size_t k = 0; k < planes; ++k) {
        const bool need_background = background[k] && !result.background[k];
        if (result.sigma[k] && !need_background) {
            continue;
        }
        if (!have_masks) {
            masks = usable_masks(input, joint, context);
            result.masked = std::any_of(masks.begin(), masks.end(),
                                        [](const auto& mask) { return !mask.empty(); });
            have_masks = true;
        }
        const double share = 0.9 / static_cast<double>(planes);
        const PlaneNoise noise =
            measure(input, k, joint, masks.size() == 1 ? masks.front() : masks[k], need_background,
                    result.sigma[k],
                    context.part(0.1 + share * static_cast<double>(k),
                                 0.1 + share * static_cast<double>(k + 1)));
        result.sigma[k] = noise.sigma;
        if (need_background) {
            result.background[k] = noise.background;
        }
        changed = true;
    }
    if (changed) {
        run.store();
    }
    return result;
}

std::uint32_t to_word(std::size_t value) { return static_cast<std::uint32_t>(value); }

} // namespace

Image fast_wavelet_noise_reduction_on_gpu(const Image& input, const FastNoiseReduction& settings,
                                          const ExecutionContext& context) {
    const std::size_t channels = input.channels();
    const std::size_t scales = settings.scales;
    if (scales == 0 || scales > 6 || (settings.joint && channels != 3)) {
        throw std::invalid_argument("fast_wavelet_noise_reduction_on_gpu: invalid settings");
    }
    const ExecutionContext measuring = context.part(0.0, measuring_share);
    const bool protect = settings.protection > 0.0;
    std::vector<bool> background(channels, false);
    for (std::size_t k = 0; k < channels; ++k) {
        background[k] = protect && (!settings.joint || k == 0);
    }
    const WaveletMeasurements measured =
        measurements(input, settings.joint, channels, background, measuring);

    // The thresholds of each plane, as reduce_plane of wavelet_noise_reduction.cpp computes them.
    std::vector<std::array<float, table_words>> tables(channels);
    for (std::size_t k = 0; k < channels; ++k) {
        const PlaneNoise noise{.sigma = measured.sigma[k].value_or(0.0),
                               .background = measured.background[k].value_or(0.0)};
        const double factor = settings.joint && k > 0 ? settings.colour_strength : 1.0;
        auto& table = tables[k];
        table.fill(0.0F);
        for (std::size_t j = 0; j < scales; ++j) {
            const double width = noise.sigma * starlet_noise_factor(j);
            const double threshold = factor * settings.strength *
                                     std::pow(settings.falloff, static_cast<double>(j)) * width;
            table[entry_threshold + j] = static_cast<float>(threshold);
            // Coefficients above this are significant (step 4 of wavelet_noise_reduction.cpp).
            table[entry_layer + j] = static_cast<float>(std::max(threshold, 4.0 * width));
        }
        table[entry_background] = static_cast<float>(noise.background);
        table[entry_full] = static_cast<float>(settings.protection * noise.sigma);
        table[entry_amount] = static_cast<float>(wavelet_amount(settings.amount, factor));
    }
    measuring.report_progress(1.0);

    // Planes: c_j and c_j+1 alternate in a and b; near (significance, dilated, smoothed), the
    // removed part and the protection weights.
    const std::uint32_t near = plane_fourth;
    const std::uint32_t removed = plane_fifth;
    const std::uint32_t keep = plane_sixth;
    Program program;
    program.add(Operation::load, {plane_a, removed});
    for (std::size_t j = 0; j < scales; ++j) {
        const std::uint32_t finer = j % 2 == 0 ? plane_a : plane_b;
        const std::uint32_t coarser = j % 2 == 0 ? plane_b : plane_a;
        const std::uint32_t layer = to_word(j);
        program.add(Operation::rows, {finer, layer});
        program.add(Operation::columns, {coarser, layer});
        if (j == 0 && protect) {
            program.add(Operation::keep, {coarser, keep});
        }
        const bool any = std::any_of(tables.begin(), tables.end(), [j](const auto& table) {
            return table[entry_threshold + j] > 0.0F;
        });
        if (!any) {
            continue; // no noise measured: nothing to remove
        }
        const std::size_t radius = std::size_t{4} << j;
        program.add(Operation::significant, {finer, coarser, layer, near});
        add_local_minimum(program, near, radius, true);
        program.add(Operation::rows, {near, layer});
        program.add(Operation::columns, {near, layer});
        program.add(Operation::remove, {finer, coarser, layer, near, keep, removed});
    }
    program.add(Operation::final_noise, {removed});

    KernelParameters parameters;
    parameters.process = 0;
    parameters.joint = settings.joint ? 1 : 0;
    parameters.masked = measured.masked ? 1 : 0;
    parameters.table = program.add_tables(tables);
    parameters.hard = settings.hard ? 1 : 0;
    parameters.protection = protect ? 1 : 0;
    const std::vector<std::vector<std::byte>> blocks{tile_parameters(parameters)};
    // The longest chain of reaches to a pixel of the result: the smoothed significance of the
    // last layer (2^J), its dilation (4 * 2^(J-1)) and c_J (2 (2^J - 1)).
    const std::size_t last = std::size_t{1} << (scales - 1);
    const TileKernel kernel{.name = "wavelet_fast",
                            .source = kernels::wavelet_fast,
                            .margin = 2 * last + 4 * last + starlet_reach(scales),
                            .passes = program.passes(),
                            .scratch_planes = protect ? 7U : 6U,
                            .constants = program.words()};
    return run_tile_kernel(input, kernel, blocks, context.part(measuring_share, 1.0));
}

bool fast_sharpening_covers(const FastSharpening& settings) {
    double gains = 0.0;
    for (std::size_t j = 0; j < settings.scales; ++j) {
        gains += settings.amount * std::pow(settings.falloff, static_cast<double>(j));
    }
    return gains <= fast_gain_limit;
}

Image fast_wavelet_sharpening_on_gpu(const Image& input, const FastSharpening& settings,
                                     const ExecutionContext& context) {
    const std::size_t channels = input.channels();
    const std::size_t scales = settings.scales;
    if (scales == 0 || scales > 5 || (settings.joint && channels != 3) ||
        !fast_sharpening_covers(settings)) {
        throw std::invalid_argument("fast_wavelet_sharpening_on_gpu: invalid settings");
    }
    const ExecutionContext measuring = context.part(0.0, measuring_share);
    const std::size_t planes = settings.joint ? 1 : channels;
    const WaveletMeasurements measured =
        measurements(input, settings.joint, planes, std::vector<bool>(channels, false), measuring);
    const BrightnessGuard guard(settings.joint ? measured.guard_sigma.value() : 0.0);
    std::vector<std::array<float, table_words>> tables(channels);
    for (auto& table : tables) {
        table.fill(0.0F);
    }
    for (std::size_t k = 0; k < planes; ++k) {
        const PlaneNoise noise{.sigma = measured.sigma[k].value_or(0.0), .background = 0.0};
        auto& table = tables[k];
        table[entry_low] = float_result(guard.low);
        table[entry_high] = float_result(guard.high);
        for (std::size_t j = 0; j < scales; ++j) {
            const double threshold =
                settings.noise_threshold * noise.sigma * starlet_noise_factor(j);
            table[entry_threshold + j] = static_cast<float>(threshold);
            table[entry_layer + j] = static_cast<float>(
                settings.amount * std::pow(settings.falloff, static_cast<double>(j)));
            if (j == 0) {
                table[entry_texture] = static_cast<float>(threshold);
            }
        }
    }
    measuring.report_progress(1.0);

    // Planes: c_j and c_j+1 alternate in a and b; the change, c_1 for the texture and the floor.
    const std::uint32_t change = plane_fourth;
    const std::uint32_t level = plane_fifth;
    const std::uint32_t floor = plane_sixth;
    const bool deringing = settings.deringing > 0.0;
    Program program;
    program.add(Operation::load, {plane_a, change});
    for (std::size_t j = 0; j < scales; ++j) {
        const std::uint32_t finer = j % 2 == 0 ? plane_a : plane_b;
        const std::uint32_t coarser = j % 2 == 0 ? plane_b : plane_a;
        const std::uint32_t layer = to_word(j);
        program.add(Operation::rows, {finer, layer});
        program.add(Operation::columns, {coarser, layer});
        if (deringing && j == 0) {
            program.add(Operation::copy, {coarser, level});
        }
        // The floor starts from c_2, or from c_1 when only one layer is enhanced.
        if (deringing && (j == 1 || scales == 1)) {
            program.add(Operation::copy, {coarser, floor});
        }
        program.add(Operation::enhance, {finer, coarser, layer, change});
    }
    const std::size_t reach = starlet_reach(scales);
    if (deringing) {
        add_local_minimum(program, floor, reach, false);
        for (std::size_t j = 0; j < scales; ++j) {
            program.add(Operation::rows, {floor, to_word(j)});
            program.add(Operation::columns, {floor, to_word(j)});
        }
    }
    program.add(Operation::final_sharpen, {change, level, floor});

    KernelParameters parameters;
    parameters.process = 1;
    parameters.joint = settings.joint ? 1 : 0;
    parameters.masked = measured.masked ? 1 : 0;
    parameters.table = program.add_tables(tables);
    parameters.deringing = static_cast<float>(settings.deringing);
    const std::vector<std::vector<std::byte>> blocks{tile_parameters(parameters)};
    // The longest chain of reaches: c_J for the layers; with deringing the floor's source (c_2,
    // or c_1 for one layer), its local minimum and its smoothing, reach each.
    const std::size_t floor_source = starlet_reach(std::min<std::size_t>(scales, 2));
    const TileKernel kernel{.name = "wavelet_fast",
                            .source = kernels::wavelet_fast,
                            .margin = deringing ? floor_source + 2 * reach : reach,
                            .passes = program.passes(),
                            .scratch_planes = deringing ? 7U : 5U,
                            .constants = program.words()};
    return run_tile_kernel(input, kernel, blocks, context.part(measuring_share, 1.0));
}

} // namespace starbench::detail
