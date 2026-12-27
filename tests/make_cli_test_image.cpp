// SPDX-License-Identifier: GPL-3.0-or-later

// Writes the input image used by the command-line tests: 7 x 5 pixels, 3 channels, stored as
// 16-bit unsigned integers, with four header keywords. With --solved it also has an astrometric
// solution (the FITS world coordinate keywords) and the acquisition keywords DATE-OBS, FOCALLEN
// and XPIXSZ. With --mosaic it writes instead the raw frame of a colour sensor: 16 x 12 pixels,
// 1 channel, 32-bit floating point, BAYERPAT 'RGGB', with a little noise and one hot pixel. With
// --field 1 or --field 2 it writes one of two solved fields of a mosaic side by side: 40 x 30
// pixels, 1 channel, 32-bit floating point, a smooth sky at 2 arcseconds per pixel, overlapping
// by a quarter. With --sky image or --sky reference it writes one of two solved views of one
// invented sky (a faint nebula, clumps and stars): the image, 320 x 240 pixels at 4 arcseconds
// with a gradient, or a reference nearly four times as wide at 12 arcseconds, turned, at half the
// gain; both with a little noise. With --sky halpha it writes an H-alpha image of 5 x 3.4 degrees
// (400 x 270 pixels at 45 arcseconds) of the sky of the fake hips2fits (survey_test_support.h)
// with a slope across it, for the H-alpha all-sky map as the reference. With --sky filled it
// writes a nebula that fills most of the frame, with three patches of dark sky, on a gradient:
// 300 x 200 pixels, 1 channel, 32-bit floating point, with noise; a polynomial background model
// holds the nebula. With --images it writes an XISF unit of two images instead: the input image
// in 32-bit floating point with the id "pattern", then a grey 4 x 3 image of 16-bit unsigned
// integers with the id "dark", all of its samples 1000. With --project it writes a Starbench
// project of the input image with a second layer screened over it at half its opacity. With
// --display it writes the input image in 32-bit floating point with a display function. With
// --profile it writes the input image in 32-bit floating point with an ICC profile of Adobe RGB
// (colour_profile_support.h).
//
// Usage: make_cli_test_image <output.fits> [--solved | --mosaic | --field 1|2 |
//                                           --sky image|reference|halpha|filled]
//        make_cli_test_image <output.xisf> --images | --project | --display
//        make_cli_test_image <output.xisf|output.tif> --profile

#include "colour_profile_support.h"
#include "survey_test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/project_file.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

/// One of the two views of the invented sky (see the top of the file).
starbench::Image sky_view(bool reference) {
    const std::size_t width = reference ? 400 : 320;
    const std::size_t height = reference ? 300 : 240;
    const starbench::SkyPosition centre{83.8, 22.0};
    const auto solution = starbench::WorldCoordinates::from_pointing(
        centre, width, height, reference ? 12.0 : 4.0, reference ? 17.0 : 0.0, false);
    // Sources from a fixed linear congruential sequence (the constants of D. E. Knuth's MMIX),
    // the same on every system: offsets in degrees east and north, peaks and widths.
    std::uint64_t state = 7;
    const auto uniform = [&state] {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return (static_cast<double>(state >> 11U) + 0.5) / 9007199254740992.0;
    };
    struct Source {
        double east, north, peak, sigma;
    };
    std::vector<Source> sources{{0.02, -0.01, 0.02, 220.0}};
    for (int k = 0; k < 120; ++k) {
        sources.push_back({(uniform() - 0.5) * 1.4, (uniform() - 0.5) * 1.0,
                           0.004 + 0.006 * uniform(), 40.0 + 60.0 * uniform()});
    }
    const double psf = reference ? 13.0 : 4.0;
    for (int k = 0; k < 600; ++k) {
        sources.push_back({(uniform() - 0.5) * 1.4, (uniform() - 0.5) * 1.0,
                           (0.05 + 0.5 * uniform()) * 100.0 / (psf * psf), 0.0});
    }
    const double cosine = std::cos(centre.dec * 3.141592653589793 / 180.0);
    starbench::Image sky(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const starbench::SkyPosition at =
                solution.pixel_to_sky({static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5});
            const double east = (at.ra - centre.ra) * cosine;
            const double north = at.dec - centre.dec;
            double light = 0.0;
            for (const Source& source : sources) {
                const double width2 = source.sigma * source.sigma + psf * psf;
                const double dx = (east - source.east) * 3600.0;
                const double dy = (north - source.north) * 3600.0;
                const double distance2 = dx * dx + dy * dy;
                if (distance2 < 25.0 * width2) {
                    const double peak = source.sigma > 0.0
                                            ? source.peak * source.sigma * source.sigma / width2
                                            : source.peak;
                    light += peak * std::exp(-0.5 * distance2 / width2);
                }
            }
            const double u =
                2.0 * (static_cast<double>(x) + 0.5) / static_cast<double>(width) - 1.0;
            const double v =
                2.0 * (static_cast<double>(y) + 0.5) / static_cast<double>(height) - 1.0;
            // Noise of width 0.001 from the sum of four uniform deviates.
            const double noise =
                0.001 * std::sqrt(3.0) * (uniform() + uniform() + uniform() + uniform() - 2.0);
            sky.at(x, y) = static_cast<float>(
                noise + (reference ? 0.03 + 0.5 * light : 0.1 + light + 0.02 * u - 0.01 * v));
        }
    }
    starbench::write_world_coordinates(sky.metadata(), solution);
    return sky;
}

