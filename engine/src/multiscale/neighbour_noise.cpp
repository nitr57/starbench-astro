// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/neighbour_noise.h"

#include "multiscale/opponent_colour.h"
#include "multiscale/starlet.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "statistics_range.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <random>
#include <stdexcept>
#include <vector>

namespace starbench::detail {

namespace {

/// Rows per block of the loops that take the differences.
constexpr std::size_t rows_per_block = 64;

/// Width of the clipping of the noise measurement, in noise widths.
constexpr double clip_widths = 3.0;

/// The sampled Gaussian of width blur, centred, scaled to a sum of 1; {1} for blur 0.
std::vector<double> blur_weights(double blur) {
    if (!(blur > 0.0)) {
        return {1.0};
    }
    // int(6 b + 1/2) samples on each side.
    const auto reach = static_cast<std::size_t>(6.0 * blur + 0.5);
    std::vector<double> weights(2 * reach + 1);
    double sum = 0.0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        const double k = static_cast<double>(i) - static_cast<double>(reach);
        weights[i] = std::exp(-0.5 * (k / blur) * (k / blur));
        sum += weights[i];
    }
    for (double& weight : weights) {
        weight /= sum;
    }
    return weights;
}

/// The convolution of two centred sequences, centred (full length).
std::vector<double> convolved(const std::vector<double>& a, const std::vector<double>& b) {
    std::vector<double> result(a.size() + b.size() - 1, 0.0);
    for (std::size_t i = 0; i < a.size(); ++i) {
        for (std::size_t k = 0; k < b.size(); ++k) {
            result[i + k] += a[i] * b[k];
        }
    }
    return result;
}

/// The one-dimensional responses of c_0 .. c_count to a blurred impulse: the blur, then the B3
/// filters at spacings 1, 2, 4, ...
std::vector<std::vector<double>> blurred_responses(std::size_t count, double blur) {
    std::vector<std::vector<double>> responses{blur_weights(blur)};
    for (std::size_t j = 0; j < count; ++j) {
        const std::size_t spacing = std::size_t{1} << j;
        std::vector<double> filter(4 * spacing + 1, 0.0);
        filter[0] = 1.0 / 16.0;
        filter[spacing] = 4.0 / 16.0;
        filter[2 * spacing] = 6.0 / 16.0;
        filter[3 * spacing] = 4.0 / 16.0;
        filter[4 * spacing] = 1.0 / 16.0;
        responses.push_back(convolved(responses.back(), filter));
    }
    return responses;
}

/// The inner product of two centred sequences of odd lengths, aligned at their centres.
double centred_product(const std::vector<double>& a, const std::vector<double>& b) {
    const std::size_t shift = (b.size() - a.size()) / 2; // b is the longer
    double sum = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        sum += a[i] * b[i + shift];
    }
    return sum;
}

/// The side of the square blocks of equal samples that mark an area without noise, the steps by
/// which the marks then grow into equal neighbours, and how far from a sample the samples that
/// decide whether it is marked can lie (the top of neighbour_noise.h).
constexpr std::size_t flat_side = 5;
constexpr std::size_t flat_growth = 2;
constexpr std::size_t flat_reach = flat_side - 1 + flat_growth;

