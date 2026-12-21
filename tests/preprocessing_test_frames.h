// SPDX-License-Identifier: GPL-3.0-or-later

// Small synthetic frames for the tests of preprocessing: FITS files with the header keywords a
// capture program writes, and samples that follow a simple model of a camera (bias, dark current,
// a vignetted flat field and light), with a deterministic pattern instead of noise. Lights can
// show a field of stars, each a circular Gaussian integrated over the pixels, through a shift and
// a rotation about the centre, and frames can have hot pixels at known places. A colour camera's
// frames are mosaics of an RGGB pattern (BAYERPAT), each site taking its colour's share of the
// light. The same frames as the graphical program's tests of its Preprocessing window
// (app/tests/preprocessing_test_frames.h), with the colour camera added.

#pragma once

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace starbench::test {

/// A star of a synthetic field, in the coordinates of a frame without shift or rotation (the
/// centre of the top left pixel at 0.5, 0.5), with its light in samples times pixels.
struct SyntheticStar {
    double x = 0.0;
    double y = 0.0;
    double flux = 0.0;
};

struct SyntheticFrame {
    /// IMAGETYP: "Bias", "Dark", "Flat", "Light"; empty for none.
    std::string image_type = "Light";
    std::string filter = "L";
    double exposure = 60.0;
    double temperature = -10.0;
    /// DATE-LOC, the local time of the start.
    std::string local_time = "2026-11-13T21:00:00";
    double gain = 100.0;
    double offset = 500.0;
    std::string readout_mode = "Low Conversion Gain";
    std::size_t width = 24;
    std::size_t height = 16;
    /// Varies the pattern from frame to frame.
    unsigned seed = 1;
    /// Written as 32-bit floating point with NCOMBINE, as a master is.
    bool master = false;
    /// OBJECT; empty for none.
    std::string object;
    /// The stars of a light (synthetic_stars), their full width at half maximum in pixels, and a
    /// factor on their light (the filter's throughput). A light with stars has a smooth sky and
    /// a pattern that changes with the seed in place of noise.
    const std::vector<SyntheticStar>* stars = nullptr;
    double star_fwhm = 2.6;
    double star_light = 1.0;
    /// The sky of a light with stars, before the vignetting.
    double sky = 0.05;
    /// Where the field lies in the frame: turned by rotation degrees about the frame's centre,
    /// then shifted by (shift_x, shift_y) pixels.
    double shift_x = 0.0;
    double shift_y = 0.0;
    double rotation = 0.0;
    /// Pixels with hot_value more in darks and one and a half times as much more in lights: hot
    /// pixels that change with the temperature of the sensor, so that the dark leaves some of
    /// them in a light.
    std::vector<std::array<std::size_t, 2>> hot_pixels;
    double hot_value = 0.2;
    /// Pixels of a dark current of many strengths (synthetic_warm_pixels), in darks as they are
    /// and in lights one and a half times as strong, as the hot pixels: what dark optimisation
    /// measures its factor on.
    std::size_t warm_pixels = 0;
    /// The CFA pattern of a colour camera ("RGGB"), recorded as BAYERPAT; empty for a mono
    /// camera. The light and the flat field of each site are its colour's share.
    std::string bayer;
    /// Where the telescope pointed (RA and DEC in degrees) and its focal length (FOCALLEN, mm)
    /// with the pixel size (XPIXSZ, micrometres), as a capture program writes them; none for
    /// no such keywords.
    std::optional<std::array<double, 2>> pointing;
    double focal_length = 0.0;
    double pixel_size = 0.0;
};

/// The share of the light of a site of an RGGB mosaic: red, green or blue.
inline double synthetic_site_colour(std::size_t x, std::size_t y) {
    const bool odd_x = x % 2 == 1;
    const bool odd_y = y % 2 == 1;
    if (!odd_x && !odd_y) {
        return 0.8;
    }
    return odd_x && odd_y ? 0.6 : 1.0;
}

/// A value from 0 to 1 that depends only on the numbers: a stand-in for noise.
inline double synthetic_pattern(std::size_t x, std::size_t y, unsigned seed) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 73856093U ^
                      static_cast<std::uint32_t>(y) * 19349663U ^ seed * 83492791U;
    h ^= h >> 13U;
    h *= 0x5bd1e995U;
    h ^= h >> 15U;
    return static_cast<double>(h & 0xffffU) / 65535.0;
}

