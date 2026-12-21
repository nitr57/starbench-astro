// SPDX-License-Identifier: GPL-3.0-or-later

// Writes the synthetic frames of one night for the tests of preprocessing from the command line
// and Python (preprocessing_test_frames.h, the same frames as the engine's tests): 3 bias, 3
// darks of 60 s, 3 flats of each filter and 4 lights of each filter of the target "M 31", into
// the folders bias, darks, flats and lights of the given folder. With --catalogue the lights say
// where they point (nights_pointing), and a local catalogue of the stars they show is built in
// the folder given (preprocessing_test_sky.h), so that their stacks can be plate solved without
// the network.
//
// Usage: make_preprocessing_frames <folder> [<filter>,...] [--catalogue <folder>]
//        (filters L,R by default)

#include "preprocessing_test_sky.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

int main(int argc, char* argv[]) {
    std::vector<std::string> arguments;
    std::optional<std::string> catalogue;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--catalogue" && i + 1 < argc) {
            catalogue = argv[++i];
        } else {
            arguments.push_back(argument);
        }
    }
    if (arguments.empty() || arguments.size() > 2) {
        std::cerr << "usage: make_preprocessing_frames <folder> [<filter>,...] "
                     "[--catalogue <folder>]\n";
        return 2;
    }
    try {
        starbench::test::SyntheticNights nights;
        nights.nights = 1;
        nights.odd_lights = false;
        nights.pointing = catalogue.has_value();
        if (arguments.size() == 2) {
            nights.filters.clear();
            const std::string& filters = arguments[1];
            std::size_t start = 0;
            while (start <= filters.size()) {
                const std::size_t comma = std::min(filters.find(',', start), filters.size());
                nights.filters.push_back(filters.substr(start, comma - start));
                start = comma + 1;
            }
        }
        starbench::test::write_synthetic_nights(arguments[0], nights);
        if (catalogue) {
            starbench::test::build_nights_catalogue(*catalogue);
        }
    } catch (const std::exception& error) {
        std::cerr << "make_preprocessing_frames: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