/// The H-alpha image of the sky of the fake hips2fits.
starbench::Image halpha_view() {
    const auto solution =
        starbench::WorldCoordinates::from_pointing({83.8, 22.0}, 400, 270, 45.0, 0.0, false);
    starbench::Image image(400, 270, 1);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const starbench::SkyPosition at =
                solution.pixel_to_sky({static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5});
            image.at(x, y) = static_cast<float>(0.001 * starbench::test::plain_survey_sky(at) +
                                                0.1 + 0.00005 * static_cast<double>(x));
        }
    }
    starbench::write_world_coordinates(image.metadata(), solution);
    image.metadata().keywords.push_back({"FILTER", std::string("Ha"), ""});
    return image;
}

/// The nebula that fills the frame (see the top of the file).
starbench::Image filled_view() {
    starbench::Image image(300, 200, 1);
    // Gaussian noise of 0.002 from a fixed linear congruential sequence (the constants of D. E.
    // Knuth's MMIX) and the Box-Muller transform, the same on every system.
    std::uint64_t state = 3;
    const auto uniform = [&state] {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return (static_cast<double>(state >> 11U) + 0.5) / 9007199254740992.0;
    };
    const double patches[3][3] = {{-0.55, -0.45, 0.32}, {0.5, 0.35, 0.3}, {0.05, 0.7, 0.22}};
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const double u = (static_cast<double>(x) + 0.5) / 150.0 - 1.0;
            const double v = (static_cast<double>(y) + 0.5) / 100.0 - 1.0;
            double free = 0.0;
            for (const auto& patch : patches) {
                const double du = u - patch[0];
                const double dv = (v - patch[1]) * 2.0 / 3.0;
                const double r = std::sqrt(du * du + dv * dv) / patch[2];
                free = std::max(free, 1.0 / (1.0 + std::pow(r, 8.0)));
            }
            const double nebula =
                0.05 * (1.0 - free) * (1.0 + 0.2 * std::cos(2.5 * u + 1.0) * std::cos(2.0 * v));
            const double radius = std::sqrt(-2.0 * std::log(uniform()));
            const double noise = radius * std::cos(6.283185307179586 * uniform());
            image.at(x, y) =
                static_cast<float>(0.1 + 0.02 * u + 0.01 * v * v + nebula + 0.002 * noise);
        }
    }
    return image;
}

// The input image of the command-line tests, with its keywords.
starbench::Image pattern() {
    starbench::Image image(7, 5, 3);
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t y = 0; y < image.height(); ++y) {
            for (std::size_t x = 0; x < image.width(); ++x) {
                image.at(x, y, c) = static_cast<float>(x + y + c) / 14.0F;
            }
        }
    }
    image.metadata().keywords = {
        {"OBJECT", std::string("test pattern"), ""},
        {"EXPTIME", 120.0, "[s]"},
        {"GAIN", std::int64_t{100}, ""},
        {"HISTORY", {}, "written for the command-line tests"},
    };
    return image;
}

