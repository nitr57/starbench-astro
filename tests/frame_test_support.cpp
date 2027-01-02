// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_test_support.h"

#include "multiscale_reference.h"

#include <starbench/image_io.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace starbench::test {

std::vector<double> SyntheticSensor::bias(std::size_t channel) const {
    std::vector<double> plane(width * height);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            plane[y * width + x] = 0.02 + 0.001 * static_cast<double>((x * 7 + channel) % 5) +
                                   0.0002 * static_cast<double>(y % 3);
        }
    }
    return plane;
}

std::vector<std::size_t> SyntheticSensor::hot_pixels() const {
    std::vector<std::size_t> pixels;
    for (std::size_t k = 0; k < 12; ++k) {
        const std::size_t x = (k * 37 + 5) % width;
        const std::size_t y = (k * 23 + 3) % height;
        pixels.push_back(y * width + x);
    }
    return pixels;
}

std::vector<double> SyntheticSensor::dark_current(std::size_t /*channel*/) const {
    std::vector<double> plane(width * height, 1e-4);
    for (const std::size_t pixel : hot_pixels()) {
        plane[pixel] = 0.004;
    }
    return plane;
}

std::vector<double> SyntheticSensor::flat(std::size_t channel) const {
    std::vector<double> plane(width * height);
    const double cx = (static_cast<double>(width) - 1.0) / 2.0;
    const double cy = (static_cast<double>(height) - 1.0) / 2.0;
    const double corner = cx * cx + cy * cy;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double dx = static_cast<double>(x) - cx;
            const double dy = static_cast<double>(y) - cy;
            const double vignetting = 1.0 - 0.3 * (dx * dx + dy * dy) / corner;
            const double sensitivity =
                1.0 + 0.01 * std::sin(static_cast<double>(x * 13 + y * 29 + channel * 3));
            plane[y * width + x] = vignetting * sensitivity;
        }
    }
    return plane;
}

double channel_light(double light, std::size_t channel) {
    return light * (1.0 + 0.25 * static_cast<double>(channel));
}

Image synthetic_frame(const SyntheticSensor& sensor, double exposure, double light, unsigned seed) {
    Image image(sensor.width, sensor.height, sensor.channels);
    const std::size_t size = sensor.width * sensor.height;
    const std::vector<double> zero(size, 0.0);
    for (std::size_t c = 0; c < sensor.channels; ++c) {
        const std::vector<double> bias = sensor.bias(c);
        const std::vector<double> dark = sensor.dark_current(c);
        const std::vector<double> flat = sensor.flat(c);
        const std::vector<float> unit =
            with_noise(zero, 1.0, seed * 31U + static_cast<unsigned>(c));
        const auto plane = image.plane(c);
        for (std::size_t i = 0; i < size; ++i) {
            const double signal = dark[i] * exposure + channel_light(light, c) * flat[i];
            const double sigma = std::sqrt(sensor.read_noise * sensor.read_noise +
                                           sensor.shot_noise * std::max(signal, 0.0));
            plane[i] = static_cast<float>(bias[i] + signal + sigma * unit[i]);
        }
    }
    set_keyword(image, "EXPTIME", exposure);
    return image;
}

Image image_of(const SyntheticSensor& sensor, const std::vector<std::vector<double>>& planes) {
    Image image(sensor.width, sensor.height, planes.size());
    for (std::size_t c = 0; c < planes.size(); ++c) {
        std::transform(planes[c].begin(), planes[c].end(), image.plane(c).begin(),
                       [](double value) { return static_cast<float>(value); });
    }
    return image;
}

std::filesystem::path save_frame(const Image& image, const std::filesystem::path& path) {
    save_image(image, path);
    return path;
}

void write_xisf_with_cfa(const Image& frame, const std::string& pattern,
                         const std::filesystem::path& path) {
    std::string data(frame.plane(0).size() * sizeof(float), '\0');
    std::memcpy(data.data(), frame.plane(0).data(), data.size());
    const std::string xml =
        R"(<?xml version="1.0" encoding="UTF-8"?><xisf version="1.0"><Image geometry=")" +
        std::to_string(frame.width()) + ":" + std::to_string(frame.height()) +
        R"(:1" sampleFormat="Float32" bounds="0:1" colorSpace="Gray" location="attachment:4096:)" +
        std::to_string(data.size()) + R"("><ColorFilterArray pattern=")" + pattern +
        R"(" width="2" height="2"/></Image></xisf>)";
    std::string file = "XISF0100";
    const std::uint32_t length = 4096 - 16;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        file += static_cast<char>((length >> shift) & 0xFFU);
    }
    file.append(4, '\0');
    file += xml;
    file.append(4096 - file.size(), '\0');
    file += data;
    std::ofstream stream(path, std::ios::binary);
    if (!(stream << file).flush()) {
        throw std::runtime_error("cannot write " + path.string());
    }
}

void set_keyword(Image& image, const std::string& name, double value) {
    auto& keywords = image.metadata().keywords;
    std::erase_if(keywords, [&](const HeaderKeyword& keyword) { return keyword.name == name; });
    keywords.push_back({name, value, ""});
}

double median_of(std::vector<double> values) {
    std::erase_if(values, [](double value) { return !std::isfinite(value); });
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    if (n == 0) {
        return std::nan("");
    }
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

double rms_difference(const std::vector<double>& a, const std::vector<double>& b) {
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        const double d = a[i] - b[i];
        if (std::isfinite(d)) {
            sum += d * d;
            ++count;
        }
    }
    return count == 0 ? std::nan("") : std::sqrt(sum / static_cast<double>(count));
}

std::vector<double> plane_of(const Image& image, std::size_t channel) {
    const auto plane = image.plane(channel);
    return {plane.begin(), plane.end()};
}

} // namespace starbench::test