/// Whether sample (x, y) of a plane of width x height samples is marked by flat_samples, from
/// the samples within flat_reach of it alone. value(x, y) gives a sample, NaN where it is not
/// usable. Most samples of a noisy plane are settled by their four neighbours, most inside an
/// area by the block about them.
template <typename Value>
bool flat_at(const Value& value, std::size_t width, std::size_t height, std::size_t x,
             std::size_t y) {
    const float centre = value(x, y);
    // A marked sample has a neighbour of its value to its left or right, above or below: in its
    // block, or on the way to it.
    if (!((x > 0 && value(x - 1, y) == centre) || (x + 1 < width && value(x + 1, y) == centre) ||
          (y > 0 && value(x, y - 1) == centre) || (y + 1 < height && value(x, y + 1) == centre))) {
        return false;
    }
    constexpr std::size_t half = flat_side / 2;
    if (x >= half && y >= half && x + half < width && y + half < height) {
        bool block = true;
        for (std::size_t k = 0; k < flat_side * flat_side && block; ++k) {
            block = value(x - half + k % flat_side, y - half + k / flat_side) == centre;
        }
        if (block) {
            return true;
        }
    }
    // Only blocks of the centre's value can mark it, and those that do lie within flat_reach.
    // Each row of the window is a word, bit i for column left + i.
    constexpr std::size_t side = 2 * flat_reach + 1;
    static_assert(side <= 16);
    const std::size_t left = x >= flat_reach ? x - flat_reach : 0;
    const std::size_t top = y >= flat_reach ? y - flat_reach : 0;
    const std::size_t across = std::min(width, x + flat_reach + 1) - left;
    const std::size_t down = std::min(height, y + flat_reach + 1) - top;
    if (across < flat_side || down < flat_side) {
        return false;
    }
    const auto all = static_cast<std::uint32_t>((1U << across) - 1U);
    std::array<std::uint32_t, side> equal{};
    std::array<std::uint32_t, side> runs{};
    for (std::size_t j = 0; j < down; ++j) {
        for (std::size_t i = 0; i < across; ++i) {
            if (value(left + i, top + j) == centre) {
                equal.at(j) |= 1U << i;
            }
        }
        // Bit i where the flat_side samples from column i on are equal.
        runs.at(j) = equal.at(j);
        for (std::size_t k = 1; k < flat_side; ++k) {
            runs.at(j) &= equal.at(j) >> k;
        }
    }
    std::array<std::uint32_t, side> marks{};
    for (std::size_t j = 0; j + flat_side <= down; ++j) {
        std::uint32_t starts = runs.at(j);
        for (std::size_t k = 1; k < flat_side; ++k) {
            starts &= runs.at(j + k);
        }
        std::uint32_t covered = 0;
        for (std::size_t k = 0; k < flat_side; ++k) {
            covered |= starts << k;
        }
        for (std::size_t k = 0; k < flat_side; ++k) {
            marks.at(j + k) |= covered & all;
        }
    }
    for (std::size_t step = 0; step < flat_growth; ++step) {
        std::array<std::uint32_t, side> grown{};
        for (std::size_t j = 0; j < down; ++j) {
            std::uint32_t reached = (marks.at(j) << 1U) | (marks.at(j) >> 1U);
            if (j > 0) {
                reached |= marks.at(j - 1);
            }
            if (j + 1 < down) {
                reached |= marks.at(j + 1);
            }
            grown.at(j) = (marks.at(j) | (reached & equal.at(j))) & all;
        }
        marks = grown;
    }
    return ((marks.at(y - top) >> (x - left)) & 1U) != 0;
}

double difference_noise(std::span<const float> differences, const ExecutionContext& context) {
    const auto measured =
        clipped_background(differences, clip_widths, std::numeric_limits<float>::max(), context);
    return measured && std::isfinite(measured->noise) ? measured->noise : 0.0;
}

NeighbourNoise fitted_noise(const std::array<double, 2>& noise) {
    NeighbourNoise result;
    result.lag1 = noise[0];
    result.lag2 = noise[1];
    if (result.lag1 > 0.0 && result.lag2 > 0.0) {
        const double ratio = result.lag1 / result.lag2;
        double nearest = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < neighbour_blur_count; ++i) {
            const double blur = neighbour_blur(i);
            const double model = std::sqrt((1.0 - blurred_noise_correlation(blur, 1)) /
                                           (1.0 - blurred_noise_correlation(blur, 2)));
            const double distance = std::abs(model - ratio);
            if (distance < nearest) {
                nearest = distance;
                result.blur = blur;
            }
        }
    }
    if (result.lag1 > 0.0) {
        result.sigma =
            result.lag1 / std::sqrt(2.0 * (1.0 - blurred_noise_correlation(result.blur, 1)));
    }
    return result;
}

} // namespace

