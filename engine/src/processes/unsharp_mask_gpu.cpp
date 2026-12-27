// SPDX-License-Identifier: GPL-3.0-or-later

// The host side of unsharp_mask.comp and unsharp_mask_fast.comp: the program of passes that both
// run over each tile, the planes of the scratch buffer it uses, the region of each pass and the
// margin, and the bound of the fast variant.
//
// The program follows compute, brightness_only and joint_spread_share of unsharp_mask.cpp step
// by step, plane by plane: the blur G * f, the plane c of the openings, the deringing's opening
// at h and its s, the star protection's opening at hp (or s itself where hp = h) and its sp, q,
// the spread to 9 x 9, p and the row sums of G * p and G * s, then the result. With three
// channels and Each channel the star protection's weight comes from I1, computed first on
// channel 0; with Brightness only every step works on I1 on channel 0, and the final pass gives
// each channel its change. Planes are taken from a pool and given back as soon as nothing reads
// them, so the scratch buffer holds as few planes as the settings need (at most 8 per channel).
//
// Regions. Every pass reads its sources within its reach (the Gaussian's K or the starlet
// kernel's 2 across the direction of a pass, the half width of a window, the span of the
// centres of a spread). Going backwards from the result, which covers the core, each pass gets
// the region its readers need, and its sources need that region widened by its reach; what the
// input needs at the end is the margin. With the star protection it is ceil(4 radius) + 4 +
// 2 hp + 2, with the deringing alone ceil(4 radius) + 2 h + 2.

#include "processes/unsharp_mask_gpu.h"

#include "gpu/tiled_kernel.h"
#include "kernels/unsharp_mask.comp.h"
#include "kernels/unsharp_mask_fast.comp.h"
#include "multiscale/neighbour_noise.h"
#include "multiscale/opponent_colour.h"
#include "multiscale/starlet.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/gaussian_smoothing.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

/// Operations of the program, as in unsharp_mask.comp and unsharp_mask_fast.comp.
enum class Operation : std::uint32_t {
    brightness = 0,
    rows = 1,
    columns = 2,
    extreme_rows = 3,
    extreme_columns = 4,
    spread_rows = 5,
    spread_columns = 6,
    compact = 7,
    share = 8,
    held = 9,
    value = 10,
    final = 11,
    final_brightness = 12,
};

constexpr std::size_t operation_words = 12;
constexpr std::uint32_t input_plane = 0xFF;
constexpr std::uint32_t first_channel = 0x100;
constexpr std::uint32_t no_plane = 0xFFFFFFFF;
constexpr std::uint32_t domain_own = 0;
constexpr std::uint32_t domain_joint = 1;
constexpr std::uint32_t domain_first = 2;
constexpr std::uint32_t gaussian = 0;
constexpr std::uint32_t starlet = 1;
/// The half width of the spread of the star protection's share (9 x 9), as share_spread of
/// unsharp_mask.cpp.
constexpr std::size_t share_spread = 4;
/// The starlet kernel's reach.
constexpr std::size_t starlet_reach_one = 2;

/// The reach of a pass into a plane it reads, across columns (x) and rows (y).
struct Read {
    std::uint32_t plane;
    std::size_t x = 0;
    std::size_t y = 0;
};

/// A region around the core: the pixels within x columns and y rows of it.
struct Region {
    std::size_t x = 0;
    std::size_t y = 0;
};

class Program {
  public:
    explicit Program(std::size_t gaussian_reach) : gaussian_reach_(gaussian_reach) {}

    [[nodiscard]] std::size_t reach_of(std::uint32_t kernel) const {
        return kernel == gaussian ? gaussian_reach_ : starlet_reach_one;
    }

    void add(Operation operation, std::uint32_t domain, std::initializer_list<std::uint32_t> args,
             std::vector<Read> reads, std::vector<std::uint32_t> writes) {
        if (args.size() > operation_words - 4) {
            throw std::logic_error("unsharp_mask program: too many arguments");
        }
        Step step;
        step.words.fill(0);
        step.words[0] = static_cast<std::uint32_t>(operation);
        step.words[3] = domain;
        std::copy(args.begin(), args.end(), step.words.begin() + 4);
        step.reads = std::move(reads);
        step.writes = std::move(writes);
        step.final = operation == Operation::final || operation == Operation::final_brightness;
        steps_.push_back(std::move(step));
    }

