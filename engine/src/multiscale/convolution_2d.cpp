// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/convolution_2d.h"

#include "multiscale/fourier.h"
#include "process/float_result.h"
#include "process/parallel.h"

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
#include <vector>

namespace starbench::detail {

namespace {

/// The crossover between the two ways, in the units of convolution_way's cost model: the tiled
/// way is taken where the taps of the direct sums (one product and sum per tap and result) cost
/// more than this many times the butterfly operations of the transforms (Nx Ny log2(Nx Ny) per
/// tile, for each dense range of magnitudes, which the tiled way transforms on its own). Found
/// by timing both ways on a plane of 24 million samples with square kernels from 3 x 3 to
/// 31 x 31 and elongated ones up to 1 x 61, the samples spread over one, two and six ranges:
/// the ratio of the time per butterfly to the time per tap, divided by the number of ranges,
/// lay between 9 and 16 for the kernels where both ways took about the same time.
constexpr double direct_taps_per_transform_operation = 12.0;

/// The largest edge of a tile: a complex plane of 4096 x 4096 in double is 256 MiB.
constexpr std::size_t largest_tile_edge = 4096;

/// The smallest edge of a tile: below it the work of a tile besides its transforms (the ranges
/// of its samples, the table of sums, the results) outweighs the transforms the cost counts.
constexpr std::size_t smallest_tile_edge = 32;

/// Tiles of at most this many samples are computed several at once, each on one thread with
/// working memory of its own (about 40 bytes per sample, 10 MiB for 512 x 512); larger tiles
/// one after another, their lines on the threads.
constexpr std::size_t largest_tile_of_one_thread = std::size_t{512} * 512;

/// The width of a range of magnitudes of the tiled way, in binary orders (see the top of
/// convolution_2d.h).
constexpr int magnitude_bits = 6;

/// Added to the exponent (std::ilogb) of a sample before dividing by magnitude_bits, so that
/// every exponent of a float gives a range from 0.
constexpr int magnitude_offset = 160;

/// The code of a sample that is 0 (or a sample without a value, read as 0): in no range.
constexpr std::uint8_t no_range = 0xFF;

/// The number of ranges of magnitudes of float samples.
constexpr std::size_t magnitude_ranges =
    static_cast<std::size_t>((127 + magnitude_offset) / magnitude_bits) + 1;

static_assert(magnitude_ranges < no_range);

/// The range of magnitudes of a finite float sample other than 0.
std::uint8_t magnitude_range(float value) {
    return static_cast<std::uint8_t>((std::ilogb(value) + magnitude_offset) / magnitude_bits);
}

/// A range whose samples, times the taps, need at most this share of the operations of the
/// transforms is added tap by tap: the scattered sums cost more per operation than the
/// transforms, which are mostly additions in a fixed pattern.
constexpr double scattered_share = 0.3;

/// A normalised result of the tiled way whose usable weights add up to at most this share of the
/// sum of the magnitudes of the weights, as the marks give it, is summed directly (see the top
/// of convolution_2d.h).
constexpr double smallest_usable_share = 0x1p-10;

/// Rows per block of the direct sums.
constexpr std::size_t direct_rows_per_block = 2;

/// Columns per strip of the column transforms.
constexpr std::size_t transform_strip = 16;

/// The context without its progress callback, for loops whose progress the caller reports.
ExecutionContext quiet(const ExecutionContext& context) {
    ExecutionContext result = context;
    result.progress = {};
    return result;
}

/// The kernel's reach to the left of the centre and to its right, above and below.
struct Reach {
    std::size_t left = 0;
    std::size_t right = 0;
    std::size_t top = 0;
    std::size_t bottom = 0;
};

/// What the input of a result at x reaches: the taps i give the samples x - (i - cx), from
/// x - (width - 1 - cx) to x + cx.
Reach reach_of(const Kernel2d& kernel) {
    return Reach{.left = kernel.width - 1 - kernel.centre_x,
                 .right = kernel.centre_x,
                 .top = kernel.height - 1 - kernel.centre_y,
                 .bottom = kernel.centre_y};
}

void check_kernel(const Kernel2d& kernel) {
    if (kernel.width == 0 || kernel.height == 0 ||
        kernel.weights.size() != kernel.width * kernel.height || kernel.centre_x >= kernel.width ||
        kernel.centre_y >= kernel.height) {
        throw std::invalid_argument("convolve_planes: the kernel does not fit its size");
    }
    const Reach reach = reach_of(kernel);
    if (std::max({reach.left, reach.right, reach.top, reach.bottom}) > largest_kernel_reach) {
        throw std::invalid_argument("convolve_planes: the kernel reaches too far");
    }
}

/// The sums of the weights and of their magnitudes, and the smallest weight above 0.
struct WeightSums {
    double total = 0.0;
    double magnitudes = 0.0;
    double smallest_positive = 0.0;
};

WeightSums weight_sums(const Kernel2d& kernel) {
    WeightSums sums;
    double smallest = std::numeric_limits<double>::infinity();
    for (const double w : kernel.weights) {
        sums.total += w;
        sums.magnitudes += std::abs(w);
        if (w > 0.0) {
            smallest = std::min(smallest, w);
        }
    }
    sums.smallest_positive = std::isfinite(smallest) ? smallest : 0.0;
    return sums;
}

/// The smallest and the largest usable sample of a plane (0 and 0 if there is none).
std::array<double, 2> usable_range(std::span<const float> plane, const ExecutionContext& context) {
    std::mutex mutex;
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    parallel_for(plane.size(), std::size_t{1} << 16U, quiet(context),
                 [&](std::size_t begin, std::size_t end) {
                     double l = std::numeric_limits<double>::infinity();
                     double h = -std::numeric_limits<double>::infinity();
                     for (std::size_t i = begin; i < end; ++i) {
                         if (std::isfinite(plane[i])) {
                             l = std::min(l, static_cast<double>(plane[i]));
                             h = std::max(h, static_cast<double>(plane[i]));
                         }
                     }
                     const std::lock_guard lock(mutex);
                     low = std::min(low, l);
                     high = std::max(high, h);
                 });
    return low <= high ? std::array<double, 2>{low, high} : std::array<double, 2>{0.0, 0.0};
}

// --- Direct sums ---

/// The columns of each row of the kernel whose weights are not 0, which alone are summed.
std::vector<std::vector<std::size_t>> nonzero_taps(const Kernel2d& kernel) {
    std::vector<std::vector<std::size_t>> taps(kernel.height);
    for (std::size_t j = 0; j < kernel.height; ++j) {
        for (std::size_t i = 0; i < kernel.width; ++i) {
            if (kernel.at(i, j) != 0.0) {
                taps[j].push_back(i);
            }
        }
    }
    return taps;
}

void convolve_direct(const PlaneConvolution& plane, PlaneSize size,
                     const ExecutionContext& context) {
    const Kernel2d& kernel = *plane.kernel;
    const std::size_t width = size.width;
    const std::size_t height = size.height;
    const std::vector<std::uint8_t> usable = finite_mask(plane.source);
    const bool masked = !usable.empty();
    const bool negative = has_negative_weight(kernel);
    const WeightSums sums_of_weights = weight_sums(kernel);
    const Reach reach = reach_of(kernel);
    const std::vector<std::vector<std::size_t>> taps = nonzero_taps(kernel);
    // The column of the plane at each place of an extended row.
    const std::size_t extended = width + kernel.width - 1;
    std::vector<std::size_t> columns(extended);
    for (std::size_t e = 0; e < extended; ++e) {
        columns[e] = mirror_index(
            static_cast<std::ptrdiff_t>(e) - static_cast<std::ptrdiff_t>(reach.left), width);
    }
    parallel_for(height, direct_rows_per_block, context, [&](std::size_t begin, std::size_t end) {
        std::vector<float> values(extended);
        // With a mask: 1 for a usable sample (kernels of weights of at least 0) or for an
        // unusable one (kernels with negative weights), else 0.
        std::vector<float> marks(masked ? extended : 0);
        std::vector<double> sums(width);
        std::vector<double> weights(masked ? width : 0);
        for (std::size_t y = begin; y < end; ++y) {
            std::fill(sums.begin(), sums.end(), 0.0);
            std::fill(weights.begin(), weights.end(), 0.0);
            for (std::size_t j = 0; j < kernel.height; ++j) {
                if (taps[j].empty()) {
                    continue;
                }
                // Row j of the kernel gives the samples of row y - (j - cy).
                const std::size_t source_row =
                    mirror_index(static_cast<std::ptrdiff_t>(y + kernel.centre_y) -
                                     static_cast<std::ptrdiff_t>(j),
                                 height);
                const float* row = plane.source.data() + source_row * width;
                if (masked) {
                    const std::uint8_t* mask = usable.data() + source_row * width;
                    for (std::size_t e = 0; e < extended; ++e) {
                        const bool use = mask[columns[e]] != 0;
                        values[e] = use ? row[columns[e]] : 0.0F;
                        marks[e] = use != negative ? 1.0F : 0.0F;
                    }
                } else {
                    for (std::size_t e = 0; e < reach.left; ++e) {
                        values[e] = row[columns[e]];
                    }
                    std::copy_n(row, width, values.data() + reach.left);
                    for (std::size_t e = reach.left + width; e < extended; ++e) {
                        values[e] = row[columns[e]];
                    }
                }
                for (const std::size_t i : taps[j]) {
                    // Tap i reaches x - (i - cx), at place x + width_k - 1 - i of the row.
                    const double w = kernel.at(i, j);
                    const float* v = values.data() + (kernel.width - 1 - i);
                    for (std::size_t x = 0; x < width; ++x) {
                        sums[x] += w * static_cast<double>(v[x]);
                    }
                    if (masked) {
                        const float* m = marks.data() + (kernel.width - 1 - i);
                        for (std::size_t x = 0; x < width; ++x) {
                            weights[x] += w * static_cast<double>(m[x]);
                        }
                    }
                }
            }
            const float* own = plane.source.data() + y * width;
            float* out = plane.target.data() + y * width;
            for (std::size_t x = 0; x < width; ++x) {
                const float v0 = own[x];
                if (!std::isfinite(v0)) {
                    out[x] = v0;
                    continue;
                }
                if (!masked) {
                    out[x] = float_result(sums[x]);
                } else if (negative) {
                    // weights: the sum of the weights of the unusable samples.
                    out[x] = float_result(sums[x] + static_cast<double>(v0) * weights[x]);
                } else {
                    // weights: the sum of the weights of the usable samples.
                    double result = weights[x] > 0.0 ? sums[x] / weights[x] : 0.0;
                    if (!kernel.divided_by_sum) {
                        result *= sums_of_weights.total;
                    }
                    out[x] = float_result(result);
                }
            }
        }
    });
}

// --- Fourier transform in tiles ---

/// The tiles of a plane for a kernel.
struct TileGeometry {
    /// The edges of the transform, powers of two.
    std::size_t nx = 0;
    std::size_t ny = 0;
    /// The results of a tile in each direction: nx - kernel width + 1, ny - kernel height + 1.
    std::size_t ux = 0;
    std::size_t uy = 0;
    std::size_t tiles_x = 0;
    std::size_t tiles_y = 0;

