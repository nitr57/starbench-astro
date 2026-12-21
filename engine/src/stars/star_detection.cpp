// SPDX-License-Identifier: GPL-3.0-or-later

// Steps 1 to 6 of star_selection (stars/star_detection.h); the method is described at the top of
// processes/star_selection.cpp.

#include "stars/star_detection.h"

#include "multiscale/starlet.h"
#include "process/parallel.h"
#include "processes/brightness.h"
#include "radix_selection.h"
#include "statistics_range.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

/// Samples per block of the loops over the plane.
constexpr std::size_t samples_per_block = std::size_t{1} << 16U;

/// Footprints reach down to this fraction of the detection level, but not below
/// smallest_footprint noise widths.
constexpr double footprint_fraction = 0.5;
constexpr double smallest_footprint = 1.5;

/// The noise classes by level: at most this many, each with at least smallest_class pixels.
constexpr std::size_t noise_classes = 32;
constexpr std::size_t smallest_class = 4096;
/// Bins of the histogram of the levels from which the classes are cut.
constexpr std::size_t level_bins = 4096;
/// The noise of a class is at least this fraction of the noise over the whole image.
constexpr double least_noise_fraction = 0.25;
/// From the median absolute deviation to the standard deviation of Gaussian noise.
constexpr double mad_to_sigma = 1.4826;

constexpr double pi = 3.14159265358979323846;

/// A star footprint wider than the largest star must be round, with the longest axis at most
/// this many times the shortest, or thin, with the standard deviation of its pixel positions
/// across it at most this share of the largest star (a diffraction spike).
constexpr double most_elongated_star = 1.6;
constexpr double thinnest_share = 0.125;

/// The profile test (step 6): the fractions of the height at which the edge width is measured,
/// the heights (in footprint levels times the noise) from which a candidate is tested and from
/// which it is a reference, the references on each side of a height that give the locus there,
/// the spread of the stars around the locus, and the noise widths of the allowance.
constexpr double edge_top = 0.9;
constexpr double edge_bottom = 0.25;
constexpr double tested_height = 4.0;
constexpr double reference_height = 8.0;
constexpr std::size_t locus_neighbours = 25;
constexpr double locus_spread = 1.3;
constexpr double locus_noise_widths = 2.0;
/// The profile of a star above a quarter of its height is as round as those of the other stars:
/// the ratio of its axes is at most most_elongated_profile times the ratio of the locus, plus
/// elongation_noise_widths times the noise over the height.
constexpr double most_elongated_profile = 1.2;
constexpr double elongation_noise_widths = 3.0;
/// A profile whose area above nine tenths of the height is at least this share of its area
/// above a quarter has a flat top (clipped at the white point, or compressed by a stretch); its
/// shape is not tested, since clipping merges close pairs and bleeds.
constexpr double flat_top_share = 0.25;
/// The region of a candidate too faint for the profile test is at most this many times the
/// area A_25 of the locus.
constexpr double faint_area_factor = 2.0;

/// A candidate is sharper than any star when the mean of the four pixels beside its peak stands
/// above the sky less than this share of the peak's height above it, the sky being the median of
/// the sixteen pixels two steps from the peak: a Gaussian profile of a standard deviation of 0.3
/// pixels centred on a pixel gives 0.053, one of 0.4 pixels (the narrowest profile the star
/// measurement takes as a star, stars/star_fit.h) 0.13, and more off the pixel's centre.
constexpr double sharpest_neighbour_share = 0.05;

/// A spike piece is elongated: its longest axis at least this many times its shortest. It is
/// taken with a star at least spike_contrast times higher, within spike_reach x 2^K pixels.
constexpr double least_spike_elongation = 2.0;
constexpr double spike_contrast = 10.0;
constexpr std::size_t spike_reach = 2;

/// The noise of D as a function of the level c_K: the mean levels of the classes and their noise.
struct NoiseModel {
    std::vector<double> levels;
    std::vector<double> sigmas;

    /// The noise at a level, interpolated linearly between the classes and constant beyond the
    /// first and last.
    [[nodiscard]] double at(double level) const {
        if (levels.size() == 1 || !(level > levels.front())) {
            return sigmas.front();
        }
        if (level >= levels.back()) {
            return sigmas.back();
        }
        const auto upper = std::upper_bound(levels.begin(), levels.end(), level);
        const auto i = static_cast<std::size_t>(upper - levels.begin());
        const double t = (level - levels[i - 1]) / (levels[i] - levels[i - 1]);
        return sigmas[i - 1] + (sigmas[i] - sigmas[i - 1]) * t;
    }
};