/// count stars spread over width x height, at least margin pixels from the edges, with light
/// from 1 to 6 samples times pixels; the same for the same numbers.
inline std::vector<SyntheticStar> synthetic_stars(std::size_t count, std::size_t width,
                                                  std::size_t height, unsigned seed,
                                                  double margin = 12.0) {
    std::vector<SyntheticStar> stars;
    for (std::size_t i = 0; i < count; ++i) {
        const double u = synthetic_pattern(i, 1, seed);
        const double v = synthetic_pattern(i, 2, seed);
        const double w = synthetic_pattern(i, 3, seed);
        stars.push_back({margin + u * (static_cast<double>(width) - 2.0 * margin),
                         margin + v * (static_cast<double>(height) - 2.0 * margin),
                         1.0 + 5.0 * w * w});
    }
    return stars;
}

/// Where a star of the field lies in the frame.
inline std::array<double, 2> synthetic_position(const SyntheticFrame& frame,
                                                const SyntheticStar& star) {
    const double cx = static_cast<double>(frame.width) / 2.0;
    const double cy = static_cast<double>(frame.height) / 2.0;
    const double angle = frame.rotation * 3.14159265358979323846 / 180.0;
    const double dx = star.x - cx;
    const double dy = star.y - cy;
    return {cx + std::cos(angle) * dx - std::sin(angle) * dy + frame.shift_x,
            cy + std::sin(angle) * dx + std::cos(angle) * dy + frame.shift_y};
}

/// The places and dark currents of count warm pixels of a frame: the same places in every frame of
/// its size, the currents spread evenly in their logarithm from 0.005 to 0.3.
inline std::vector<std::tuple<std::size_t, std::size_t, double>>
synthetic_warm_pixels(std::size_t width, std::size_t height, std::size_t count) {
    std::vector<std::tuple<std::size_t, std::size_t, double>> pixels;
    std::set<std::size_t> taken;
    std::uint64_t state = 12345;
    while (pixels.size() < count && taken.size() < width * height) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const std::size_t place = static_cast<std::size_t>(state >> 33U) % (width * height);
        if (!taken.insert(place).second) {
            continue;
        }
        const double share =
            count > 1 ? static_cast<double>(pixels.size()) / static_cast<double>(count - 1) : 0.0;
        pixels.emplace_back(place % width, place / width, 0.005 * std::pow(60.0, share));
    }
    return pixels;
}

