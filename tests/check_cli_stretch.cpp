// SPDX-License-Identifier: GPL-3.0-or-later

// Checks the result of the command-line test that applies midtone_stretch: the output has the
// size and the header keywords of the input, and every sample is the value worked out here from
// the input with
//
//     x = clip((value - black) / (white - black), 0, 1),
//     f(x) = ((m - 1) x) / ((2m - 1) x - m).
//
// Usage: check_cli_stretch <input> <output> <black point> <midtone> <white point>

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    if (argc != 6) {
        std::cerr << "Usage: check_cli_stretch <input> <output> <black point> <midtone> "
                     "<white point>\n";
        return EXIT_FAILURE;
    }
    try {
        const starbench::Image input = starbench::load_image(argv[1]);
        const starbench::Image output = starbench::load_image(argv[2]);
        // The program does not set a locale, so std::stod reads '.' as the decimal separator.
        const double black = std::stod(argv[3]);
        const double m = std::stod(argv[4]);
        const double white = std::stod(argv[5]);

        if (output.width() != input.width() || output.height() != input.height() ||
            output.channels() != input.channels()) {
            std::cerr << "check_cli_stretch: the output has another size than the input\n";
            return EXIT_FAILURE;
        }
        if (output.metadata().keywords != input.metadata().keywords) {
            std::cerr << "check_cli_stretch: the header keywords were not kept\n";
            return EXIT_FAILURE;
        }
        double largest_error = 0.0;
        for (std::size_t i = 0; i < input.sample_count(); ++i) {
            const double x = std::clamp(
                (static_cast<double>(input.samples()[i]) - black) / (white - black), 0.0, 1.0);
            const double expected = ((m - 1.0) * x) / ((2.0 * m - 1.0) * x - m);
            largest_error = std::max(largest_error,
                                     std::abs(static_cast<double>(output.samples()[i]) - expected));
        }
        if (!(largest_error <= 1e-6)) {
            std::cerr << "check_cli_stretch: a sample differs by " << largest_error << '\n';
            return EXIT_FAILURE;
        }
        std::cout << "check_cli_stretch: " << input.sample_count()
                  << " samples as expected, largest difference " << largest_error << '\n';
    } catch (const std::exception& error) {
        std::cerr << "check_cli_stretch: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