/// 1.4826 times the median absolute deviation from the median of the values (which it
/// reorders); 0 for no values. Takes the upper of the two middle values for an even count.
double robust_sigma(std::span<float> values) {
    if (values.empty()) {
        return 0.0;
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    const auto median = static_cast<double>(*middle);
    for (float& value : values) {
        value = static_cast<float>(std::abs(static_cast<double>(value) - median));
    }
    std::nth_element(values.begin(), middle, values.end());
    return mad_to_sigma * static_cast<double>(*middle);
}

/// Measures the noise of the detail plane in classes of the level (step 3 at the top of
/// processes/star_selection.cpp). sorted is working memory, whose contents do not matter. The
/// range of the levels and the noise of the classes are found on the context's threads, which
/// gives the same results as on one.
NoiseModel measure_noise(std::span<const float> detail, std::span<const float> level,
                         std::span<const std::uint8_t> usable, double overall,
                         std::vector<float>& sorted, const ExecutionContext& context) {
    const std::size_t count = detail.size();
    const auto is_usable = [&](std::size_t i) { return usable.empty() || usable[i] != 0; };
    // The lowest and highest usable level and the usable samples, of each block of samples.
    struct Range {
        double lowest = std::numeric_limits<double>::infinity();
        double highest = -std::numeric_limits<double>::infinity();
        std::size_t used = 0;
    };
    std::vector<Range> ranges((count + samples_per_block - 1) / samples_per_block);
    parallel_for(ranges.size(), 1, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t block = begin; block < end; ++block) {
            // In locals, which the mask's bytes cannot alias.
            Range range;
            const std::size_t last = std::min(count, (block + 1) * samples_per_block);
            for (std::size_t i = block * samples_per_block; i < last; ++i) {
                if (is_usable(i)) {
                    range.lowest = std::min(range.lowest, static_cast<double>(level[i]));
                    range.highest = std::max(range.highest, static_cast<double>(level[i]));
                    ++range.used;
                }
            }
            ranges[block] = range;
        }
    });
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -std::numeric_limits<double>::infinity();
    std::size_t used = 0;
    for (const Range& range : ranges) {
        lowest = std::min(lowest, range.lowest);
        highest = std::max(highest, range.highest);
        used += range.used;
    }
    const double floor = least_noise_fraction * overall;
    if (used < 2 * smallest_class || !(highest > lowest)) {
        return NoiseModel{{0.0}, {overall}};
    }
    // The histogram of the levels, cut into classes of about equal count.
    const double bin_width = (highest - lowest) / static_cast<double>(level_bins);
    const auto bin_of = [&](float value) {
        const double position = (static_cast<double>(value) - lowest) / bin_width;
        return std::min(level_bins - 1, static_cast<std::size_t>(std::max(0.0, position)));
    };
    std::vector<std::size_t> histogram(level_bins);
    std::mutex adding;
    parallel_for(ranges.size(), 1, context, [&](std::size_t begin, std::size_t end) {
        std::vector<std::size_t> counts(level_bins);
        const std::size_t last = std::min(count, end * samples_per_block);
        const std::uint8_t* const mask = usable.empty() ? nullptr : usable.data();
        const float* const levels = level.data();
        std::size_t* const bins = counts.data();
        for (std::size_t i = begin * samples_per_block; i < last; ++i) {
            if (mask == nullptr || mask[i] != 0) {
                ++bins[bin_of(levels[i])];
            }
        }
        const std::lock_guard lock(adding);
        for (std::size_t bin = 0; bin < level_bins; ++bin) {
            histogram[bin] += counts[bin];
        }
    });
    const std::size_t target = std::max(smallest_class, used / noise_classes);
    std::vector<std::size_t> class_of_bin(level_bins);
    std::vector<std::size_t> class_counts{0};
    for (std::size_t bin = 0; bin < level_bins; ++bin) {
        if (class_counts.back() >= target) {
            class_counts.push_back(0);
        }
        class_of_bin[bin] = class_counts.size() - 1;
        class_counts.back() += histogram[bin];
    }
    if (class_counts.size() > 1 && class_counts.back() < smallest_class) {
        // The last class is too small: it joins the one before.
        for (std::size_t& owner : class_of_bin) {
            owner = std::min(owner, class_counts.size() - 2);
        }
        class_counts[class_counts.size() - 2] += class_counts.back();
        class_counts.pop_back();
    }
    // The detail samples sorted by class, and the mean level of each class.
    std::vector<std::size_t> offsets(class_counts.size() + 1);
    for (std::size_t c = 0; c < class_counts.size(); ++c) {
        offsets[c + 1] = offsets[c] + class_counts[c];
    }
    sorted.resize(used);
    std::vector<double> level_sums(class_counts.size());
    std::vector<std::size_t> filled(offsets.begin(), offsets.end() - 1);
    for (std::size_t i = 0; i < count; ++i) {
        if (is_usable(i)) {
            const std::size_t c = class_of_bin[bin_of(level[i])];
            sorted[filled[c]++] = detail[i];
            level_sums[c] += static_cast<double>(level[i]);
        }
    }
    NoiseModel model;
    model.sigmas.resize(class_counts.size());
    parallel_for(class_counts.size(), 1, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t c = begin; c < end; ++c) {
            const std::span<float> values(sorted.data() + offsets[c], class_counts[c]);
            model.sigmas[c] = std::max(floor, robust_sigma(values));
        }
    });
    for (std::size_t c = 0; c < class_counts.size(); ++c) {
        model.levels.push_back(level_sums[c] / static_cast<double>(class_counts[c]));
    }
    return model;
}