    /// A plane of the scratch buffer that nothing holds.
    std::uint32_t take() {
        if (!free_.empty()) {
            const std::uint32_t plane = free_.back();
            free_.pop_back();
            return plane;
        }
        return planes_++;
    }

    void give_back(std::uint32_t plane) {
        if (plane != no_plane) {
            free_.push_back(plane & 0xFFU);
        }
    }

    /// Sets the region of every pass and the margin, going backwards from the result.
    void finish() {
        std::array<std::optional<Region>, 256> needed{};
        const auto widen = [&](std::uint32_t plane, Region region) {
            auto& entry = needed[plane & 0xFFU];
            entry =
                entry ? Region{std::max(entry->x, region.x), std::max(entry->y, region.y)} : region;
        };
        for (auto step = steps_.rbegin(); step != steps_.rend(); ++step) {
            Region region;
            if (!step->final) {
                for (const std::uint32_t plane : step->writes) {
                    if (plane == no_plane) {
                        continue;
                    }
                    if (const auto& entry = needed[plane & 0xFFU]) {
                        region.x = std::max(region.x, entry->x);
                        region.y = std::max(region.y, entry->y);
                    }
                }
            }
            for (const std::uint32_t plane : step->writes) {
                if (plane != no_plane) {
                    needed[plane & 0xFFU].reset();
                }
            }
            for (const Read& read : step->reads) {
                if (read.plane != no_plane) {
                    widen(read.plane, Region{region.x + read.x, region.y + read.y});
                }
            }
            step->words[1] = static_cast<std::uint32_t>(region.x);
            step->words[2] = static_cast<std::uint32_t>(region.y);
        }
        const auto& input = needed[input_plane];
        margin_ = input ? std::max(input->x, input->y) : 0;
    }

    [[nodiscard]] std::vector<std::uint32_t> words() const {
        std::vector<std::uint32_t> result;
        result.reserve(steps_.size() * operation_words);
        for (const Step& step : steps_) {
            result.insert(result.end(), step.words.begin(), step.words.end());
        }
        return result;
    }

    [[nodiscard]] std::size_t passes() const noexcept { return steps_.size(); }

    /// The lines that compile unsharp_mask.comp for the operation of each pass. The final steps
    /// alone depend on the rules.
    [[nodiscard]] std::vector<std::string> defines(std::uint32_t rules) const {
        std::vector<std::string> result;
        result.reserve(steps_.size());
        for (const Step& step : steps_) {
            const auto operation = static_cast<Operation>(step.words[0]);
            std::string lines = "#define UNSHARP_OPERATION " + std::to_string(step.words[0]) + "\n";
            if (operation == Operation::value || operation == Operation::final) {
                lines += "#define UNSHARP_RULES " + std::to_string(rules) + "\n";
            }
            result.push_back(std::move(lines));
        }
        return result;
    }

    [[nodiscard]] std::size_t planes() const noexcept { return planes_; }
    [[nodiscard]] std::size_t margin() const noexcept { return margin_; }

  private:
    struct Step {
        std::array<std::uint32_t, operation_words> words{};
        std::vector<Read> reads;
        std::vector<std::uint32_t> writes;
        bool final = false;
    };

    std::size_t gaussian_reach_;
    std::vector<Step> steps_;
    std::vector<std::uint32_t> free_;
    std::uint32_t planes_ = 0;
    std::size_t margin_ = 0;
};

/// The inner half width of the split of a window of half width radius (unsharp_mask.comp): about
/// the root of half the radius, which reads the fewest samples; windows up to 9 x 9 are read
/// whole.
std::size_t inner_half_width(std::size_t radius) {
    if (radius <= share_spread) {
        return radius;
    }
    std::size_t inner = 0;
    while ((inner + 1) * (inner + 1) * 2 <= radius) {
        ++inner;
    }
    return std::clamp<std::size_t>(inner, 1, radius);
}