    /// The butterfly operations of the transforms of one plane: Nx Ny log2(Nx Ny) per tile.
    [[nodiscard]] double operations() const {
        const double n = static_cast<double>(nx) * static_cast<double>(ny);
        return static_cast<double>(tiles_x * tiles_y) * n * std::log2(n);
    }
};

/// The edges of a tile in one direction that can serve a kernel of k taps on a line of n
/// samples: from the smallest power of two above k - 1 (at least smallest_tile_edge) up to the one
/// that holds the whole line with the reach, at most largest_tile_edge.
std::vector<std::size_t> tile_edges(std::size_t n, std::size_t k) {
    std::vector<std::size_t> edges;
    const std::size_t smallest = std::max(fourier_length(k), smallest_tile_edge);
    const std::size_t whole = std::max(smallest, fourier_length(n + k - 1));
    for (std::size_t edge = smallest; edge <= std::min(whole, largest_tile_edge); edge *= 2) {
        edges.push_back(edge);
    }
    return edges;
}

/// The tiles that cost the fewest operations; on a tie, the smaller tiles.
TileGeometry tile_geometry(const Kernel2d& kernel, PlaneSize size) {
    TileGeometry best;
    double best_cost = std::numeric_limits<double>::infinity();
    for (const std::size_t nx : tile_edges(size.width, kernel.width)) {
        for (const std::size_t ny : tile_edges(size.height, kernel.height)) {
            TileGeometry geometry;
            geometry.nx = nx;
            geometry.ny = ny;
            geometry.ux = nx - kernel.width + 1;
            geometry.uy = ny - kernel.height + 1;
            geometry.tiles_x = (size.width + geometry.ux - 1) / geometry.ux;
            geometry.tiles_y = (size.height + geometry.uy - 1) / geometry.uy;
            const double cost = geometry.operations();
            if (cost < best_cost) {
                best_cost = cost;
                best = geometry;
            }
        }
    }
    return best;
}

/// The two-dimensional transform of a tile of nx x ny complex samples, row after row: rows, then
/// columns (forward), or columns, then rows (inverse), each line by FourierTransform on the
/// threads of the context. rows says which rows need the row transform: forward, the rows that
/// are not all 0 (the transform of 0 is 0); inverse, the rows whose results are read.
class TileTransform {
  public:
    TileTransform(std::size_t nx, std::size_t ny) : nx_(nx), ny_(ny), row_(nx), column_(ny) {}

