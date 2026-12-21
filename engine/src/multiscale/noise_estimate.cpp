// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/noise_estimate.h"

#include "multiscale/starlet.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "statistics_range.h"

#include <starbench/statistics.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

/// k: a coefficient is significant from k noise widths of its layer on.
constexpr double support_k = 3.0;

/// The most layers of the support, and the fewest.
constexpr std::size_t most_layers = 4;
constexpr std::size_t fewest_layers = 2;

/// c_J for J = 2, 3, 4 (the top of noise_estimate.h).
constexpr std::array<double, 3> narrowing{0.9852885, 0.9852975, 0.9852979};

/// Side of a tile, and tiles per block of the parallel loops.
constexpr std::size_t tile_side = 256;
constexpr std::size_t tiles_per_block = 4;

/// Margins of c_0 .. c_4 around a tile: c_j+1 needs c_j within 2 * 2^j samples.
constexpr std::array<std::size_t, most_layers + 1> margins{30, 28, 24, 16, 0};

/// The bins of m_J / sigma_0: bins_per_width per seed width, up to widths seed widths; the
/// search stays below widths / k seed widths.
constexpr std::size_t bins_per_width = 128;
constexpr std::size_t widths = 16;
constexpr std::size_t bin_count = bins_per_width * widths;
constexpr double search_limit = static_cast<double>(widths) / support_k;

/// q = w_1 / e_0 in units of sigma_0 / q_per_width. Within the bins |q| <= 16 * 1024 + 1, so q^2
/// < 2^29 and the sums of up to 2^34 samples fit in 64 bits. Beyond the bins q is limited to
/// q_limit (its sums there are not used).
constexpr double q_per_width = 1024.0;
constexpr float q_limit = 4194304.0F; // 2^22

/// Adding and subtracting 1.5 * 2^23 rounds a float below 2^22 in magnitude to an integer, to
/// nearest with ties to even.
constexpr float rounding = 12582912.0F;

/// The fewest samples outside the support.
constexpr std::size_t minimum_kept_count = 64;

/// The search: steps of the plain iteration before bisection takes over, and evaluations in all.
constexpr int plain_steps = 40;
constexpr int most_evaluations = 300;

/// Usable lattice samples below which the seed is taken from all samples.
constexpr std::size_t lattice_minimum = 1024;

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = std::size_t{1} << 16U;

/// The B3 filter: centre, at +-spacing and at +-2 spacing; all exact in single precision.
constexpr float h0 = 0.375F;
constexpr float h1 = 0.25F;
constexpr float h2 = 0.0625F;

/// Added to the sums of the weights of the normalised convolution, to divide by something.
constexpr float tiny_weight = 0x1p-60F;

/// The bins of one number of layers: the samples and the sums of q and q^2 of each, bin_count
/// bins, one for the samples beyond them (whose sums are not used) and one for unusable samples.
struct Bins {
    std::vector<std::uint64_t> count = std::vector<std::uint64_t>(bin_count + 2, 0);
    std::vector<std::int64_t> sum = std::vector<std::int64_t>(bin_count + 2, 0);
    std::vector<std::uint64_t> squares = std::vector<std::uint64_t>(bin_count + 2, 0);

    void add(const Bins& other) {
        for (std::size_t b = 0; b < count.size(); ++b) {
            count[b] += other.count[b];
            sum[b] += other.sum[b];
            squares[b] += other.squares[b];
        }
    }
};

/// The bins of the three numbers of layers, J = 2, 3, 4 at index J - 2.
using Histograms = std::array<Bins, 3>;

/// A sample of the exact search: m_J / sigma_0 and q.
struct Gathered {
    float t = 0.0F;
    std::int32_t q = 0;

    friend bool operator<(const Gathered& a, const Gathered& b) {
        return a.t < b.t || (a.t == b.t && a.q < b.q);
    }
};

/// One row pass of the B3 filter with spacing s over rows samples: out (width out_width) from in
/// (row stride in_stride, out_width + 4 s samples used per row).
void row_pass(const float* __restrict__ in, std::size_t in_stride, float* __restrict__ out,
              std::size_t out_width, std::size_t rows, std::size_t s) {
    for (std::size_t y = 0; y < rows; ++y) {
        const float* a = in + y * in_stride;
        float* o = out + y * out_width;
        for (std::size_t x = 0; x < out_width; ++x) {
            o[x] = h0 * a[x + 2 * s] + h1 * (a[x + s] + a[x + 3 * s]) + h2 * (a[x] + a[x + 4 * s]);
        }
    }
}

/// One column pass of the B3 filter with spacing s: rows_out rows of width from in (rows_out +
/// 4 s rows of the same width).
void column_pass(const float* __restrict__ in, float* __restrict__ out, std::size_t width,
                 std::size_t rows_out, std::size_t s) {
    for (std::size_t y = 0; y < rows_out; ++y) {
        const float* r0 = in + y * width;
        const float* r1 = r0 + s * width;
        const float* r2 = r0 + 2 * s * width;
        const float* r3 = r0 + 3 * s * width;
        const float* r4 = r0 + 4 * s * width;
        float* o = out + y * width;
        for (std::size_t x = 0; x < width; ++x) {
            o[x] = h0 * r2[x] + h1 * (r1[x] + r3[x]) + h2 * (r0[x] + r4[x]);
        }
    }
}