std::vector<std::uint8_t> flat_samples(std::span<const float> plane, PlaneSize size,
                                       std::span<const std::uint8_t> usable,
                                       const ExecutionContext& context) {
    const std::size_t width = size.width;
    const std::size_t height = size.height;
    if (plane.size() != size.count() || (!usable.empty() && usable.size() != size.count())) {
        throw std::invalid_argument("flat_samples: invalid arguments");
    }
    if (width < flat_side || height < flat_side) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        context.report_progress(1.0);
        return {};
    }
    const auto taken = [&](std::size_t s) { return usable.empty() || usable[s] != 0; };
    const std::size_t count = size.count();
    // 1 where the flat_side samples from the sample on to the right are usable and equal.
    std::vector<std::uint8_t> first(count);
    std::vector<std::uint8_t> found(height, 0);
    parallel_for(
        height, rows_per_block, context.part(0.0, 0.5), [&](std::size_t begin, std::size_t end) {
            for (std::size_t y = begin; y < end; ++y) {
                const std::size_t row = y * width;
                std::size_t run = 0; // equal usable samples from x + 1 on
                for (std::size_t x = width; x-- > 0;) {
                    const std::size_t s = row + x;
                    run = !taken(s)                             ? 0
                          : run > 0 && plane[s] == plane[s + 1] ? std::min(run + 1, flat_side)
                                                                : 1;
                    first[s] = run == flat_side ? 1 : 0;
                    found[y] = found[y] | first[s];
                }
            }
        });
    if (std::find(found.begin(), found.end(), std::uint8_t{1}) == found.end()) {
        context.report_progress(1.0);
        return {};
    }
    // The blocks, at their first sample; then every sample of a block.
    std::vector<std::uint8_t> marks(count, 0);
    const std::size_t last = height - flat_side + 1;
    std::fill(found.begin(), found.end(), std::uint8_t{0});
    parallel_for(last, rows_per_block, context.part(0.5, 0.6),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t y = begin; y < end; ++y) {
                         for (std::size_t x = 0; x + flat_side <= width; ++x) {
                             const std::size_t s = y * width + x;
                             bool block = true;
                             for (std::size_t k = 0; k < flat_side && block; ++k) {
                                 const std::size_t t = s + k * width;
                                 block = first[t] != 0 && plane[t] == plane[s];
                             }
                             marks[s] = block ? 1 : 0;
                             found[y] = found[y] | marks[s];
                         }
                     }
                 });
    if (std::find(found.begin(), found.end(), std::uint8_t{1}) == found.end()) {
        context.report_progress(1.0);
        return {};
    }
    parallel_for(height, rows_per_block, context.part(0.6, 0.7),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t y = begin; y < end; ++y) {
                         const std::size_t row = y * width;
                         for (std::size_t x = 0; x < width; ++x) {
                             std::uint8_t covered = 0;
                             for (std::size_t k = 0; k < flat_side && k <= x; ++k) {
                                 covered |= marks[row + x - k];
                             }
                             first[row + x] = covered;
                         }
                     }
                 });
    parallel_for(height, rows_per_block, context.part(0.7, 0.8),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t y = begin; y < end; ++y) {
                         const std::size_t row = y * width;
                         for (std::size_t x = 0; x < width; ++x) {
                             std::uint8_t covered = 0;
                             for (std::size_t k = 0; k < flat_side && k <= y; ++k) {
                                 covered |= first[row - k * width + x];
                             }
                             marks[row + x] = covered;
                         }
                     }
                 });
    for (std::size_t step = 0; step < flat_growth; ++step) {
        const double from = 0.8 + 0.2 * static_cast<double>(step) / flat_growth;
        parallel_for(height, rows_per_block, context.part(from, from + 0.2 / flat_growth),
                     [&](std::size_t begin, std::size_t end) {
                         for (std::size_t y = begin; y < end; ++y) {
                             for (std::size_t x = 0; x < width; ++x) {
                                 const std::size_t s = y * width + x;
                                 const auto reaches = [&](std::size_t t) {
                                     return marks[t] != 0 && plane[t] == plane[s];
                                 };
                                 first[s] =
                                     marks[s] != 0 ||
                                             (taken(s) && ((x > 0 && reaches(s - 1)) ||
                                                           (x + 1 < width && reaches(s + 1)) ||
                                                           (y > 0 && reaches(s - width)) ||
                                                           (y + 1 < height && reaches(s + width))))
                                         ? 1
                                         : 0;
                             }
                         }
                     });
        marks.swap(first);
    }
    return marks;
}