    void forward(std::vector<ComplexSample>& tile, const std::vector<std::uint8_t>& rows,
                 const ExecutionContext& context) const {
        transform_rows(tile, rows, false, context);
        transform_columns(tile, false, context);
    }

    void inverse(std::vector<ComplexSample>& tile, const std::vector<std::uint8_t>& rows,
                 const ExecutionContext& context) const {
        transform_columns(tile, true, context);
        transform_rows(tile, rows, true, context);
    }

  private:
    void transform_rows(std::vector<ComplexSample>& tile, const std::vector<std::uint8_t>& rows,
                        bool inverse, const ExecutionContext& context) const {
        parallel_for(ny_, 8, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t y = begin; y < end; ++y) {
                if (rows[y] != 0) {
                    row_.transform(std::span(tile).subspan(y * nx_, nx_), inverse);
                }
            }
        });
    }

    void transform_columns(std::vector<ComplexSample>& tile, bool inverse,
                           const ExecutionContext& context) const {
        const std::size_t strips = (nx_ + transform_strip - 1) / transform_strip;
        parallel_for(strips, 1, context, [&](std::size_t begin, std::size_t end) {
            std::vector<ComplexSample> lines(transform_strip * ny_);
            for (std::size_t s = begin; s < end; ++s) {
                const std::size_t x0 = s * transform_strip;
                const std::size_t n = std::min(transform_strip, nx_ - x0);
                for (std::size_t y = 0; y < ny_; ++y) {
                    const ComplexSample* row = tile.data() + y * nx_ + x0;
                    for (std::size_t c = 0; c < n; ++c) {
                        lines[c * ny_ + y] = row[c];
                    }
                }
                for (std::size_t c = 0; c < n; ++c) {
                    column_.transform(std::span(lines).subspan(c * ny_, ny_), inverse);
                }
                for (std::size_t y = 0; y < ny_; ++y) {
                    ComplexSample* row = tile.data() + y * nx_ + x0;
                    for (std::size_t c = 0; c < n; ++c) {
                        row[c] = lines[c * ny_ + y];
                    }
                }
            }
        });
    }

    std::size_t nx_;
    std::size_t ny_;
    FourierTransform row_;
    FourierTransform column_;
};

/// A real plane that the tiled way transforms: the samples of a channel (its unusable samples
/// as 0), or the marks of its unusable samples (1, the others 0).
struct TiledPlane {
    const float* source = nullptr;
    const std::uint8_t* usable = nullptr;
    bool marks = false;