/// Signal to noise ratio of a value with noise sigma; a positive value over no noise counts as
/// infinitely significant.
double ratio(double value, double sigma) {
    if (sigma > 0.0) {
        return value / sigma;
    }
    return value > 0.0 ? std::numeric_limits<double>::infinity() : 0.0;
}

/// The peaks (step 4): footprint pixels with D / sigma above faintest at which D is highest
/// among their eight neighbours in the image; of equal neighbours the one that comes first in
/// rows from the top, each from the left, is the peak. Sorted by falling D, then by index.
std::vector<std::size_t> find_peaks(std::span<const float> detail, std::span<const float> noise,
                                    std::span<const std::uint8_t> in_set, detail::PlaneSize size,
                                    double faintest, const ExecutionContext& context) {
    std::vector<std::uint8_t> is_peak(size.count());
    detail::parallel_for(size.height, 16, context, [&](std::size_t first_row, std::size_t end_row) {
        for (std::size_t y = first_row; y < end_row; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                const std::size_t i = y * size.width + x;
                if (in_set[i] == 0 || !(ratio(detail[i], noise[i]) > faintest)) {
                    continue;
                }
                bool highest = true;
                for (std::ptrdiff_t dy = -1; dy <= 1 && highest; ++dy) {
                    for (std::ptrdiff_t dx = -1; dx <= 1; ++dx) {
                        const auto nx = static_cast<std::ptrdiff_t>(x) + dx;
                        const auto ny = static_cast<std::ptrdiff_t>(y) + dy;
                        if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 ||
                            nx >= static_cast<std::ptrdiff_t>(size.width) ||
                            ny >= static_cast<std::ptrdiff_t>(size.height)) {
                            continue;
                        }
                        const std::size_t n = static_cast<std::size_t>(ny) * size.width +
                                              static_cast<std::size_t>(nx);
                        if (in_set[n] == 0) {
                            continue;
                        }
                        const bool before = n < i;
                        if (detail[n] > detail[i] || (before && detail[n] == detail[i])) {
                            highest = false;
                            break;
                        }
                    }
                }
                is_peak[i] = highest ? 1 : 0;
            }
        }
    });
    std::vector<std::size_t> peaks;
    for (std::size_t i = 0; i < is_peak.size(); ++i) {
        if (is_peak[i] != 0) {
            peaks.push_back(i);
        }
    }
    std::sort(peaks.begin(), peaks.end(), [&](std::size_t a, std::size_t b) {
        return detail[a] != detail[b] ? detail[a] > detail[b] : a < b;
    });
    return peaks;
}

/// The regions of the peaks (step 4): labels receives 0 for pixels of no region and the number
/// of the region (from 1, in the order of the peaks that got one) for the others. parts receives
/// an empty part at index 0 and the measurements of each region.
void claim_regions(std::span<const float> detail, std::span<const float> noise,
                   std::span<const float> larger, std::span<const std::uint8_t> in_set,
                   detail::PlaneSize size, std::span<const std::size_t> peaks, double reach,
                   std::vector<std::uint32_t>& labels, std::vector<StarCandidate>& parts,
                   const ExecutionContext& context) {
    labels.assign(size.count(), 0);
    parts.assign(1, StarCandidate{});
    std::vector<std::size_t> region;
    const double reach_squared = reach * reach;
    for (std::size_t k = 0; k < peaks.size(); ++k) {
        const std::size_t start = peaks[k];
        if (labels[start] != 0) {
            continue;
        }
        if (k % 1024 == 0 && context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const auto label = static_cast<std::uint32_t>(parts.size());
        const auto sx = static_cast<std::ptrdiff_t>(start % size.width);
        const auto sy = static_cast<std::ptrdiff_t>(start / size.width);
        region.clear();
        region.push_back(start);
        labels[start] = label;
        // Every pixel reached is in region once; the pixels reached from it follow, so the
        // region is the set of pixels reachable from the peak, whatever the order of the steps.
        for (std::size_t r = 0; r < region.size(); ++r) {
            const std::size_t i = region[r];
            const auto x = static_cast<std::ptrdiff_t>(i % size.width);
            const auto y = static_cast<std::ptrdiff_t>(i / size.width);
            for (std::ptrdiff_t dy = -1; dy <= 1; ++dy) {
                for (std::ptrdiff_t dx = -1; dx <= 1; ++dx) {
                    const std::ptrdiff_t nx = x + dx;
                    const std::ptrdiff_t ny = y + dy;
                    if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 ||
                        nx >= static_cast<std::ptrdiff_t>(size.width) ||
                        ny >= static_cast<std::ptrdiff_t>(size.height)) {
                        continue;
                    }
                    const std::size_t n =
                        static_cast<std::size_t>(ny) * size.width + static_cast<std::size_t>(nx);
                    if (in_set[n] == 0 || labels[n] != 0 ||
                        static_cast<double>(detail[n]) >
                            static_cast<double>(detail[i]) + static_cast<double>(noise[n])) {
                        continue;
                    }
                    const auto ox = static_cast<double>(nx - sx);
                    const auto oy = static_cast<double>(ny - sy);
                    if (ox * ox + oy * oy > reach_squared) {
                        continue;
                    }
                    labels[n] = label;
                    region.push_back(n);
                }
            }
        }
        // The measurements, summed in the order of the pixels.
        std::sort(region.begin(), region.end());
        StarCandidate part;
        part.peak_index = start;
        part.height = static_cast<double>(detail[start]);
        part.height_noise = static_cast<double>(noise[start]);
        for (const std::size_t i : region) {
            const auto d = static_cast<double>(detail[i]);
            part.peak = std::max(part.peak, ratio(d, noise[i]));
            part.small += std::max(d, 0.0);
            part.all += std::max(d + static_cast<double>(larger[i]), 0.0);
            ++part.area;
            part.shape.add(i % size.width, i / size.width);
        }
        parts.push_back(part);
    }
}