/// The column pass of a normalised convolution: the sums of the values over the sums of the
/// weights, 0 where no weight is in reach.
void column_pass_normalised(const float* __restrict__ values, const float* __restrict__ weights,
                            float* __restrict__ out, std::size_t width, std::size_t rows_out,
                            std::size_t s) {
    for (std::size_t y = 0; y < rows_out; ++y) {
        float* o = out + y * width;
        for (std::size_t x = 0; x < width; ++x) {
            const std::size_t i = y * width + x;
            const std::size_t d = s * width;
            const float v = h0 * values[i + 2 * d] + h1 * (values[i + d] + values[i + 3 * d]) +
                            h2 * (values[i] + values[i + 4 * d]);
            const float w = h0 * weights[i + 2 * d] + h1 * (weights[i + d] + weights[i + 3 * d]) +
                            h2 * (weights[i] + weights[i + 4 * d]);
            // A weight in reach is at least 1/256, which tiny does not change; where none is,
            // no value is either, and 0 / tiny = 0.
            o[x] = v / (w + tiny_weight);
        }
    }
}

/// out = a * b.
void multiply(const float* __restrict__ a, const float* __restrict__ b, float* __restrict__ out,
              std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        out[i] = a[i] * b[i];
    }
}

/// x = w_1 / e_0 and m = |x| for a row of the first layer.
void first_detail(const float* __restrict__ c, const float* __restrict__ n, float* __restrict__ x,
                  float* __restrict__ m, std::size_t width, float inverse) {
    for (std::size_t i = 0; i < width; ++i) {
        x[i] = (c[i] - n[i]) * inverse;
        m[i] = std::abs(x[i]);
    }
}

/// m = max(m, |w_j| / e_j) and t = m / sigma_0 for a row of a further layer.
void next_detail(const float* __restrict__ c, const float* __restrict__ n, float* __restrict__ m,
                 float* __restrict__ t, std::size_t width, float inverse, float seed) {
    for (std::size_t i = 0; i < width; ++i) {
        const float w = std::abs(c[i] - n[i]) * inverse;
        m[i] = m[i] < w ? w : m[i];
        t[i] = m[i] * seed;
    }
}

/// The same for the last layer, whose t replaces m.
void last_detail(const float* __restrict__ c, const float* __restrict__ n, float* __restrict__ m,
                 std::size_t width, float inverse, float seed) {
    for (std::size_t i = 0; i < width; ++i) {
        const float w = std::abs(c[i] - n[i]) * inverse;
        m[i] = (m[i] < w ? w : m[i]) * seed;
    }
}

/// The plane, its size and mask, and the factors of the significance.
struct Source {
    std::span<const float> plane;
    PlaneSize size;
    std::span<const std::uint8_t> usable;
    /// 1 / e_j.
    std::array<float, most_layers> inverse_factors{};
    /// 1 / sigma_0 and q_per_width / sigma_0.
    float inverse_seed = 0.0F;
    float q_scale = 0.0F;
    /// Kept working memory, if any.
    NoiseWorkspace::Parts* workspace = nullptr;
};

/// The layers of one tile at a time, in working memory of its own (one per thread).
class TileLayers {
  public:
    explicit TileLayers(const Source& source) { prepare(source); }

    /// Makes the working memory for the source, all zero as it is when made, in the memory it
    /// holds from before where that suffices.
    void prepare(const Source& source) {
        source_ = &source;
        const std::size_t region = (tile_side + 2 * margins[0]) * (tile_side + 2 * margins[0]);
        current_.assign(region, 0.0F);
        next_.assign(region, 0.0F);
        rows_.assign(region, 0.0F);
        if (!source.usable.empty()) {
            weights_.assign(region, 0.0F);
            values_.assign(region, 0.0F);
            weight_rows_.assign(region, 0.0F);
        }
        x_.assign(tile_side * tile_side, 0.0F);
        for (auto& t : t_) {
            t.assign(tile_side * tile_side, 0.0F);
        }
        use_.assign(tile_side * tile_side, std::uint8_t{0});
    }

