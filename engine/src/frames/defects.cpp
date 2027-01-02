// SPDX-License-Identifier: GPL-3.0-or-later

// Defective pixels: found in a master dark or in a frame, and replaced by the median of their
// neighbours.
//
// Sources, published descriptions only:
//
// - Hot, cold and dead pixels and bad columns, mapped from calibration frames and replaced by
//   values of their neighbours: S. B. Howell, "Handbook of CCD Astronomy", 2nd edition, Cambridge
//   University Press 2006, chapter 4, and R. Berry and J. Burnell, "The Handbook of Astronomical
//   Image Processing", 2nd edition, Willmann-Bell 2005.
// - The centre and spread of the differences are the median and 1.4826 times the median absolute
//   deviation (P. J. Rousseeuw and C. Croux, Journal of the American Statistical Association 88
//   (1993), 1273-1283; see starbench/statistics.h), so that the defects themselves and the stars
//   hardly move them.
// - Telling a defect in a single frame from a star by its sharpness: a star has passed through
//   the optics and is spread over several pixels by the point spread function, a defect or a
//   cosmic-ray hit is not. J. E. Rhoads, "Cosmic-Ray Rejection by Linear Filtering of Single
//   Images", PASP 112 (2000), 703-710, compares features with the point spread function; P. G.
//   van Dokkum, "Cosmic-Ray Rejection by Laplacian Edge Detection", PASP 113 (2001), 1420-1427,
//   compares the sharpness of a feature with that of the structure around it, with a limit that
//   depends on how well the image is sampled. The test here is of that kind but simpler: it
//   compares the third brightest neighbour with the brightness the sharpest star allowed would
//   give it, computed for a Gaussian profile integrated over the pixels. For a given FWHM a
//   Gaussian concentrates more light in the centre pixel than the profiles of A. F. J. Moffat
//   (Astronomy and Astrophysics 3 (1969), 455-461) do, so it is the safe bound.
//
// See docs/procedures/cosmetic_correction.md for the formulas.

#include <starbench/defects.h>

#include <starbench/star_measurement.h>
#include <starbench/statistics.h>

#include "frames/acquisition.h"
#include "frames/defect_statistics.h"
#include "frames/frame_set.h"
#include "io/header_text.h"
#include "process/parallel.h"
#include "statistics_range.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define STARBENCH_DEFECTS_SSE2 1
#else
#define STARBENCH_DEFECTS_SSE2 0
#endif

namespace starbench {

namespace detail {

namespace {

/// Rows of a plane per block of the loop over the differences.
constexpr std::size_t difference_rows = 16;

float lower(float a, float b) { return b < a ? b : a; }
float upper(float a, float b) { return a < b ? b : a; }
#if STARBENCH_DEFECTS_SSE2
/// Four samples, one per lane (wrapped, since a vector type cannot be a template argument
/// without losing its attributes).
struct Quad {
    __m128 lanes;
};
Quad lower(Quad a, Quad b) { return {_mm_min_ps(a.lanes, b.lanes)}; }
Quad upper(Quad a, Quad b) { return {_mm_max_ps(a.lanes, b.lanes)}; }
#endif

template <typename Lane> void order(Lane& a, Lane& b) {
    const Lane low = lower(a, b);
    b = upper(a, b);
    a = low;
}

/// Sorts eight values (finite, here) with a network of 19 comparators, the fewest for eight
/// inputs (D. E. Knuth, "The Art of Computer Programming", vol. 3, 2nd edition, Addison-Wesley
/// 1998, section 5.3.4), each lane of a vector on its own. Of the results only the
/// two middle ones are used; the compiler leaves out the comparators that do not lead to them.
/// Values that compare equal come out in an order of their own, so the two middle values have
/// the bits of those insertion sort gives except for the sign of a zero.
template <typename Lane> void sort_eight(std::array<Lane, 8>& v) {
    order(v[0], v[2]);
    order(v[1], v[3]);
    order(v[4], v[6]);
    order(v[5], v[7]);
    order(v[0], v[4]);
    order(v[1], v[5]);
    order(v[2], v[6]);
    order(v[3], v[7]);
    order(v[0], v[1]);
    order(v[2], v[3]);
    order(v[4], v[5]);
    order(v[6], v[7]);
    order(v[2], v[4]);
    order(v[3], v[5]);
    order(v[1], v[4]);
    order(v[3], v[6]);
    order(v[1], v[2]);
    order(v[3], v[4]);
    order(v[5], v[6]);
}

/// The key of a float whose order as an unsigned number is the order of the values (NaN left
/// aside): positive values get the sign bit set, negative ones all bits inverted. -0 lies just
/// below +0.
std::uint32_t ordered_key(float value) {
    const auto bits = std::bit_cast<std::uint32_t>(value);
    return (bits & 0x80000000U) != 0 ? ~bits : (bits | 0x80000000U);
}

float value_of_key(std::uint32_t key) {
    return std::bit_cast<float>((key & 0x80000000U) != 0 ? (key & 0x7FFFFFFFU) : ~key);
}

/// Exact selection among the few thousand keys of a tile: histograms of the top 11, the next 11
/// and the last 10 bits narrow the range of the wanted rank until few keys are left, which
/// std::nth_element then orders. The buffers are kept from one selection to the next.
class KeySelection {
  public:
    /// The keys at rank and, if with_next, at rank + 1 (counted from 0 in ascending order); the
    /// key at rank twice otherwise. There must be more keys than rank (rank + 1 if with_next).
    std::pair<std::uint32_t, std::uint32_t> select(std::span<const std::uint32_t> keys,
                                                   std::size_t rank, bool with_next) {
        std::span<const std::uint32_t> current = keys;
        std::size_t below = 0;
        unsigned shift = 32;
        bool next_known = !with_next;
        std::uint32_t next = 0;
        bool into_first = true;
        while (current.size() > few_keys && shift > 0) {
            const unsigned bits = std::min(shift, 11U);
            shift -= bits;
            const std::uint32_t mask = (1U << bits) - 1U;
            std::fill_n(counts_.begin(), std::size_t{mask} + 1, 0U);
            for (const std::uint32_t key : current) {
                ++counts_[(key >> shift) & mask];
            }
            std::uint32_t bin = 0;
            while (below + counts_[bin] <= rank) {
                below += counts_[bin];
                ++bin;
            }
            if (!next_known && rank + 1 == below + counts_[bin]) {
                // The next rank is the smallest key of a bin above.
                next = std::numeric_limits<std::uint32_t>::max();
                for (const std::uint32_t key : current) {
                    if (((key >> shift) & mask) > bin) {
                        next = std::min(next, key);
                    }
                }
                next_known = true;
            }
            std::vector<std::uint32_t>& kept = into_first ? first_ : second_;
            kept.clear();
            for (const std::uint32_t key : current) {
                if (((key >> shift) & mask) == bin) {
                    kept.push_back(key);
                }
            }
            current = kept;
            into_first = !into_first;
        }
        last_.assign(current.begin(), current.end());
        const auto at = last_.begin() + static_cast<std::ptrdiff_t>(rank - below);
        std::nth_element(last_.begin(), at, last_.end());
        if (!next_known) {
            next = *std::min_element(at + 1, last_.end());
        }
        return {*at, with_next ? next : *at};
    }

  private:
    static constexpr std::size_t few_keys = 48;
    std::array<std::uint32_t, 2048> counts_{};
    std::vector<std::uint32_t> first_;
    std::vector<std::uint32_t> second_;
    std::vector<std::uint32_t> last_;
};

/// The median of values, which it reorders; NaN for none.
double median_by_selection(std::vector<float>& values) {
    const std::size_t count = values.size();
    if (count == 0) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(count / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double upper_value = *middle;
    if (count % 2 == 1) {
        return upper_value;
    }
    const double lower_value = *std::max_element(values.begin(), middle);
    return (lower_value + upper_value) / 2.0;
}

} // namespace

double median_of_few(float* values, std::size_t count) {
    for (std::size_t i = 1; i < count; ++i) {
        const float value = values[i];
        std::size_t j = i;
        for (; j > 0 && values[j - 1] > value; --j) {
            values[j] = values[j - 1];
        }
        values[j] = value;
    }
    if (count % 2 == 1) {
        return values[count / 2];
    }
    return (static_cast<double>(values[count / 2 - 1]) + static_cast<double>(values[count / 2])) /
           2.0;
}

double robust_spread(std::vector<float>& values) {
    const double centre = median_by_selection(values);
    if (std::isnan(centre)) {
        return centre;
    }
    double sum = 0.0;
    double squares = 0.0;
    for (float& value : values) {
        const double deviation = static_cast<double>(value) - centre;
        sum += deviation;
        squares += deviation * deviation;
        value = static_cast<float>(std::abs(deviation));
    }
    const double mad = median_by_selection(values);
    if (mad > 0.0) {
        return mad_to_standard_deviation * mad;
    }
    const double count = static_cast<double>(values.size());
    const double mean = sum / count;
    return std::sqrt(std::max(0.0, squares / count - mean * mean));
}

DifferencePlane neighbour_differences(const float* samples, const DefectPlaneView& view,
                                      std::span<const std::uint8_t> kinds,
                                      const ExecutionContext& context) {
    const std::size_t width = view.width;
    const std::size_t height = view.height;
    DifferencePlane differences(view.size());
    if (view.size() == 0) {
        return differences;
    }
    constexpr float none = std::numeric_limits<float>::quiet_NaN();

    // The samples of the view one row after the other.
    DifferencePlane copy;
    const float* plane = samples;
    if (view.step != 1 || view.x0 != 0 || view.y0 != 0 || view.image_width != width) {
        ExecutionContext quiet = context;
        quiet.progress = nullptr;
        copy.resize(view.size());
        parallel_for(height, difference_rows, quiet, [&](std::size_t begin, std::size_t end) {
            for (std::size_t y = begin; y < end; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    copy[y * width + x] = samples[view.index(x, y)];
                }
            }
        });
        plane = copy.data();
    }
    const auto valid_at = [&](std::size_t i) { return kinds[i] == 0 && std::isfinite(plane[i]); };

    // Any valid pixel: its valid neighbours row by row from the top left, sorted by insertion.
    const auto any_pixel = [&](std::size_t x, std::size_t y) {
        std::array<float, 8> around{};
        std::size_t count = 0;
        for (std::size_t ny = y == 0 ? 0 : y - 1; ny <= y + 1 && ny < height; ++ny) {
            for (std::size_t nx = x == 0 ? 0 : x - 1; nx <= x + 1 && nx < width; ++nx) {
                const std::size_t i = ny * width + nx;
                if ((nx != x || ny != y) && valid_at(i)) {
                    around[count++] = plane[i];
                }
            }
        }
        float& out = differences[y * width + x];
        if (count < minimum_defect_neighbours) {
            out = none;
            return;
        }
        const double median = median_of_few(around.data(), count);
        out = static_cast<float>(static_cast<double>(plane[y * width + x]) - median);
    };

