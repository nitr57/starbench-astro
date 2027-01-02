// SPDX-License-Identifier: GPL-3.0-or-later

// Synthetic raw frames for the tests of frame combination and calibration: a sensor with a bias
// pattern, dark current with hot pixels and a vignetting flat field, read noise and Poisson-like
// shot noise (Gaussian noise whose variance grows with the signal, from with_noise in
// multiscale_reference.h).

#pragma once

#include <starbench/image.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace starbench::test {

/// The true signals of a synthetic sensor of width x height pixels, one plane per channel, in
/// sample units (0 to 1).
struct SyntheticSensor {
    std::size_t width = 64;
    std::size_t height = 48;
    std::size_t channels = 1;

    /// Bias level of each pixel: 0.02 plus a column pattern.
    [[nodiscard]] std::vector<double> bias(std::size_t channel) const;
    /// Dark current per second of exposure: 1e-4 everywhere, 0.004 at the hot pixels.
    [[nodiscard]] std::vector<double> dark_current(std::size_t channel) const;
    /// The hot pixels (indices into a plane), the same in every channel.
    [[nodiscard]] std::vector<std::size_t> hot_pixels() const;
    /// The flat field: vignetting falling to about 0.7 in the corners, times a pixel-to-pixel
    /// sensitivity of +-1 %; its maximum is near 1.
    [[nodiscard]] std::vector<double> flat(std::size_t channel) const;

    /// Read noise and the shot-noise factor: a pixel of signal s (above the bias) gets Gaussian
    /// noise of standard deviation sqrt(read_noise^2 + shot_noise * s).
    double read_noise = 0.002;
    double shot_noise = 1e-4;
};

/// One raw frame of the sensor: bias + dark current x exposure + light x flat, with noise from
/// the seed, and the header keyword EXPTIME. light is the light before the flat, the same for
/// every pixel; channel c gets light x (1 + 0.25 c).
[[nodiscard]] Image synthetic_frame(const SyntheticSensor& sensor, double exposure, double light,
                                    unsigned seed);

/// The light of synthetic_frame in channel c, before the flat.
[[nodiscard]] double channel_light(double light, std::size_t channel);

/// Planes as an image, rounded to float.
[[nodiscard]] Image image_of(const SyntheticSensor& sensor,
                             const std::vector<std::vector<double>>& planes);

/// Saves an image as a 32-bit floating-point FITS file (or XISF by the extension) and returns the
/// path.
std::filesystem::path save_frame(const Image& image, const std::filesystem::path& path);

/// Writes a frame of one channel as an XISF file whose CFA pattern only its ColorFilterArray
/// element names (no BAYERPAT): the header in 4096 bytes, the samples behind it as 32-bit floats,
/// little-endian.
void write_xisf_with_cfa(const Image& frame, const std::string& pattern,
                         const std::filesystem::path& path);

/// Sets a header keyword with a number value, replacing one of the same name.
void set_keyword(Image& image, const std::string& name, double value);

/// The median of values (copied).
[[nodiscard]] double median_of(std::vector<double> values);

/// The root mean square of a - b over the finite pairs.
[[nodiscard]] double rms_difference(const std::vector<double>& a, const std::vector<double>& b);

/// A plane of an image as doubles.
[[nodiscard]] std::vector<double> plane_of(const Image& image, std::size_t channel = 0);

} // namespace starbench::test