    /// Computes tile index (row after row of tiles): x = w_1 / e_0, t_J = m_J / sigma_0 and
    /// whether each sample is usable.
    void compute(std::size_t index) {
        const PlaneSize size = source_->size;
        const std::size_t across = (size.width + tile_side - 1) / tile_side;
        x0_ = (index % across) * tile_side;
        y0_ = (index / across) * tile_side;
        width_ = std::min(tile_side, size.width - x0_);
        height_ = std::min(tile_side, size.height - y0_);
        // A tile whose region is usable throughout gives the same samples without the weights:
        // they sum to 1 exactly.
        const bool masked = !load();
        for (std::size_t j = 0; j < most_layers; ++j) {
            const std::size_t s = std::size_t{1} << j;
            const std::size_t in_width = width_ + 2 * margins[j];
            const std::size_t in_height = height_ + 2 * margins[j];
            const std::size_t out_width = width_ + 2 * margins[j + 1];
            const std::size_t out_height = height_ + 2 * margins[j + 1];
            if (masked) {
                // The values times their certainty (finite: load sets unusable samples to 0, and
                // every smoothed plane is finite), and the certainty of c_j's region.
                const std::size_t inset = margins[0] - margins[j];
                const std::size_t full_width = width_ + 2 * margins[0];
                for (std::size_t y = 0; y < in_height; ++y) {
                    const float* c = current_.data() + y * in_width;
                    const float* u = weights_.data() + (y + inset) * full_width + inset;
                    multiply(c, u, values_.data() + y * in_width, in_width);
                }
                row_pass(values_.data(), in_width, rows_.data(), out_width, in_height, s);
                row_pass(weights_.data() + inset * full_width + inset, full_width,
                         weight_rows_.data(), out_width, in_height, s);
                column_pass_normalised(rows_.data(), weight_rows_.data(), next_.data(), out_width,
                                       out_height, s);
            } else {
                row_pass(current_.data(), in_width, rows_.data(), out_width, in_height, s);
                column_pass(rows_.data(), next_.data(), out_width, out_height, s);
            }
            details(j, in_width, out_width);
            std::swap(current_, next_);
        }
    }

    [[nodiscard]] std::size_t width() const noexcept { return width_; }
    [[nodiscard]] std::size_t height() const noexcept { return height_; }
    [[nodiscard]] const std::vector<float>& x() const noexcept { return x_; }
    /// t_J for J = 2, 3, 4 at index J - 2.
    [[nodiscard]] const std::vector<float>& t(std::size_t layers) const noexcept {
        return t_[layers - fewest_layers];
    }
    [[nodiscard]] const std::vector<std::uint8_t>& use() const noexcept { return use_; }

    /// The working memory it holds.
    [[nodiscard]] std::size_t bytes() const noexcept {
        std::size_t floats = current_.capacity() + next_.capacity() + rows_.capacity() +
                             weights_.capacity() + values_.capacity() + weight_rows_.capacity() +
                             x_.capacity();
        for (const auto& t : t_) {
            floats += t.capacity();
        }
        return floats * sizeof(float) + columns_.capacity() * sizeof(std::size_t) + use_.capacity();
    }

  private:
    /// c_0 over the tile and its margin, by the mirror rule; with a mask its certainty too.
    /// Whether every sample of the region is usable.
    bool load() {
        const PlaneSize size = source_->size;
        const std::size_t m = margins[0];
        const std::size_t full_width = width_ + 2 * m;
        const std::size_t full_height = height_ + 2 * m;
        columns_.resize(full_width);
        for (std::size_t x = 0; x < full_width; ++x) {
            columns_[x] = mirror_index(
                static_cast<std::ptrdiff_t>(x0_ + x) - static_cast<std::ptrdiff_t>(m), size.width);
        }
        const bool inside = x0_ >= m && x0_ + width_ + m <= size.width;
        const bool masked = !source_->usable.empty();
        bool all = true;
        for (std::size_t y = 0; y < full_height; ++y) {
            const std::size_t row = mirror_index(
                static_cast<std::ptrdiff_t>(y0_ + y) - static_cast<std::ptrdiff_t>(m), size.height);
            const float* source_row = source_->plane.data() + row * size.width;
            float* out = current_.data() + y * full_width;
            if (inside) {
                std::copy_n(source_row + (x0_ - m), full_width, out);
            } else {
                for (std::size_t x = 0; x < full_width; ++x) {
                    out[x] = source_row[columns_[x]];
                }
            }
            if (masked) {
                const std::uint8_t* mask_row = source_->usable.data() + row * size.width;
                float* u = weights_.data() + y * full_width;
                std::uint8_t every = 1;
                if (inside) {
                    const std::uint8_t* from = mask_row + (x0_ - m);
                    for (std::size_t x = 0; x < full_width; ++x) {
                        every &= static_cast<std::uint8_t>(from[x] != 0);
                        u[x] = from[x] != 0 ? 1.0F : 0.0F;
                    }
                } else {
                    for (std::size_t x = 0; x < full_width; ++x) {
                        every &= static_cast<std::uint8_t>(mask_row[columns_[x]] != 0);
                        u[x] = mask_row[columns_[x]] != 0 ? 1.0F : 0.0F;
                    }
                }
                if (every == 0) {
                    // Unusable samples take no part: 0 keeps the products with their
                    // certainty finite.
                    for (std::size_t x = 0; x < full_width; ++x) {
                        out[x] = u[x] != 0.0F ? out[x] : 0.0F;
                    }
                }
                all = all && every != 0;
            }
        }
        for (std::size_t y = 0; y < height_; ++y) {
            for (std::size_t x = 0; x < width_; ++x) {
                use_[y * width_ + x] =
                    masked ? source_->usable[(y0_ + y) * size.width + x0_ + x] : std::uint8_t{1};
            }
        }
        return all;
    }