    [[nodiscard]] float at(std::size_t index) const {
        const bool use = usable == nullptr || usable[index] != 0;
        if (marks) {
            return use ? 0.0F : 1.0F;
        }
        return use ? source[index] : 0.0F;
    }
};

/// One or two planes transformed together, and the channels they give.
struct TiledJob {
    std::array<TiledPlane, 2> planes{};
    std::size_t count = 1;
    /// The channels (indices into the planes of convolve_planes) that the job finishes: two
    /// channels without unusable samples, or one channel with its marks as the second plane,
    /// or one channel alone.
    std::array<std::size_t, 2> channels{};
    std::size_t channel_count = 1;
    bool with_marks = false;
};

/// What the tiled way knows of a channel for its results.
struct ChannelFacts {
    std::array<double, 2> range{};
    std::vector<std::uint8_t> usable;
};

/// The spectrum of the kernel for the tiles: its weights wrapped onto the tile (tap (i, j) at
/// ((i - cx) mod Nx, (j - cy) mod Ny)), transformed and divided by Nx Ny.
std::vector<ComplexSample> kernel_spectrum(const Kernel2d& kernel, const TileGeometry& geometry,
                                           const TileTransform& transform,
                                           const ExecutionContext& context) {
    std::vector<ComplexSample> spectrum(geometry.nx * geometry.ny);
    std::vector<std::uint8_t> rows(geometry.ny, 0);
    for (std::size_t j = 0; j < kernel.height; ++j) {
        const std::size_t y =
            (j + geometry.ny - kernel.centre_y) % geometry.ny; // (j - cy) mod Ny, cy < Ny
        for (std::size_t i = 0; i < kernel.width; ++i) {
            const std::size_t x = (i + geometry.nx - kernel.centre_x) % geometry.nx;
            spectrum[y * geometry.nx + x].re = kernel.at(i, j);
        }
        rows[y] = 1;
    }
    transform.forward(spectrum, rows, context);
    const double scale =
        1.0 / (static_cast<double>(geometry.nx) * static_cast<double>(geometry.ny));
    for (ComplexSample& s : spectrum) {
        s.re *= scale;
        s.im *= scale;
    }
    return spectrum;
}

/// The working memory of a tile: the ranges of its samples, the sums of its results, the
/// complex tile and the table of sums of a range.
struct TileWork {
    std::array<std::vector<std::uint8_t>, 2> codes;
    std::array<std::vector<double>, 2> sums;
    std::vector<ComplexSample> tile;
    std::vector<std::uint32_t> table;
};

/// The convolution of the planes of one kernel by tiles.
class TiledConvolution {
  public:
    TiledConvolution(const Kernel2d& kernel, PlaneSize size, const ExecutionContext& context)
        : kernel_(kernel), size_(size), geometry_(tile_geometry(kernel, size)),
          reach_(reach_of(kernel)), transform_(geometry_.nx, geometry_.ny),
          negative_(has_negative_weight(kernel)), weights_(weight_sums(kernel)),
          taps_(nonzero_taps(kernel)) {
        spectrum_ = kernel_spectrum(kernel, geometry_, transform_, quiet(context));
        columns_.resize(geometry_.tiles_x);
        rows_.resize(geometry_.tiles_y);
        for (std::size_t t = 0; t < geometry_.tiles_x; ++t) {
            columns_[t] = positions(t * geometry_.ux, reach_.left, geometry_.nx, size.width);
        }
        for (std::size_t t = 0; t < geometry_.tiles_y; ++t) {
            rows_[t] = positions(t * geometry_.uy, reach_.top, geometry_.ny, size.height);
        }
        const double pair_operations = 2.0 * static_cast<double>(geometry_.nx * geometry_.ny) *
                                       std::log2(static_cast<double>(geometry_.nx * geometry_.ny));
        std::size_t taps = 0;
        for (const auto& row : taps_) {
            taps += row.size();
        }
        scattered_samples_ =
            static_cast<std::size_t>(scattered_share * pair_operations /
                                     static_cast<double>(std::max<std::size_t>(taps, 1)));
    }

    [[nodiscard]] std::size_t tiles() const { return geometry_.tiles_x * geometry_.tiles_y; }

    /// Whether tiles are computed several at once (largest_tile_of_one_thread).
    [[nodiscard]] bool small_tiles() const {
        return geometry_.nx * geometry_.ny <= largest_tile_of_one_thread;
    }

