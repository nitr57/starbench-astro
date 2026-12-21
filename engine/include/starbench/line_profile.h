// SPDX-License-Identifier: GPL-3.0-or-later

// The values of an image along a line or a polyline (a path), averaged over a width across it,
// per channel: a profile, to see how a gradient runs, how wide a filament or a star's wing is,
// or where a seam lies. A cross profile is the profile of a short line at right angles to a
// path at a distance along it (cross_line).
//
// Coordinates are those of starbench/layer_transform.h and starbench/star_measurement.h: x to the
// right, y downwards, the pixel at column i and row j is the square from (i, j) to (i + 1, j + 1),
// so the centre of the top left pixel is at (0.5, 0.5).
//
// Sampling. The path is sampled at equal steps of its length, from its start: at the distances
// k s for k = 0, 1, ... while k s is at most the length L (the end is a sample when L is a whole
// number of steps). The step s is the spacing asked for (one pixel by default), widened to
// L / (most_samples - 1) when more samples would be needed, so that a long path gives at most
// most_samples. At each sample the values are read at n points across the line, at right angles
// to the segment of the path the sample lies on (at a vertex, the segment that starts there):
// n = ceil(width), spaced width / n apart and centred on the path, so that a width of 1 reads the
// path itself and a width of 5 reads it and two points on either side, one pixel apart. Each
// point is read by bilinear interpolation between the centres of the four nearest pixels; a point
// between the edge of the image and the centres of its outer pixels takes the outer pixels' values
// (the coordinate is clamped to the centres), and a point outside the image is not read. A value
// is the mean of the points read that hold a number (NaN and infinities are left out, and so is a
// point whose interpolation touches one) and, with a selection, whose pixel (the one the point
// lies in) the selection chooses: weight above 0, or below 1 when it is inverted, as the
// statistics measure a selection. A sample with no point counted has NaN values and the count 0.

#pragma once

#include <starbench/image.h>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace starbench {

/// A point of the image, in the coordinates above.
struct ProfilePoint {
    double x = 0.0;
    double y = 0.0;

    friend bool operator==(const ProfilePoint&, const ProfilePoint&) = default;
};

/// The limits of the options; the MCP server and its tests take them from here.
inline constexpr double profile_width_maximum = 200.0;
inline constexpr std::size_t profile_samples_maximum = 10000;
inline constexpr std::size_t profile_points_maximum = 1000;

/// How a profile is taken.
struct LineProfileOptions {
    /// The width across the path over which a value is averaged, in pixels, above 0 and at most
    /// profile_width_maximum.
    double width = 1.0;
    /// The spacing of the samples along the path asked for, in pixels, above 0.
    double spacing = 1.0;
    /// The most samples, from 2 to profile_samples_maximum.
    std::size_t most_samples = 1000;
    /// The weights of a selection, one channel of the image's size, or null for none.
    const Image* selection = nullptr;
    /// Whether the selection is inverted: it chooses the pixels whose weight is below 1.
    bool selection_inverted = false;
};

/// The values at one distance along the path.
struct ProfileSample {
    /// From the start of the path, in pixels.
    double distance = 0.0;
    /// The point on the path.
    ProfilePoint point;
    /// The mean per channel, NaN where no point was counted.
    std::vector<double> values;
    /// The points across the line that were counted.
    std::size_t count = 0;
};

/// A profile: the length of the path, the spacing of the samples (as asked, or widened) and the
/// samples in order along the path.
struct LineProfile {
    double length = 0.0;
    double spacing = 0.0;
    /// Points read across the line at each sample (ceil of the width).
    std::size_t across = 1;
    std::vector<ProfileSample> samples;
};

/// The profile of the image along the path of 2 to profile_points_maximum points. Throws
/// ParameterError (parameter "path", "width", "spacing", "most_samples" or "selection") for a path
/// with too few or too many points or a coordinate that is not finite, a path of length 0,
/// options outside their ranges, and a selection that is not one channel of the image's size; and
/// for an empty image.
[[nodiscard]] LineProfile line_profile(const Image& image, std::span<const ProfilePoint> path,
                                       const LineProfileOptions& options = {});

/// The point at a distance along the path (clamped to its length) and the unit direction of the
/// path there (of the segment that starts at a vertex; of the last segment at the end).
struct PathPlace {
    ProfilePoint point;
    double dx = 1.0;
    double dy = 0.0;
};
[[nodiscard]] PathPlace place_on_path(std::span<const ProfilePoint> path, double distance);

/// The line of a cross profile: length long, at right angles to the path at a distance along it
/// (clamped to its length) and centred on it, from the left of the path to its right as one
/// looks along it on the screen (for a path to the right, from above to below). Throws as
/// line_profile for the path, and ParameterError (parameter "length") for a length that is not
/// above 0.
[[nodiscard]] std::array<ProfilePoint, 2> cross_line(std::span<const ProfilePoint> path,
                                                     double distance, double length);

} // namespace starbench