    /// Layer j + 1 = c_j - c_j+1 over the tile: x for j = 0, the significance for j > 0.
    void details(std::size_t j, std::size_t in_width, std::size_t out_width) {
        const std::size_t a = margins[j];
        const std::size_t b = margins[j + 1];
        const float inverse = source_->inverse_factors[j];
        const float seed = source_->inverse_seed;
        for (std::size_t y = 0; y < height_; ++y) {
            const float* c = current_.data() + (y + a) * in_width + a;
            const float* n = next_.data() + (y + b) * out_width + b;
            float* m = significance_row(y);
            if (j == 0) {
                first_detail(c, n, x_.data() + y * width_, m, width_, inverse);
            } else if (j + 1 < most_layers) {
                next_detail(c, n, m, t_[j - 1].data() + y * width_, width_, inverse, seed);
            } else {
                last_detail(c, n, m, width_, inverse, seed);
            }
        }
    }

    /// The running maximum m over the layers so far: held in t_J of the last J (written last).
    float* significance_row(std::size_t y) { return t_[2].data() + y * width_; }

    const Source* source_ = nullptr;
    std::size_t x0_ = 0;
    std::size_t y0_ = 0;
    std::size_t width_ = 0;
    std::size_t height_ = 0;
    std::vector<std::size_t> columns_;
    std::vector<float> current_;
    std::vector<float> next_;
    std::vector<float> rows_;
    std::vector<float> weights_;
    std::vector<float> values_;
    std::vector<float> weight_rows_;
    std::vector<float> x_;
    std::array<std::vector<float>, 3> t_;
    std::vector<std::uint8_t> use_;
};

} // namespace

struct NoiseWorkspace::Parts {
    std::vector<std::unique_ptr<TileLayers>> tiles;
    std::vector<float> lattice;
};

NoiseWorkspace::NoiseWorkspace() : parts_(std::make_unique<Parts>()) {}
NoiseWorkspace::~NoiseWorkspace() = default;
NoiseWorkspace::NoiseWorkspace(NoiseWorkspace&&) noexcept = default;
NoiseWorkspace& NoiseWorkspace::operator=(NoiseWorkspace&&) noexcept = default;

std::size_t NoiseWorkspace::bytes() const noexcept {
    std::size_t bytes = parts_->lattice.capacity() * sizeof(float);
    for (const auto& tile : parts_->tiles) {
        bytes += tile ? tile->bytes() : 0;
    }
    return bytes;
}