    /// Computes the job for tile t (row after row of tiles) in work and writes the results of
    /// its channels. facts holds what is known of each channel.
    void run(const TiledJob& job, std::size_t t, std::span<const PlaneConvolution> planes,
             const std::vector<ChannelFacts>& facts, TileWork& work,
             const ExecutionContext& context) const {
        const std::size_t tx = t % geometry_.tiles_x;
        const std::size_t ty = t / geometry_.tiles_x;
        const std::size_t nx = geometry_.nx;
        const std::size_t ny = geometry_.ny;
        const std::size_t ux = geometry_.ux;
        const std::size_t uy = geometry_.uy;
        const std::vector<std::size_t>& columns = columns_[tx];
        const std::vector<std::size_t>& rows = rows_[ty];
        const std::size_t width = size_.width;

        // The range of each sample of the tile, and how many samples each range has.
        std::array<std::array<std::size_t, magnitude_ranges>, 2> counts{};
        for (std::size_t p = 0; p < job.count; ++p) {
            work.codes[p].resize(nx * ny);
            std::mutex mutex;
            const TiledPlane& plane = job.planes[p];
            parallel_for(ny, 16, context, [&](std::size_t begin, std::size_t end) {
                std::array<std::size_t, magnitude_ranges> local{};
                for (std::size_t y = begin; y < end; ++y) {
                    const std::size_t base = rows[y] * width;
                    std::uint8_t* code = work.codes[p].data() + y * nx;
                    for (std::size_t x = 0; x < nx; ++x) {
                        const float v = plane.at(base + columns[x]);
                        code[x] = v == 0.0F ? no_range : magnitude_range(v);
                        if (v != 0.0F) {
                            ++local[code[x]];
                        }
                    }
                }
                const std::lock_guard lock(mutex);
                for (std::size_t r = 0; r < magnitude_ranges; ++r) {
                    counts[p][r] += local[r];
                }
            });
            work.sums[p].assign(ux * uy, 0.0);
        }

        for (std::size_t r = 0; r < magnitude_ranges; ++r) {
            const std::size_t together = counts[0][r] + (job.count > 1 ? counts[1][r] : 0);
            if (together == 0) {
                continue;
            }
            if (together <= scattered_samples_) {
                for (std::size_t p = 0; p < job.count; ++p) {
                    if (counts[p][r] != 0) {
                        scatter(job.planes[p], p, static_cast<std::uint8_t>(r), columns, rows, work,
                                context);
                    }
                }
                continue;
            }
            transformed(job, counts, static_cast<std::uint8_t>(r), columns, rows, work, context);
        }
        finish(job, tx, ty, planes, facts, work, context);
    }

  private:
    /// The positions in the plane of the samples of a tile along one direction: the tile's
    /// first result at start, reach samples before it.
    static std::vector<std::size_t> positions(std::size_t start, std::size_t reach,
                                              std::size_t edge, std::size_t n) {
        std::vector<std::size_t> result(edge);
        for (std::size_t q = 0; q < edge; ++q) {
            result[q] = mirror_index(
                static_cast<std::ptrdiff_t>(start + q) - static_cast<std::ptrdiff_t>(reach), n);
        }
        return result;
    }