/// Writes the frame as a FITS file (16-bit integers, or 32-bit floating point for a master).
inline void write_synthetic_frame(const std::filesystem::path& path, const SyntheticFrame& frame) {
    Image image(frame.width, frame.height, 1);
    const double bias = 0.02;
    const double dark = 0.0002 * frame.exposure;
    for (std::size_t y = 0; y < frame.height; ++y) {
        for (std::size_t x = 0; x < frame.width; ++x) {
            const double dx =
                (static_cast<double>(x) + 0.5) / static_cast<double>(frame.width) - 0.5;
            const double dy =
                (static_cast<double>(y) + 0.5) / static_cast<double>(frame.height) - 0.5;
            const double vignette = 1.0 - 0.6 * (dx * dx + dy * dy);
            const double noise = 0.002 * (synthetic_pattern(x, y, frame.seed) - 0.5);
            const double colour = frame.bayer.empty() ? 1.0 : synthetic_site_colour(x, y);
            double value = bias + noise;
            if (frame.image_type == "Dark") {
                value += dark;
            } else if (frame.image_type == "Flat") {
                value += dark + 0.4 * vignette * colour;
            } else if (frame.image_type == "Light" && frame.stars != nullptr) {
                value += dark + vignette * frame.sky * colour;
            } else if (frame.image_type == "Light") {
                value += dark + vignette * (0.05 + 0.02 * synthetic_pattern(x, y, 7)) * colour;
            }
            image.at(x, y) = static_cast<float>(value);
        }
    }
    if (frame.image_type == "Light" && frame.stars != nullptr) {
        // Each star integrated over the pixels within 4 sigma: the product of the differences
        // of the error function at the pixel's edges.
        const double sigma = frame.star_fwhm / (2.0 * std::sqrt(2.0 * std::log(2.0)));
        const double scale = 1.0 / (sigma * std::sqrt(2.0));
        const auto vignette_at = [&](std::size_t x, std::size_t y) {
            const double dx =
                (static_cast<double>(x) + 0.5) / static_cast<double>(frame.width) - 0.5;
            const double dy =
                (static_cast<double>(y) + 0.5) / static_cast<double>(frame.height) - 0.5;
            return 1.0 - 0.6 * (dx * dx + dy * dy);
        };
        for (const SyntheticStar& star : *frame.stars) {
            const auto [sx, sy] = synthetic_position(frame, star);
            const double reach = 4.0 * sigma + 1.0;
            const auto first_x = static_cast<long>(std::floor(std::max(0.0, sx - reach)));
            const auto first_y = static_cast<long>(std::floor(std::max(0.0, sy - reach)));
            const auto last_x = static_cast<long>(
                std::min(static_cast<double>(frame.width) - 1.0, std::floor(sx + reach)));
            const auto last_y = static_cast<long>(
                std::min(static_cast<double>(frame.height) - 1.0, std::floor(sy + reach)));
            for (long y = first_y; y <= last_y; ++y) {
                const double fy = 0.5 * (std::erf((static_cast<double>(y + 1) - sy) * scale) -
                                         std::erf((static_cast<double>(y) - sy) * scale));
                for (long x = first_x; x <= last_x; ++x) {
                    const double fx = 0.5 * (std::erf((static_cast<double>(x + 1) - sx) * scale) -
                                             std::erf((static_cast<double>(x) - sx) * scale));
                    const auto px = static_cast<std::size_t>(x);
                    const auto py = static_cast<std::size_t>(y);
                    const double colour = frame.bayer.empty() ? 1.0 : synthetic_site_colour(px, py);
                    image.at(px, py) += static_cast<float>(star.flux * frame.star_light * fx * fy *
                                                           vignette_at(px, py) * colour);
                }
            }
        }
    }
    if (frame.image_type == "Dark" || frame.image_type == "Light") {
        const double light_factor = frame.image_type == "Dark" ? 1.0 : 1.5;
        for (const auto& [x, y] : frame.hot_pixels) {
            image.at(x, y) += static_cast<float>(light_factor * frame.hot_value);
        }
        for (const auto& [x, y, current] :
             synthetic_warm_pixels(frame.width, frame.height, frame.warm_pixels)) {
            image.at(x, y) += static_cast<float>(light_factor * current);
        }
    }
    auto& keywords = image.metadata().keywords;
    if (!frame.object.empty()) {
        keywords.push_back({"OBJECT", frame.object, ""});
    }
    if (!frame.image_type.empty()) {
        keywords.push_back({"IMAGETYP", frame.image_type, ""});
    }
    keywords.push_back({"EXPTIME", frame.exposure, "[s]"});
    keywords.push_back({"DATE-LOC", frame.local_time, ""});
    keywords.push_back({"XBINNING", std::int64_t{1}, ""});
    keywords.push_back({"YBINNING", std::int64_t{1}, ""});
    keywords.push_back({"GAIN", frame.gain, ""});
    keywords.push_back({"OFFSET", frame.offset, ""});
    keywords.push_back({"CCD-TEMP", frame.temperature, ""});
    if (!frame.readout_mode.empty()) {
        keywords.push_back({"READOUTM", frame.readout_mode, ""});
    }
    if ((frame.image_type == "Flat" || frame.image_type == "Light") && !frame.filter.empty()) {
        keywords.push_back({"FILTER", frame.filter, ""});
    }
    if (!frame.bayer.empty()) {
        keywords.push_back({"BAYERPAT", frame.bayer, ""});
    }
    if (frame.master) {
        keywords.push_back({"NCOMBINE", std::int64_t{20}, ""});
    }
    if (frame.pointing) {
        keywords.push_back({"RA", (*frame.pointing)[0], "[deg]"});
        keywords.push_back({"DEC", (*frame.pointing)[1], "[deg]"});
        keywords.push_back({"FOCALLEN", frame.focal_length, "[mm]"});
        keywords.push_back({"XPIXSZ", frame.pixel_size, "[um]"});
    }
    SaveOptions options;
    options.format = FileFormat::fits;
    options.sample_format = frame.master ? SampleFormat::float32 : SampleFormat::uint16;
    std::filesystem::create_directories(path.parent_path());
    save_image(image, path, options);
}