    parallel_for(height, difference_rows, context, [&](std::size_t begin, std::size_t end) {
        // Which pixels of the block's rows and of the rows next to them are valid; per column,
        // whether the pixel and those above and below it are; per pixel, whether it and its
        // eight neighbours are.
        const std::size_t first = begin == 0 ? 0 : begin - 1;
        const std::size_t last = std::min(height, end + 1);
        std::vector<std::uint8_t> valid((last - first) * width);
        for (std::size_t i = first * width; i < last * width; ++i) {
            valid[i - first * width] = valid_at(i) ? 1 : 0;
        }
        std::vector<std::uint8_t> column(width);
        std::vector<std::uint8_t> full(width, 0);
        for (std::size_t y = begin; y < end; ++y) {
            const std::uint8_t* valid_row = valid.data() + (y - first) * width;
            float* out = differences.data() + y * width;
            if (y == 0 || y + 1 >= height || width < 3) {
                for (std::size_t x = 0; x < width; ++x) {
                    if (valid_row[x] != 0) {
                        any_pixel(x, y);
                    } else {
                        out[x] = none;
                    }
                }
                continue;
            }
            const std::uint8_t* valid_up = valid_row - width;
            const std::uint8_t* valid_down = valid_row + width;
            for (std::size_t x = 0; x < width; ++x) {
                column[x] = static_cast<std::uint8_t>(valid_up[x] & valid_row[x] & valid_down[x]);
            }
            for (std::size_t x = 1; x + 1 < width; ++x) {
                full[x] = static_cast<std::uint8_t>(column[x - 1] & column[x] & column[x + 1]);
            }
            const float* up = plane + (y - 1) * width;
            const float* row = plane + y * width;
            const float* down = plane + (y + 1) * width;

            // A pixel inside the plane: by the network if its neighbours are all valid. The sign
            // of a zero among the middle values depends on the order of the sort, so then by
            // insertion as well.
            const auto inner_pixel = [&](std::size_t x) {
                if (full[x] == 0) {
                    if (valid_row[x] != 0) {
                        any_pixel(x, y);
                    } else {
                        out[x] = none;
                    }
                    return;
                }
                std::array<float, 8> v{up[x - 1],  up[x],       up[x + 1], row[x - 1],
                                       row[x + 1], down[x - 1], down[x],   down[x + 1]};
                sort_eight(v);
                if (v[3] == 0.0F || v[4] == 0.0F) {
                    any_pixel(x, y);
                    return;
                }
                const double median = (static_cast<double>(v[3]) + static_cast<double>(v[4])) / 2.0;
                out[x] = static_cast<float>(static_cast<double>(row[x]) - median);
            };

            const auto edge_pixel = [&](std::size_t x) {
                if (valid_row[x] != 0) {
                    any_pixel(x, y);
                } else {
                    out[x] = none;
                }
            };
            edge_pixel(0);
            std::size_t x = 1;
#if STARBENCH_DEFECTS_SSE2
            // Four pixels at once, each in a lane of its own.
            for (; x + 5 <= width; x += 4) {
                std::uint32_t flags = 0;
                std::memcpy(&flags, full.data() + x, sizeof(flags));
                if (flags != 0x01010101U) {
                    for (std::size_t lane = x; lane < x + 4; ++lane) {
                        inner_pixel(lane);
                    }
                    continue;
                }
                std::array<Quad, 8> v{
                    Quad{_mm_loadu_ps(up + x - 1)},  Quad{_mm_loadu_ps(up + x)},
                    Quad{_mm_loadu_ps(up + x + 1)},  Quad{_mm_loadu_ps(row + x - 1)},
                    Quad{_mm_loadu_ps(row + x + 1)}, Quad{_mm_loadu_ps(down + x - 1)},
                    Quad{_mm_loadu_ps(down + x)},    Quad{_mm_loadu_ps(down + x + 1)}};
                sort_eight(v);
                const __m128 middle_low = v[3].lanes;
                const __m128 middle_high = v[4].lanes;
                const __m128 zero = _mm_setzero_ps();
                const int zeros = _mm_movemask_ps(
                    _mm_or_ps(_mm_cmpeq_ps(middle_low, zero), _mm_cmpeq_ps(middle_high, zero)));
                // (low + high) / 2 in double precision: lanes 0 and 1, then 2 and 3.
                const __m128 centre = _mm_loadu_ps(row + x);
                const __m128d half = _mm_set1_pd(0.5);
                const __m128d median_first = _mm_mul_pd(
                    _mm_add_pd(_mm_cvtps_pd(middle_low), _mm_cvtps_pd(middle_high)), half);
                const __m128d median_second =
                    _mm_mul_pd(_mm_add_pd(_mm_cvtps_pd(_mm_movehl_ps(middle_low, middle_low)),
                                          _mm_cvtps_pd(_mm_movehl_ps(middle_high, middle_high))),
                               half);
                const __m128 low_result =
                    _mm_cvtpd_ps(_mm_sub_pd(_mm_cvtps_pd(centre), median_first));
                const __m128 high_result = _mm_cvtpd_ps(
                    _mm_sub_pd(_mm_cvtps_pd(_mm_movehl_ps(centre, centre)), median_second));
                _mm_storeu_ps(out + x, _mm_movelh_ps(low_result, high_result));
                if (zeros != 0) {
                    for (std::size_t lane = 0; lane < 4; ++lane) {
                        if ((static_cast<unsigned>(zeros) & (1U << lane)) != 0) {
                            any_pixel(x + lane, y);
                        }
                    }
                }
            }
#endif
            for (; x + 1 < width; ++x) {
                inner_pixel(x);
            }
            edge_pixel(width - 1);
        }
    });
    return differences;
}

double plane_spread(std::span<const float> differences, const ExecutionContext& context) {
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    const std::size_t count = finite_count(differences, quiet);
    if (count == 0) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const RangeStatistics statistics = rounded_deviation_statistics(differences, count, quiet);
    if (statistics.mad > 0.0) {
        return mad_to_standard_deviation * statistics.mad;
    }
    // The standard deviation instead, summed in the order robust_spread leaves the values in.
    std::vector<float> values;
    values.reserve(count);
    for (const float value : differences) {
        if (std::isfinite(value)) {
            values.push_back(value);
        }
    }
    return robust_spread(values);
}

std::vector<double> tile_spreads(std::span<const float> differences, std::size_t width,
                                 std::size_t height, double whole,
                                 const ExecutionContext& context) {
    const std::size_t tiles_x = (width + defect_tile_size - 1) / defect_tile_size;
    const std::size_t tiles_y = (height + defect_tile_size - 1) / defect_tile_size;
    std::vector<double> sigma(tiles_x * tiles_y);
    parallel_for(tiles_y, 1, context, [&](std::size_t begin, std::size_t end) {
        std::vector<float> values;
        std::vector<std::uint32_t> keys;
        KeySelection selection;
        for (std::size_t ty = begin; ty < end; ++ty) {
            for (std::size_t tx = 0; tx < tiles_x; ++tx) {
                values.clear();
                for (std::size_t y = ty * defect_tile_size;
                     y < std::min(height, (ty + 1) * defect_tile_size); ++y) {
                    for (std::size_t x = tx * defect_tile_size;
                         x < std::min(width, (tx + 1) * defect_tile_size); ++x) {
                        const float value = differences[y * width + x];
                        if (std::isfinite(value)) {
                            values.push_back(value);
                        }
                    }
                }
                double& spread = sigma[ty * tiles_x + tx];
                const std::size_t count = values.size();
                if (count < minimum_defect_tile_samples) {
                    spread = whole;
                    continue;
                }
                // robust_spread by radix selection: the median of the values, then that of their
                // deviations rounded to float. Only the sign of a zero median can differ from
                // robust_spread's, which no deviation shows.
                const std::size_t rank = (count - 1) / 2;
                const bool even = count % 2 == 0;
                keys.resize(count);
                for (std::size_t i = 0; i < count; ++i) {
                    keys[i] = ordered_key(values[i]);
                }
                const auto [low, high] = selection.select(keys, rank, even);
                const double centre = even ? (static_cast<double>(value_of_key(low)) +
                                              static_cast<double>(value_of_key(high))) /
                                                 2.0
                                           : static_cast<double>(value_of_key(low));
                for (std::size_t i = 0; i < count; ++i) {
                    keys[i] = std::bit_cast<std::uint32_t>(
                        static_cast<float>(std::abs(static_cast<double>(values[i]) - centre)));
                }
                const auto [mad_low, mad_high] = selection.select(keys, rank, even);
                const double mad = even ? (static_cast<double>(std::bit_cast<float>(mad_low)) +
                                           static_cast<double>(std::bit_cast<float>(mad_high))) /
                                              2.0
                                        : static_cast<double>(std::bit_cast<float>(mad_low));
                spread = mad > 0.0 ? mad_to_standard_deviation * mad : robust_spread(values);
            }
        }
    });
    return sigma;
}

} // namespace detail

namespace {

struct NamedNeighbours {
    DefectNeighbours value;
    std::string_view identifier;
};

constexpr std::array<NamedNeighbours, 3> neighbour_choices{{
    {DefectNeighbours::automatic, "automatic"},
    {DefectNeighbours::adjacent, "adjacent"},
    {DefectNeighbours::cfa, "cfa"},
}};

enum Kind : std::uint8_t { kind_good = 0, kind_hot = 1, kind_cold = 2 };

using detail::defect_tile_size;
using detail::median_of_few;
using detail::minimum_defect_neighbours;
using detail::robust_spread;
using PlaneView = detail::DefectPlaneView;

/// The brightest neighbours a defect may have: clusters of up to three pixels are found.
constexpr std::size_t bright_neighbours_allowed = 2;
/// The local background is the median of the ring of pixels at this distance (Chebyshev).
constexpr std::size_t background_ring = 3;
/// The ratio of a sharp star's neighbour to its peak is lowered by this factor, and the noise
/// margin below, so that the noise of a star does not make it look sharper than it is.
constexpr double star_ratio_safety = 0.8;
constexpr double star_noise_margin = 2.0;
/// The finer test of a candidate found in a frame with adjacent neighbours (direct_too_dark):
/// the mean of its four direct neighbours lies below the share of its light a star gives them
/// (lowered by star_ratio_safety) by more than this many standard deviations of that comparison,
/// the shot noise of a star's light included.
constexpr double direct_noise_margin = 2.0;
/// The shot noise of a star's light, which the finer test weighs, is that of a frame whose sky
/// noise is this many electrons: a noise unit of light holds at least this many electrons. A
/// sensor with a read noise of 1.5 electrons and a sky of 4 electrons, a dark narrowband frame,
/// gives 2.5; fewer electrons, more shot noise, are hardly met.
constexpr double least_sky_electrons = 2.0;
/// The variances, in units of the variance of one pixel's noise, of the median of eight pixels
/// (the neighbour median in a difference) and of the median of the 24 pixels of the ring at
/// background_ring, for normally distributed noise: the noise of one pixel is that of the
/// differences over the root of 1 + the first.
constexpr double median_of_eight_variance = 0.168;
constexpr double median_of_ring_variance = 0.062;
/// The finer test is left out where a direct neighbour lies more than this many noise units
/// below the background: a cold or dead pixel beside a star would pull the mean down.
constexpr double dark_neighbour_limit = 3.0;
/// A hot pixel of a map lies in a star when its third brightest neighbour lies more than this
/// many noise units above the background.
constexpr double star_presence = 5.0;
/// The test across the colours of raw CFA data: the pixels next to a star's pixel lie this many
/// noise units above their background, and the share of the light a star gives them is lowered
/// by this factor, since the colours of a star differ. (Judging a candidate by its neighbours of
/// the other colours, on each axis apart so that a column cannot protect itself, follows the idea
/// of the cosmetic correction of Seti Astro Suite Pro,
/// https://github.com/setiastro/setiastrosuitepro, GPL-3.0; the measures, limits and margins here
/// are Starbench's, and no code of it is used.)
constexpr double cross_presence = 3.0;
constexpr double cross_colour_margin = 0.5;
/// A map or a frame with more defects than this share gets a warning.
constexpr double implausible_share = 0.01;
/// Rows of a plane per block of the parallel loops.
constexpr std::size_t rows_per_block = 16;

std::vector<PlaneView> plane_views(std::size_t width, std::size_t height, bool cfa) {
    if (!cfa) {
        return {PlaneView{width, 0, 0, 1, width, height}};
    }
    std::vector<PlaneView> views;
    for (std::size_t y0 = 0; y0 < 2; ++y0) {
        for (std::size_t x0 = 0; x0 < 2; ++x0) {
            views.push_back({width, x0, y0, 2, (width - x0 + 1) / 2, (height - y0 + 1) / 2});
        }
    }
    return views;
}

/// The median of values, which it reorders; NaN for none.
double median_in_place(std::vector<float>& values) {
    const std::size_t count = values.size();
    if (count == 0) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(count / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double upper = *middle;
    if (count % 2 == 1) {
        return upper;
    }
    const double lower = *std::max_element(values.begin(), middle);
    return (lower + upper) / 2.0;
}

/// One byte per pixel of a plane, made without writing it first.
using KindPlane = std::vector<std::uint8_t, detail::DefaultInitAllocator<std::uint8_t>>;

/// What a plane is judged on: its samples and the kinds already known (the map's).
struct PlaneData {
    const float* samples = nullptr;
    PlaneView view;
    /// Per pixel of the view: kind_good, kind_hot or kind_cold.
    KindPlane kinds;

    [[nodiscard]] float value(std::size_t x, std::size_t y) const {
        return samples[view.index(x, y)];
    }
    /// Finite and not a known defect.
    [[nodiscard]] bool valid(std::size_t x, std::size_t y) const {
        return kinds[y * view.width + x] == kind_good && std::isfinite(value(x, y));
    }
    /// The valid ones of the eight neighbours of (x, y); returns their number.
    std::size_t neighbours(std::size_t x, std::size_t y, std::array<float, 8>& out) const {
        std::size_t count = 0;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0) {
                    continue;
                }
                const auto nx = static_cast<std::ptrdiff_t>(x) + dx;
                const auto ny = static_cast<std::ptrdiff_t>(y) + dy;
                if (nx < 0 || ny < 0 || nx >= static_cast<std::ptrdiff_t>(view.width) ||
                    ny >= static_cast<std::ptrdiff_t>(view.height)) {
                    continue;
                }
                const auto ux = static_cast<std::size_t>(nx);
                const auto uy = static_cast<std::size_t>(ny);
                if (valid(ux, uy)) {
                    out[count++] = value(ux, uy);
                }
            }
        }
        return count;
    }
    /// The median (quarter 2) or lower quartile (quarter 1, the value at rank (n - 1) / 4 of n
    /// sorted values, rounded down) of the valid pixels of the ring at background_ring around
    /// (x, y); NaN if there is none.
    [[nodiscard]] double ring_level(std::size_t x, std::size_t y, int quarter) const {
        std::array<float, 8 * background_ring> ring{};
        std::size_t count = 0;
        const auto r = static_cast<std::ptrdiff_t>(background_ring);
        for (std::ptrdiff_t dy = -r; dy <= r; ++dy) {
            for (std::ptrdiff_t dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) != r) {
                    continue;
                }
                const auto nx = static_cast<std::ptrdiff_t>(x) + dx;
                const auto ny = static_cast<std::ptrdiff_t>(y) + dy;
                if (nx < 0 || ny < 0 || nx >= static_cast<std::ptrdiff_t>(view.width) ||
                    ny >= static_cast<std::ptrdiff_t>(view.height)) {
                    continue;
                }
                if (valid(static_cast<std::size_t>(nx), static_cast<std::size_t>(ny))) {
                    ring[count++] =
                        value(static_cast<std::size_t>(nx), static_cast<std::size_t>(ny));
                }
            }
        }
        if (count == 0) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        const double median = median_of_few(ring.data(), count); // sorts the ring
        return quarter == 2 ? median : static_cast<double>(ring[(count - 1) / 4]);
    }
};