namespace {

/// Calls visit(state, layers, begin, end) for every block of tiles begin .. end - 1 (row after
/// row of tiles), on the threads of the context, and then finish(state) once on each thread that
/// took part. Each thread makes its working memory for one tile and its State once rather than
/// for every block, since many threads asking the system for fresh memory at once wait for each
/// other. visit computes each tile with layers.compute. Which thread takes which block is not
/// defined; results that are sums of integers or are sorted do not depend on it. Progress is
/// reported from the calling thread, as parallel_for reports it.
template <typename State>
void for_each_tile_block(const Source& source, const ExecutionContext& context,
                         const std::function<void(State& state, TileLayers& layers,
                                                  std::size_t begin, std::size_t end)>& visit,
                         const std::function<void(State& state)>& finish) {
    const PlaneSize size = source.size;
    const std::size_t across = (size.width + tile_side - 1) / tile_side;
    const std::size_t down = (size.height + tile_side - 1) / tile_side;
    const std::size_t tiles = across * down;
    const std::size_t blocks = (tiles + tiles_per_block - 1) / tiles_per_block;
    const std::size_t workers = std::min<std::size_t>(blocks, std::max(context.thread_count(), 1U));
    std::atomic<std::size_t> next{0};
    std::atomic<std::size_t> done{0};
    std::atomic<bool> stop{false};
    const std::thread::id caller = std::this_thread::get_id();
    ExecutionContext quiet = context;
    quiet.progress = {};
    if (source.workspace != nullptr && source.workspace->tiles.size() < workers) {
        source.workspace->tiles.resize(workers);
    }
    // Block p is the p-th thread's: so are the tiles' buffers of a workspace.
    parallel_for(workers, 1, quiet, [&](std::size_t participant, std::size_t) {
        std::optional<TileLayers> own;
        TileLayers* kept = nullptr;
        if (source.workspace != nullptr) {
            std::unique_ptr<TileLayers>& held = source.workspace->tiles[participant];
            if (held) {
                held->prepare(source);
            } else {
                held = std::make_unique<TileLayers>(source);
            }
            kept = held.get();
        } else {
            kept = &own.emplace(source);
        }
        TileLayers& layers = *kept;
        State state;
        try {
            while (!stop.load(std::memory_order_relaxed) && !context.cancel_requested()) {
                const std::size_t block = next.fetch_add(1, std::memory_order_relaxed);
                if (block >= blocks) {
                    break;
                }
                const std::size_t begin = block * tiles_per_block;
                visit(state, layers, begin, std::min(begin + tiles_per_block, tiles));
                const std::size_t finished = done.fetch_add(1, std::memory_order_relaxed) + 1;
                if (std::this_thread::get_id() == caller) {
                    context.report_progress(static_cast<double>(finished) /
                                            static_cast<double>(blocks));
                }
            }
        } catch (...) {
            stop.store(true, std::memory_order_relaxed);
            throw;
        }
        finish(state);
    });
    if (done.load() != blocks) {
        throw ProcessCancelled();
    }
    context.report_progress(1.0);
}

/// The bin of t, or bin_count for a t beyond the bins (or not finite).
std::uint32_t bin_of(float t) {
    // t * bins_per_width is exact; the bin b of t holds b <= t * bins_per_width < b + 1.
    return t < static_cast<float>(widths)
               ? static_cast<std::uint32_t>(t * static_cast<float>(bins_per_width))
               : static_cast<std::uint32_t>(bin_count);
}

/// q of x: x times q_scale rounded to an integer, 0 beyond q_limit (or if not finite).
std::int32_t q_of(float x, float q_scale) {
    float v = x * q_scale;
    v = v > -q_limit && v < q_limit ? v : 0.0F;
    return static_cast<std::int32_t>((v + rounding) - rounding);
}

/// The first pass: the bins of all three numbers of layers.
Histograms count_bins(const Source& source, const ExecutionContext& context) {
    // The bins of a thread: the three sums of a bin side by side, so that a sample touches one
    // place of memory per number of layers rather than three.
    struct Bin {
        std::uint64_t count = 0;
        std::int64_t sum = 0;
        std::uint64_t squares = 0;
    };
    struct Local {
        std::array<std::vector<Bin>, 3> bins{std::vector<Bin>(bin_count + 2),
                                             std::vector<Bin>(bin_count + 2),
                                             std::vector<Bin>(bin_count + 2)};
    };
    Histograms histograms;
    std::mutex mutex;
    for_each_tile_block<Local>(
        source, context,
        [&](Local& local, TileLayers& layers, std::size_t begin, std::size_t end) {
            Bin* two = local.bins[0].data();
            Bin* three = local.bins[1].data();
            Bin* four = local.bins[2].data();
            for (std::size_t index = begin; index < end; ++index) {
                layers.compute(index);
                const std::size_t count = layers.width() * layers.height();
                const float* x = layers.x().data();
                const std::uint8_t* use = layers.use().data();
                const float* t2 = layers.t(2).data();
                const float* t3 = layers.t(3).data();
                const float* t4 = layers.t(4).data();
                static_assert(fewest_layers == 2 && most_layers == 4);
                constexpr auto unusable = static_cast<std::uint32_t>(bin_count + 1);
                for (std::size_t i = 0; i < count; ++i) {
                    const std::int32_t q = q_of(x[i], source.q_scale);
                    const auto square = static_cast<std::uint64_t>(static_cast<std::int64_t>(q) *
                                                                   static_cast<std::int64_t>(q));
                    const bool usable = use[i] != 0;
                    const std::uint32_t b2 = usable ? bin_of(t2[i]) : unusable;
                    const std::uint32_t b3 = usable ? bin_of(t3[i]) : unusable;
                    const std::uint32_t b4 = usable ? bin_of(t4[i]) : unusable;
                    ++two[b2].count;
                    two[b2].sum += q;
                    two[b2].squares += square;
                    ++three[b3].count;
                    three[b3].sum += q;
                    three[b3].squares += square;
                    ++four[b4].count;
                    four[b4].sum += q;
                    four[b4].squares += square;
                }
            }
        },
        [&](Local& local) {
            // Sums of integers: the order of the blocks does not matter.
            const std::lock_guard lock(mutex);
            for (std::size_t k = 0; k < histograms.size(); ++k) {
                Bins& target = histograms[k];
                const std::vector<Bin>& part = local.bins[k];
                for (std::size_t b = 0; b < part.size(); ++b) {
                    target.count[b] += part[b].count;
                    target.sum[b] += part[b].sum;
                    target.squares[b] += part[b].squares;
                }
            }
        });
    return histograms;
}

/// The exact search's pass: m_J / sigma_0 and q of every usable sample, sorted.
std::vector<Gathered> gather(const Source& source, std::size_t layers,
                             const ExecutionContext& context) {
    std::vector<Gathered> gathered;
    std::mutex mutex;
    for_each_tile_block<std::vector<Gathered>>(
        source, context,
        [&](std::vector<Gathered>& local, TileLayers& tile, std::size_t begin, std::size_t end) {
            for (std::size_t index = begin; index < end; ++index) {
                tile.compute(index);
                const std::size_t count = tile.width() * tile.height();
                const auto& x = tile.x();
                const auto& t = tile.t(layers);
                const auto& use = tile.use();
                for (std::size_t i = 0; i < count; ++i) {
                    if (use[i] != 0) {
                        local.push_back(Gathered{.t = t[i], .q = q_of(x[i], source.q_scale)});
                    }
                }
            }
        },
        [&](std::vector<Gathered>& local) {
            const std::lock_guard lock(mutex);
            gathered.insert(gathered.end(), local.begin(), local.end());
        });
    // Sorted, the order of the blocks does not matter.
    std::sort(gathered.begin(), gathered.end());
    return gathered;
}

/// Samples and sums of q and q^2 of a selection, in double precision.
struct Totals {
    double count = 0.0;
    double sum = 0.0;
    double squares = 0.0;
};

/// f_J from the totals of the samples outside the support.
double standard_deviation(const Totals& totals, double seed, std::size_t layers) {
    if (totals.count < 2.0) {
        return 0.0;
    }
    const double mean = totals.sum / totals.count;
    const double variance = std::max(0.0, totals.squares / totals.count - mean * mean);
    return std::sqrt(variance) * seed / q_per_width / narrowing[layers - fewest_layers];
}

/// Where f crosses the identity (step 4 at the top of noise_estimate.h), searched from the seed
/// below upper: the plain iteration while it stays within the bracket found so far, bisection of
/// the bracket otherwise and after plain_steps steps.
std::optional<double> crossing(const std::function<double(double)>& f, double seed, double upper) {
    double lo = 0.0;   // f above the identity here (or 0)
    double hi = upper; // with checked, f at or below the identity here
    bool checked = false;
    double s = seed;
    for (int evaluation = 0; evaluation < most_evaluations; ++evaluation) {
        const double v = f(s);
        if (v == s) {
            return s;
        }
        if (v > s) {
            if (!checked && s >= upper) {
                return std::nullopt; // above the identity up to the end of the range
            }
            lo = s;
        } else {
            hi = s;
            checked = true;
        }
        if (checked && hi - lo <= noise_search_tolerance * hi) {
            return 0.5 * (lo + hi);
        }
        double next = v;
        if (evaluation >= plain_steps || !(next > lo && next < hi)) {
            next = checked ? 0.5 * (lo + hi) : hi;
        }
        s = next;
    }
    return std::nullopt;
}

/// Cumulative bins: totals of the bins below b at index b.
struct Cumulative {
    std::vector<std::uint64_t> count;
    std::vector<std::int64_t> sum;
    std::vector<std::uint64_t> squares;