/// The size of the frames of write_synthetic_nights.
inline constexpr std::size_t nights_width = 128;
inline constexpr std::size_t nights_height = 96;

/// The stars of the target of write_synthetic_nights.
inline const std::vector<SyntheticStar>& nights_field() {
    static const std::vector<SyntheticStar> stars =
        synthetic_stars(40, nights_width, nights_height, 3, 14.0);
    return stars;
}

/// Hot pixels of the sensor, away from the stars of the field wherever the field lies.
inline const std::vector<std::array<std::size_t, 2>>& nights_hot_pixels() {
    static const std::vector<std::array<std::size_t, 2>> pixels{{4, 4}, {123, 91}, {4, 91}};
    return pixels;
}

/// Frames of one target over one or more nights, for write_synthetic_nights.
struct SyntheticNights {
    /// Lights dithered between frames, or all at the same place.
    bool dithered = true;
    /// With a light without stars and a light of another size.
    bool odd_lights = true;
    /// Lights per filter and night.
    unsigned lights = 4;
    /// Filters of the lights.
    std::vector<std::string> filters{"L", "R"};
    /// Nights: the second is after a meridian flip, the field turned by 180 degrees.
    unsigned nights = 2;
    /// A colour camera's frames (RGGB), whose lights and flats have no filter: give filters
    /// {""} with it.
    std::string bayer;
    /// The target (OBJECT) and the beginning of the lights' file names.
    std::string object = "M 31";
    std::string prefix = "M31";
    /// Lights with the keywords of where they point (nights_pointing): the field of
    /// nights_field at nights_scale arcseconds per pixel, north up.
    bool pointing = false;
    /// Warm pixels of the darks and the lights (SyntheticFrame::warm_pixels).
    std::size_t warm_pixels = 0;
};

/// Where the lights of write_synthetic_nights point with SyntheticNights::pointing (RA and DEC
/// in degrees), and their scale in arcseconds per pixel (a focal length of 412.53 mm with
/// pixels of 4 micrometres).
inline constexpr std::array<double, 2> nights_pointing{150.0, 30.0};
inline constexpr double nights_focal_length = 412.53;
inline constexpr double nights_pixel_size = 4.0;
inline constexpr double nights_scale = 206.264806247 * nights_pixel_size / nights_focal_length;