    /// Adds the samples of range r of plane p tap by tap into its sums.
    void scatter(const TiledPlane& plane, std::size_t p, std::uint8_t r,
                 const std::vector<std::size_t>& columns, const std::vector<std::size_t>& rows,
                 TileWork& work, const ExecutionContext& context) const {
        const std::size_t nx = geometry_.nx;
        const std::size_t ny = geometry_.ny;
        const std::size_t ux = geometry_.ux;
        const std::size_t uy = geometry_.uy;
        const std::size_t width = size_.width;
        // The samples of the range, row after row of the tile, and where each row's start.
        struct Sample {
            std::size_t x;
            double value;
        };
        std::vector<Sample> samples;
        std::vector<std::size_t> starts(ny + 1, 0);
        for (std::size_t y = 0; y < ny; ++y) {
            starts[y] = samples.size();
            const std::uint8_t* code = work.codes[p].data() + y * nx;
            for (std::size_t x = 0; x < nx; ++x) {
                if (code[x] == r) {
                    samples.push_back(Sample{
                        .x = x,
                        .value = static_cast<double>(plane.at(rows[y] * width + columns[x]))});
                }
            }
        }
        starts[ny] = samples.size();
        // A sample at (qx, qy) of the tile is tap (i, j) of the result
        // (qx - (kw - 1 - i), qy - (kh - 1 - j)). Each result adds its terms by j, then by the
        // samples' order, then by i.
        const std::size_t kw = kernel_.width;
        const std::size_t kh = kernel_.height;
        std::vector<double>& sums = work.sums[p];
        parallel_for(uy, 4, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t v = begin; v < end; ++v) {
                double* out = sums.data() + v * ux;
                for (std::size_t j = 0; j < kh; ++j) {
                    const std::size_t qy = v + kh - 1 - j;
                    for (std::size_t s = starts[qy]; s < starts[qy + 1]; ++s) {
                        const Sample& sample = samples[s];
                        for (const std::size_t i : taps_[j]) {
                            const std::size_t shift = kw - 1 - i;
                            if (sample.x < shift || sample.x - shift >= ux) {
                                continue;
                            }
                            out[sample.x - shift] += kernel_.at(i, j) * sample.value;
                        }
                    }
                }
            }
        });
    }

    /// Transforms the samples of range r of the job's planes together and adds the results
    /// with a sample of the range within their reach to the sums.
    void transformed(const TiledJob& job,
                     const std::array<std::array<std::size_t, magnitude_ranges>, 2>& counts,
                     std::uint8_t r, const std::vector<std::size_t>& columns,
                     const std::vector<std::size_t>& rows, TileWork& work,
                     const ExecutionContext& context) const {
        const std::size_t nx = geometry_.nx;
        const std::size_t ny = geometry_.ny;
        const std::size_t ux = geometry_.ux;
        const std::size_t uy = geometry_.uy;
        const std::size_t width = size_.width;
        std::vector<ComplexSample>& tile = work.tile;
        const auto& codes = work.codes;
        tile.resize(nx * ny);
        std::vector<std::uint8_t> filled(ny, 0);
        parallel_for(ny, 16, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t y = begin; y < end; ++y) {
                const std::size_t base = rows[y] * width;
                ComplexSample* line = tile.data() + y * nx;
                bool any = false;
                for (std::size_t x = 0; x < nx; ++x) {
                    ComplexSample sample{};
                    if (codes[0][y * nx + x] == r) {
                        sample.re = static_cast<double>(job.planes[0].at(base + columns[x]));
                        any = true;
                    }
                    if (job.count > 1 && codes[1][y * nx + x] == r) {
                        sample.im = static_cast<double>(job.planes[1].at(base + columns[x]));
                        any = true;
                    }
                    line[x] = sample;
                }
                filled[y] = any ? 1 : 0;
            }
        });
        transform_.forward(tile, filled, context);
        parallel_for(ny, 16, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin * nx; i < end * nx; ++i) {
                const ComplexSample a = tile[i];
                const ComplexSample b = spectrum_[i];
                tile[i] =
                    ComplexSample{.re = a.re * b.re - a.im * b.im, .im = a.re * b.im + a.im * b.re};
            }
        });
        std::vector<std::uint8_t> read(ny, 0);
        std::fill(read.begin() + static_cast<std::ptrdiff_t>(reach_.top),
                  read.begin() + static_cast<std::ptrdiff_t>(reach_.top + uy), 1);
        transform_.inverse(tile, read, context);
        for (std::size_t p = 0; p < job.count; ++p) {
            if (counts[p][r] == 0) {
                continue;
            }
            count_range(p, r, work, context);
            const std::size_t kw = kernel_.width;
            const std::size_t kh = kernel_.height;
            const std::size_t stride = nx + 1;
            std::vector<double>& sums = work.sums[p];
            const std::vector<std::uint32_t>& table = work.table;
            parallel_for(uy, 16, context, [&](std::size_t begin, std::size_t end) {
                for (std::size_t v = begin; v < end; ++v) {
                    // The inputs of result (u, v) are the tile's samples u .. u + kw - 1,
                    // v .. v + kh - 1; its value is at (u + left, v + top).
                    const std::uint32_t* top = table.data() + v * stride;
                    const std::uint32_t* bottom = table.data() + (v + kh) * stride;
                    const ComplexSample* line = tile.data() + (v + reach_.top) * nx + reach_.left;
                    double* out = sums.data() + v * ux;
                    for (std::size_t u = 0; u < ux; ++u) {
                        const std::uint32_t within =
                            bottom[u + kw] - bottom[u] - top[u + kw] + top[u];
                        if (within != 0) {
                            out[u] += p == 0 ? line[u].re : line[u].im;
                        }
                    }
                }
            });
        }
    }

    /// The table of sums of the samples of range r of plane p: entry (x, y) of (nx + 1) x
    /// (ny + 1) counts those in the tile's columns before x and rows before y.
    void count_range(std::size_t p, std::uint8_t r, TileWork& work,
                     const ExecutionContext& context) const {
        const std::size_t nx = geometry_.nx;
        const std::size_t ny = geometry_.ny;
        const std::size_t stride = nx + 1;
        std::vector<std::uint32_t>& table = work.table;
        const std::vector<std::uint8_t>& codes = work.codes[p];
        table.resize(stride * (ny + 1));
        std::fill_n(table.begin(), stride, 0U);
        // Along the rows, then down the columns, in strips.
        parallel_for(ny, 16, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t y = begin; y < end; ++y) {
                std::uint32_t* entry = table.data() + (y + 1) * stride;
                const std::uint8_t* code = codes.data() + y * nx;
                entry[0] = 0;
                for (std::size_t x = 0; x < nx; ++x) {
                    entry[x + 1] = entry[x] + (code[x] == r ? 1U : 0U);
                }
            }
        });
        const std::size_t strip = 256;
        parallel_for((stride + strip - 1) / strip, 1, context,
                     [&](std::size_t begin, std::size_t end) {
                         for (std::size_t s = begin; s < end; ++s) {
                             const std::size_t x0 = s * strip;
                             const std::size_t x1 = std::min(stride, x0 + strip);
                             for (std::size_t y = 1; y <= ny; ++y) {
                                 std::uint32_t* entry = table.data() + y * stride;
                                 const std::uint32_t* above = entry - stride;
                                 for (std::size_t x = x0; x < x1; ++x) {
                                     entry[x] += above[x];
                                 }
                             }
                         }
                     });
    }

    /// Writes the results of the job's channels for the tile at (tx, ty) from the sums.
    void finish(const TiledJob& job, std::size_t tx, std::size_t ty,
                std::span<const PlaneConvolution> planes, const std::vector<ChannelFacts>& facts,
                const TileWork& work, const ExecutionContext& context) const {
        const std::size_t ux = geometry_.ux;
        const std::size_t x0 = tx * ux;
        const std::size_t y0 = ty * geometry_.uy;
        const std::size_t columns = std::min(ux, size_.width - x0);
        const std::size_t lines = std::min(geometry_.uy, size_.height - y0);
        const double total = weights_.total;
        const bool positive = !negative_;
        parallel_for(lines, 16, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t v = begin; v < end; ++v) {
                const std::size_t row = (y0 + v) * size_.width + x0;
                if (!job.with_marks) {
                    for (std::size_t c = 0; c < job.channel_count; ++c) {
                        const PlaneConvolution& plane = planes[job.channels[c]];
                        const std::array<double, 2>& range = facts[job.channels[c]].range;
                        const double* sum = work.sums[c].data() + v * ux;
                        for (std::size_t u = 0; u < columns; ++u) {
                            double s = sum[u];
                            if (positive) {
                                s = std::clamp(s, total * range[0], total * range[1]);
                            }
                            plane.target[row + u] = float_result(s);
                        }
                    }
                    continue;
                }
                const PlaneConvolution& plane = planes[job.channels[0]];
                const std::array<double, 2>& range = facts[job.channels[0]].range;
                const double* values = work.sums[0].data() + v * ux;
                const double* marked = work.sums[1].data() + v * ux;
                for (std::size_t u = 0; u < columns; ++u) {
                    const float v0 = plane.source[row + u];
                    if (!std::isfinite(v0)) {
                        plane.target[row + u] = v0;
                        continue;
                    }
                    // marked: the sum of the weights of the unusable samples, 0 exactly where
                    // none lies within the reach.
                    if (!positive) {
                        plane.target[row + u] =
                            float_result(values[u] + static_cast<double>(v0) * marked[u]);
                        continue;
                    }
                    if (marked[u] == 0.0) {
                        plane.target[row + u] =
                            float_result(std::clamp(values[u], total * range[0], total * range[1]));
                        continue;
                    }
                    // A small or cancelled sum of the usable weights would divide the error of
                    // the transforms by its share: such a result is summed directly instead.
                    if (total - marked[u] <= smallest_usable_share * weights_.magnitudes) {
                        plane.target[row + u] = float_result(direct_normalised(
                            plane, facts[job.channels[0]].usable, x0 + u, y0 + v));
                        continue;
                    }
                    const double usable = std::max(total - marked[u], weights_.smallest_positive);
                    double result = std::clamp(values[u] / usable, range[0], range[1]);
                    if (!kernel_.divided_by_sum) {
                        result *= total;
                    }
                    plane.target[row + u] = float_result(result);
                }
            }
        });
    }

    /// The normalised result at (x, y) of a kernel of weights of at least 0 as convolve_direct
    /// computes it, in the same order: the usable samples (mask usable) within the reach times
    /// their weights, divided by the sum of those weights (0 where it is 0), times the sum of
    /// all weights where they were not divided by it.
    [[nodiscard]] double direct_normalised(const PlaneConvolution& plane,
                                           const std::vector<std::uint8_t>& usable, std::size_t x,
                                           std::size_t y) const {
        double sum = 0.0;
        double weight = 0.0;
        for (std::size_t j = 0; j < kernel_.height; ++j) {
            if (taps_[j].empty()) {
                continue;
            }
            const std::size_t source_row = mirror_index(
                static_cast<std::ptrdiff_t>(y + kernel_.centre_y) - static_cast<std::ptrdiff_t>(j),
                size_.height);
            for (const std::size_t i : taps_[j]) {
                const std::size_t column =
                    mirror_index(static_cast<std::ptrdiff_t>(x + kernel_.centre_x) -
                                     static_cast<std::ptrdiff_t>(i),
                                 size_.width);
                const std::size_t at = source_row * size_.width + column;
                const bool use = usable[at] != 0;
                const double w = kernel_.at(i, j);
                sum += w * static_cast<double>(use ? plane.source[at] : 0.0F);
                weight += w * static_cast<double>(use ? 1.0F : 0.0F);
            }
        }
        double result = weight > 0.0 ? sum / weight : 0.0;
        if (!kernel_.divided_by_sum) {
            result *= weights_.total;
        }
        return result;
    }

    const Kernel2d& kernel_;
    PlaneSize size_;
    TileGeometry geometry_;
    Reach reach_;
    TileTransform transform_;
    bool negative_ = false;
    WeightSums weights_;
    std::vector<std::vector<std::size_t>> taps_;
    std::vector<ComplexSample> spectrum_;
    std::vector<std::vector<std::size_t>> columns_;
    std::vector<std::vector<std::size_t>> rows_;
    std::size_t scattered_samples_ = 0;
};

