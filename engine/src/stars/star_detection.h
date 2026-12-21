// SPDX-License-Identifier: GPL-3.0-or-later

// Finding the stars of an image: the steps 1 to 6 of the process star_selection (its method is
// described at the top of processes/star_selection.cpp), shared with the measurement of stars for
// registering frames (starbench/star_measurement.h). The process goes on from the candidates with
// the halos and the soft edges of its selection; the measurement fits each star's profile in the
// image.
//
// Every step is computed per pixel, per candidate or in a fixed order, so the result does not
// depend on the number of threads.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace starbench::detail {

/// Sums of the pixel coordinates of a set, for its shape.
struct Moments {
    double n = 0.0;
    double x = 0.0;
    double y = 0.0;
    double xx = 0.0;
    double yy = 0.0;
    double xy = 0.0;

    void add(std::size_t px, std::size_t py) {
        add(static_cast<double>(px), static_cast<double>(py), 1.0);
    }

    /// Adds a position with a weight.
    void add(double fx, double fy, double weight) {
        n += weight;
        x += weight * fx;
        y += weight * fy;
        xx += weight * fx * fx;
        yy += weight * fy * fy;
        xy += weight * fx * fy;
    }

    /// The distance of a point from the longest axis of the pixels (the line through their
    /// centroid along the first eigenvector of their covariance).
    [[nodiscard]] double distance_to_axis(double px, double py) const;

    /// The variances of the pixel positions along the longest and the shortest axis (the
    /// eigenvalues of their covariance), each pixel counted as a unit square (variance 1/12
    /// along each axis).
    [[nodiscard]] std::pair<double, double> axes() const;
};

/// One candidate: the region of a peak in the detail plane D (step 4 of star_selection).
struct StarCandidate {
    /// Highest signal to noise ratio D / sigma.
    double peak = -std::numeric_limits<double>::infinity();
    /// The pixel of the peak, D there, and the noise sigma there.
    std::size_t peak_index = 0;
    double height = 0.0;
    double height_noise = 0.0;
    double small = 0.0;
    double all = 0.0;
    std::size_t area = 0;
    /// Pixels with D at least edge_top and edge_bottom times the height.
    std::size_t top_area = 0;
    std::size_t bottom_area = 0;
    /// The ratio of the longest to the shortest axis of the profile above a quarter of the
    /// height (step 6).
    double elongation = 1.0;
    Moments shape;
    /// Passes the compactness and shape tests of step 5.
    bool compact = false;
    /// Thin and elongated (a spike piece).
    bool spike = false;
    bool star = false;
    /// Taken with a star as a piece of its spike: no halo of its own.
    bool attached = false;
    /// Sharper than any star can be: its peak pixel stands alone above its neighbours, as a hot
    /// pixel or a cosmic ray hit does (step 6). Such a candidate is never a reference of the
    /// stellar locus.
    bool sharper_than_star = false;

    /// The edge width e (step 6).
    [[nodiscard]] double edge_width() const;
    /// D at the peak in noise widths; infinite for a positive height over no noise.
    [[nodiscard]] double height_ratio() const;
};

/// The settings of star_selection that decide which spots are stars.
struct StarDetectionSettings {
    /// Faintest star, in noise widths of D.
    double faintest = 5.0;
    /// Largest star, in pixels.
    double largest = 16.0;
    /// The share of a candidate's light that must lie in small structures.
    double compactness = 0.3;
};

/// The candidates of an image and the planes that the steps after them need.
struct StarCandidates {
    PlaneSize size;
    /// J and K of the method: D holds the starlet layers 2 to J, the level c_K.
    std::size_t small_layers = 0;
    std::size_t layers = 0;
    /// 2^K pixels: the reach of a region.
    std::size_t outer = 0;
    /// Footprint pixels have D above this many noise widths.
    double footprint_level = 0.0;
    /// 1.4826 times the median absolute deviation of the finest starlet layer over the whole
    /// image, divided by its noise factor: the noise of one pixel of the brightness plane.
    double pixel_noise = 0.0;
    /// The brightness plane b (step 1), the mask of its usable samples (empty if all are) and the
    /// noise sigma of D at each pixel (step 3).
    std::vector<float> brightness;
    std::vector<std::uint8_t> usable;
    std::vector<float> noise;
    /// For each pixel the number of its region in parts, 0 for none.
    std::vector<std::uint32_t> labels;
    /// The regions, from index 1; index 0 is empty. star tells the stars.
    std::vector<StarCandidate> parts;
};

/// Steps 1 to 6 of star_selection, with the spike pieces taken with their stars. Progress is
/// reported from 0 to 0.68 of the context's range, as the process reports these steps; the
/// context's cancellation is honoured (ProcessCancelled).
[[nodiscard]] StarCandidates find_star_candidates(const Image& input,
                                                  const StarDetectionSettings& settings,
                                                  const ExecutionContext& context);

/// Regions of candidates per pixel for which star_candidates_memory counts the lists of the
/// candidates: one in 256 pixels, some ten times the stars of a dense field.
inline constexpr std::size_t pixels_per_counted_candidate = 256;

/// The most memory find_star_candidates holds at one time for an image of the size and channels,
/// in bytes, besides the image: the planes of its steps, 21 bytes a pixel for an image of one or
/// two channels (whose brightness it reads from the image until the transform is done) and 24
/// for three or more, with unusable samples (masked) 25 and 29 for the mask and the sums of the
/// weights of the smoothing; the lists of up to one candidate per pixels_per_counted_candidate
/// pixels; and the selection of medians on threads threads (selection_memory in
/// radix_selection.h).
[[nodiscard]] std::size_t star_candidates_memory(PlaneSize size, std::size_t channels, bool masked,
                                                 unsigned threads) noexcept;

} // namespace starbench::detail