// An XISF unit of two images (XISF 1.0, section 9.2), written byte by byte: the header in 4096
// bytes, the two data blocks behind it, little-endian.
void write_two_images(const char* path) {
    const starbench::Image first = pattern();
    std::string data(first.samples().size() * sizeof(float), '\0');
    std::memcpy(data.data(), first.samples().data(), data.size());
    const std::size_t second_at = 4096 + data.size();
    for (std::size_t i = 0; i < 12; ++i) {
        data += static_cast<char>(1000 & 0xFF);
        data += static_cast<char>(1000 >> 8);
    }
    const std::string xml =
        R"(<?xml version="1.0" encoding="UTF-8"?>)"
        R"(<xisf version="1.0">)"
        R"(<Image id="pattern" geometry="7:5:3" sampleFormat="Float32" bounds="0:1")"
        R"( colorSpace="RGB" location="attachment:4096:)" +
        std::to_string(second_at - 4096) +
        R"("><FITSKeyword name="OBJECT" value="'test pattern'" comment=""/></Image>)"
        R"(<Image id="dark" geometry="4:3:1" sampleFormat="UInt16" location="attachment:)" +
        std::to_string(second_at) + R"(:24"/></xisf>)";
    std::string file = "XISF0100";
    const std::uint32_t length = 4096 - 16;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        file += static_cast<char>((length >> shift) & 0xFFU);
    }
    file.append(4, '\0');
    file += xml;
    file.append(4096 - file.size(), '\0');
    file += data;
    std::ofstream out(path, std::ios::binary);
    out.write(file.data(), static_cast<std::streamsize>(file.size()));
    if (!out.flush()) {
        throw std::runtime_error("cannot write the file");
    }
}

} // namespace