/// The noise of the differences: 1.4826 times their MAD in tiles of defect_tile_size,
/// interpolated bilinearly between the centres of the tiles.
class NoiseMap {
  public:
    NoiseMap(std::span<const float> differences, std::size_t width, std::size_t height,
             const ExecutionContext& context)
        : width_(width), height_(height),
          tiles_x_((width + defect_tile_size - 1) / defect_tile_size),
          tiles_y_((height + defect_tile_size - 1) / defect_tile_size),
          whole_(detail::plane_spread(differences, context)),
          sigma_(detail::tile_spreads(differences, width, height, whole_, context)) {
        columns_.reserve(width);
        for (std::size_t x = 0; x < width; ++x) {
            columns_.push_back(interpolation(x, width_, tiles_x_));
        }
        rows_.reserve(height);
        for (std::size_t y = 0; y < height; ++y) {
            rows_.push_back(interpolation(y, height_, tiles_y_));
        }
    }

    /// The noise of the whole plane.
    [[nodiscard]] double whole() const { return whole_; }

    /// The noise at a pixel; NaN for a plane without any finite difference.
    [[nodiscard]] double at(std::size_t x, std::size_t y) const {
        const auto [x_low, x_high, x_weight] = columns_[x];
        const auto [y_low, y_high, y_weight] = rows_[y];
        const auto tile = [&](std::size_t tx, std::size_t ty) {
            return sigma_[ty * tiles_x_ + tx];
        };
        return (1.0 - y_weight) *
                   ((1.0 - x_weight) * tile(x_low, y_low) + x_weight * tile(x_high, y_low)) +
               y_weight *
                   ((1.0 - x_weight) * tile(x_low, y_high) + x_weight * tile(x_high, y_high));
    }

  private:
    struct Interpolation {
        std::size_t low;
        std::size_t high;
        double weight;
    };

    /// The centre of tile t along an axis of the given length.
    static double centre(std::size_t tile, std::size_t length) {
        const std::size_t begin = tile * defect_tile_size;
        const std::size_t end = std::min(length, begin + defect_tile_size);
        return (static_cast<double>(begin) + static_cast<double>(end) - 1.0) / 2.0;
    }

    static Interpolation interpolation(std::size_t position, std::size_t length,
                                       std::size_t tiles) {
        const auto p = static_cast<double>(position);
        const std::size_t tile = position / defect_tile_size;
        if (p <= centre(0, length)) {
            return {0, 0, 0.0};
        }
        if (p >= centre(tiles - 1, length)) {
            return {tiles - 1, tiles - 1, 0.0};
        }
        const std::size_t low = p < centre(tile, length) ? tile - 1 : tile;
        const double a = centre(low, length);
        const double b = centre(low + 1, length);
        return {low, low + 1, (p - a) / (b - a)};
    }

    std::size_t width_;
    std::size_t height_;
    std::size_t tiles_x_;
    std::size_t tiles_y_;
    double whole_ = 0.0;
    std::vector<double> sigma_;
    // The interpolation of each column and each row.
    std::vector<Interpolation> columns_;
    std::vector<Interpolation> rows_;
};

/// The smallest ratio of the third brightest of the eight neighbours of a pixel to the pixel
/// itself, over the pixels near the centre of a star whose profile is a Gaussian of the given
/// FWHM, integrated over the pixels, for every position of the centre within a pixel (in steps
/// of 1/40 of a pixel). Pixels below 2 % of the brightest are not counted: their brighter
/// neighbours lie towards the centre.
double sharp_star_ratio(double fwhm) {
    constexpr int half = 4;   // the star is computed on 9 x 9 pixels
    constexpr int steps = 20; // positions of the centre from 0 to 0.5 pixels, both axes
    const double scale = fwhm / (2.0 * std::sqrt(2.0 * std::log(2.0))) * std::sqrt(2.0);
    // The share of the light falling into the pixels along one axis.
    const auto shares = [&](double offset) {
        std::array<double, 2 * half + 1> share{};
        for (int i = -half; i <= half; ++i) {
            share[static_cast<std::size_t>(i + half)] =
                0.5 * (std::erf((i + 0.5 - offset) / scale) - std::erf((i - 0.5 - offset) / scale));
        }
        return share;
    };
    double smallest = 1.0;
    for (int sy = 0; sy <= steps; ++sy) {
        const auto rows = shares(0.5 * sy / steps);
        for (int sx = 0; sx <= steps; ++sx) {
            const auto columns = shares(0.5 * sx / steps);
            const auto at = [&](int x, int y) {
                return rows[static_cast<std::size_t>(y + half)] *
                       columns[static_cast<std::size_t>(x + half)];
            };
            const double peak = at(0, 0);
            for (int y = -2; y <= 2; ++y) {
                for (int x = -2; x <= 2; ++x) {
                    const double centre = at(x, y);
                    if (centre < 0.02 * peak) {
                        continue;
                    }
                    std::array<double, 8> around{};
                    std::size_t n = 0;
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            if (dx != 0 || dy != 0) {
                                around[n++] = at(x + dx, y + dy);
                            }
                        }
                    }
                    std::sort(around.begin(), around.end(), std::greater<>());
                    smallest = std::min(smallest, around[bright_neighbours_allowed] / centre);
                }
            }
        }
    }
    return smallest;
}

/// The smallest ratio of the mean of the four direct neighbours of a pixel (left, right, above,
/// below) to the pixel itself, over the pixels near the centre of a star whose profile is a
/// Gaussian of the given FWHM, integrated over the pixels, for every position of the centre within
/// a pixel (in steps of 1/40 of a pixel), with the pixels counted as in sharp_star_ratio. The
/// smallest is that of the brightest pixel of a star centred on it: off the centre of a pixel, or
/// at its corner, the pixel loses light to the neighbours on that side.
double direct_star_ratio(double fwhm) {
    constexpr int half = 4;
    constexpr int steps = 20;
    const double scale = fwhm / (2.0 * std::sqrt(2.0 * std::log(2.0))) * std::sqrt(2.0);
    const auto shares = [&](double offset) {
        std::array<double, 2 * half + 1> share{};
        for (int i = -half; i <= half; ++i) {
            share[static_cast<std::size_t>(i + half)] =
                0.5 * (std::erf((i + 0.5 - offset) / scale) - std::erf((i - 0.5 - offset) / scale));
        }
        return share;
    };
    double smallest = 1.0;
    for (int sy = 0; sy <= steps; ++sy) {
        const auto rows = shares(0.5 * sy / steps);
        for (int sx = 0; sx <= steps; ++sx) {
            const auto columns = shares(0.5 * sx / steps);
            const auto at = [&](int x, int y) {
                return rows[static_cast<std::size_t>(y + half)] *
                       columns[static_cast<std::size_t>(x + half)];
            };
            const double peak = at(0, 0);
            for (int y = -2; y <= 2; ++y) {
                for (int x = -2; x <= 2; ++x) {
                    const double centre = at(x, y);
                    if (centre < 0.02 * peak) {
                        continue;
                    }
                    const double mean =
                        (at(x - 1, y) + at(x + 1, y) + at(x, y - 1) + at(x, y + 1)) / 4.0;
                    smallest = std::min(smallest, mean / centre);
                }
            }
        }
    }
    return smallest;
}

/// The smallest ratio to a pixel of the brighter of the pixels left and right of it, or of the
/// brighter of those above and below it, over the pixels of a star (at least a tenth of the
/// brightest) whose profile is a Gaussian of the given FWHM integrated over the pixels, for every
/// position of the centre within a pixel (in steps of 1/40 of a pixel).
double adjacent_star_ratio(double fwhm) {
    constexpr int half = 4;
    constexpr int steps = 20;
    const double scale = fwhm / (2.0 * std::sqrt(2.0 * std::log(2.0))) * std::sqrt(2.0);
    const auto shares = [&](double offset) {
        std::array<double, 2 * half + 1> share{};
        for (int i = -half; i <= half; ++i) {
            share[static_cast<std::size_t>(i + half)] =
                0.5 * (std::erf((i + 0.5 - offset) / scale) - std::erf((i - 0.5 - offset) / scale));
        }
        return share;
    };
    double smallest = 1.0;
    for (int sy = 0; sy <= steps; ++sy) {
        const auto rows = shares(0.5 * sy / steps);
        for (int sx = 0; sx <= steps; ++sx) {
            const auto columns = shares(0.5 * sx / steps);
            const auto at = [&](int x, int y) {
                return rows[static_cast<std::size_t>(y + half)] *
                       columns[static_cast<std::size_t>(x + half)];
            };
            const double peak = at(0, 0);
            for (int y = -3; y <= 3; ++y) {
                for (int x = -3; x <= 3; ++x) {
                    const double centre = at(x, y);
                    if (centre < 0.1 * peak) {
                        continue;
                    }
                    const double darker = std::min(std::max(at(x - 1, y), at(x + 1, y)),
                                                   std::max(at(x, y - 1), at(x, y + 1)));
                    smallest = std::min(smallest, darker / centre);
                }
            }
        }
    }
    return smallest;
}

/// The third largest of count values (count >= 3), which it reorders.
float third_largest(std::array<float, 8>& values, std::size_t count) {
    std::nth_element(values.begin(),
                     values.begin() + static_cast<std::ptrdiff_t>(bright_neighbours_allowed),
                     values.begin() + static_cast<std::ptrdiff_t>(count), std::greater<>());
    return values[bright_neighbours_allowed];
}

void check_limit(double value, const char* name, bool zero_allowed) {
    if (!std::isfinite(value) || value < 0.0 || (!zero_allowed && value == 0.0)) {
        throw ParameterError(name, detail::number_text(value) + " is not a number " +
                                       (zero_allowed ? "of 0 or more" : "above 0"));
    }
}

void check_share(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value >= 1.0) {
        throw ParameterError(name,
                             detail::number_text(value) + " is not a share from 0 to below 1");
    }
}

/// Whether BAYERPAT names the filters of a 2 x 2 cell, so that the pixels two away are of the same
/// colour: four letters, each red, green, blue, cyan, magenta, yellow or emerald. The four Bayer
/// patterns are among them; a value such as "NONE" for a monochrome camera and the 36 letters of a
/// 6 x 6 cell are not.
bool names_cfa_cell(const Image& image) {
    const auto& keywords = image.metadata().keywords;
    const auto bayer = std::find_if(keywords.begin(), keywords.end(),
                                    [](const auto& keyword) { return keyword.name == "BAYERPAT"; });
    const auto* value = bayer == keywords.end() ? nullptr : std::get_if<std::string>(&bayer->value);
    if (value == nullptr) {
        return false;
    }
    const std::string_view cell = detail::trim(*value);
    return cell.size() == 4 && cell.find_first_not_of("RGBCMYErgbcmye") == std::string_view::npos;
}

void check_cfa_fits(const Image& image, DefectNeighbours neighbours, const char* what) {
    if (neighbours == DefectNeighbours::cfa &&
        (image.channels() != 1 || image.width() < 2 || image.height() < 2)) {
        throw ProcessError(std::string("neighbours of the same CFA colour need a single-channel "
                                       "image of at least 2 x 2 pixels, but ") +
                           what + " has " + std::to_string(image.channels()) + " channels and " +
                           std::to_string(image.width()) + " x " + std::to_string(image.height()) +
                           " pixels");
    }
}

Kind map_kind(float sample) {
    if (sample >= 0.75F) {
        return kind_hot;
    }
    if (sample >= 0.25F) {
        return kind_cold;
    }
    return kind_good;
}

std::string share_text(std::uint64_t part, std::uint64_t whole) {
    return detail::number_text(100.0 * static_cast<double>(part) / static_cast<double>(whole)) +
           " %";
}

/// A column is compared with the profile of the columns up to this far on both sides.
constexpr std::size_t column_neighbours = 3;
/// Where those are not all there (at the edges) or not all usable (beside a defective column),
/// the line through the usable columns up to this far on both sides, or up to twice as far if
/// fewer than minimum_line_columns are there.
constexpr std::size_t column_line_reach = 4;
constexpr std::size_t minimum_line_columns = 3;
/// The test of the columns is repeated with the columns it found left out of their neighbours'
/// baselines until it finds the same columns, at most this many times.
constexpr int column_passes = 4;

/// The variance of the median of six samples of normally distributed noise, in units of the
/// variance of one: the uncertainty of the baseline of a column with all its neighbours.
constexpr double median_of_six_variance = 0.2145;

/// The level a column's neighbours give for it, and the variance of that level in units of the
/// variance of one column's noise.
struct ColumnBaseline {
    double level = std::numeric_limits<double>::quiet_NaN();
    double variance = median_of_six_variance;
};