/// Scratch space of measure_edge: a window around the peak, marking the pixels reached.
struct EdgeScratch {
    std::vector<std::uint8_t> reached;
    std::vector<std::size_t> pixels;
};

/// The areas A_90 and A_25 of a part (step 6): the pixels reached from its peak by the steps of
/// claim_regions (a rise of at most the noise of the pixel stepped to) through usable pixels
/// with D at least a quarter of the height, within reach pixels of the peak, regardless of the
/// regions; A_25 counts them all, A_90 those with D at least nine tenths of the height. So the
/// edge is measured on the whole hill of the peak, also where a higher neighbour claimed a part
/// of it, and a peak on a ridge of a larger structure spreads along the ridge.
void measure_edge(StarCandidate& part, std::span<const float> detail, std::span<const float> noise,
                  std::span<const std::uint8_t> usable, detail::PlaneSize size, std::size_t reach,
                  EdgeScratch& scratch) {
    const std::size_t side = 2 * reach + 1;
    scratch.reached.resize(side * side);
    const auto sx = static_cast<std::ptrdiff_t>(part.peak_index % size.width);
    const auto sy = static_cast<std::ptrdiff_t>(part.peak_index / size.width);
    const auto offset = static_cast<std::ptrdiff_t>(reach);
    const auto window_index = [&](std::ptrdiff_t x, std::ptrdiff_t y) {
        return static_cast<std::size_t>(y - sy + offset) * side +
               static_cast<std::size_t>(x - sx + offset);
    };
    const double top = edge_top * part.height;
    const double bottom = edge_bottom * part.height;
    const auto reach_squared = static_cast<std::ptrdiff_t>(reach * reach);
    scratch.pixels.clear();
    scratch.pixels.push_back(part.peak_index);
    scratch.reached[window_index(sx, sy)] = 1;
    std::size_t top_area = 0;
    Moments profile;
    for (std::size_t r = 0; r < scratch.pixels.size(); ++r) {
        const std::size_t i = scratch.pixels[r];
        const auto x = static_cast<std::ptrdiff_t>(i % size.width);
        const auto y = static_cast<std::ptrdiff_t>(i / size.width);
        top_area += static_cast<double>(detail[i]) >= top ? 1U : 0U;
        profile.add(static_cast<double>(x - sx), static_cast<double>(y - sy),
                    std::min(static_cast<double>(detail[i]), top) - bottom);
        for (std::ptrdiff_t dy = -1; dy <= 1; ++dy) {
            for (std::ptrdiff_t dx = -1; dx <= 1; ++dx) {
                const std::ptrdiff_t nx = x + dx;
                const std::ptrdiff_t ny = y + dy;
                if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 ||
                    nx >= static_cast<std::ptrdiff_t>(size.width) ||
                    ny >= static_cast<std::ptrdiff_t>(size.height) ||
                    (nx - sx) * (nx - sx) + (ny - sy) * (ny - sy) > reach_squared) {
                    continue;
                }
                const std::size_t n =
                    static_cast<std::size_t>(ny) * size.width + static_cast<std::size_t>(nx);
                const auto d = static_cast<double>(detail[n]);
                const std::size_t w = window_index(nx, ny);
                if (scratch.reached[w] != 0 || (!usable.empty() && usable[n] == 0) ||
                    !(d >= bottom) ||
                    d > static_cast<double>(detail[i]) + static_cast<double>(noise[n])) {
                    continue;
                }
                scratch.reached[w] = 1;
                scratch.pixels.push_back(n);
            }
        }
    }
    part.top_area = top_area;
    if (profile.n > 0.0) {
        const auto [longest, shortest] = profile.axes();
        part.elongation = std::sqrt(longest / shortest);
    }
    part.bottom_area = scratch.pixels.size();
    for (const std::size_t i : scratch.pixels) {
        scratch.reached[window_index(static_cast<std::ptrdiff_t>(i % size.width),
                                     static_cast<std::ptrdiff_t>(i / size.width))] = 0;
    }
}

