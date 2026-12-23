// SPDX-License-Identifier: GPL-3.0-or-later

// Writes the frames used by the command-line tests of illumination, 480 x 320 pixels: a master
// flat with a cos^4 falloff of about 10 % in the corners, and a light divided by it whose
// calibration HISTORY names the flat, once as it should be (right.fits) and once with an offset
// left in the light (over.fits); a stack from another program (stack.fits, NCOMBINE 40); for the
// search of the master flat, a light whose flat lies in the subfolder masters of the folder
// above (search/night/lights/light.fits), and a light with two master flats that fit
// (two/light.fits).
//
// Usage: make_cli_illumination <output-folder>

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <random>
#include <string>
#include <utility>
#include <variant>

namespace {

constexpr std::size_t width = 480;
constexpr std::size_t height = 320;

double falloff(double x, double y) {
    const double r = std::hypot(x - 0.5 * width, y - 0.5 * height) /
                     (0.5 * std::hypot(static_cast<double>(width), static_cast<double>(height)));
    return std::pow(std::cos(std::atan(0.25 * r)), 4.0);
}

starbench::Image frame(double level, double offset, double noise, unsigned seed, bool divide) {
    starbench::Image image(width, height, 1);
    std::mt19937 random(seed);
    std::normal_distribution<double> normal(0.0, noise);
    auto samples = image.plane(0);
    const double middle = falloff(0.5 * width, 0.5 * height);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double shape =
                falloff(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
            double value = offset + level * shape + normal(random);
            if (divide) {
                value /= shape / middle;
            }
            samples[y * width + x] = static_cast<float>(value);
        }
    }
    return image;
}

void history(starbench::Image& image, const std::string& text) {
    image.metadata().keywords.push_back({"HISTORY", std::monostate{}, text});
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "Usage: make_cli_illumination <output-folder>\n";
        return EXIT_FAILURE;
    }
    try {
        const std::filesystem::path directory(argv[1]);
        std::filesystem::create_directories(directory);
        starbench::Image flat = frame(0.5, 0.0, 0.0004, 1, false);
        flat.metadata().keywords.push_back({"IMAGETYP", std::string("Master Flat"), ""});
        history(flat, "subtracted from every frame: flat_dark.fits");
        starbench::save_image(flat, directory / "flat.fits");
        for (const auto& [name, offset] : {std::pair{"right", 0.0}, std::pair{"over", 0.003}}) {
            starbench::Image light = frame(0.03, offset, 0.0004, 2, true);
            light.metadata().keywords.push_back({"IMAGETYP", std::string("Light Frame"), ""});
            history(light, "Starbench calibrate:");
            history(light, "subtracted master bias bias.fits");
            history(light, "divided by master flat flat.fits normalised by the mean");
            starbench::save_image(light, directory / (std::string(name) + ".fits"));
        }
        starbench::Image stack = frame(0.03, 0.0, 0.0002, 4, false);
        stack.metadata().keywords.push_back({"IMAGETYP", std::string("LIGHT"), ""});
        stack.metadata().keywords.push_back({"NCOMBINE", std::int64_t{40}, ""});
        starbench::save_image(stack, directory / "stack.fits");
        history(stack, "Join Fields: 2 fields, feather 20 px");
        starbench::save_image(stack, directory / "mosaic.fits");

        std::filesystem::create_directories(directory / "search" / "night" / "lights");
        std::filesystem::create_directories(directory / "search" / "night" / "masters");
        starbench::save_image(flat, directory / "search" / "night" / "masters" / "flat_above.fits");
        starbench::Image light = frame(0.03, 0.0, 0.0004, 2, true);
        light.metadata().keywords.push_back({"IMAGETYP", std::string("Light Frame"), ""});
        history(light, "Starbench calibrate:");
        history(light, "divided by master flat flat_above.fits normalised by the mean");
        starbench::save_image(light, directory / "search" / "night" / "lights" / "light.fits");

        std::filesystem::create_directories(directory / "two" / "masters");
        starbench::save_image(flat, directory / "two" / "master_flat_a.fits");
        starbench::save_image(flat, directory / "two" / "masters" / "master_flat_b.fits");
        starbench::Image plain = frame(0.03, 0.0, 0.0004, 2, true);
        plain.metadata().keywords.push_back({"IMAGETYP", std::string("Light Frame"), ""});
        starbench::save_image(plain, directory / "two" / "light.fits");
    } catch (const std::exception& failure) {
        std::cerr << "make_cli_illumination: " << failure.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