    explicit Cumulative(const Bins& bins)
        : count(bin_count + 1, 0), sum(bin_count + 1, 0), squares(bin_count + 1, 0) {
        for (std::size_t b = 0; b < bin_count; ++b) {
            count[b + 1] = count[b] + bins.count[b];
            sum[b + 1] = sum[b] + bins.sum[b];
            squares[b + 1] = squares[b] + bins.squares[b];
        }
    }
};

/// A search's result: the estimate and the samples outside the support there.
struct Found {
    double sigma = 0.0;
    double kept = 0.0;
};

/// The search on the bins, the bin at the cut counted in proportion.
std::optional<Found> search_bins(const Bins& bins, double seed, std::size_t layers) {
    const Cumulative cumulative(bins);
    const auto totals = [&](double sigma) {
        const double position = std::min(support_k * sigma / seed, static_cast<double>(widths)) *
                                static_cast<double>(bins_per_width);
        const auto b = std::min(static_cast<std::size_t>(position), bin_count);
        const double part = b < bin_count ? position - static_cast<double>(b) : 0.0;
        Totals result{.count = static_cast<double>(cumulative.count[b]),
                      .sum = static_cast<double>(cumulative.sum[b]),
                      .squares = static_cast<double>(cumulative.squares[b])};
        if (b < bin_count) {
            result.count += part * static_cast<double>(bins.count[b]);
            result.sum += part * static_cast<double>(bins.sum[b]);
            result.squares += part * static_cast<double>(bins.squares[b]);
        }
        return result;
    };
    const auto found =
        crossing([&](double sigma) { return standard_deviation(totals(sigma), seed, layers); },
                 seed, search_limit * seed);
    if (!found) {
        return std::nullopt;
    }
    return Found{.sigma = *found, .kept = totals(*found).count};
}

/// The exact search on every usable sample.
std::optional<Found> search_exact(const Source& source, double seed, std::size_t layers,
                                  const ExecutionContext& context) {
    const std::vector<Gathered> gathered = gather(source, layers, context);
    // Totals of the first k samples at index k.
    std::vector<std::int64_t> sums(gathered.size() + 1, 0);
    std::vector<std::uint64_t> squares(gathered.size() + 1, 0);
    for (std::size_t k = 0; k < gathered.size(); ++k) {
        const std::int64_t q = gathered[k].q;
        sums[k + 1] = sums[k] + q;
        squares[k + 1] = squares[k] + static_cast<std::uint64_t>(q * q);
    }
    const auto totals = [&](double sigma) {
        // The samples with m_J / sigma_0 < 3 sigma / sigma_0.
        const double cut = support_k * sigma / seed;
        const auto end =
            std::partition_point(gathered.begin(), gathered.end(), [cut](const Gathered& g) {
                return static_cast<double>(g.t) < cut;
            });
        const auto k = static_cast<std::size_t>(end - gathered.begin());
        return Totals{.count = static_cast<double>(k),
                      .sum = static_cast<double>(sums[k]),
                      .squares = static_cast<double>(squares[k])};
    };
    const auto found =
        crossing([&](double sigma) { return standard_deviation(totals(sigma), seed, layers); },
                 seed, search_limit * seed);
    if (!found) {
        return std::nullopt;
    }
    return Found{.sigma = *found, .kept = totals(*found).count};
}

/// The first-layer MAD (estimate_noise) over all usable samples.
double first_layer_mad(std::span<const float> plane, PlaneSize size,
                       std::span<const std::uint8_t> usable, const ExecutionContext& context) {
    PlaneBuffer coarser(size.count());
    std::vector<float> denominators;
    smooth_plane(plane, coarser, size, starlet_kernel(0), usable, denominators,
                 context.part(0.0, 0.5));
    PlaneBuffer scratch(size.count());
    return estimate_noise(plane, coarser, usable, scratch, context.part(0.5, 1.0));
}

/// c_1 at one sample, by the two-dimensional B3 filter with the mirror rule, normalised over the
/// usable samples, in double precision.
double smoothed_at(std::span<const float> plane, PlaneSize size,
                   std::span<const std::uint8_t> usable, std::size_t x, std::size_t y) {
    constexpr std::array<double, 5> h{1.0 / 16.0, 4.0 / 16.0, 6.0 / 16.0, 4.0 / 16.0, 1.0 / 16.0};
    if (usable.empty() && x >= 2 && y >= 2 && x + 2 < size.width && y + 2 < size.height) {
        double sum = 0.0;
        for (std::size_t l = 0; l < 5; ++l) {
            const float* row = plane.data() + (y + l - 2) * size.width + x - 2;
            double line = 0.0;
            for (std::size_t k = 0; k < 5; ++k) {
                line += h[k] * static_cast<double>(row[k]);
            }
            sum += h[l] * line;
        }
        return sum;
    }
    double sum = 0.0;
    double weight = 0.0;
    for (std::size_t l = 0; l < 5; ++l) {
        const std::size_t yy = mirror_index(static_cast<std::ptrdiff_t>(y + l) - 2, size.height);
        for (std::size_t k = 0; k < 5; ++k) {
            const std::size_t xx = mirror_index(static_cast<std::ptrdiff_t>(x + k) - 2, size.width);
            const std::size_t i = yy * size.width + xx;
            if (!usable.empty() && usable[i] == 0) {
                continue;
            }
            sum += h[k] * h[l] * static_cast<double>(plane[i]);
            weight += h[k] * h[l];
        }
    }
    return weight > 0.0 ? sum / weight : 0.0;
}

/// The seed from a lattice of every s-th sample of every s-th row; 0 if the lattice holds fewer
/// than lattice_minimum usable samples or no deviation.
double lattice_seed(std::span<const float> plane, PlaneSize size,
                    std::span<const std::uint8_t> usable, std::size_t s,
                    const ExecutionContext& context, NoiseWorkspace::Parts* workspace) {
    const std::size_t across = (size.width - s / 2 + s - 1) / s;
    const std::size_t down = (size.height - s / 2 + s - 1) / s;
    // Every element is written below.
    std::vector<float> own;
    std::vector<float>& details = workspace != nullptr ? workspace->lattice : own;
    details.resize(across * down);
    parallel_for(down, 16, context.part(0.0, 0.5), [&](std::size_t begin, std::size_t end) {
        for (std::size_t r = begin; r < end; ++r) {
            const std::size_t y = s / 2 + r * s;
            for (std::size_t c = 0; c < across; ++c) {
                const std::size_t x = s / 2 + c * s;
                const std::size_t i = y * size.width + x;
                details[r * across + c] = usable.empty() || usable[i] != 0
                                              ? float_result(static_cast<double>(plane[i]) -
                                                             smoothed_at(plane, size, usable, x, y))
                                              : std::numeric_limits<float>::quiet_NaN();
            }
        }
    });
    const RangeStatistics statistics =
        range_statistics(details, -std::numeric_limits<float>::max(),
                         std::numeric_limits<float>::max(), context.part(0.5, 1.0));
    if (statistics.count < lattice_minimum || !(statistics.mad > 0.0)) {
        return 0.0;
    }
    return mad_to_standard_deviation * statistics.mad / starlet_noise_factor(0);
}

std::size_t usable_count(std::span<const std::uint8_t> usable, std::size_t count,
                         const ExecutionContext& context) {
    if (usable.empty()) {
        return count;
    }
    const std::size_t blocks = (count + samples_per_block - 1) / samples_per_block;
    std::vector<std::size_t> counts(blocks, 0);
    parallel_for(count, samples_per_block, context, [&](std::size_t begin, std::size_t end) {
        counts[begin / samples_per_block] = static_cast<std::size_t>(
            std::count_if(usable.begin() + static_cast<std::ptrdiff_t>(begin),
                          usable.begin() + static_cast<std::ptrdiff_t>(end),
                          [](std::uint8_t u) { return u != 0; }));
    });
    std::size_t total = 0;
    for (const std::size_t c : counts) {
        total += c;
    }
    return total;
}

} // namespace