/// Builds the program for the rules.
class Builder {
  public:
    Builder(const UnsharpRules& rules, std::size_t reach, std::size_t channels, bool masked,
            bool exact)
        : rules_(rules), program_(reach), reach_(reach), exact_(exact) {
        brightness_ = rules.brightness && channels == 3;
        deringing_ = rules.deringing > 0.0;
        protecting_ = rules.protection > 0.0;
        joint_share_ = protecting_ && !brightness_ && channels == 3;
        masked_ = masked;
    }

    Program build(BrightnessGuard guard) {
        const std::uint32_t joint = domain_joint | domain_first;
        const std::uint32_t own = brightness_ ? joint : domain_own;
        // The plane treated: the channel, or I1 with Brightness only.
        std::uint32_t f = input_plane;
        if (brightness_) {
            f = program_.take();
            program_.add(Operation::brightness, own, {f}, {{input_plane}}, {f});
        }
        // The spread share of I1 that the three channels share with Each channel.
        std::uint32_t shared_share = no_plane;
        if (joint_share_) {
            const std::uint32_t i1 = program_.take();
            program_.add(Operation::brightness, joint, {i1}, {{input_plane}}, {i1});
            const std::uint32_t c = smoothed_for_opening(i1, joint);
            const std::uint32_t sp =
                bright_compact_part(i1, c, rules_.protection_half_width, joint);
            program_.give_back(c);
            shared_share = spread_share(i1, sp, joint);
            program_.give_back(sp);
            program_.give_back(i1);
        }
        // G * f: its row sums and the sums of the weights, which G * s and G * p share.
        const std::uint32_t blurred = program_.take();
        const std::uint32_t weights = masked_ ? program_.take() : no_plane;
        rows(f, blurred, weights, gaussian, own);
        std::uint32_t compact = no_plane;
        std::uint32_t held = no_plane;
        std::uint32_t compact_spread = no_plane;
        std::uint32_t held_spread = no_plane;
        if (deringing_ || protecting_) {
            const std::uint32_t c = smoothed_for_opening(f, own);
            std::uint32_t protected_compact = no_plane;
            if (deringing_) {
                compact = bright_compact_part(f, c, rules_.half_width, own);
            }
            if (protecting_) {
                protected_compact =
                    deringing_ && rules_.protection_half_width == rules_.half_width
                        ? compact
                        : bright_compact_part(f, c, rules_.protection_half_width, own);
            }
            program_.give_back(c);
            if (protecting_) {
                std::uint32_t share = shared_share | first_channel;
                if (shared_share == no_plane) {
                    share = spread_share(f, protected_compact, own);
                }
                held = program_.take();
                program_.add(Operation::held, own, {protected_compact, share, held},
                             {{protected_compact}, {share}}, {held});
                program_.give_back(share);
                if (protected_compact != compact) {
                    program_.give_back(protected_compact);
                }
                held_spread = program_.take();
                rows(held, held_spread, no_plane, gaussian, own);
            }
            if (deringing_) {
                compact_spread = program_.take();
                rows(compact, compact_spread, no_plane, gaussian, own);
            }
        }
        if (brightness_) {
            // The final passes take I1 in double from the input, as brightness_only does.
            program_.give_back(f);
            f = input_plane;
        }
        const std::vector<Read> reads{{f},
                                      {blurred, 0, reach_},
                                      {weights, 0, reach_},
                                      {compact},
                                      {compact_spread, 0, reach_},
                                      {held},
                                      {held_spread, 0, reach_}};
        if (brightness_) {
            const std::uint32_t low = program_.take();
            const std::uint32_t high = exact_ ? program_.take() : no_plane;
            program_.add(Operation::value, own,
                         {blurred, weights, compact, compact_spread, held, held_spread, low, high},
                         reads, {low, high});
            // The final operation has room for both limits, as two doubles in the exact
            // kernel and a float each in the fast one. The push constant block does not.
            const auto limit = [&](double value) {
                return exact_
                           ? float64_words(value)
                           : Float64Words{.low = std::bit_cast<std::uint32_t>(float_result(value))};
            };
            const auto start = limit(guard.low);
            const auto end = limit(guard.high);
            program_.add(Operation::final_brightness, domain_joint,
                         {low | first_channel, high == no_plane ? no_plane : high | first_channel,
                          start.low, start.high, end.low, end.high},
                         {{low}, {high}, {input_plane}}, {});
        } else {
            program_.add(Operation::final, domain_own,
                         {blurred, weights, compact, compact_spread, held, held_spread}, reads, {});
        }
        program_.finish();
        return program_;
    }