bool flat_sample(std::span<const float> plane, PlaneSize size, std::span<const std::uint8_t> usable,
                 std::size_t x, std::size_t y) {
    if (plane.size() != size.count() || (!usable.empty() && usable.size() != size.count()) ||
        x >= size.width || y >= size.height) {
        throw std::invalid_argument("flat_sample: invalid arguments");
    }
    const auto value = [&](std::size_t u, std::size_t v) {
        const std::size_t s = v * size.width + u;
        return usable.empty() || usable[s] != 0 ? plane[s]
                                                : std::numeric_limits<float>::quiet_NaN();
    };
    return flat_at(value, size.width, size.height, x, y);
}

double neighbour_blur(std::size_t index) noexcept { return static_cast<double>(index) / 20.0; }

double blurred_noise_correlation(double blur, std::size_t lag) {
    const std::vector<double> g = blur_weights(blur);
    double zero = 0.0;
    double at_lag = 0.0;
    for (std::size_t k = 0; k < g.size(); ++k) {
        zero += g[k] * g[k];
        if (k + lag < g.size()) {
            at_lag += g[k] * g[k + lag];
        }
    }
    return at_lag / zero;
}

double blurred_starlet_noise_factor(std::size_t layer, double blur) {
    if (layer >= max_starlet_layers || !(blur >= 0.0)) {
        throw std::invalid_argument("blurred_starlet_noise_factor: invalid arguments");
    }
    const std::vector<std::vector<double>> responses = blurred_responses(layer + 1, blur);
    const std::vector<double>& g = responses.front();
    const std::vector<double>& a = responses[layer];
    const std::vector<double>& b = responses[layer + 1];
    const double aa = centred_product(a, a);
    const double ab = centred_product(a, b);
    const double bb = centred_product(b, b);
    const double gg = centred_product(g, g);
    // The layer's response is A(x) A(y) - B(x) B(y); its sum of squares over that of G(x) G(y).
    return std::sqrt(std::max(aa * aa - 2.0 * ab * ab + bb * bb, 0.0)) / gg;
}

double NeighbourNoise::layer_noise(std::size_t layer) const {
    return sigma * blurred_starlet_noise_factor(layer, blur);
}

NeighbourNoise neighbour_noise(std::span<const float> plane, PlaneSize size,
                               std::span<const std::uint8_t> usable,
                               const ExecutionContext& context) {
    const std::size_t count = size.count();
    if (plane.size() != count || (!usable.empty() && usable.size() != count)) {
        throw std::invalid_argument("neighbour_noise: invalid arguments");
    }
    const std::vector<std::uint8_t> flat =
        flat_samples(plane, size, usable, context.part(0.0, 0.1));
    const auto taken = [&](std::size_t s) {
        return (usable.empty() || usable[s] != 0) && (flat.empty() || flat[s] == 0);
    };
    constexpr float none = std::numeric_limits<float>::quiet_NaN();
    std::array<double, 2> noise{};
    PlaneBuffer differences;
    for (std::size_t lag = 1; lag <= 2; ++lag) {
        const ExecutionContext part = context.part(0.1 + 0.45 * static_cast<double>(lag - 1),
                                                   0.1 + 0.45 * static_cast<double>(lag));
        const std::size_t across = size.width > lag ? size.width - lag : 0;
        const std::size_t down = size.height > lag ? size.height - lag : 0;
        const std::size_t along_rows = across * size.height;
        const std::size_t along_columns = size.width * down;
        differences.resize(along_rows + along_columns);
        // Along the rows first, then along the columns; NaN where a sample does not take part,
        // which the measurement leaves out.
        parallel_for(size.height, rows_per_block, part.part(0.0, 0.2),
                     [&](std::size_t begin, std::size_t end) {
                         for (std::size_t y = begin; y < end; ++y) {
                             const std::size_t row = y * size.width;
                             for (std::size_t x = 0; x < across; ++x) {
                                 const std::size_t s = row + x;
                                 differences[y * across + x] =
                                     taken(s) && taken(s + lag)
                                         ? float_result(static_cast<double>(plane[s + lag]) -
                                                        static_cast<double>(plane[s]))
                                         : none;
                             }
                             if (y < down) {
                                 for (std::size_t x = 0; x < size.width; ++x) {
                                     const std::size_t s = row + x;
                                     const std::size_t below = s + lag * size.width;
                                     differences[along_rows + row + x] =
                                         taken(s) && taken(below)
                                             ? float_result(static_cast<double>(plane[below]) -
                                                            static_cast<double>(plane[s]))
                                             : none;
                                 }
                             }
                         }
                     });
        noise.at(lag - 1) = difference_noise(differences, part.part(0.2, 1.0));
    }
    const NeighbourNoise result = fitted_noise(noise);
    context.report_progress(1.0);
    return result;
}