/// Whether the peak of a part stands alone in the brightness plane, sharper than any star can be
/// (sharpest_neighbour_share). False where a pixel needed lies outside the image or is not
/// usable.
bool sharper_than_star(const StarCandidate& part, std::span<const float> brightness,
                       std::span<const std::uint8_t> usable, detail::PlaneSize size) {
    const auto px = static_cast<std::ptrdiff_t>(part.peak_index % size.width);
    const auto py = static_cast<std::ptrdiff_t>(part.peak_index / size.width);
    if (px < 2 || py < 2 || px + 2 >= static_cast<std::ptrdiff_t>(size.width) ||
        py + 2 >= static_cast<std::ptrdiff_t>(size.height)) {
        return false;
    }
    const auto sample = [&](std::ptrdiff_t dx, std::ptrdiff_t dy, double& value) {
        const std::size_t i =
            static_cast<std::size_t>(py + dy) * size.width + static_cast<std::size_t>(px + dx);
        value = static_cast<double>(brightness[i]);
        return (usable.empty() || usable[i] != 0) && std::isfinite(value);
    };
    std::array<double, 16> ring{};
    std::size_t count = 0;
    for (std::ptrdiff_t dy = -2; dy <= 2; ++dy) {
        for (std::ptrdiff_t dx = -2; dx <= 2; ++dx) {
            if (std::max(std::abs(dx), std::abs(dy)) == 2 && !sample(dx, dy, ring[count++])) {
                return false;
            }
        }
    }
    std::sort(ring.begin(), ring.end());
    const double sky = 0.5 * (ring[7] + ring[8]);
    double peak = 0.0;
    double beside = 0.0;
    for (const auto& [dx, dy] : std::array<std::pair<std::ptrdiff_t, std::ptrdiff_t>, 4>{
             {{1, 0}, {-1, 0}, {0, 1}, {0, -1}}}) {
        double value = 0.0;
        if (!sample(dx, dy, value)) {
            return false;
        }
        beside += 0.25 * value;
    }
    if (!sample(0, 0, peak) || !(peak > sky)) {
        return false;
    }
    return beside - sky < sharpest_neighbour_share * (peak - sky);
}

/// The stellar locus (step 6): the heights of the references in rising order, and at each of
/// them the locus of the edge width e and of the area A_25.
struct Locus {
    std::vector<double> heights;
    std::vector<double> edge_widths;
    std::vector<double> quarter_areas;
    /// The ratio of the axes of the stars' profiles: 1 where they are round, more in a frame
    /// whose stars are all drawn out, by the tracking or the optics.
    std::vector<double> elongations;

    /// The index of the lowest reference height at or above a height, or of the highest.
    [[nodiscard]] std::size_t index(double height) const {
        const auto above = std::lower_bound(heights.begin(), heights.end(), height);
        return std::min(static_cast<std::size_t>(above - heights.begin()), heights.size() - 1);
    }
};

/// The median of a value over the references nearest in height (the window of
/// locus_neighbours on each side; the lower middle value of an even count), made
/// non-decreasing in height by taking at each height the least median at that height and above.
std::vector<double> locus_of(const std::vector<std::pair<double, double>>& references) {
    const std::size_t count = references.size();
    std::vector<double> locus;
    std::vector<double> window;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t first = i >= locus_neighbours ? i - locus_neighbours : 0;
        const std::size_t end = std::min(count, i + locus_neighbours + 1);
        window.clear();
        for (std::size_t j = first; j < end; ++j) {
            window.push_back(references[j].second);
        }
        const auto middle = window.begin() + static_cast<std::ptrdiff_t>((window.size() - 1) / 2);
        std::nth_element(window.begin(), middle, window.end());
        locus.push_back(*middle);
    }
    for (std::size_t i = count; i-- > 1;) {
        locus[i - 1] = std::min(locus[i - 1], locus[i]);
    }
    return locus;
}

Locus stellar_locus(const std::vector<StarCandidate>& parts, double footprint_level) {
    std::vector<std::pair<double, double>> edges;
    std::vector<std::pair<double, double>> areas;
    std::vector<std::pair<double, double>> elongations;
    for (const StarCandidate& part : parts) {
        if (part.area > 0 && part.compact && !part.sharper_than_star &&
            part.height_ratio() >= reference_height * footprint_level) {
            edges.emplace_back(part.height, part.edge_width());
            areas.emplace_back(part.height, static_cast<double>(part.bottom_area));
            elongations.emplace_back(part.height, part.elongation);
        }
    }
    // Sorted by height, then by value, so that the locus does not depend on the order of the
    // parts.
    std::sort(edges.begin(), edges.end());
    std::sort(areas.begin(), areas.end());
    std::sort(elongations.begin(), elongations.end());
    Locus locus;
    for (const auto& reference : edges) {
        locus.heights.push_back(reference.first);
    }
    locus.edge_widths = locus_of(edges);
    locus.quarter_areas = locus_of(areas);
    locus.elongations = locus_of(elongations);
    return locus;
}

} // namespace