  private:
    void rows(std::uint32_t source, std::uint32_t sums, std::uint32_t weights, std::uint32_t kernel,
              std::uint32_t domain) {
        program_.add(Operation::rows, domain, {source, sums, weights, kernel},
                     {{source, program_.reach_of(kernel), 0}}, {sums, weights});
    }

    /// c: the plane smoothed with the first starlet kernel (smoothed_for_opening).
    std::uint32_t smoothed_for_opening(std::uint32_t f, std::uint32_t domain) {
        const std::uint32_t sums = program_.take();
        const std::uint32_t weights = masked_ ? program_.take() : no_plane;
        rows(f, sums, weights, starlet, domain);
        const std::uint32_t c = program_.take();
        program_.add(Operation::columns, domain, {sums, weights, c, starlet},
                     {{sums, 0, starlet_reach_one}, {weights, 0, starlet_reach_one}}, {c});
        program_.give_back(sums);
        program_.give_back(weights);
        return c;
    }

    /// local_minimum or local_maximum of source into a new plane.
    std::uint32_t local_extreme(std::uint32_t source, std::size_t radius, bool maximum,
                                std::uint32_t domain) {
        const std::size_t inner = inner_half_width(radius);
        const auto r = static_cast<std::uint32_t>(radius);
        const auto a = static_cast<std::uint32_t>(inner);
        const std::uint32_t largest = maximum ? 1 : 0;
        std::uint32_t current = program_.take();
        program_.add(Operation::extreme_rows, domain, {source, current, a, largest},
                     {{source, inner, 0}}, {current});
        if (inner < radius) {
            const std::uint32_t next = program_.take();
            program_.add(Operation::spread_rows, domain, {current, next, r, a, largest},
                         {{current, radius - inner, 0}}, {next});
            program_.give_back(current);
            current = next;
        }
        std::uint32_t next = program_.take();
        program_.add(Operation::extreme_columns, domain, {current, next, a, largest},
                     {{current, 0, inner}}, {next});
        program_.give_back(current);
        current = next;
        if (inner < radius) {
            next = program_.take();
            program_.add(Operation::spread_columns, domain, {current, next, r, a, largest},
                         {{current, 0, radius - inner}}, {next});
            program_.give_back(current);
            current = next;
        }
        return current;
    }

    /// The bright, compact part max(f - o, 0) of f, o the opening of c with a square of the half
    /// width (bright_compact_part), into a new plane; c stays.
    std::uint32_t bright_compact_part(std::uint32_t f, std::uint32_t c, std::size_t half_width,
                                      std::uint32_t domain) {
        const std::uint32_t minimum = local_extreme(c, half_width, false, domain);
        const std::uint32_t opening = local_extreme(minimum, half_width, true, domain);
        program_.give_back(minimum);
        program_.add(Operation::compact, domain, {f, opening, opening}, {{f}, {opening}},
                     {opening});
        return opening;
    }

    /// The share q of sp in f spread to its largest value over 9 x 9 (spread_share), into a new
    /// plane.
    std::uint32_t spread_share(std::uint32_t f, std::uint32_t compact, std::uint32_t domain) {
        const std::uint32_t share = program_.take();
        program_.add(Operation::share, domain, {f, compact, share}, {{f}, {compact}}, {share});
        const std::uint32_t spread = local_extreme(share, share_spread, true, domain);
        program_.give_back(share);
        return spread;
    }

    const UnsharpRules& rules_;
    Program program_;
    std::size_t reach_;
    bool exact_;
    bool brightness_ = false;
    bool deringing_ = false;
    bool protecting_ = false;
    bool joint_share_ = false;
    bool masked_ = false;
};

/// The kernel's own parameters, member for member as in unsharp_mask.comp.
struct KernelParameters {
    std::uint32_t normalised_offset = 0;
    std::uint32_t rules = 0;
    std::uint32_t gaussian_count = 0;
    std::uint32_t gaussian_offset = 0;
    std::uint32_t starlet_offset = 0;
    Float64Words amount;
    Float64Words threshold;
    Float64Words deringing;
    Float64Words protection;
    Float64Words amount_plus_one;
};