void convolve_tiled(std::span<const PlaneConvolution> planes, PlaneSize size,
                    const ExecutionContext& context) {
    const ExecutionContext silent = quiet(context);
    std::vector<ChannelFacts> facts(planes.size());
    for (std::size_t c = 0; c < planes.size(); ++c) {
        facts[c].usable = finite_mask(planes[c].source);
        facts[c].range = usable_range(planes[c].source, silent);
    }
    // The kernels in the order the planes name them first, each with its jobs.
    std::vector<const Kernel2d*> kernels;
    for (const PlaneConvolution& plane : planes) {
        if (std::find(kernels.begin(), kernels.end(), plane.kernel) == kernels.end()) {
            kernels.push_back(plane.kernel);
        }
    }
    std::vector<std::vector<TiledJob>> jobs(kernels.size());
    std::size_t units = 0;
    std::vector<std::size_t> tiles(kernels.size());
    for (std::size_t k = 0; k < kernels.size(); ++k) {
        std::optional<std::size_t> waiting;
        for (std::size_t c = 0; c < planes.size(); ++c) {
            if (planes[c].kernel != kernels[k]) {
                continue;
            }
            const std::uint8_t* usable = facts[c].usable.empty() ? nullptr : facts[c].usable.data();
            const TiledPlane values{.source = planes[c].source.data(), .usable = usable};
            if (usable != nullptr) {
                TiledJob job;
                job.planes = {values,
                              TiledPlane{.source = nullptr, .usable = usable, .marks = true}};
                job.count = 2;
                job.channels = {c, c};
                job.with_marks = true;
                jobs[k].push_back(job);
            } else if (waiting) {
                TiledJob& job = jobs[k][*waiting];
                job.planes[1] = values;
                job.count = 2;
                job.channels[1] = c;
                job.channel_count = 2;
                waiting.reset();
            } else {
                TiledJob job;
                job.planes[0] = values;
                job.channels[0] = c;
                waiting = jobs[k].size();
                jobs[k].push_back(job);
            }
        }
        tiles[k] =
            tile_geometry(*kernels[k], size).tiles_x * tile_geometry(*kernels[k], size).tiles_y;
        units += jobs[k].size() * tiles[k];
    }
    std::size_t done = 0;
    for (std::size_t k = 0; k < kernels.size(); ++k) {
        const TiledConvolution convolution(*kernels[k], size, silent);
        const std::size_t count = convolution.tiles();
        if (convolution.small_tiles()) {
            // Several tiles at once, each on one thread: the same sums in the same order as one
            // after another, so the results do not depend on the threads.
            const std::size_t units_here = jobs[k].size() * count;
            const ExecutionContext part =
                context.part(static_cast<double>(done) / static_cast<double>(units),
                             static_cast<double>(done + units_here) / static_cast<double>(units));
            ExecutionContext one_thread = silent;
            one_thread.thread_limit = 1;
            std::vector<TileWork> work(parallel_slot_count(units_here, 1, part));
            parallel_for_slots(units_here, 1, part,
                               [&](std::size_t slot, std::size_t begin, std::size_t end) {
                                   for (std::size_t unit = begin; unit < end; ++unit) {
                                       convolution.run(jobs[k][unit / count], unit % count, planes,
                                                       facts, work[slot], one_thread);
                                   }
                               });
            done += units_here;
            continue;
        }
        TileWork work;
        for (const TiledJob& job : jobs[k]) {
            for (std::size_t t = 0; t < count; ++t) {
                if (context.cancel_requested()) {
                    throw ProcessCancelled();
                }
                convolution.run(job, t, planes, facts, work, silent);
                ++done;
                context.report_progress(static_cast<double>(done) / static_cast<double>(units));
            }
        }
    }
}

} // namespace