double Moments::distance_to_axis(double px, double py) const {
    const double mx = x / n;
    const double my = y / n;
    const double vx = xx / n - mx * mx;
    const double vy = yy / n - my * my;
    const double cxy = xy / n - mx * my;
    const double angle = 0.5 * std::atan2(2.0 * cxy, vx - vy);
    return std::abs((px - mx) * std::sin(angle) - (py - my) * std::cos(angle));
}

std::pair<double, double> Moments::axes() const {
    const double mx = x / n;
    const double my = y / n;
    const double vx = xx / n - mx * mx + 1.0 / 12.0;
    const double vy = yy / n - my * my + 1.0 / 12.0;
    const double cxy = xy / n - mx * my;
    const double mean = (vx + vy) / 2.0;
    const double spread = std::sqrt(((vx - vy) / 2.0) * ((vx - vy) / 2.0) + cxy * cxy);
    return {mean + spread, std::max(mean - spread, 1.0 / 12.0)};
}

double StarCandidate::edge_width() const {
    return 2.0 * (std::sqrt(static_cast<double>(bottom_area) / pi) -
                  std::sqrt(static_cast<double>(top_area) / pi));
}

double StarCandidate::height_ratio() const { return ratio(height, height_noise); }

std::size_t star_candidates_memory(PlaneSize size, std::size_t channels, bool masked,
                                   unsigned threads) noexcept {
    // In bytes a pixel. The transform's last layer holds w_1, D, E, c_K-1 and c_K, and the
    // brightness of an image of three or more channels; with unusable samples the mask and the
    // sums of the weights too. claim_regions holds the brightness, D, E, the noise, the footprint
    // and the labels, and the mask.
    const std::size_t transform =
        5 * sizeof(float) + (channels >= 3 ? sizeof(float) : 0) + (masked ? sizeof(float) + 1 : 0);
    const std::size_t regions = 4 * sizeof(float) + 1 + sizeof(std::uint32_t) + (masked ? 1 : 0);
    const std::size_t lists =
        (sizeof(StarCandidate) + sizeof(std::size_t)) * size.count() / pixels_per_counted_candidate;
    return std::max(transform, regions) * size.count() + lists + selection_memory(threads);
}