/// The fast kernel's own parameters, member for member as in unsharp_mask_fast.comp.
struct FastKernelParameters {
    std::uint32_t normalised_offset = 0;
    std::uint32_t rules = 0;
    std::uint32_t gaussian_count = 0;
    std::uint32_t gaussian_offset = 0;
    std::uint32_t starlet_offset = 0;
    float amount = 0.0F;
    float threshold = 0.0F;
    float deringing = 0.0F;
    float protection = 0.0F;
    float amount_plus_one = 0.0F;
};

/// Share of the progress range for finding the channels with special values.
constexpr double scanning_share = 0.02;
/// Samples per block of the scan.
constexpr std::size_t samples_per_block = std::size_t{1} << 16U;

/// The least magnitude of a sample, other than 0, for which the bound of the fast kernel holds
/// with the star protection (unsharp_mask_fast.comp, (6)): every term of its smoothings stays a
/// normal float, so that the share keeps its relative bound.
constexpr float least_fast_share_sample = 0x1p-100F;

/// Which planes take the normalised convolution, as the kernels read them from the constant
/// buffer: a word for I1 (1 if one of the three channels of an RGB image has a NaN or infinite
/// sample), then a word for each channel (1 if it has one). tiny: whether a finite sample lies
/// above 0 and below least_fast_share_sample in magnitude.
struct NormalisedPlanes {
    std::vector<std::uint32_t> words;
    bool any_channel = false;
    bool tiny = false;

    [[nodiscard]] bool brightness() const { return words.front() != 0; }
};

NormalisedPlanes normalised_planes(const Image& input, const ExecutionContext& context) {
    NormalisedPlanes result;
    result.words.assign(input.channels() + 1, 0);
    ExecutionContext quiet = context;
    quiet.progress = {};
    std::atomic<bool> tiny{false};
    for (std::size_t c = 0; c < input.channels(); ++c) {
        const std::span<const float> plane = input.plane(c);
        std::atomic<bool> finite{true};
        parallel_for(plane.size(), samples_per_block, quiet,
                     [&](std::size_t begin, std::size_t end) {
                         bool block_finite = true;
                         bool block_tiny = false;
                         for (std::size_t i = begin; i < end; ++i) {
                             const float magnitude = std::abs(plane[i]);
                             block_finite = block_finite && std::isfinite(magnitude);
                             block_tiny = block_tiny ||
                                          (magnitude > 0.0F && magnitude < least_fast_share_sample);
                         }
                         if (!block_finite) {
                             finite.store(false, std::memory_order_relaxed);
                         }
                         if (block_tiny) {
                             tiny.store(true, std::memory_order_relaxed);
                         }
                     });
        if (!finite.load(std::memory_order_relaxed)) {
            result.words[1 + c] = 1;
            result.any_channel = true;
        }
    }
    result.tiny = tiny.load(std::memory_order_relaxed);
    if (input.channels() == 3 && result.any_channel) {
        result.words.front() = 1;
    }
    context.report_progress(1.0);
    return result;
}

/// Whether the planes that the program smooths with these rules include one with special
/// values: the channels, or I1 with Brightness only.
bool masked_run(const UnsharpRules& rules, std::size_t channels,
                const NormalisedPlanes& normalised) {
    return rules.brightness && channels == 3 ? normalised.brightness() : normalised.any_channel;
}

void check_kernel(const SymmetricKernel& kernel, const char* name) {
    if (kernel.spacing != 1 || kernel.weights.empty() || !smooths_directly(kernel)) {
        throw std::invalid_argument(std::string(name) +
                                    ": the kernel must have spacing 1 and at most "
                                    "largest_direct_taps weights beyond the centre");
    }
}

std::uint32_t rule_bits(const UnsharpRules& rules) {
    return (rules.deringing > 0.0 ? 1U : 0U) | (rules.protection > 0.0 ? 2U : 0U);
}

} // namespace