bool has_negative_weight(const Kernel2d& kernel) noexcept {
    return std::any_of(kernel.weights.begin(), kernel.weights.end(),
                       [](double w) { return w < 0.0; });
}

std::size_t dense_magnitude_ranges(std::span<const float> plane, const ExecutionContext& context) {
    std::array<std::size_t, magnitude_ranges> counts{};
    std::mutex mutex;
    parallel_for(plane.size(), std::size_t{1} << 16U, quiet(context),
                 [&](std::size_t begin, std::size_t end) {
                     std::array<std::size_t, magnitude_ranges> local{};
                     for (std::size_t i = begin; i < end; ++i) {
                         const float v = plane[i];
                         if (std::isfinite(v) && v != 0.0F) {
                             ++local[magnitude_range(v)];
                         }
                     }
                     const std::lock_guard lock(mutex);
                     for (std::size_t r = 0; r < magnitude_ranges; ++r) {
                         counts[r] += local[r];
                     }
                 });
    std::size_t all = 0;
    for (const std::size_t count : counts) {
        all += count;
    }
    std::size_t dense = 0;
    for (const std::size_t count : counts) {
        dense += count > 0 && count >= all / 32 ? 1 : 0;
    }
    return std::max<std::size_t>(dense, 1);
}

ConvolutionWay convolution_way(const Kernel2d& kernel, PlaneSize size, std::size_t ranges) {
    if (size.count() == 0) {
        return ConvolutionWay::direct;
    }
    std::size_t taps = 0;
    for (const double w : kernel.weights) {
        taps += w != 0.0 ? 1 : 0;
    }
    const double direct = static_cast<double>(taps) * static_cast<double>(size.count());
    const double tiled = tile_geometry(kernel, size).operations() *
                         static_cast<double>(std::max<std::size_t>(ranges, 1));
    return direct > direct_taps_per_transform_operation * tiled ? ConvolutionWay::tiled
                                                                : ConvolutionWay::direct;
}

std::size_t taps_always_direct() noexcept {
    // log2 of the smallest tile, 32 x 32, is 10 exactly.
    const double least_operations_per_sample =
        std::log2(static_cast<double>(smallest_tile_edge * smallest_tile_edge));
    return static_cast<std::size_t>(direct_taps_per_transform_operation *
                                    least_operations_per_sample);
}

void convolve_planes(std::span<const PlaneConvolution> planes, PlaneSize size, ConvolutionWay way,
                     const ExecutionContext& context) {
    for (const PlaneConvolution& plane : planes) {
        if (plane.kernel == nullptr || plane.source.size() != size.count() ||
            plane.target.size() != size.count()) {
            throw std::invalid_argument("convolve_planes: sizes do not fit");
        }
        check_kernel(*plane.kernel);
    }
    if (size.count() == 0 || planes.empty()) {
        context.report_progress(1.0);
        return;
    }
    if (way == ConvolutionWay::tiled) {
        convolve_tiled(planes, size, context);
        return;
    }
    const double share = 1.0 / static_cast<double>(planes.size());
    for (std::size_t c = 0; c < planes.size(); ++c) {
        convolve_direct(
            planes[c], size,
            context.part(share * static_cast<double>(c), share * static_cast<double>(c + 1)));
    }
}

} // namespace starbench::detail