/// The median of values, which it reorders.
double median_of_doubles(std::vector<double>& values) {
    const std::size_t count = values.size();
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(count / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double upper_value = *middle;
    if (count % 2 == 1) {
        return upper_value;
    }
    const double lower_value = *std::max_element(values.begin(), middle);
    return (lower_value + upper_value) / 2.0;
}

/// The level the profile of the columns would have at column x if x were like its neighbours,
/// with the columns marked in excluded left out; NaN without enough usable neighbours. A column
/// with all column_neighbours on both sides usable takes their median, which a smooth pattern of
/// the columns moves little as long as it is about straight across them. Elsewhere a median of
/// the six would follow a slope: at the edge the neighbours lie on one side only, and beside a
/// defective column they lie mostly on one side. There the line through the usable columns
/// nearby (Theil-Sen: the median of the slopes of all pairs, then the median of the intercepts;
/// H. Theil, Indagationes Mathematicae 12 (1950), 85-91; P. K. Sen, Journal of the American
/// Statistical Association 63 (1968), 1379-1389) gives the level at x, extrapolated at the edges.
/// Its variance is taken as that of a least-squares line's level at x, 1/n + (mean offset)^2 /
/// (sum of squared offsets from their mean), which Theil-Sen's exceeds a little: extrapolated
/// one column beyond four it is 1.5, against 0.21 for the median of six.
ColumnBaseline column_baseline(std::span<const double> profile,
                               std::span<const std::uint8_t> excluded, std::size_t x,
                               std::vector<double>& scratch) {
    const std::size_t width = profile.size();
    const auto usable = [&](std::size_t other) {
        return other < width && excluded[other] == 0 && std::isfinite(profile[other]);
    };
    std::array<float, 2 * column_neighbours> around{};
    std::size_t count = 0;
    for (std::size_t j = 1; j <= column_neighbours; ++j) {
        for (const std::size_t other : {x - j, x + j}) {
            if (usable(other)) {
                around[count++] = static_cast<float>(profile[other]);
            }
        }
    }
    if (count == around.size()) {
        return {.level = detail::median_of_few(around.data(), count)};
    }
    std::array<std::size_t, 4 * column_line_reach> columns{};
    std::size_t found = 0;
    for (std::size_t reach = column_line_reach; reach <= 2 * column_line_reach; reach *= 2) {
        found = 0;
        for (std::size_t j = 1; j <= reach; ++j) {
            for (const std::size_t other : {x - j, x + j}) {
                if (usable(other)) {
                    columns[found++] = other;
                }
            }
        }
        if (found >= minimum_line_columns) {
            break;
        }
    }
    if (found < minimum_line_columns) {
        return {};
    }
    const auto offset = [&](std::size_t column) {
        return static_cast<double>(column) - static_cast<double>(x);
    };
    scratch.clear();
    for (std::size_t a = 0; a < found; ++a) {
        for (std::size_t b = a + 1; b < found; ++b) {
            scratch.push_back((profile[columns[b]] - profile[columns[a]]) /
                              (offset(columns[b]) - offset(columns[a])));
        }
    }
    const double slope = median_of_doubles(scratch);
    scratch.clear();
    for (std::size_t a = 0; a < found; ++a) {
        scratch.push_back(profile[columns[a]] - slope * offset(columns[a]));
    }
    const double level = median_of_doubles(scratch);
    double mean_offset = 0.0;
    for (std::size_t a = 0; a < found; ++a) {
        mean_offset += offset(columns[a]);
    }
    mean_offset /= static_cast<double>(found);
    double squares = 0.0;
    for (std::size_t a = 0; a < found; ++a) {
        squares += (offset(columns[a]) - mean_offset) * (offset(columns[a]) - mean_offset);
    }
    return {.level = level,
            .variance = 1.0 / static_cast<double>(found) + mean_offset * mean_offset / squares};
}

} // namespace

std::string_view defect_neighbours_identifier(DefectNeighbours neighbours) noexcept {
    for (const auto& entry : neighbour_choices) {
        if (entry.value == neighbours) {
            return entry.identifier;
        }
    }
    return "unknown";
}

std::optional<DefectNeighbours> defect_neighbours_from_identifier(std::string_view text) {
    for (const auto& entry : neighbour_choices) {
        if (entry.identifier == text) {
            return entry.value;
        }
    }
    return std::nullopt;
}

DefectNeighbours resolve_defect_neighbours(DefectNeighbours neighbours,
                                           const Image& image) noexcept {
    if (neighbours != DefectNeighbours::automatic) {
        return neighbours;
    }
    return image.channels() == 1 && names_cfa_cell(image) ? DefectNeighbours::cfa
                                                          : DefectNeighbours::adjacent;
}

DefectMap make_defect_map(const Image& dark, const DefectMapOptions& options,
                          std::string_view dark_name, const ExecutionContext& context) {
    check_limit(options.hot_sigma, "hot_sigma", true);
    check_limit(options.cold_sigma, "cold_sigma", true);
    check_share(options.hot_share, "hot_share");
    check_share(options.cold_share, "cold_share");
    check_limit(options.column_sigma, "column_sigma", true);
    if (dark.plane_size() == 0 || dark.channels() == 0) {
        throw ProcessError("the master dark for the defect map is empty");
    }
    const DefectNeighbours neighbours = resolve_defect_neighbours(options.neighbours, dark);
    check_cfa_fits(dark, neighbours, "the master dark");

    const std::size_t width = dark.width();
    const std::size_t height = dark.height();
    const std::size_t channels = dark.channels();
    const std::vector<PlaneView> views =
        plane_views(width, height, neighbours == DefectNeighbours::cfa);
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    context.report_progress(0.0);

    DefectMap result;
    DefectMapReport& report = result.report;
    report.neighbours = neighbours;
    report.pixels = dark.plane_size();
    result.image = Image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        const auto samples = dark.plane(c);
        // The difference of each pixel from its neighbours in units of the local noise.
        std::vector<float> scores(dark.plane_size(), std::numeric_limits<float>::quiet_NaN());
        std::vector<std::uint8_t> kinds(dark.plane_size(), kind_good);
        std::vector<float> plane_noise;
        std::uint64_t hot_columns = 0;
        std::uint64_t cold_columns = 0;
        for (std::size_t v = 0; v < views.size(); ++v) {
            const PlaneView& view = views[v];
            PlaneData plane{samples.data(), view, KindPlane(view.size(), kind_good)};
            std::vector<float> line;
            const auto median_of_line = [&](auto&& sample_at, std::size_t count) {
                line.clear();
                for (std::size_t k = 0; k < count; ++k) {
                    const double value = sample_at(k);
                    if (std::isfinite(value)) {
                        line.push_back(static_cast<float>(value));
                    }
                }
                return median_in_place(line);
            };

            // Defective columns, from the profile of the columns: the median of each column
            // after the median of each row is subtracted, compared with the baseline of its
            // neighbours (column_baseline). Columns whose difference lies more than column_sigma
            // robust standard deviations from that of all columns are defective in their whole
            // height; the others are pattern.
            std::vector<Kind> column_kinds(view.width, kind_good);
            if (options.column_sigma > 0.0) {
                std::vector<double> row_levels(view.height);
                for (std::size_t y = 0; y < view.height; ++y) {
                    row_levels[y] = median_of_line(
                        [&](std::size_t x) { return static_cast<double>(plane.value(x, y)); },
                        view.width);
                }
                std::vector<double> profile(view.width);
                for (std::size_t x = 0; x < view.width; ++x) {
                    profile[x] = median_of_line(
                        [&](std::size_t y) {
                            return static_cast<double>(plane.value(x, y)) - row_levels[y];
                        },
                        view.height);
                }
                // The columns found leave the baselines of their neighbours and the test is
                // repeated, so that a defective column does not make the next one look defective.
                std::vector<std::uint8_t> excluded(view.width, 0);
                std::vector<double> excess(view.width);
                std::vector<float> finite_excess;
                std::vector<double> scratch;
                for (int pass = 0; pass < column_passes; ++pass) {
                    std::fill(excess.begin(), excess.end(),
                              std::numeric_limits<double>::quiet_NaN());
                    finite_excess.clear();
                    for (std::size_t x = 0; x < view.width; ++x) {
                        // A baseline less certain than the median of six neighbours (a line,
                        // above all one extrapolated at an edge) scales the difference down by
                        // the ratio of the expected spreads, so that noise does not pass the
                        // limit there more often than elsewhere.
                        const ColumnBaseline baseline =
                            column_baseline(profile, excluded, x, scratch);
                        if (std::isfinite(baseline.level) && std::isfinite(profile[x])) {
                            const double widening =
                                std::max(1.0, std::sqrt((1.0 + baseline.variance) /
                                                        (1.0 + median_of_six_variance)));
                            excess[x] = (profile[x] - baseline.level) / widening;
                            finite_excess.push_back(static_cast<float>(excess[x]));
                        }
                    }
                    std::vector<Kind> found(view.width, kind_good);
                    if (finite_excess.size() >= minimum_defect_neighbours) {
                        std::vector<float> copy = finite_excess;
                        const double centre = median_in_place(copy);
                        const double spread = robust_spread(finite_excess);
                        for (std::size_t x = 0; x < view.width && spread > 0.0; ++x) {
                            const double score = (excess[x] - centre) / spread;
                            if (score > options.column_sigma) {
                                found[x] = kind_hot;
                            } else if (score < -options.column_sigma) {
                                found[x] = kind_cold;
                            }
                        }
                    }
                    const bool same = found == column_kinds;
                    column_kinds = std::move(found);
                    if (same) {
                        break;
                    }
                    for (std::size_t x = 0; x < view.width; ++x) {
                        excluded[x] = column_kinds[x] != kind_good ? 1 : 0;
                    }
                }
                for (const Kind kind : column_kinds) {
                    hot_columns += kind == kind_hot ? 1 : 0;
                    cold_columns += kind == kind_cold ? 1 : 0;
                }
                // The pixels of defective columns are neither judged nor neighbours.
                for (std::size_t y = 0; y < view.height; ++y) {
                    for (std::size_t x = 0; x < view.width; ++x) {
                        plane.kinds[y * view.width + x] = column_kinds[x];
                    }
                }
            }

            // The patterns of rows and columns, such as offsets that alternate from row to row,
            // are not defects: the median of each row of the differences is subtracted, then
            // that of each column.
            detail::DifferencePlane differences =
                detail::neighbour_differences(plane.samples, view, plane.kinds, quiet);
            for (std::size_t y = 0; y < view.height; ++y) {
                float* row = differences.data() + y * view.width;
                const double median = median_of_line(
                    [&](std::size_t x) { return static_cast<double>(row[x]); }, view.width);
                for (std::size_t x = 0; x < view.width && std::isfinite(median); ++x) {
                    row[x] = static_cast<float>(static_cast<double>(row[x]) - median);
                }
            }
            for (std::size_t x = 0; x < view.width; ++x) {
                const double median = median_of_line(
                    [&](std::size_t y) {
                        return static_cast<double>(differences[y * view.width + x]);
                    },
                    view.height);
                for (std::size_t y = 0; y < view.height && std::isfinite(median); ++y) {
                    float& value = differences[y * view.width + x];
                    value = static_cast<float>(static_cast<double>(value) - median);
                }
            }

            const NoiseMap noise(differences, view.width, view.height, quiet);
            plane_noise.push_back(static_cast<float>(noise.whole()));
            detail::parallel_for(
                view.height, rows_per_block, quiet, [&](std::size_t begin, std::size_t end) {
                    for (std::size_t y = begin; y < end; ++y) {
                        for (std::size_t x = 0; x < view.width; ++x) {
                            const std::size_t i = view.index(x, y);
                            if (column_kinds[x] != kind_good) {
                                kinds[i] = column_kinds[x];
                                continue;
                            }
                            const double difference = differences[y * view.width + x];
                            const double sigma = noise.at(x, y);
                            if (std::isfinite(difference) && sigma > 0.0) {
                                scores[i] = static_cast<float>(difference / sigma);
                            }
                        }
                    }
                });
            context.report_progress(static_cast<double>(c * views.size() + v + 1) /
                                    static_cast<double>(channels * views.size()));
        }

        // The limits, then the worst shares.
        for (std::size_t i = 0; i < scores.size(); ++i) {
            if (kinds[i] != kind_good || !std::isfinite(scores[i])) {
                continue;
            }
            if (options.hot_sigma > 0.0 && scores[i] > options.hot_sigma) {
                kinds[i] = kind_hot;
            } else if (options.cold_sigma > 0.0 && scores[i] < -options.cold_sigma) {
                kinds[i] = kind_cold;
            }
        }
        const auto mark_worst = [&](double share, bool hot) {
            const auto wanted = static_cast<std::size_t>(
                std::floor(share * static_cast<double>(dark.plane_size())));
            if (wanted == 0) {
                return;
            }
            // Candidates ordered by how far they lie out, then by position: the same pixels on
            // every run.
            std::vector<std::pair<float, std::size_t>> candidates;
            for (std::size_t i = 0; i < scores.size(); ++i) {
                const float score = hot ? scores[i] : -scores[i];
                if (std::isfinite(score) && score > 0.0F) {
                    candidates.emplace_back(score, i);
                }
            }
            const auto order = [](const std::pair<float, std::size_t>& a,
                                  const std::pair<float, std::size_t>& b) {
                return a.first > b.first || (a.first == b.first && a.second < b.second);
            };
            const std::size_t count = std::min(wanted, candidates.size());
            std::nth_element(candidates.begin(),
                             candidates.begin() + static_cast<std::ptrdiff_t>(count) - 1,
                             candidates.end(), order);
            for (std::size_t k = 0; k < count; ++k) {
                const std::size_t i = candidates[k].second;
                if (kinds[i] == kind_good) {
                    kinds[i] = hot ? kind_hot : kind_cold;
                }
            }
        };
        mark_worst(options.hot_share, true);
        mark_worst(options.cold_share, false);

        std::uint64_t hot = 0;
        std::uint64_t cold = 0;
        const auto output = result.image.plane(c);
        for (std::size_t i = 0; i < kinds.size(); ++i) {
            if (kinds[i] == kind_hot) {
                output[i] = defect_map_hot;
                ++hot;
            } else if (kinds[i] == kind_cold) {
                output[i] = defect_map_cold;
                ++cold;
            }
        }
        report.noise.push_back(median_in_place(plane_noise));
        report.hot.push_back(hot);
        report.cold.push_back(cold);
        report.hot_columns.push_back(hot_columns);
        report.cold_columns.push_back(cold_columns);
        if (static_cast<double>(hot + cold) >
            implausible_share * static_cast<double>(report.pixels)) {
            report.warnings.push_back(
                "the defect map marks " + share_text(hot + cold, report.pixels) + " of the pixels" +
                (channels == 1 ? std::string() : " of channel " + std::to_string(c + 1)) +
                "; the limits may be too low, or the frame may not be a dark");
        }
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }

    std::uint64_t hot_total = 0;
    std::uint64_t cold_total = 0;
    std::uint64_t hot_columns_total = 0;
    std::uint64_t cold_columns_total = 0;
    for (std::size_t c = 0; c < channels; ++c) {
        hot_total += report.hot[c];
        cold_total += report.cold[c];
        hot_columns_total += report.hot_columns[c];
        cold_columns_total += report.cold_columns[c];
    }
    auto& keywords = result.image.metadata().keywords;
    keywords.push_back({"IMAGETYP", std::string("Defect map"), "hot 1, cold 0.5, others 0"});
    keywords.push_back({"DEFHOT", static_cast<std::int64_t>(hot_total), "hot pixels marked"});
    keywords.push_back({"DEFCOLD", static_cast<std::int64_t>(cold_total), "cold pixels marked"});
    for (const auto& keyword : dark.metadata().keywords) {
        if (keyword.name == "BAYERPAT" || keyword.name == "XBAYROFF" ||
            keyword.name == "YBAYROFF" || keyword.name == "XBINNING" ||
            keyword.name == "YBINNING") {
            keywords.push_back(keyword);
        }
    }
    const auto limit_text = [](double limit) {
        return limit > 0.0 ? detail::number_text(limit) + " sigma" : std::string("off");
    };
    std::vector<std::string> history{"Starbench defect map:"};
    if (!dark_name.empty()) {
        history.push_back("of master dark " + std::string(dark_name));
    }
    history.push_back("neighbours " + std::string(defect_neighbours_identifier(neighbours)) +
                      ", hot " + limit_text(options.hot_sigma) + ", cold " +
                      limit_text(options.cold_sigma) + ", columns " +
                      limit_text(options.column_sigma));
    if (options.hot_share > 0.0 || options.cold_share > 0.0) {
        history.push_back("worst shares: hot " + detail::number_text(options.hot_share) +
                          ", cold " + detail::number_text(options.cold_share));
    }
    history.push_back(std::to_string(hot_total) + " hot and " + std::to_string(cold_total) +
                      " cold pixels, " + std::to_string(hot_columns_total) + " hot and " +
                      std::to_string(cold_columns_total) + " cold columns");
    for (std::string& entry : history) {
        keywords.push_back({"HISTORY", std::monostate{}, std::move(entry)});
    }
    context.report_progress(1.0);
    return result;
}