std::size_t unsharp_mask_margin(const UnsharpRules& rules, std::size_t reach,
                                std::size_t channels) {
    return Builder(rules, reach, channels, true, true).build(BrightnessGuard(0.0)).margin();
}

namespace {

BrightnessGuard guard_for(const Image& input, const UnsharpRules& rules,
                          const ExecutionContext& context) {
    return BrightnessGuard(rules.brightness && input.channels() == 3
                               ? brightness_noise(input, context.part(0.0, 0.0))
                               : 0.0);
}

/// The exact kernel, with the planes that take the normalised convolution already found.
Image exact_unsharp_mask(const Image& input, const SymmetricKernel& kernel,
                         const UnsharpRules& rules, const NormalisedPlanes& normalised,
                         const ExecutionContext& context) {
    const Program program = Builder(rules, kernel.reach(), input.channels(),
                                    masked_run(rules, input.channels(), normalised), true)
                                .build(guard_for(input, rules, context));
    std::vector<std::uint32_t> constants = program.words();
    KernelParameters parameters;
    parameters.rules = rule_bits(rules);
    parameters.gaussian_count = static_cast<std::uint32_t>(kernel.weights.size());
    parameters.gaussian_offset = static_cast<std::uint32_t>(constants.size());
    for (const double weight : kernel.weights) {
        const Float64Words words = float64_words(weight);
        constants.push_back(words.low);
        constants.push_back(words.high);
    }
    parameters.starlet_offset = static_cast<std::uint32_t>(constants.size());
    for (const double weight : starlet_kernel(0).weights) {
        const Float64Words words = float64_words(weight);
        constants.push_back(words.low);
        constants.push_back(words.high);
    }
    parameters.normalised_offset = static_cast<std::uint32_t>(constants.size());
    constants.insert(constants.end(), normalised.words.begin(), normalised.words.end());
    parameters.amount = float64_words(rules.amount);
    parameters.threshold = float64_words(rules.threshold);
    parameters.deringing = float64_words(rules.deringing);
    parameters.protection = float64_words(rules.protection);
    parameters.amount_plus_one = float64_words(1.0 + rules.amount);
    const std::vector<std::vector<std::byte>> blocks{tile_parameters(parameters)};
    // Each operation is compiled on its own, so that no compiler sees all of them, with their
    // loops around the 64-bit arithmetic, in one kernel.
    const std::vector<std::string> defines = program.defines(parameters.rules);
    std::vector<TilePass> variants;
    variants.reserve(defines.size());
    for (const std::string& lines : defines) {
        variants.push_back(TilePass{.defines = lines});
    }
    const TileKernel tile_kernel{.name = "unsharp_mask",
                                 .source = kernels::unsharp_mask,
                                 .margin = program.margin(),
                                 .passes = program.passes(),
                                 .scratch_planes = program.planes(),
                                 .constants = constants,
                                 .variants = variants};
    return run_tile_kernel(input, tile_kernel, blocks, context);
}

} // namespace

Image unsharp_mask_on_gpu(const Image& input, const SymmetricKernel& kernel,
                          const UnsharpRules& rules, const ExecutionContext& context) {
    check_kernel(kernel, "unsharp_mask_on_gpu");
    const NormalisedPlanes normalised = normalised_planes(input, context.part(0.0, scanning_share));
    return exact_unsharp_mask(input, kernel, rules, normalised, context.part(scanning_share, 1.0));
}

