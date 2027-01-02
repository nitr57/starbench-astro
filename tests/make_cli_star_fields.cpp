// SPDX-License-Identifier: GPL-3.0-or-later

// Writes the star fields used by the command-line tests of stars and register: three frames of
// one synthetic field (star_field_support.h), 320 x 240 pixels, the second shifted and turned a
// little and the third turned by 180 degrees, and a frame without stars; and for the tests of
// aberration two fields of 640 x 480 pixels of Moffat stars (star_psf_support.h), one uniform
// and one whose stars grow towards the right, with a focal length and a pixel size; and two
// colour frames whose red and blue lie apart from green.
//
// Usage: make_cli_star_fields <output-folder>

#include "star_field_support.h"
#include "star_psf_support.h"

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "Usage: make_cli_star_fields <output-folder>\n";
        return EXIT_FAILURE;
    }
    try {
        const std::filesystem::path directory(argv[1]);
        std::filesystem::create_directories(directory);
        const std::vector<starbench::test::FieldStar> stars =
            starbench::test::star_field(320, 240, 220, 21);
        const std::vector<std::array<double, 4>> poses{
            {0.0, 1.0, 0.0, 0.0}, {3.0, 1.0, 8.5, -4.25}, {180.0, 1.0, -2.0, 3.0}};
        for (std::size_t k = 0; k < poses.size(); ++k) {
            starbench::test::FrameSettings settings;
            settings.transform =
                starbench::test::matrix_transform(starbench::test::similarity_matrix(
                    320, 240, poses[k][0], poses[k][1], poses[k][2], poses[k][3]));
            settings.seed = static_cast<unsigned>(k + 1);
            // The first frame is the sharpest, so that it becomes the reference.
            settings.fwhm = k == 0 ? 2.7 : 3.0;
            starbench::Image image = starbench::test::render_frame(stars, settings);
            image.metadata().keywords.push_back({"EXPTIME", 60.0, "[s]"});
            image.metadata().keywords.push_back({"EGAIN", 0.5, "e-/DN"});
            starbench::save_image(image, directory / ("light_" + std::to_string(k + 1) + ".fits"));
        }
        starbench::save_image(starbench::test::render_frame({}, starbench::test::FrameSettings{}),
                              directory / "blank.fits");
        // Two colour frames of the field whose red and blue lie apart from green, as the air
        // spreads them, by a different amount in each frame, the second dithered.
        const std::array<std::array<double, 4>, 2> spreads{
            {{0.3, -0.2, -0.5, 0.6}, {0.5, -0.4, -0.9, 1.1}}};
        for (std::size_t k = 0; k < spreads.size(); ++k) {
            const auto matrix = starbench::test::similarity_matrix(
                320, 240, 0.0, 1.0, k == 0 ? 0.0 : 6.5, k == 0 ? 0.0 : -3.25);
            starbench::Image image(320, 240, 3);
            for (std::size_t c = 0; c < 3; ++c) {
                const double sx = c == 0 ? spreads[k][0] : (c == 2 ? spreads[k][2] : 0.0);
                const double sy = c == 0 ? spreads[k][1] : (c == 2 ? spreads[k][3] : 0.0);
                const auto place = starbench::test::matrix_transform(matrix);
                starbench::test::FrameSettings settings;
                settings.transform = [place, sx, sy](double x, double y) {
                    const std::array<double, 2> p = place(x, y);
                    return std::array<double, 2>{p[0] + sx, p[1] + sy};
                };
                settings.seed = static_cast<unsigned>(10 + 3 * k + c);
                settings.fwhm = k == 0 ? 2.7 : 3.0;
                const starbench::Image plane = starbench::test::render_frame(stars, settings);
                std::copy(plane.plane(0).begin(), plane.plane(0).end(), image.plane(c).begin());
            }
            starbench::save_image(image, directory / ("colour_" + std::to_string(k + 1) + ".fits"));
        }
        const std::vector<starbench::test::FieldStar> field =
            starbench::test::star_field(640, 480, 700, 23, 0.0, 0.25, 25.0);
        for (const bool tilted : {false, true}) {
            starbench::test::ProfileFieldSettings settings;
            settings.width = 640;
            settings.height = 480;
            settings.moffat = true;
            settings.profile = [tilted](double x, double y) {
                const auto p = starbench::test::field_position(x, y, 640, 480);
                return starbench::test::ProfileAt{tilted ? 3.5 + 0.7 * p[0] : 3.5, 1.0, 0.0};
            };
            starbench::Image image = starbench::test::render_profile_field(field, settings);
            image.metadata().keywords.push_back({"FOCALLEN", 400.0, "[mm]"});
            image.metadata().keywords.push_back({"XPIXSZ", 3.76, "[um]"});
            starbench::save_image(image, directory / (tilted ? "tilted.fits" : "uniform.fits"));
        }
    } catch (const std::exception& error) {
        std::cerr << "make_cli_star_fields: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
