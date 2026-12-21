// SPDX-License-Identifier: GPL-3.0-or-later

// Synthetic truth for the tests of the drizzle integration: a scene of stars with a narrow
// Gaussian profile, resolved Gaussian structures and a sky, in reference coordinates and per
// colour; frames that see it through a known transformation (with or without a distortion
// model), each pixel the mean of the scene over its footprint, as one channel, colour channels
// or a Bayer mosaic, with Gaussian noise of a fixed seed; and their registration record.

#pragma once

#include <starbench/colour_filter_array.h>
#include <starbench/image.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace starbench::test {

/// A star: its centre (the centre of the top left pixel at 0.5, 0.5), its light (sample units
/// times reference pixels) and the standard deviation of its profile, all in reference pixels;
/// the share of the light in each colour channel.
struct TruthStar {
    double x = 0.0;
    double y = 0.0;
    double flux = 1.0;
    double sigma = 0.55;
    std::array<double, 3> colour{1.0, 1.0, 1.0};
};

/// A resolved structure: a Gaussian of the amplitude (sample units) and standard deviation.
struct TruthBlob {
    double x = 0.0;
    double y = 0.0;
    double amplitude = 0.0;
    double sigma = 4.0;
    std::array<double, 3> colour{1.0, 1.0, 1.0};
};

struct Scene {
    double sky = 0.1;
    std::vector<TruthStar> stars;
    std::vector<TruthBlob> blobs;

    /// The brightness at a point of the reference in a colour channel.
    [[nodiscard]] double brightness(double x, double y, std::size_t channel = 0) const;
};

/// A Gaussian sample from the generator (Box-Muller on its 32-bit outputs, the same everywhere).
[[nodiscard]] double gaussian(std::mt19937& generator);

/// How a frame sees the scene.
struct SceneFrame {
    std::size_t width = 96;
    std::size_t height = 80;
    /// From reference to frame.
    FrameTransform transform;
    /// 1 or 3 channels; with a mosaic one channel whose pixels see the colour of their place.
    std::size_t channels = 1;
    std::optional<CfaPattern> mosaic;
    double noise = 0.002;
    unsigned seed = 1;
    /// Subsamples per pixel along each axis.
    std::size_t subsamples = 8;
};

/// Renders the frame: each pixel the mean of the scene over its footprint on the reference
/// (the images of its corners, the inside interpolated bilinearly), plus noise: the brightness
/// of the sky per area, as a calibrated frame records it (the flat field evens out how much sky
/// a pixel sees).
[[nodiscard]] Image render_scene(const Scene& scene, const SceneFrame& frame);

/// A similarity about the centre of a width x height reference (as similarity_matrix) as a
/// transformation.
[[nodiscard]] FrameTransform similarity(std::size_t width, std::size_t height, double degrees,
                                        double dx, double dy);

/// A distortion model over a reference of width x height pixels fitted, as Star Alignment fits
/// one, to a smooth field of the kind optics leave whose correction reaches largest pixels.
[[nodiscard]] std::shared_ptr<const DistortionModel>
smooth_distortion(std::size_t width, std::size_t height, double largest);

/// Saves the frames into the folder as frame_<k>.fits and writes their record (every frame
/// registered with its transformation, frame reference the reference) as registration.json;
/// returns the record's path.
std::filesystem::path write_scene_record(const std::filesystem::path& folder,
                                         const std::vector<Image>& frames,
                                         const std::vector<FrameTransform>& transforms,
                                         std::size_t reference);

} // namespace starbench::test