std::size_t noise_support_memory(PlaneSize size, bool masked, unsigned threads) noexcept {
    const std::size_t across = (size.width + tile_side - 1) / tile_side;
    const std::size_t down = (size.height + tile_side - 1) / tile_side;
    const std::size_t blocks = (across * down + tiles_per_block - 1) / tiles_per_block;
    const std::size_t workers = std::min<std::size_t>(blocks, std::max(threads, 1U));
    // TileLayers::prepare and load, and the bins of count_bins (three sums of 8 bytes).
    const std::size_t full = tile_side + 2 * margins[0];
    const std::size_t tile = full * full * (masked ? 6 : 3) * sizeof(float) +
                             tile_side * tile_side * (4 * sizeof(float) + 1) +
                             full * sizeof(std::size_t) + 3 * (bin_count + 2) * 24;
    // The lattice holds about noise_lattice_samples; the exact search a sample and two sums for
    // each usable sample; the bins of the three numbers of layers and their running sums.
    const std::size_t lattice = 2 * std::min(size.count(), noise_lattice_samples) * sizeof(float);
    const std::size_t exact =
        std::min(size.count(), noise_exact_samples) * (sizeof(Gathered) + 2 * sizeof(std::int64_t));
    const std::size_t bins = 4 * 3 * (bin_count + 2) * sizeof(std::uint64_t);
    // first_layer_mad: the smoothed plane and the details, and the sums of the weights.
    const std::size_t planes = size.count() * (masked ? 3 : 2) * sizeof(float);
    return workers * tile + lattice + exact + bins + planes;
}

