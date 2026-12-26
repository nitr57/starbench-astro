// SPDX-License-Identifier: GPL-3.0-or-later

// Read back both files from line-profile and compare every sample with the engine. The same
// path and options are given in CMakeLists.txt and python/tests/test_line_profile.py.

#include <starbench/image_io.h>
#include <starbench/line_profile.h>
#include <starbench/world_coordinates.h>

#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using starbench::ProfilePoint;

std::string shortest(double value) {
    std::array<char, 32> buffer{};
    const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return {buffer.data(), end.ptr};
}

void check(const starbench::Image& image, const std::filesystem::path& input,
           std::span<const ProfilePoint> path, const char* csv) {
    starbench::LineProfileOptions options;
    options.width = 2.4;
    options.spacing = 0.37;
    options.most_samples = 11;
    const auto profile = starbench::line_profile(image, path, options);
    const auto solution = starbench::read_world_coordinates(image.metadata()).solution;
    std::ifstream file(csv, std::ios::binary);
    const auto expect = [&](const std::string& expected) {
        std::string line;
        if (!std::getline(file, line) || file.eof() || line != expected) {
            throw std::runtime_error("expected '" + expected + "', got '" + line + "'");
        }
    };
    expect("# Starbench line profile");
    expect("# Image: " + input.stem().string());
    expect("# File: " + input.filename().string());
    std::string line;
    for (const auto& point : path) {
        line += (line.empty() ? "" : " to ") + shortest(point.x) + ", " + shortest(point.y);
    }
    expect("# Line: " + line);
    expect("# Width: 2.4 px");
    expect("# Spacing: " + shortest(profile.spacing) + " px");
    expect("# Length: " + shortest(profile.length) + " px");
    std::string columns = "distance_px";
    if (solution) {
        expect("# Pixel scale: " + shortest(solution->pixel_scale()) + " arcsec/px");
        columns += ",distance_arcsec";
    }
    columns += ",x,y,count";
    if (image.channels() == 1) {
        columns += ",grey";
    } else if (image.channels() == 3) {
        columns += ",red,green,blue";
    } else {
        for (std::size_t i = 1; i <= image.channels(); ++i) {
            columns += ",channel_" + std::to_string(i);
        }
    }
    expect(columns);
    for (const auto& sample : profile.samples) {
        if (!std::getline(file, line) || file.eof()) {
            throw std::runtime_error("missing row or final newline");
        }
        std::string_view row(line);
        const auto field = [&](double expected) {
            const auto part = row.substr(0, row.find(','));
            double number = 0.0;
            const auto end = std::from_chars(part.data(), part.data() + part.size(), number);
            if (end.ec != std::errc{} || end.ptr != part.data() + part.size() ||
                (std::isnan(expected) ? !std::isnan(number) || part != "nan"
                                      : number != expected || part != shortest(expected))) {
                throw std::runtime_error("expected " + shortest(expected) + " in row " + line);
            }
            row.remove_prefix(part.size() + (row.size() > part.size() ? 1 : 0));
        };
        field(sample.distance);
        if (solution) {
            field(sample.distance * solution->pixel_scale());
        }
        field(sample.point.x);
        field(sample.point.y);
        field(static_cast<double>(sample.count));
        for (const double value : sample.values) {
            field(value);
        }
        if (!row.empty() || line.ends_with(',')) {
            throw std::runtime_error("extra column in " + line);
        }
    }
    if (file.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("extra rows");
    }
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc != 4) {
        std::cerr << "Usage: check_cli_line_profile <input> <along.csv> <cross.csv>\n";
        return EXIT_FAILURE;
    }
    try {
        const auto image = starbench::load_image(argv[1]);
        const std::array<ProfilePoint, 3> path{{{-1.25, 1.5}, {4.5, 1.5}, {2.25, 4.2}}};
        check(image, argv[1], path, argv[2]);
        check(image, argv[1], starbench::cross_line(path, 5.75, 4.6), argv[3]);
    } catch (const std::exception& error) {
        std::cerr << "check_cli_line_profile: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