namespace {

/// A width rounded to hundredths of a pixel, as it is used and shown.
double hundredths(double value) { return std::round(value * 100.0) / 100.0; }

/// The pixels of the image within a centred square of at most side pixels, all channels.
Image centred_window(const Image& image, std::size_t side) {
    const std::size_t width = std::min(side, image.width());
    const std::size_t height = std::min(side, image.height());
    const std::size_t x0 = (image.width() - width) / 2;
    const std::size_t y0 = (image.height() - height) / 2;
    Image window(width, height, image.channels());
    for (std::size_t c = 0; c < image.channels(); ++c) {
        const auto from = image.plane(c);
        auto to = window.plane(c);
        for (std::size_t y = 0; y < height; ++y) {
            std::copy_n(from.begin() + static_cast<std::ptrdiff_t>((y0 + y) * image.width() + x0),
                        width, to.begin() + static_cast<std::ptrdiff_t>(y * width));
        }
    }
    return window;
}

/// The median FWHM along the shortest axis of the stars of an image that measure cleanly:
/// unsaturated, not crowded, away from the edge, at a signal to noise ratio of 10 or more. Spots
/// as sharp as a single pixel (hot pixels, cosmic-ray hits) are not stars to measure_stars.
std::pair<double, std::size_t> stars_width(const Image& image, const ExecutionContext& context) {
    const StarMeasurement measurement = measure_stars(image, {}, context);
    std::vector<double> widths;
    for (const MeasuredStar& star : measurement.stars) {
        if (!star.saturated && !star.crowded && !star.edge && !star.extra &&
            star.signal_to_noise >= 10.0 && std::isfinite(star.fwhm_minor)) {
            widths.push_back(star.fwhm_minor);
        }
    }
    if (widths.empty()) {
        return {std::numeric_limits<double>::quiet_NaN(), 0};
    }
    return {median_of_doubles(widths), widths.size()};
}

} // namespace

std::string_view star_width_source_identifier(StarWidthSource source) noexcept {
    switch (source) {
    case StarWidthSource::none:
        return "none";
    case StarWidthSource::given:
        return "given";
    case StarWidthSource::measured:
        return "measured";
    case StarWidthSource::too_few_stars:
        return "too_few_stars";
    case StarWidthSource::raw_colour:
        return "raw_colour";
    }
    return "given";
}

StarWidth choose_star_width(const Image& image, const DefectCorrectionOptions& options,
                            const ExecutionContext& context) {
    const DefectDetectionOptions& detection = options.detection;
    const bool automatic = detection.star_fwhm == automatic_star_fwhm;
    StarWidth width;
    width.fwhm = detection.star_fwhm;
    width.source = StarWidthSource::given;
    if (resolve_defect_neighbours(options.neighbours, image) == DefectNeighbours::cfa) {
        // Raw CFA data is not measured: the measurement takes the frame's colours for structure,
        // and the test across the colours finds the hot pixels it was made for only with
        // raw_colour_star_fwhm (see docs/procedures/cosmetic_correction.md). The test runs with
        // detection only: a map alone takes the width without it.
        if (automatic) {
            width.fwhm = options.detect && detection.cfa_star_test ? raw_colour_star_fwhm
                                                                   : fallback_star_fwhm;
            width.source = StarWidthSource::raw_colour;
        }
        return width;
    }
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    std::pair<double, std::size_t> found =
        stars_width(centred_window(image, star_width_window), quiet);
    if (found.second < fewest_width_stars &&
        (image.width() > star_width_window || image.height() > star_width_window)) {
        found = stars_width(image, quiet);
    }
    const auto [measured, stars] = found;
    if (stars < fewest_width_stars) {
        width.stars = stars;
        if (automatic) {
            width.fwhm = fallback_star_fwhm;
            width.source = StarWidthSource::too_few_stars;
        }
        return width;
    }
    width.measured = hundredths(measured);
    width.stars = stars;
    if (automatic) {
        width.fwhm = std::clamp(hundredths(automatic_star_width_factor * measured), 0.5,
                                largest_automatic_star_fwhm);
        width.source = StarWidthSource::measured;
    } else if (detection.star_fwhm > width.measured) {
        width.warning = "the sharpest stars to keep, " + detail::number_text(detection.star_fwhm) +
                        " px, are wider than the stars measure (" +
                        detail::number_text(width.measured) +
                        " px): the cores of sharp stars may be taken for defects";
    }
    return width;
}

std::string star_width_text(const StarWidth& width) {
    const std::string fwhm = detail::number_text(width.fwhm) + " px";
    switch (width.source) {
    case StarWidthSource::none:
        return {};
    case StarWidthSource::given:
        return std::isfinite(width.measured) ? fwhm + ", set by hand; stars measure " +
                                                   detail::number_text(width.measured) + " px"
                                             : fwhm + ", set by hand";
    case StarWidthSource::measured:
        return fwhm + ", " + detail::number_text(automatic_star_width_factor) + " x " +
               detail::number_text(width.measured) + " px measured on " +
               std::to_string(width.stars) + " stars";
    case StarWidthSource::too_few_stars:
        return fwhm + ", too few stars to measure (" + std::to_string(width.stars) + ")";
    case StarWidthSource::raw_colour:
        return fwhm + " for raw colour data, not measured";
    }
    return fwhm;
}

void check_defect_correction(const DefectCorrectionOptions& options) {
    if (options.detect) {
        check_limit(options.detection.hot_sigma, "hot_sigma", false);
        check_limit(options.detection.cold_sigma, "cold_sigma", false);
    }
    const double star_fwhm = options.detection.star_fwhm;
    if (star_fwhm != automatic_star_fwhm && (!std::isfinite(star_fwhm) || star_fwhm < 0.5)) {
        throw ParameterError("star_fwhm", detail::number_text(star_fwhm) +
                                              " is not a FWHM of 0.5 pixels or more, nor 0 for "
                                              "automatic");
    }
}

namespace {

/// What judging the average of a series (SeriesDefectFinder::finish) asks of the correction
/// besides the replacing.
struct AverageJudging {
    /// Marks the pixels found by detection: defect_map_hot, defect_map_cold.
    Image* found = nullptr;
    /// A cold pixel also lies this many noise units below the darker quarter of its ring.
    double cold_ring_margin = 0.0;
    /// A hot pixel lies at most this far above the median of its neighbours, in units of the
    /// samples (0: no limit).
    double hot_ceiling = 0.0;
    /// The test across the colours takes a pixel of another colour as lit from this many noise
    /// units above its background.
    double cross_presence = 0.0;
    /// The sharpest stars to keep, chosen already.
    StarWidth star_width;
};

DefectCorrection correct_defects_judging(Image& image, const Image* map,
                                         const DefectCorrectionOptions& options,
                                         const ExecutionContext& context,
                                         const AverageJudging* judging);

} // namespace

DefectCorrection correct_defects(Image& image, const Image* map,
                                 const DefectCorrectionOptions& options,
                                 const ExecutionContext& context) {
    return correct_defects_judging(image, map, options, context, nullptr);
}

