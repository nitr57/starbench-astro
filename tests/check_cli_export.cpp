// SPDX-License-Identifier: GPL-3.0-or-later

// Checks the files of the command-line tests that export with convert, read with libpng and
// libjpeg (export_reading.h):
//
// - png16: a 16-bit PNG file of the input's size, tagged sRGB, whose samples are the engine's
//   export pixels of the input (starbench/image_export.h) rounded to 16 bits, bit for bit;
// - jpeg: a colour JPEG file of the size given, chroma at full resolution, with an ICC profile.
//
// Usage: check_cli_export <input> <output> png16|jpeg <width> <height>

#include "export_reading.h"

#include <starbench/image.h>
#include <starbench/image_export.h>
#include <starbench/image_io.h>

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>

namespace {

bool check(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "check_cli_export: " << what << '\n';
    }
    return condition;
}

std::uint16_t rounded(float value) {
    if (!(value > 0.0F)) {
        return 0;
    }
    if (value >= 1.0F) {
        return 65535;
    }
    return static_cast<std::uint16_t>(static_cast<double>(value) * 65535.0 + 0.5);
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc != 6) {
        std::cerr << "Usage: check_cli_export <input> <output> png16|jpeg <width> <height>\n";
        return EXIT_FAILURE;
    }
    try {
        const std::string kind = argv[3];
        const std::size_t width = std::stoul(argv[4]);
        const std::size_t height = std::stoul(argv[5]);
        bool good = true;
        if (kind == "png16") {
            const starbench::Image input = starbench::load_image(argv[1]);
            starbench::ExportOptions options;
            options.png_bits = 16;
            const starbench::Image pixels = starbench::export_pixels(input, options);
            const auto file = starbench::test::read_png(argv[2]);
            good = check(file.width == width && file.height == height, "size") && good;
            good = check(file.bits == 16, "bits") && good;
            good = check(file.srgb, "sRGB chunk") && good;
            const std::size_t channels = pixels.channels();
            good = check(file.samples.size() == width * height * channels, "samples") && good;
            for (std::size_t i = 0; good && i < width * height; ++i) {
                for (std::size_t c = 0; c < channels; ++c) {
                    good = check(file.samples[i * channels + c] == rounded(pixels.plane(c)[i]),
                                 "sample " + std::to_string(i)) &&
                           good;
                }
            }
        } else if (kind == "jpeg") {
            const auto file = starbench::test::read_jpeg(argv[2]);
            good = check(file.width == width && file.height == height, "size") && good;
            good = check(file.components == 3, "components") && good;
            for (const auto& factors : file.sampling) {
                good = check(factors[0] == 1 && factors[1] == 1, "full chroma") && good;
            }
            good = check(file.icc_markers == 1 && !file.icc.empty(), "ICC profile") && good;
        } else {
            std::cerr << "check_cli_export: unknown kind " << kind << '\n';
            return EXIT_FAILURE;
        }
        return good ? EXIT_SUCCESS : EXIT_FAILURE;
    } catch (const std::exception& error) {
        std::cerr << "check_cli_export: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