StarCandidates find_star_candidates(const Image& input, const StarDetectionSettings& settings,
                                    const ExecutionContext& context) {
    const double faintest = settings.faintest;
    const double largest = settings.largest;
    const double compactness = settings.compactness;

    const PlaneSize size{.width = input.width(), .height = input.height()};
    const std::size_t count = size.count();
    const auto small_layers =
        std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(std::log2(largest) - 1e-9)));
    const std::size_t layers = small_layers + 2;
    const std::size_t outer = std::size_t{1} << layers;

    // 1. Brightness, and the pixels that take part. The brightness of an image of one or two
    // channels is its first plane (brightness_plane): the transform reads it there, and the
    // candidates get their copy once the planes of the transform are released.
    const bool first_plane = input.channels() == 1 || input.channels() == 2;
    std::vector<float> brightness;
    if (!first_plane) {
        brightness = brightness_plane(input, context.part(0.0, 0.05));
    }
    const std::span<const float> c0 = first_plane ? input.plane(0) : brightness;
    std::vector<std::uint8_t> usable = finite_mask(c0);
    const auto is_usable = [&](std::size_t i) { return usable.empty() || usable[i] != 0; };

    // 2. D = c_1 - c_J, E = c_J - c_K, the level c_K and the finest layer w_1 = c_0 - c_1. The
    // smoothed planes c_1 .. c_K are those of for_each_starlet_layer (starlet.h), computed here
    // so that c_1 becomes D, c_J becomes E and c_K the level where they lie, rather than being
    // copied: besides c_0 and w_1 at most four planes at once (D, E, c_K-1 and c_K).
    std::vector<float> finest(count);
    std::vector<float> detail_plane;
    std::vector<float> larger;
    std::vector<float> level;
    // c_j of the next smoothing when no plane above holds it, and memory to reuse.
    std::vector<float> held;
    std::vector<float> spare;
    const auto subtract = [&](std::vector<float>& plane, std::span<const float> coarser,
                              const ExecutionContext& part) {
        parallel_for(count, samples_per_block, part, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                plane[i] = static_cast<float>(static_cast<double>(plane[i]) -
                                              static_cast<double>(coarser[i]));
            }
        });
    };
    {
        const ExecutionContext all_layers = context.part(0.05, 0.5);
        const double share = 1.0 / static_cast<double>(layers);
        constexpr double visitor_share = 0.2;
        std::vector<float> denominators;
        std::span<const float> finer = c0;
        for (std::size_t layer = 0; layer < layers; ++layer) {
            const double begin = share * static_cast<double>(layer);
            const double middle = begin + share * (1.0 - visitor_share);
            const double end = layer + 1 == layers ? 1.0 : share * static_cast<double>(layer + 1);
            std::vector<float> coarser;
            coarser.swap(spare);
            coarser.resize(count);
            smooth_plane(finer, coarser, size, starlet_kernel(layer), usable, denominators,
                         all_layers.part(begin, middle));
            const ExecutionContext part = all_layers.part(middle, end);
            if (layer == 0) {
                parallel_for(
                    count, samples_per_block, part, [&](std::size_t first, std::size_t last) {
                        for (std::size_t i = first; i < last; ++i) {
                            finest[i] = is_usable(i)
                                            ? static_cast<float>(static_cast<double>(finer[i]) -
                                                                 static_cast<double>(coarser[i]))
                                            : 0.0F;
                        }
                    });
            }
            if (layer == 1) {
                // c_1 is not smoothed again.
                detail_plane.swap(held);
            }
            if (layer == small_layers - 1) {
                subtract(detail_plane, coarser, part);
            }
            if (layer == layers - 1) {
                subtract(larger, coarser, part);
                level.swap(coarser);
                break;
            }
            // c_j is not smoothed again: unless D took it, its memory is reused.
            spare.swap(held);
            if (layer == small_layers - 1) {
                larger.swap(coarser);
                finer = larger;
            } else {
                held.swap(coarser);
                finer = held;
            }
        }
    }
    // c_K-1, whose memory the noise model reuses.
    spare.swap(held);

    // 3. The noise of D by level, from the usable samples only (with unusable ones, of a copy in
    // the memory of c_K-1).
    const auto overall_sigma = [&](const std::vector<float>& plane, double from, double to) {
        std::span<const float> samples = plane;
        if (!usable.empty()) {
            spare.assign(plane.begin(), plane.end());
            for (std::size_t i = 0; i < count; ++i) {
                if (!is_usable(i)) {
                    spare[i] = std::numeric_limits<float>::quiet_NaN();
                }
            }
            samples = spare;
        }
        const RangeStatistics statistics =
            range_statistics(samples, -std::numeric_limits<float>::max(),
                             std::numeric_limits<float>::max(), context.part(from, to));
        return statistics.count == 0 ? 0.0 : mad_to_sigma * statistics.mad;
    };
    const double sigma_detail = overall_sigma(detail_plane, 0.5, 0.53);
    const double sigma_finest = overall_sigma(finest, 0.53, 0.56);
    {
        ExecutionContext classes = context;
        classes.progress = {};
        const NoiseModel model = measure_noise(finest, level, usable, sigma_finest, spare, classes);
        std::vector<float>().swap(spare);
        std::vector<float>().swap(finest);
        if (first_plane) {
            ExecutionContext quiet = context;
            quiet.progress = {};
            brightness = brightness_plane(input, quiet);
        }
        // level becomes the noise of D at each pixel.
        const double factor = sigma_finest > 0.0 ? sigma_detail / sigma_finest : 0.0;
        parallel_for(count, samples_per_block, context.part(0.56, 0.6),
                     [&](std::size_t begin, std::size_t end) {
                         for (std::size_t i = begin; i < end; ++i) {
                             level[i] = static_cast<float>(factor *
                                                           model.at(static_cast<double>(level[i])));
                         }
                     });
    }
    std::vector<float>& noise = level;

    // 4. Footprint pixels, peaks and their regions.
    const double footprint_level = std::max(smallest_footprint, footprint_fraction * faintest);
    std::vector<std::uint8_t> in_set(count);
    parallel_for(
        count, samples_per_block, context.part(0.6, 0.62), [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                in_set[i] =
                    is_usable(i) && ratio(detail_plane[i], noise[i]) > footprint_level ? 1 : 0;
            }
        });
    // Peaks and their regions.
    const std::vector<std::size_t> peaks =
        find_peaks(detail_plane, noise, in_set, size, faintest, context.part(0.62, 0.64));
    std::vector<std::uint32_t> labels;
    std::vector<StarCandidate> parts;
    claim_regions(detail_plane, noise, larger, in_set, size, peaks, static_cast<double>(outer),
                  labels, parts, context.part(0.64, 0.67));

    // 5. Compactness and shape.
    for (StarCandidate& part : parts) {
        if (part.area == 0) {
            continue;
        }
        const double share = part.all > 0.0 ? part.small / part.all : 1.0;
        // A region wider than the largest star must be round, or as thin as the
        // diffraction spike of a star, to be a star.
        const auto [longest, shortest] = part.shape.axes();
        const bool large = 2.0 * std::sqrt(static_cast<double>(part.area) / pi) > largest;
        const bool thin = std::sqrt(shortest) <= thinnest_share * largest;
        const bool round = longest <= most_elongated_star * most_elongated_star * shortest;
        part.spike = thin && longest >= least_spike_elongation * least_spike_elongation * shortest;
        part.compact = share >= compactness && (!large || round || thin);
    }

    // 6. Profile against the stellar locus.
    parallel_for(
        parts.size(), 64, context.part(0.67, 0.68), [&](std::size_t begin, std::size_t end) {
            EdgeScratch scratch;
            for (std::size_t p = begin; p < end; ++p) {
                StarCandidate& part = parts[p];
                if (part.compact && part.height_ratio() >= tested_height * footprint_level) {
                    measure_edge(part, detail_plane, noise, usable, size,
                                 static_cast<std::size_t>(largest), scratch);
                }
                if (part.compact && part.height_ratio() >= reference_height * footprint_level) {
                    part.sharper_than_star = sharper_than_star(part, brightness, usable, size);
                }
            }
        });
    const Locus locus = stellar_locus(parts, footprint_level);
    for (StarCandidate& part : parts) {
        if (!part.compact) {
            continue;
        }
        const double height_ratio = part.height_ratio();
        if (locus.heights.empty()) {
            part.star = true;
            continue;
        }
        const std::size_t at = locus.index(part.height);
        if (height_ratio < tested_height * footprint_level) {
            part.star =
                static_cast<double>(part.area) <= faint_area_factor * locus.quarter_areas[at];
            continue;
        }
        const double allowance = 2.0 * locus_noise_widths / height_ratio;
        const bool flat_top = static_cast<double>(part.top_area) >=
                              flat_top_share * static_cast<double>(part.bottom_area);
        part.star = part.edge_width() <= locus.edge_widths[at] * (locus_spread + allowance) &&
                    (flat_top || part.elongation <= most_elongated_profile * locus.elongations[at] +
                                                        elongation_noise_widths / height_ratio);
    }
    // Spike pieces: thin, elongated candidates near a much higher star whose longer axis
    // points at it. The stars are sorted into square cells of the size of the reach.
    {
        const auto cell_size = static_cast<double>(spike_reach * outer);
        const auto cells_across =
            static_cast<std::size_t>(static_cast<double>(size.width) / cell_size) + 1;
        const auto cell_of = [&](double x, double y) {
            return std::pair<std::size_t, std::size_t>{static_cast<std::size_t>(x / cell_size),
                                                       static_cast<std::size_t>(y / cell_size)};
        };
        std::vector<std::pair<std::size_t, std::size_t>> stars_by_cell;
        for (std::size_t p = 1; p < parts.size(); ++p) {
            if (parts[p].star) {
                const auto [cx, cy] = cell_of(parts[p].shape.x / parts[p].shape.n,
                                              parts[p].shape.y / parts[p].shape.n);
                stars_by_cell.emplace_back(cy * cells_across + cx, p);
            }
        }
        std::sort(stars_by_cell.begin(), stars_by_cell.end());
        for (std::size_t p = 1; p < parts.size(); ++p) {
            StarCandidate& piece = parts[p];
            if (piece.star || !piece.spike) {
                continue;
            }
            const double px = piece.shape.x / piece.shape.n;
            const double py = piece.shape.y / piece.shape.n;
            const auto [cx, cy] = cell_of(px, py);
            // The first star in the order of the parts that the piece belongs to.
            std::size_t found = 0;
            for (std::size_t y = cy > 0 ? cy - 1 : 0; y <= cy + 1; ++y) {
                for (std::size_t x = cx > 0 ? cx - 1 : 0; x <= std::min(cx + 1, cells_across - 1);
                     ++x) {
                    const std::size_t key = y * cells_across + x;
                    for (auto star = std::lower_bound(stars_by_cell.begin(), stars_by_cell.end(),
                                                      std::pair<std::size_t, std::size_t>{key, 0});
                         star != stars_by_cell.end() && star->first == key; ++star) {
                        const StarCandidate& owner = parts[star->second];
                        if ((found != 0 && star->second >= found) || owner.attached ||
                            !(owner.height >= spike_contrast * piece.height)) {
                            continue;
                        }
                        const double ox = owner.shape.x / owner.shape.n;
                        const double oy = owner.shape.y / owner.shape.n;
                        const double reach =
                            std::max(1.0, std::sqrt(static_cast<double>(owner.area) / pi));
                        if ((ox - px) * (ox - px) + (oy - py) * (oy - py) <=
                                cell_size * cell_size &&
                            piece.shape.distance_to_axis(ox, oy) <= reach) {
                            found = star->second;
                        }
                    }
                }
            }
            if (found != 0) {
                piece.star = true;
                piece.attached = true;
            }
        }
    }
    std::vector<float>().swap(detail_plane);
    std::vector<float>().swap(larger);
    std::vector<std::uint8_t>().swap(in_set);
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }

    StarCandidates candidates;
    candidates.size = size;
    candidates.small_layers = small_layers;
    candidates.layers = layers;
    candidates.outer = outer;
    candidates.footprint_level = footprint_level;
    candidates.pixel_noise = sigma_finest / starlet_noise_factor(0);
    candidates.brightness = std::move(brightness);
    candidates.usable = std::move(usable);
    candidates.noise = std::move(noise);
    candidates.labels = std::move(labels);
    candidates.parts = std::move(parts);
    return candidates;
}

} // namespace starbench::detail