double brightness_noise(const Image& input, const ExecutionContext& context) {
    const auto r = input.plane(0);
    const auto g = input.plane(1);
    const auto b = input.plane(2);
    const auto brightness = [&](std::size_t i) {
        return float_result(to_opponent(r[i], g[i], b[i]).i1);
    };
    const std::size_t width = input.width();
    const std::size_t height = input.height();
    const auto value = [&](std::size_t x, std::size_t y) {
        const float v = brightness(y * width + x);
        return std::isfinite(v) ? v : std::numeric_limits<float>::quiet_NaN();
    };
    // Index the same pairs as neighbour_noise, along rows first, then columns. Take one pair
    // per equal part of the list, varying its position so that a regular pattern of pixels
    // cannot always fall between the samples. A fixed sequence keeps every run alike.
    constexpr std::size_t limit = 32768;
    std::minstd_rand positions(1);
    std::array<double, 2> noise{};
    PlaneBuffer differences;
    bool enough = true;
    for (std::size_t lag = 1; lag <= 2 && enough; ++lag) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const std::size_t across = width > lag ? width - lag : 0;
        const std::size_t along_rows = across * height;
        const std::size_t pairs = along_rows + (height > lag ? height - lag : 0) * width;
        const std::size_t count = std::min(pairs, limit);
        differences.resize(count);
        for (std::size_t k = 0; k < count; ++k) {
            std::size_t pair = k;
            if (pairs > limit) {
                const auto boundary = [pairs](std::size_t part) {
                    return part * (pairs / limit) + part * (pairs % limit) / limit;
                };
                const std::size_t start = boundary(k);
                pair = start + positions() % (boundary(k + 1) - start);
            }
            const bool row = pair < along_rows;
            const std::size_t i = row ? pair + (pair / across) * lag : pair - along_rows;
            const std::size_t j = i + (row ? lag : lag * width);
            // A non-finite sample makes the difference non-finite. Clipping leaves it out, and
            // so the samples of areas without noise.
            const auto flat = [&](std::size_t s) {
                return flat_at(value, width, height, s % width, s / width);
            };
            differences[k] = flat(i) || flat(j)
                                 ? std::numeric_limits<float>::quiet_NaN()
                                 : float_result(static_cast<double>(brightness(j)) - brightness(i));
        }
        // Too few pairs left outside areas without noise and missing samples: see the header.
        const auto left = static_cast<std::size_t>(std::count_if(
            differences.begin(), differences.end(), [](float d) { return std::isfinite(d); }));
        enough = left >= (count + 3) / 4;
        if (enough) {
            noise.at(lag - 1) =
                difference_noise(differences, context.part(0.25 * static_cast<double>(lag - 1),
                                                           0.25 * static_cast<double>(lag)));
        }
    }
    if (enough) {
        context.report_progress(1.0);
        return fitted_noise(noise).sigma;
    }
    differences = PlaneBuffer(); // release before the plane is measured
    const std::size_t count = width * height;
    PlaneBuffer plane(count);
    std::vector<std::uint8_t> usable(count);
    parallel_for(height, rows_per_block, context.part(0.5, 0.55),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t i = begin * width; i < end * width; ++i) {
                         plane[i] = brightness(i);
                         usable[i] = std::isfinite(plane[i]) ? 1 : 0;
                     }
                 });
    return neighbour_noise(plane, PlaneSize{width, height}, usable, context.part(0.55, 1.0)).sigma;
}

} // namespace starbench::detail