NoiseEstimate estimate_noise_support(std::span<const float> plane, PlaneSize size,
                                     std::span<const std::uint8_t> usable,
                                     const ExecutionContext& context, std::size_t exact_up_to,
                                     NoiseWorkspace* workspace) {
    NoiseWorkspace::Parts* const kept = workspace != nullptr ? &workspace->parts() : nullptr;
    if (plane.size() != size.count() || (!usable.empty() && usable.size() != size.count())) {
        throw std::invalid_argument("estimate_noise_support: sizes do not fit");
    }
    ExecutionContext quiet = context;
    quiet.progress = {};
    NoiseEstimate result;
    result.usable = usable_count(usable, size.count(), quiet);
    if (result.usable == 0) {
        context.report_progress(1.0);
        return result;
    }
    const bool exact = result.usable <= exact_up_to;

    // 1. The seed.
    double seed = 0.0;
    if (result.usable > noise_seed_samples) {
        const auto s = static_cast<std::size_t>(std::ceil(std::sqrt(
            static_cast<double>(size.count()) / static_cast<double>(noise_lattice_samples))));
        seed = lattice_seed(plane, size, usable, s, context.part(0.0, 0.05), kept);
    }
    double mad = 0.0;
    if (seed == 0.0) {
        mad = first_layer_mad(plane, size, usable, quiet);
        seed = mad;
    }
    if (!(seed > 0.0) || !std::isfinite(seed)) {
        result.sigma = std::isfinite(seed) ? seed : 0.0;
        context.report_progress(1.0);
        return result;
    }

    // 2. The parts of the search that do not change with sigma.
    Source source{.plane = plane, .size = size, .usable = usable, .workspace = kept};
    for (std::size_t j = 0; j < most_layers; ++j) {
        source.inverse_factors[j] = static_cast<float>(1.0 / starlet_noise_factor(j));
    }
    source.inverse_seed = static_cast<float>(1.0 / seed);
    source.q_scale = static_cast<float>(q_per_width / seed);
    std::optional<Histograms> histograms;
    if (!exact) {
        histograms = count_bins(source, context.part(0.05, 1.0));
    }
    const auto needed =
        std::max(minimum_kept_count, static_cast<std::size_t>(std::ceil(
                                         noise_minimum_kept * static_cast<double>(result.usable))));

    // 3. to 5. From four layers down.
    for (std::size_t layers = most_layers; layers >= fewest_layers; --layers) {
        const double share = 0.95 / static_cast<double>(most_layers - fewest_layers + 1);
        const double begin = 0.05 + share * static_cast<double>(most_layers - layers);
        const std::optional<Found> found =
            exact ? search_exact(source, seed, layers, context.part(begin, begin + share))
                  : search_bins((*histograms)[layers - fewest_layers], seed, layers);
        if (found && found->kept >= static_cast<double>(needed)) {
            result.sigma = found->sigma;
            result.layers = layers;
            result.kept = static_cast<std::size_t>(std::llround(found->kept));
            context.report_progress(1.0);
            return result;
        }
    }
    result.sigma = mad > 0.0 ? mad : first_layer_mad(plane, size, usable, quiet);
    context.report_progress(1.0);
    return result;
}

double noise_sigma(std::span<const float> plane, PlaneSize size,
                   std::span<const std::uint8_t> usable, const ExecutionContext& context,
                   NoiseWorkspace* workspace) {
    return estimate_noise_support(plane, size, usable, context, noise_exact_samples, workspace)
        .sigma;
}

} // namespace starbench::detail