namespace {

DefectCorrection correct_defects_judging(Image& image, const Image* map,
                                         const DefectCorrectionOptions& options,
                                         const ExecutionContext& context,
                                         const AverageJudging* judging) {
    check_defect_correction(options);
    if (map != nullptr && (map->width() != image.width() || map->height() != image.height() ||
                           (map->channels() != 1 && map->channels() != image.channels()))) {
        throw ProcessError("the defect map is " + std::to_string(map->width()) + " x " +
                           std::to_string(map->height()) + " pixels with " +
                           std::to_string(map->channels()) + " channels, but the image is " +
                           std::to_string(image.width()) + " x " + std::to_string(image.height()) +
                           " with " + std::to_string(image.channels()) +
                           " channels; a map needs the image's size and 1 channel or its "
                           "channels");
    }
    const DefectDetectionOptions& detection = options.detection;
    const DefectNeighbours resolved = resolve_defect_neighbours(options.neighbours, image);
    check_cfa_fits(image, resolved, "the image");
    const bool cfa = resolved == DefectNeighbours::cfa;
    DefectCorrection result;
    // The sharpest stars to keep, measured on the image as it comes, where they count: for
    // detection and for the hot pixels of a map.
    if (judging != nullptr) {
        result.star_width = judging->star_width;
    } else if (options.detect || map != nullptr) {
        result.star_width = choose_star_width(image, options, context);
    } else {
        // Nothing to judge by the stars: no star width chosen (StarWidthSource::none).
        result.star_width.fwhm = detection.star_fwhm;
    }
    const double star_fwhm = result.star_width.fwhm;
    const std::vector<PlaneView> views = plane_views(image.width(), image.height(), cfa);
    // A star of the given FWHM in the frame is half as wide in a plane of one CFA place.
    const double ratio =
        star_fwhm > 0.0 ? star_ratio_safety * sharp_star_ratio(star_fwhm / (cfa ? 2.0 : 1.0)) : 0.0;
    // With the test across the colours, which keeps the stars, a pixel found in the frame is
    // judged by its neighbours of the same colour as if they lay next to it: as a star of
    // star_fwhm would light pixels one pixel away. That finds the defects that the comparison with
    // neighbours two pixels away, where a sharp star has little light left, would let pass.
    const bool cross = cfa && options.detect && detection.cfa_star_test;
    const double found_ratio = cross ? star_ratio_safety * sharp_star_ratio(star_fwhm) : ratio;
    const double cross_ratio =
        cross ? star_ratio_safety * cross_colour_margin * adjacent_star_ratio(star_fwhm) : 0.0;
    // A candidate found in a frame with adjacent neighbours is also too sharp where the mean of
    // its four direct neighbours lies too far below the share of its light that the sharpest star
    // allowed gives them (direct_star_ratio), weighed by the noise of that comparison: finer than
    // the third brightest neighbour for weak candidates, whose light is a few noise units. Not for
    // the planes of raw colour data, whose neighbours lie two pixels away, nor for the average of
    // a series, which its vote judges.
    const bool direct = options.detect && !cfa && judging == nullptr && star_fwhm > 0.0;
    const double direct_share = direct ? direct_star_ratio(star_fwhm) : 0.0;
    const double direct_ratio = star_ratio_safety * direct_share;
    // The variance of m - b - direct_ratio (v - b), for the mean m of the four direct neighbours,
    // the background b and the pixel v: in units of the variance of one pixel's noise where all
    // of it is that of the sky, and the variance a star's light adds as shot noise, in units of
    // the variance that light of v - b adds to one pixel: its four neighbours carry direct_share
    // of it each, v all of it.
    const double direct_variance =
        0.25 + direct_ratio * direct_ratio +
        (1.0 - direct_ratio) * (1.0 - direct_ratio) * median_of_ring_variance;
    const double direct_shot_variance = direct_share / 4.0 + direct_ratio * direct_ratio;
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    context.report_progress(0.0);

    // What a plane of a channel is judged on: its samples with the kinds the map gives, and, for
    // detection or hot pixels of the map, the differences from the neighbours and their noise.
    struct Prepared {
        PlaneData plane;
        std::uint64_t from_map = 0;
        std::uint64_t hot_in_map = 0;
        detail::DifferencePlane differences;
        std::optional<NoiseMap> noise;
    };
    const auto prepare = [&](std::size_t c, std::size_t v) {
        const PlaneView& view = views[v];
        Prepared prepared{
            PlaneData{image.plane(c).data(), view, KindPlane(view.size())}, 0, 0, {}, std::nullopt};
        PlaneData& plane = prepared.plane;
        const std::size_t blocks = (view.height + rows_per_block - 1) / rows_per_block;
        // The kinds the map gives: marked pixels, and hot ones among them.
        std::vector<std::array<std::uint64_t, 2>> map_counts(blocks);
        const float* marks =
            map != nullptr ? map->plane(map->channels() == 1 ? 0 : c).data() : nullptr;
        detail::parallel_for(view.height, rows_per_block, quiet,
                             [&](std::size_t begin, std::size_t end) {
                                 std::array<std::uint64_t, 2> counts{};
                                 for (std::size_t y = begin; y < end; ++y) {
                                     std::uint8_t* kinds = plane.kinds.data() + y * view.width;
                                     if (marks == nullptr) {
                                         std::fill_n(kinds, view.width, std::uint8_t{kind_good});
                                         continue;
                                     }
                                     for (std::size_t x = 0; x < view.width; ++x) {
                                         const Kind kind = map_kind(marks[view.index(x, y)]);
                                         kinds[x] = kind;
                                         counts[0] += kind != kind_good ? 1U : 0U;
                                         counts[1] += kind == kind_hot ? 1U : 0U;
                                     }
                                 }
                                 map_counts[begin / rows_per_block] = counts;
                             });
        for (const auto& counts : map_counts) {
            prepared.from_map += counts[0];
            prepared.hot_in_map += counts[1];
        }
        if (options.detect || prepared.hot_in_map > 0) {
            prepared.differences =
                detail::neighbour_differences(plane.samples, view, plane.kinds, quiet);
            prepared.noise.emplace(prepared.differences, view.width, view.height, quiet);
        }
        return prepared;
    };
    // With the test across the colours, the planes of all four places are prepared first, since
    // a pixel is judged by the pixels of the other colours next to it.
    std::vector<Prepared> all;
    // Whether the pixels next to the pixel (x, y) of plane v, which have other colours, carry the
    // light of a star: on each axis, the left or the right one and the one above or below lies
    // above the background of its own plane by cross_presence of its noise, and by the share of
    // the pixel's light above its background that the sharpest star allowed gives it, less the
    // noise margin.
    const double presence = judging != nullptr ? judging->cross_presence : cross_presence;
    const auto lit_around = [&](std::size_t v, std::size_t x, std::size_t y, double light) {
        const PlaneView& view = views[v];
        const std::size_t column = view.x0 + 2 * x;
        const std::size_t row = view.y0 + 2 * y;
        const auto lit = [&](int dx, int dy) {
            const auto nx = static_cast<std::ptrdiff_t>(column) + dx;
            const auto ny = static_cast<std::ptrdiff_t>(row) + dy;
            if (nx < 0 || ny < 0 || nx >= static_cast<std::ptrdiff_t>(image.width()) ||
                ny >= static_cast<std::ptrdiff_t>(image.height())) {
                return false;
            }
            const auto ux = static_cast<std::size_t>(nx);
            const auto uy = static_cast<std::size_t>(ny);
            const Prepared& other = all[(uy % 2) * 2 + ux % 2];
            const std::size_t px = ux / 2;
            const std::size_t py = uy / 2;
            if (!other.noise || !other.plane.valid(px, py)) {
                return false;
            }
            const double sigma = other.noise->at(px, py);
            const double above = other.plane.value(px, py) - other.plane.ring_level(px, py, 2);
            return sigma > 0.0 && std::isfinite(above) && above > presence * sigma &&
                   above > cross_ratio * light - star_noise_margin * sigma;
        };
        return (lit(-1, 0) || lit(1, 0)) && (lit(0, -1) || lit(0, 1));
    };

    struct Replacement {
        std::size_t channel;
        std::size_t index;
        float value;
    };
    std::vector<Replacement> replacements;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        all.clear();
        if (cross) {
            for (std::size_t v = 0; v < views.size(); ++v) {
                all.push_back(prepare(c, v));
            }
        }
        for (std::size_t v = 0; v < views.size(); ++v) {
            Prepared local;
            Prepared& prepared = cross ? all[v] : (local = prepare(c, v));
            const PlaneView& view = views[v];
            PlaneData& plane = prepared.plane;
            const std::size_t blocks = (view.height + rows_per_block - 1) / rows_per_block;
            std::uint64_t from_map = prepared.from_map;
            const std::uint64_t hot_in_map = prepared.hot_in_map;
            const detail::DifferencePlane& differences = prepared.differences;
            const std::optional<NoiseMap>& noise = prepared.noise;
            const double cold_margin = judging != nullptr ? judging->cold_ring_margin : 0.0;
            const double hot_ceiling = judging != nullptr && judging->hot_ceiling > 0.0
                                           ? judging->hot_ceiling
                                           : std::numeric_limits<double>::infinity();
            float* found_marks = judging != nullptr && judging->found != nullptr
                                     ? judging->found->plane(c).data()
                                     : nullptr;
            // Whether the mean of the four direct neighbours of (x, y) lies too far below what the
            // sharpest star allowed would give them (see direct); false where one of them is
            // missing, not valid or far below the background. The shot noise of a star's light
            // is not known without the gain: it is taken as large as for a sky noise of
            // least_sky_electrons, a variance of 1 / least_sky_electrons of a pixel's per noise
            // unit of light.
            const auto direct_too_dark = [&](std::size_t x, std::size_t y, double value,
                                             double background, double sigma) {
                if (x == 0 || y == 0 || x + 1 >= view.width || y + 1 >= view.height) {
                    return false;
                }
                const std::array<std::pair<std::size_t, std::size_t>, 4> places{
                    {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}}};
                double sum = 0.0;
                double lowest = std::numeric_limits<double>::infinity();
                for (const auto& [nx, ny] : places) {
                    if (!plane.valid(nx, ny)) {
                        return false;
                    }
                    const double sample = plane.value(nx, ny);
                    sum += sample;
                    lowest = std::min(lowest, sample);
                }
                if (lowest < background - dark_neighbour_limit * sigma) {
                    return false;
                }
                const double light = value - background;
                const double pixel_variance = sigma * sigma / (1.0 + median_of_eight_variance);
                const double pixel_sigma = std::sqrt(pixel_variance);
                const double spread = std::sqrt(pixel_variance * direct_variance +
                                                pixel_sigma / least_sky_electrons *
                                                    std::max(light, 0.0) * direct_shot_variance);
                return sum / 4.0 - background < direct_ratio * light - direct_noise_margin * spread;
            };
            // The neighbours of (x, y) and whether it is too sharp for a star: its third
            // brightest neighbour lies below what the sharpest star allowed would give it, or,
            // with finer, the mean of its direct neighbours does (direct_too_dark). Also gives
            // the height of the third brightest neighbour above the background.
            struct Sharpness {
                bool known = false;
                bool too_sharp = false;
                double third_above = 0.0;
            };
            const auto sharpness = [&](std::size_t x, std::size_t y, double value, double sigma,
                                       double limit, bool finer) {
                std::array<float, 8> around{};
                const std::size_t count = plane.neighbours(x, y, around);
                const double background = plane.ring_level(x, y, 2);
                Sharpness answer;
                if (count < minimum_defect_neighbours || !std::isfinite(background) ||
                    !std::isfinite(value)) {
                    return answer;
                }
                const double third = third_largest(around, count);
                answer.known = true;
                answer.third_above = third - background;
                answer.too_sharp =
                    third - background < limit * (value - background) - star_noise_margin * sigma;
                if (finer && !answer.too_sharp) {
                    answer.too_sharp = direct_too_dark(x, y, value, background, sigma);
                }
                return answer;
            };
            // The pixels a pass marks, per block of rows: few, so they are listed rather than
            // marked in a plane, and the kinds are changed once the pass, which reads them, is
            // done.
            std::vector<std::vector<std::pair<std::size_t, Kind>>> marked(blocks);

            // Hot pixels of the map that lie in a star keep their calibrated value: the dark has
            // taken out what it could, and the median of the neighbours would cut the star. A
            // pixel too sharp for a star of star_fwhm (as chosen) is replaced; so is one in the
            // background.
            if (hot_in_map > 0) {
                detail::parallel_for(
                    view.height, rows_per_block, quiet, [&](std::size_t begin, std::size_t end) {
                        auto& list = marked[begin / rows_per_block];
                        for (std::size_t y = begin; y < end; ++y) {
                            for (std::size_t x = 0; x < view.width; ++x) {
                                if (plane.kinds[y * view.width + x] != kind_hot) {
                                    continue;
                                }
                                const double sigma = noise->at(x, y);
                                if (!(sigma > 0.0)) {
                                    continue;
                                }
                                const Sharpness star =
                                    sharpness(x, y, plane.value(x, y), sigma, ratio, false);
                                if (star.known && !star.too_sharp &&
                                    star.third_above > star_presence * sigma) {
                                    list.emplace_back(y * view.width + x, kind_good);
                                }
                            }
                        }
                    });
                for (auto& list : marked) {
                    for (const auto& [i, kind] : list) {
                        plane.kinds[i] = kind;
                        --from_map;
                        ++result.kept_in_stars;
                    }
                    list.clear();
                }
            }

            if (options.detect) {
                // The differences were measured without the map's pixels, so those kept are not
                // judged again.
                detail::parallel_for(
                    view.height, rows_per_block, quiet, [&](std::size_t begin, std::size_t end) {
                        auto& list = marked[begin / rows_per_block];
                        for (std::size_t y = begin; y < end; ++y) {
                            for (std::size_t x = 0; x < view.width; ++x) {
                                const double difference = differences[y * view.width + x];
                                if (!std::isfinite(difference)) {
                                    continue;
                                }
                                const double sigma = noise->at(x, y);
                                if (!(sigma > 0.0)) {
                                    continue;
                                }
                                const double value = plane.value(x, y);
                                if (difference > detection.hot_sigma * sigma) {
                                    if (difference <= hot_ceiling &&
                                        sharpness(x, y, value, sigma, found_ratio, direct)
                                            .too_sharp &&
                                        !(cross &&
                                          lit_around(v, x, y, value - plane.ring_level(x, y, 2)))) {
                                        list.emplace_back(y * view.width + x, kind_hot);
                                    }
                                } else if (difference < -detection.cold_sigma * sigma) {
                                    // Below the background around it as well: the darker
                                    // quarter of the ring. The flank of a star, the gap
                                    // between two close stars and the noise of a saturated
                                    // core lie below their neighbours but above that.
                                    const double ring = plane.ring_level(x, y, 1);
                                    if (value <
                                        (cold_margin > 0.0 ? ring - cold_margin * sigma : ring)) {
                                        list.emplace_back(y * view.width + x, kind_cold);
                                    }
                                }
                            }
                        }
                    });
                for (const auto& list : marked) {
                    for (const auto& [i, kind] : list) {
                        plane.kinds[i] = kind;
                        ++result.found;
                        if (found_marks != nullptr) {
                            found_marks[view.index(i % view.width, i / view.width)] =
                                kind == kind_hot ? defect_map_hot : defect_map_cold;
                        }
                    }
                }
            }
            result.from_map += from_map;
            if (judging != nullptr) {
                // The average is judged, not corrected: what was found is in judging->found.
                context.report_progress(static_cast<double>(c * views.size() + v + 1) /
                                        static_cast<double>(image.channels() * views.size()));
                continue;
            }

            // Every defect gets the median of its valid neighbours. Defects are not valid, so no
            // replacement depends on another.
            std::vector<std::vector<Replacement>> replaced(blocks);
            std::vector<std::array<std::uint64_t, 2>> kind_counts(blocks);
            detail::parallel_for(
                view.height, rows_per_block, quiet, [&](std::size_t begin, std::size_t end) {
                    std::array<float, 8> around{};
                    auto& block = replaced[begin / rows_per_block];
                    std::array<std::uint64_t, 2> counts{};
                    for (std::size_t y = begin; y < end; ++y) {
                        for (std::size_t x = 0; x < view.width; ++x) {
                            const std::uint8_t kind = plane.kinds[y * view.width + x];
                            if (kind == kind_good) {
                                continue;
                            }
                            counts[0] += kind == kind_hot ? 1U : 0U;
                            counts[1] += kind == kind_cold ? 1U : 0U;
                            const std::size_t count = plane.neighbours(x, y, around);
                            block.push_back({c, view.index(x, y),
                                             count == 0 ? std::numeric_limits<float>::quiet_NaN()
                                                        : static_cast<float>(median_of_few(
                                                              around.data(), count))});
                        }
                    }
                    kind_counts[begin / rows_per_block] = counts;
                });
            for (const auto& counts : kind_counts) {
                result.hot += counts[0];
                result.cold += counts[1];
            }
            for (auto& block : replaced) {
                replacements.insert(replacements.end(), block.begin(), block.end());
            }
            context.report_progress(static_cast<double>(c * views.size() + v + 1) /
                                    static_cast<double>(image.channels() * views.size()));
        }
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    for (const Replacement& replacement : replacements) {
        image.plane(replacement.channel)[replacement.index] = replacement.value;
        if (std::isnan(replacement.value)) {
            ++result.without_neighbours;
        } else {
            ++result.replaced;
        }
    }
    return result;
}

} // namespace