double fast_unsharp_mask_bound(const UnsharpRules& rules, std::size_t reach, std::size_t channels,
                               bool normalised) {
    // Term by term as derived at the top of unsharp_mask_fast.comp, in units of u.
    constexpr double u = 0x1p-24;
    const double a = rules.amount;
    const bool brightness = rules.brightness && channels == 3;
    const bool joint_share = rules.protection > 0.0 && !brightness && channels == 3;
    // (2) The smoothing with the Gaussian.
    const double m = 17.0 + std::ceil(static_cast<double>(reach) / 16.0);
    const double e = (2.0 * m + 7.0) * u;
    const double g = normalised ? 4.0 * e / (1.0 - 2.0 * e) + 6.0 * u : 2.0 * e + u;
    // (1) The plane treated, and the plane of the joint share.
    const double iota = brightness ? 7.5 * u : 0.0;
    const double iota_share = brightness || joint_share ? 7.5 * u : 0.0;
    // (3) to (5) c, the openings, s and sp.
    const auto compact_error = [](double input_error) {
        const double smoothed = 18.0 * u + input_error;
        return smoothed + input_error + 3.0 * u;
    };
    const double sigma = compact_error(iota);
    // (6) to (9) q, its spread, W and p.
    const double theta = compact_error(iota_share) + iota_share + 6.0 * u;
    const double omega = theta / 0.3 + 13.0 * u;
    const double pi = omega + sigma + 5.5 * u;
    // (10) d, and (11) the sharpened value.
    double difference = iota + (g + iota) + 2.0 * u;
    double largest = 1.0;
    if (rules.protection > 0.0) {
        difference += 2.0 * pi + g + 6.0 * u;
        largest = 2.0;
    }
    double value =
        iota + a * difference + a * (5.0 * largest + 0.5) * u + 2.5 * u * (1.0 + a * largest);
    // (12) The deringing.
    if (rules.deringing > 0.0) {
        value += a * (sigma + g) + (1.0 + a) * sigma + (10.0 * a + 5.0) * u + (7.0 * a + 2.0) * u;
    }
    // (13) The change of the channels with Brightness only.
    if (!brightness) {
        return value;
    }
    return 3.0 * value + (1.0 + a) * (3.0 * iota + 22.5 * u);
}

Image fast_unsharp_mask_on_gpu(const Image& input, const SymmetricKernel& kernel,
                               const UnsharpRules& rules, const ExecutionContext& context) {
    check_kernel(kernel, "fast_unsharp_mask_on_gpu");
    const NormalisedPlanes normalised = normalised_planes(input, context.part(0.0, scanning_share));
    const bool masked = masked_run(rules, input.channels(), normalised);
    if (fast_unsharp_mask_bound(rules, kernel.reach(), input.channels(), masked) >
            fast_unsharp_mask_tolerance ||
        (rules.protection > 0.0 && normalised.tiny)) {
        // The exact kernel, without finding the planes with special values again; the caller's
        // record says so (GpuUse::reference_kernel).
        if (context.gpu.use != nullptr) {
            context.gpu.use->reference_kernel.store(true);
        }
        return exact_unsharp_mask(input, kernel, rules, normalised,
                                  context.part(scanning_share, 1.0));
    }
    const Program program = Builder(rules, kernel.reach(), input.channels(), masked, false)
                                .build(guard_for(input, rules, context));
    std::vector<std::uint32_t> constants = program.words();
    FastKernelParameters parameters;
    parameters.rules = rule_bits(rules);
    parameters.gaussian_count = static_cast<std::uint32_t>(kernel.weights.size());
    parameters.gaussian_offset = static_cast<std::uint32_t>(constants.size());
    for (const double weight : kernel.weights) {
        constants.push_back(std::bit_cast<std::uint32_t>(static_cast<float>(weight)));
    }
    parameters.starlet_offset = static_cast<std::uint32_t>(constants.size());
    for (const double weight : starlet_kernel(0).weights) {
        constants.push_back(std::bit_cast<std::uint32_t>(static_cast<float>(weight)));
    }
    parameters.normalised_offset = static_cast<std::uint32_t>(constants.size());
    constants.insert(constants.end(), normalised.words.begin(), normalised.words.end());
    parameters.amount = static_cast<float>(rules.amount);
    parameters.threshold = static_cast<float>(rules.threshold);
    parameters.deringing = static_cast<float>(rules.deringing);
    parameters.protection = static_cast<float>(rules.protection);
    parameters.amount_plus_one = static_cast<float>(1.0 + rules.amount);
    const std::vector<std::vector<std::byte>> blocks{tile_parameters(parameters)};
    const TileKernel tile_kernel{.name = "unsharp_mask_fast",
                                 .source = kernels::unsharp_mask_fast,
                                 .margin = program.margin(),
                                 .passes = program.passes(),
                                 .scratch_planes = program.planes(),
                                 .constants = constants};
    return run_tile_kernel(input, tile_kernel, blocks, context.part(scanning_share, 1.0));
}

} // namespace starbench::detail