/// Writes 3 bias, 3 darks of 60 s with hot pixels, 3 flats of each filter and night and the
/// lights of the target (OBJECT, "M 31" by default) into the folders "bias", "darks", "flats" and
/// "lights".
inline void write_synthetic_nights(const std::filesystem::path& folder,
                                   const SyntheticNights& nights = {}) {
    const auto write = [&](const char* sub, const std::string& name, const SyntheticFrame& frame) {
        write_synthetic_frame(folder / sub / (name + ".fits"), frame);
    };
    const std::array<const char*, 2> flat_times{"2026-11-13T18:00:00", "2026-11-14T18:00:00"};
    const std::array<const char*, 2> light_times{"2026-11-13T22:00:00", "2026-11-15T01:00:00"};
    for (unsigned i = 0; i < 3; ++i) {
        SyntheticFrame bias;
        bias.image_type = "Bias";
        bias.exposure = 0.0;
        bias.width = nights_width;
        bias.height = nights_height;
        bias.seed = i + 1;
        bias.bayer = nights.bayer;
        write("bias", "bias_" + std::to_string(i), bias);
        SyntheticFrame dark = bias;
        dark.image_type = "Dark";
        dark.exposure = 60.0;
        dark.seed = i + 10;
        dark.hot_pixels = nights_hot_pixels();
        dark.warm_pixels = nights.warm_pixels;
        write("darks", "dark_" + std::to_string(i), dark);
        for (unsigned night = 0; night < nights.nights; ++night) {
            for (const std::string& filter : nights.filters) {
                SyntheticFrame flat = bias;
                flat.image_type = "Flat";
                flat.exposure = 1.0;
                flat.filter = filter;
                flat.local_time = flat_times.at(night);
                flat.seed = i + 20 + 7 * night;
                write("flats",
                      "flat_" + (filter.empty() ? std::string("colour") : filter) + "_" +
                          std::to_string(night) + "_" + std::to_string(i),
                      flat);
            }
        }
    }
    unsigned seed = 100;
    for (unsigned night = 0; night < nights.nights; ++night) {
        for (std::size_t f = 0; f < nights.filters.size(); ++f) {
            const std::string& filter = nights.filters[f];
            for (unsigned i = 0; i < nights.lights; ++i) {
                SyntheticFrame light;
                light.width = nights_width;
                light.height = nights_height;
                light.filter = filter;
                light.object = nights.object;
                light.bayer = nights.bayer;
                light.local_time = light_times.at(night);
                light.seed = ++seed;
                light.stars = &nights_field();
                light.star_light = f == 0 ? 1.0 : 0.6;
                light.hot_pixels = nights_hot_pixels();
                light.warm_pixels = nights.warm_pixels;
                if (nights.pointing) {
                    light.pointing = nights_pointing;
                    light.focal_length = nights_focal_length;
                    light.pixel_size = nights_pixel_size;
                }
                if (nights.dithered) {
                    light.shift_x = (i % 2 == 0 ? -3.0 : 3.0) + 0.37 * i + 0.21 * night;
                    light.shift_y = (i < 2 ? 2.0 : -2.0) - 0.29 * i + 0.4 * static_cast<double>(f);
                    light.rotation = 0.3 * i - 0.5;
                }
                light.rotation += 180.0 * night;
                write("lights",
                      nights.prefix + "_" + (filter.empty() ? std::string("colour") : filter) +
                          "_" + std::to_string(night) + "_" + std::to_string(i),
                      light);
            }
        }
    }
    if (nights.odd_lights) {
        // A light without stars, of the first night and filter, and a light of another size.
        SyntheticFrame starless;
        starless.width = nights_width;
        starless.height = nights_height;
        starless.filter = nights.filters.front();
        starless.object = nights.object;
        starless.bayer = nights.bayer;
        starless.local_time = light_times.front();
        starless.seed = 99;
        write("lights", nights.prefix + "_starless", starless);
        SyntheticFrame small = starless;
        small.width = 64;
        small.height = 48;
        write("lights", nights.prefix + "_small", small);
    }
}

} // namespace starbench::test