namespace {

/// Each frame's samples, in units of its noise, are summed as whole multiples of this share of
/// the noise, so that the sum does not depend on the order of the frames; a frame's sample is
/// limited to as many noise units as an int16_t holds of them (+-1024).
constexpr double series_steps_per_noise = 32.0;
constexpr std::int32_t series_largest_step = 32767;
/// The level of a plane is the median of at most about this many of its samples, taken on a
/// regular grid.
constexpr std::size_t series_level_samples = std::size_t{1} << 20U;
/// The sums are locked in about this many bands of rows.
constexpr std::size_t series_bands = 64;
/// What measuring a plane of a frame holds per sample of the plane: its differences from the
/// neighbours (4), its kinds (1) and the copy of the differences that their spread takes where
/// their MAD is 0 (4).
constexpr std::size_t series_plane_bytes = 9;
/// The test across the colours of the average takes a pixel of another colour as lit from this
/// many noise units of the average above its background: where a star's light there is too
/// faint to tell, as for a star that sits on the pixel in some frames only, the pixel is kept.
/// The neighbours of a hot pixel lie above it on both axes in about 0.2 % of cases.
constexpr double series_cross_presence = 2.0;
/// A raw colour average is measured for its stars on the mean of each 2 x 2 cell, which widens
/// a star: by the variance of a box two pixels wide, 1/3 of a pixel squared, which as a FWHM
/// squared is 8 ln 2 / 3 of a pixel squared.
const double series_cell_widening = 8.0 * std::log(2.0) / 3.0;

/// The median of the finite samples of a view on a regular grid of at most about
/// series_level_samples of them; NaN for none.
double series_level(const float* samples, const PlaneView& view) {
    std::size_t stride = 1;
    while (view.size() / (stride * stride) > series_level_samples) {
        ++stride;
    }
    std::vector<float> values;
    values.reserve((view.width / stride + 1) * (view.height / stride + 1));
    for (std::size_t y = 0; y < view.height; y += stride) {
        for (std::size_t x = 0; x < view.width; x += stride) {
            const float value = samples[view.index(x, y)];
            if (std::isfinite(value)) {
                values.push_back(value);
            }
        }
    }
    return median_in_place(values);
}

/// The sharpest stars of an average to keep, chosen automatically: measured on the average as on
/// a single frame, or for raw colour data on the mean of each 2 x 2 cell, which holds one sample
/// of every colour and so has no pattern, with the widening by the cell taken out.
StarWidth series_star_width(const Image& average, DefectNeighbours neighbours,
                            const ExecutionContext& context) {
    DefectCorrectionOptions measuring;
    measuring.detect = true;
    measuring.neighbours = DefectNeighbours::adjacent;
    if (neighbours != DefectNeighbours::cfa) {
        return choose_star_width(average, measuring, context);
    }
    const std::size_t width = average.width();
    const std::size_t height = average.height();
    if (width < 2 || height < 2) {
        StarWidth none;
        none.source = StarWidthSource::too_few_stars;
        return none;
    }
    Image cells(width - 1, height - 1, 1);
    const auto from = average.plane(0);
    auto to = cells.plane(0);
    for (std::size_t y = 0; y + 1 < height; ++y) {
        for (std::size_t x = 0; x + 1 < width; ++x) {
            const std::size_t i = y * width + x;
            to[y * (width - 1) + x] =
                static_cast<float>((static_cast<double>(from[i]) + from[i + 1] + from[i + width] +
                                    from[i + width + 1]) /
                                   4.0);
        }
    }
    const StarWidth measured = choose_star_width(cells, measuring, context);
    StarWidth width_chosen;
    width_chosen.stars = measured.stars;
    if (measured.source != StarWidthSource::measured) {
        width_chosen.fwhm = fallback_star_fwhm;
        width_chosen.source = StarWidthSource::too_few_stars;
        return width_chosen;
    }
    const double own =
        std::sqrt(std::max(measured.measured * measured.measured - series_cell_widening, 0.25));
    width_chosen.measured = hundredths(own);
    width_chosen.fwhm =
        std::clamp(hundredths(automatic_star_width_factor * own), 0.5, raw_colour_star_fwhm);
    width_chosen.source = StarWidthSource::measured;
    return width_chosen;
}

} // namespace

std::size_t series_frames_agreeing(std::size_t frames) noexcept { return (9 * frames + 9) / 10; }

std::string series_defects_text(const SeriesDefectReport& report) {
    const std::string series = "a series of " + std::to_string(report.frames) + " frames";
    if (!report.judged) {
        return series + ", fewer than " + std::to_string(fewest_series_frames) +
               ": nothing found from it";
    }
    return series + ": " + std::to_string(report.hot) + " hot and " + std::to_string(report.cold) +
           " cold pixels";
}

void check_series_defects(const SeriesDefectOptions& options) {
    check_limit(options.hot_sigma, "hot_sigma", false);
    check_limit(options.cold_sigma, "cold_sigma", false);
    if (options.star_fwhm != automatic_star_fwhm &&
        (!std::isfinite(options.star_fwhm) || options.star_fwhm < 0.5)) {
        throw ParameterError("star_fwhm", detail::number_text(options.star_fwhm) +
                                              " is not a FWHM of 0.5 pixels or more, nor 0 for "
                                              "automatic");
    }
}

std::size_t series_measuring_bytes(std::size_t width, std::size_t height, std::size_t channels,
                                   bool cfa) noexcept {
    const std::size_t plane = cfa ? ((width + 1) / 2) * ((height + 1) / 2) : width * height;
    return width * height * channels * sizeof(std::int8_t) + plane * series_plane_bytes +
           series_level_samples * sizeof(float);
}

std::size_t series_finishing_bytes(std::size_t width, std::size_t height, std::size_t channels,
                                   bool cfa) noexcept {
    const std::size_t samples = width * height * channels;
    const std::size_t pixels = width * height;
    // While the average is made from the sums: the series and the average. Then, the average
    // and the agreement of each sample (5 bytes) with the map of the columns and the marks
    // found (4 each), and what the judging of one channel holds: its planes' differences,
    // kinds and copies (all four places of the cell at once with the test across the colours),
    // or the mean of the cells for the width of the stars of raw colour data, whichever is more;
    // the measurement of the stars holds less (docs/developer/recorded-figures.md, "Times, memory
    // and the GPU", has the peaks measured).
    const std::size_t making = samples * (series_bytes_per_sample + sizeof(float));
    const std::size_t judging = samples * (sizeof(float) + 1 + 2 * sizeof(float)) +
                                pixels * (series_plane_bytes + (cfa ? sizeof(float) : 0));
    return std::max(making, judging);
}

struct SeriesDefectFinder::State {
    SeriesDefectOptions options;
    mutable std::mutex mutex;
    bool started = false;
    /// finish has begun: the sums are being released, no frame joins.
    bool finished = false;
    /// The sums and counts are released (finish, also one that threw).
    bool released = false;
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    DefectNeighbours neighbours = DefectNeighbours::adjacent;
    std::optional<CfaPattern> pattern;
    /// Frames added whole.
    std::size_t frames = 0;
    /// Frames that have begun to add their samples.
    std::size_t joined = 0;
    /// One lock per band of rows of the sums, so that frames add to different bands at once.
    std::size_t rows_per_band = 1;
    std::size_t band_count = 0;
    std::unique_ptr<std::mutex[]> bands;
    // Per sample of the frames, channel after channel: the sum of the frames that gave it a
    // finite sample, their number, and those of them in which it lies above and below the
    // median of its neighbours.
    std::vector<std::int32_t> sum;
    std::vector<std::uint16_t> count;
    std::vector<std::uint16_t> above;
    std::vector<std::uint16_t> below;
};

SeriesDefectFinder::SeriesDefectFinder(const SeriesDefectOptions& options)
    : state_(std::make_unique<State>()) {
    state_->options = options;
}

SeriesDefectFinder::~SeriesDefectFinder() = default;

std::size_t SeriesDefectFinder::frames() const {
    const std::lock_guard lock(state_->mutex);
    return state_->frames;
}

std::size_t SeriesDefectFinder::memory_size() const {
    const std::lock_guard lock(state_->mutex);
    return state_->started && !state_->released
               ? state_->width * state_->height * state_->channels * series_bytes_per_sample
               : 0;
}

std::size_t SeriesDefectFinder::finishing_memory_size() const {
    const std::lock_guard lock(state_->mutex);
    return state_->started ? series_finishing_bytes(state_->width, state_->height, state_->channels,
                                                    state_->neighbours == DefectNeighbours::cfa)
                           : 0;
}

std::size_t SeriesDefectFinder::measuring_memory_size() const {
    const std::lock_guard lock(state_->mutex);
    return state_->started ? series_measuring_bytes(state_->width, state_->height, state_->channels,
                                                    state_->neighbours == DefectNeighbours::cfa)
                           : 0;
}

void SeriesDefectFinder::add(const Image& frame, DefectNeighbours neighbours,
                             const std::optional<CfaPattern>& pattern,
                             const ExecutionContext& context) {
    (void)add(frame, neighbours, pattern, context, {});
}