int main(int argc, char* argv[]) {
    const bool solved = argc == 3 && std::string_view(argv[2]) == "--solved";
    const bool mosaic = argc == 3 && std::string_view(argv[2]) == "--mosaic";
    const bool field = argc == 4 && std::string_view(argv[2]) == "--field" &&
                       (std::string_view(argv[3]) == "1" || std::string_view(argv[3]) == "2");
    const bool views =
        argc == 4 && std::string_view(argv[2]) == "--sky" &&
        (std::string_view(argv[3]) == "image" || std::string_view(argv[3]) == "reference" ||
         std::string_view(argv[3]) == "halpha" || std::string_view(argv[3]) == "filled");
    const bool images = argc == 3 && std::string_view(argv[2]) == "--images";
    const bool project = argc == 3 && std::string_view(argv[2]) == "--project";
    const bool display = argc == 3 && std::string_view(argv[2]) == "--display";
    const bool profile = argc == 3 && std::string_view(argv[2]) == "--profile";
    if (argc != 2 && !solved && !mosaic && !field && !views && !images && !project && !display &&
        !profile) {
        std::cerr << "Usage: make_cli_test_image <output.fits> [--solved | --mosaic | "
                     "--field 1|2 | --sky image|reference|halpha|filled | --images | "
                     "--project | --display | --profile]\n";
        return EXIT_FAILURE;
    }
    try {
        if (display) {
            starbench::Image image = pattern();
            starbench::DisplayFunction function;
            for (auto& channel : function.channels) {
                channel.midtones = 0.25;
            }
            image.metadata().display_function = function;
            starbench::save_image(image, argv[1]);
            return EXIT_SUCCESS;
        }
        if (profile) {
            starbench::Image image = pattern();
            image.metadata().icc_profile =
                starbench::test::profile_bytes(starbench::test::adobe_rgb());
            starbench::save_image(image, argv[1]);
            return EXIT_SUCCESS;
        }
        if (images) {
            write_two_images(argv[1]);
            return EXIT_SUCCESS;
        }
        if (project) {
            starbench::Document document(pattern());
            starbench::NewPixelLayer settings;
            settings.blend_mode = starbench::BlendMode::screen;
            settings.opacity = 0.5;
            starbench::Image stars(7, 5, 3);
            stars.at(3, 2, 0) = 1.0F;
            document.add_pixel_layer(std::move(stars), "Stars", 1, settings);
            starbench::save_project(document, document.flattened_image(), argv[1]);
            return EXIT_SUCCESS;
        }
        if (views && std::string_view(argv[3]) == "filled") {
            starbench::save_image(filled_view(), argv[1]);
            return EXIT_SUCCESS;
        }
        if (views && std::string_view(argv[3]) == "halpha") {
            starbench::save_image(halpha_view(), argv[1]);
            return EXIT_SUCCESS;
        }
        if (views) {
            starbench::save_image(sky_view(std::string_view(argv[3]) == "reference"), argv[1]);
            return EXIT_SUCCESS;
        }
        if (field) {
            // 40 pixels of 2 arcseconds are 0.0222 degrees; the centres 0.0167 degrees apart.
            const double side = std::string_view(argv[3]) == "1" ? -0.5 : 0.5;
            const double step = 0.0167 / std::cos(30.0 * 3.141592653589793 / 180.0);
            const auto solution = starbench::WorldCoordinates::from_pointing(
                {150.0 + side * step, 30.0}, 40, 30, 2.0, 0.0, false);
            starbench::Image sky(40, 30, 1);
            for (std::size_t y = 0; y < sky.height(); ++y) {
                for (std::size_t x = 0; x < sky.width(); ++x) {
                    const starbench::SkyPosition at = solution.pixel_to_sky(
                        {static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5});
                    sky.at(x, y) =
                        static_cast<float>(0.1 + 2.0 * (at.ra - 150.0) + 1.0 * (at.dec - 30.0));
                }
            }
            starbench::write_world_coordinates(sky.metadata(), solution);
            starbench::save_image(sky, argv[1]);
            return EXIT_SUCCESS;
        }
        if (mosaic) {
            starbench::Image raw(16, 12, 1);
            // Gaussian noise of 0.002 from a fixed linear congruential sequence (the constants
            // of D. E. Knuth's MMIX) and the Box-Muller transform, the same on every system.
            std::uint64_t state = 1;
            const auto uniform = [&state] {
                state = state * 6364136223846793005ULL + 1442695040888963407ULL;
                return (static_cast<double>(state >> 11U) + 0.5) / 9007199254740992.0;
            };
            for (std::size_t y = 0; y < raw.height(); ++y) {
                for (std::size_t x = 0; x < raw.width(); ++x) {
                    // Red, green and blue at their places, each a gentle gradient.
                    const std::size_t colour = (x % 2) + (y % 2);
                    const double radius = std::sqrt(-2.0 * std::log(uniform()));
                    const double noise = radius * std::cos(6.283185307179586 * uniform());
                    raw.at(x, y) =
                        static_cast<float>(0.1 + 0.05 * static_cast<double>(colour) +
                                           0.002 * static_cast<double>(x + y) + 0.002 * noise);
                }
            }
            raw.at(5, 6) = 0.9F;
            raw.metadata().keywords = {
                {"BAYERPAT", std::string("RGGB"), ""},
                {"HISTORY", {}, "written for the command-line tests"},
            };
            starbench::save_image(raw, argv[1]);
            return EXIT_SUCCESS;
        }
        starbench::Image image = pattern();
        if (solved) {
            image.metadata().keywords.push_back(
                {"DATE-OBS", std::string("2024-01-15T21:30:00"), ""});
            image.metadata().keywords.push_back({"FOCALLEN", 530.0, ""});
            image.metadata().keywords.push_back({"XPIXSZ", 3.76, ""});
            // M42, 1.5 arcseconds per pixel, rotated by 30 degrees, mirrored.
            starbench::write_world_coordinates(image.metadata(),
                                               starbench::WorldCoordinates::from_pointing(
                                                   {83.82208, -5.39111}, 7, 5, 1.5, 30.0, true));
        }
        starbench::SaveOptions options;
        options.sample_format = starbench::SampleFormat::uint16;
        starbench::save_image(image, argv[1], options);
    } catch (const std::exception& error) {
        std::cerr << "make_cli_test_image: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