bool SeriesDefectFinder::add(const Image& frame, DefectNeighbours neighbours,
                             const std::optional<CfaPattern>& pattern,
                             const ExecutionContext& context,
                             const std::function<bool()>& may_join) {
    State& state = *state_;
    const std::size_t width = frame.width();
    const std::size_t height = frame.height();
    const std::size_t channels = frame.channels();
    if (frame.plane_size() == 0 || channels == 0) {
        throw ProcessError("an empty frame cannot be part of a series");
    }
    if (neighbours == DefectNeighbours::automatic) {
        // As calibration resolves them: a pattern, however the file names it, is raw colour.
        neighbours = pattern && frame.channels() == 1
                         ? DefectNeighbours::cfa
                         : resolve_defect_neighbours(neighbours, frame);
    }
    check_cfa_fits(frame, neighbours, "a frame of the series");
    const auto pattern_name = [](const std::optional<CfaPattern>& named) {
        return named ? named->text() : std::string("none");
    };
    // The frame against the series as it stands (under the lock): before the frame is measured,
    // and again before it adds its samples, since a frame added meanwhile may have set the
    // series' properties.
    const auto check = [&] {
        if (state.finished) {
            throw ProcessError("the series is finished and takes no more frames");
        }
        if (state.started) {
            if (width != state.width || height != state.height || channels != state.channels) {
                throw ProcessError("the frame is " + detail::size_text(width, height, channels) +
                                   ", but the first frame of the series is " +
                                   detail::size_text(state.width, state.height, state.channels));
            }
            if (neighbours != state.neighbours || pattern != state.pattern) {
                throw ProcessError("the frame has the CFA pattern " + pattern_name(pattern) +
                                   ", but the first frame of the series has " +
                                   pattern_name(state.pattern));
            }
        }
        if (state.joined >= most_series_frames) {
            throw ProcessError("a series takes at most " + std::to_string(most_series_frames) +
                               " frames");
        }
    };
    {
        const std::lock_guard lock(state.mutex);
        check();
    }
    context.report_progress(0.0);
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    const bool cfa = neighbours == DefectNeighbours::cfa;
    const std::vector<PlaneView> views = plane_views(width, height, cfa);
    const std::size_t plane = width * height;

    // The measurement, which may be cancelled: per channel the level of each plane (each place
    // of the CFA cell) and one noise (for raw colour data the root of the mean square of the
    // spreads of the places, so that the colours keep their ratios), and per sample the side of
    // the median of its neighbours on which it lies (+1, -1; 0 for none).
    std::vector<std::int8_t> sides(plane * channels, 0);
    std::vector<std::vector<double>> levels(channels);
    std::vector<double> noises(channels, 0.0);
    const double measures = static_cast<double>(channels * views.size());
    for (std::size_t c = 0; c < channels; ++c) {
        const float* samples = frame.plane(c).data();
        double squares = 0.0;
        std::size_t counted = 0;
        for (std::size_t v = 0; v < views.size(); ++v) {
            const PlaneView& view = views[v];
            const detail::DifferencePlane differences = [&] {
                const KindPlane none(view.size(), kind_good);
                return detail::neighbour_differences(samples, view, none, quiet);
            }();
            const double spread = detail::plane_spread(differences, quiet);
            if (std::isfinite(spread)) {
                squares += spread * spread;
                ++counted;
            }
            levels[c].push_back(series_level(samples, view));
            std::int8_t* side = sides.data() + c * plane;
            detail::parallel_for(view.height, rows_per_block, quiet,
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t y = begin; y < end; ++y) {
                                         for (std::size_t x = 0; x < view.width; ++x) {
                                             const float d = differences[y * view.width + x];
                                             side[view.index(x, y)] = d > 0.0F   ? std::int8_t{1}
                                                                      : d < 0.0F ? std::int8_t{-1}
                                                                                 : std::int8_t{0};
                                         }
                                     }
                                 });
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            // Progress is that of the measurement: the adding below calls nothing back.
            context.report_progress(static_cast<double>(c * views.size() + v + 1) / measures);
        }
        noises[c] = counted > 0 ? std::sqrt(squares / static_cast<double>(counted)) : 0.0;
    }
    // The rows added so far, so that rows the threads could not take are added here.
    std::vector<std::uint8_t> added(height, 0);
    if (may_join && !may_join()) {
        return false;
    }

    std::size_t turn = 0;
    {
        const std::lock_guard lock(state.mutex);
        check();
        if (!state.started) {
            // The first frame added whole sets the series' properties; the sums are made before
            // anything is set, so that a lack of memory leaves the series unstarted.
            const std::size_t samples = plane * channels;
            std::vector<std::int32_t> sum(samples, 0);
            std::vector<std::uint16_t> count(samples, 0);
            std::vector<std::uint16_t> above(samples, 0);
            std::vector<std::uint16_t> below(samples, 0);
            // An even number of rows per band, so that a band holds whole 2 x 2 cells.
            const std::size_t rows_per_band =
                std::max<std::size_t>(2, (height / series_bands + 1) & ~std::size_t{1});
            const std::size_t band_count = (height + rows_per_band - 1) / rows_per_band;
            auto bands = std::make_unique<std::mutex[]>(band_count);
            state.sum = std::move(sum);
            state.count = std::move(count);
            state.above = std::move(above);
            state.below = std::move(below);
            state.rows_per_band = rows_per_band;
            state.band_count = band_count;
            state.bands = std::move(bands);
            state.started = true;
            state.width = width;
            state.height = height;
            state.channels = channels;
            state.neighbours = neighbours;
            state.pattern = pattern;
        }
        turn = state.joined++;
    }
    // The samples are added band of rows by band, each band under its own lock, beginning at a
    // band of the frame's turn so that frames added at once rarely wait for each other. Nothing
    // here is cancelled or calls back, and a row is added whole once: where the threads cannot
    // take the work (no memory to share it), the rows they left are added on this thread, so
    // that the frame is added whole. The sums are whole numbers: their order does not matter.
    const auto add_row = [&](std::size_t y) noexcept {
        for (std::size_t c = 0; c < channels; ++c) {
            const float* samples = frame.plane(c).data() + y * width;
            const std::int8_t* side = sides.data() + c * plane + y * width;
            const double noise = noises[c];
            const std::size_t at = c * plane + y * width;
            for (std::size_t x = 0; x < width; ++x) {
                const double level = levels[c][cfa ? (y % 2) * 2 + x % 2 : 0];
                const double value = samples[x];
                if (!std::isfinite(value) || !std::isfinite(level) || !(noise > 0.0)) {
                    continue;
                }
                const double steps =
                    std::nearbyint((value - level) / noise * series_steps_per_noise);
                state.sum[at + x] += static_cast<std::int32_t>(
                    std::clamp(steps, -double{series_largest_step}, double{series_largest_step}));
                ++state.count[at + x];
                if (side[x] > 0) {
                    ++state.above[at + x];
                } else if (side[x] < 0) {
                    ++state.below[at + x];
                }
            }
        }
        added[y] = 1;
    };
    ExecutionContext adding;
    adding.thread_limit = context.thread_limit;
    const std::size_t rows = state.rows_per_band;
    const std::size_t band_count = state.band_count;
    for (std::size_t b = 0; b < band_count; ++b) {
        const std::size_t band = (b + turn * 7) % band_count;
        const std::size_t first_row = band * rows;
        const std::size_t last_row = std::min(height, first_row + rows);
        const std::lock_guard lock(state.bands[band]);
        try {
            detail::parallel_for(
                last_row - first_row, 1, adding, [&](std::size_t begin, std::size_t end) {
                    for (std::size_t y = first_row + begin; y < first_row + end; ++y) {
                        add_row(y);
                    }
                });
        } catch (...) {
            // parallel_for has waited for the rows begun; the others follow here.
            for (std::size_t y = first_row; y < last_row; ++y) {
                if (added[y] == 0) {
                    add_row(y);
                }
            }
        }
    }
    const std::lock_guard lock(state.mutex);
    ++state.frames;
    return true;
}

SeriesDefects SeriesDefectFinder::finish(const ExecutionContext& context) {
    State& state = *state_;
    const std::lock_guard lock(state.mutex);
    const SeriesDefectOptions& options = state.options;
    check_series_defects(options);
    if (state.finished) {
        throw ProcessError("the series is finished already");
    }
    if (state.joined != state.frames) {
        throw ProcessError("frames are still being added to the series");
    }
    state.finished = true;
    const auto release = [&]() noexcept {
        std::vector<std::int32_t>().swap(state.sum);
        std::vector<std::uint16_t>().swap(state.count);
        std::vector<std::uint16_t>().swap(state.above);
        std::vector<std::uint16_t>().swap(state.below);
        state.released = true;
    };
    // A finish that is cancelled or fails releases the series too: it cannot be finished again.
    try {
        return finish_judging(context, release);
    } catch (...) {
        release();
        throw;
    }
}

SeriesDefects SeriesDefectFinder::finish_judging(const ExecutionContext& context,
                                                 const std::function<void()>& release) {
    State& state = *state_;
    const SeriesDefectOptions& options = state.options;
    SeriesDefects result;
    SeriesDefectReport& report = result.report;
    report.frames = state.frames;
    report.neighbours = state.neighbours;
    if (state.frames < fewest_series_frames) {
        release();
        return result;
    }
    report.judged = true;
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    context.report_progress(0.0);
    const std::size_t width = state.width;
    const std::size_t height = state.height;
    const std::size_t channels = state.channels;
    const std::size_t plane = width * height;
    // A pixel is judged where enough frames gave it a finite sample; others are no neighbours
    // either (NaN in the average).
    const std::size_t least = std::max(fewest_series_frames, (state.frames + 1) / 2);

    // The average over each sample's frames, in units of a frame's noise; then the agreement of
    // its frames (bit 1 above, bit 2 below), after which the sums and counts are released.
    Image average(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        float* samples = average.plane(c).data();
        detail::parallel_for(plane, 1U << 16U, quiet, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                const std::uint16_t n = state.count[c * plane + i];
                samples[i] =
                    n >= least ? static_cast<float>(static_cast<double>(state.sum[c * plane + i]) /
                                                    (series_steps_per_noise * n))
                               : std::numeric_limits<float>::quiet_NaN();
            }
        });
    }
    std::vector<std::int32_t>().swap(state.sum);
    std::vector<std::uint8_t> agreement(plane * channels, 0);
    detail::parallel_for(
        plane * channels, 1U << 16U, quiet, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                const std::uint16_t n = state.count[i];
                if (n < least) {
                    continue;
                }
                const std::size_t agreeing = series_frames_agreeing(n);
                agreement[i] = static_cast<std::uint8_t>((state.above[i] >= agreeing ? 1U : 0U) |
                                                         (state.below[i] >= agreeing ? 2U : 0U));
            }
        });
    release();

    // Defective columns of the average are not judged pixel by pixel: the map of a dark finds
    // them. They are not neighbours either.
    DefectMapOptions columns_only;
    columns_only.hot_sigma = 0.0;
    columns_only.cold_sigma = 0.0;
    columns_only.neighbours = state.neighbours;
    DefectMap columns = make_defect_map(average, columns_only, {}, quiet);
    context.report_progress(0.3);
    AverageJudging judging;
    if (options.star_fwhm == automatic_star_fwhm) {
        judging.star_width = series_star_width(average, state.neighbours, quiet);
    } else {
        judging.star_width.fwhm = options.star_fwhm;
        judging.star_width.source = StarWidthSource::given;
    }
    Image found(width, height, channels);
    judging.found = &found;
    judging.cold_ring_margin = options.cold_sigma;
    // What the average cannot tell from a star is kept. In raw colour data the pixels of a
    // colour lie two pixels apart, too far to tell the shape of an undersampled star from a
    // defect: a hot pixel there more than the hot limit of a frame's noise above its neighbours
    // (the average is in units of a frame's noise) is left to the detection in each frame, and
    // one whose light the other colours may carry is kept. Monochrome data, whose neighbours are
    // adjacent, have no such ceiling: there the test of a frame, which falls back to a width of
    // 1 pixel with few stars, leaves hot pixels of 15 noise units that the series finds.
    if (state.neighbours == DefectNeighbours::cfa) {
        judging.hot_ceiling = options.hot_sigma;
    }
    judging.cross_presence = series_cross_presence;
    DefectCorrectionOptions correction;
    correction.detect = true;
    correction.detection.hot_sigma = options.hot_sigma;
    correction.detection.cold_sigma = options.cold_sigma;
    correction.detection.star_fwhm = judging.star_width.fwhm;
    // Raw colour data whose stars are too few to measure: no width to judge the pixels of the
    // same colour two pixels away by as if they lay next to them, so they are judged where they
    // lie, which keeps the cores of stars and with them most hot pixels.
    correction.detection.cfa_star_test =
        options.cfa_star_test && (state.neighbours != DefectNeighbours::cfa ||
                                  judging.star_width.source != StarWidthSource::too_few_stars);
    correction.neighbours = state.neighbours;
    report.star_width = judging.star_width;
    correct_defects_judging(average, &columns.image, correction, context.part(0.3, 1.0), &judging);
    columns = DefectMap();
    average = Image();

    // The marks that the frames agree with; the others are taken out of the map.
    for (std::size_t c = 0; c < channels; ++c) {
        auto marks = found.plane(c);
        for (std::size_t i = 0; i < plane; ++i) {
            const std::uint8_t agreed = agreement[c * plane + i];
            if (marks[i] == defect_map_hot && (agreed & 1U) != 0) {
                ++report.hot;
            } else if (marks[i] == defect_map_cold && (agreed & 2U) != 0) {
                ++report.cold;
            } else {
                marks[i] = 0.0F;
            }
        }
    }
    result.map = std::move(found);
    auto& keywords = result.map.metadata().keywords;
    keywords.push_back({"IMAGETYP", std::string("Defect map"), "hot 1, cold 0.5, others 0"});
    keywords.push_back({"DEFHOT", static_cast<std::int64_t>(report.hot), "hot pixels marked"});
    keywords.push_back({"DEFCOLD", static_cast<std::int64_t>(report.cold), "cold pixels marked"});
    if (state.pattern) {
        keywords.push_back({"BAYERPAT", state.pattern->text(), "CFA pattern of the frames"});
    }
    const std::vector<std::string> history{
        "Starbench defect map: " + series_defects_text(report),
        "neighbours " + std::string(defect_neighbours_identifier(state.neighbours)) + ", hot " +
            detail::number_text(options.hot_sigma) + " sigma, cold " +
            detail::number_text(options.cold_sigma) + " sigma of the average",
        "marks kept where at least nine of ten (rounded up) of the frames that gave the pixel "
        "a finite sample agree; pixels with fewer than " +
            std::to_string(least) + " such frames not judged",
        "sharpest stars kept: " + star_width_text(report.star_width)};
    for (const std::string& entry : history) {
        keywords.push_back({"HISTORY", std::monostate{}, entry});
    }
    context.report_progress(1.0);
    return result;
}

} // namespace starbench
