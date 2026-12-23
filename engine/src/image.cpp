// SPDX-License-Identifier: GPL-3.0-or-later

#include "starbench/image.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>

namespace starbench {

namespace {

std::size_t checked_sample_count(std::size_t width, std::size_t height, std::size_t channels) {
    if (width == 0 || height == 0 || channels == 0) {
        throw std::invalid_argument("image width, height and channel count must be at least 1");
    }
    // Limit the buffer so that its size in bytes and every index fit into std::ptrdiff_t.
    constexpr auto max_samples =
        static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()) / sizeof(float);
    if (width > max_samples / height || width * height > max_samples / channels) {
        throw std::length_error("image dimensions are too large");
    }
    return width * height * channels;
}

} // namespace

bool DisplayFunctionChannel::identity() const noexcept { return *this == DisplayFunctionChannel{}; }

bool DisplayFunction::identity() const noexcept {
    return std::all_of(channels.begin(), channels.end(),
                       [](const DisplayFunctionChannel& channel) { return channel.identity(); });
}

bool DisplayFunction::valid() const noexcept {
    // Written so that NaN fails every comparison.
    return std::all_of(channels.begin(), channels.end(), [](const DisplayFunctionChannel& c) {
        return c.midtones >= 0.0 && c.midtones <= 1.0 && c.shadows >= 0.0 && c.highlights <= 1.0 &&
               c.shadows <= c.highlights && c.low <= 0.0 && std::isfinite(c.low) && c.high >= 1.0 &&
               std::isfinite(c.high);
    });
}

Image::Image(std::size_t width, std::size_t height, std::size_t channels)
    : width_(width), height_(height), channels_(channels),
      samples_(checked_sample_count(width, height, channels), 0.0F) {}

Image::Image(std::size_t width, std::size_t height, std::size_t channels, Uninitialized /*tag*/)
    : width_(width), height_(height), channels_(channels),
      samples_(checked_sample_count(width, height, channels)) {}

Image::Image(const Image& source, const ImageMetadata& metadata, Borrowed /*tag*/)
    : width_(source.width_), height_(source.height_), channels_(source.channels_),
      borrowed_(source.samples().data()), metadata_(metadata) {}

Image::Image(const Image& other)
    : width_(other.width_), height_(other.height_), channels_(other.channels_),
      samples_(other.samples().begin(), other.samples().end()), metadata_(other.metadata_) {}

Image Image::uninitialized(std::size_t width, std::size_t height, std::size_t channels) {
    return Image(width, height, channels, Uninitialized{});
}

Image& Image::operator=(const Image& other) {
    if (this != &other) {
        Image copy(other);
        *this = std::move(copy);
    }
    return *this;
}

Image::Image(Image&& other) noexcept
    : width_(std::exchange(other.width_, 0)), height_(std::exchange(other.height_, 0)),
      channels_(std::exchange(other.channels_, 0)), samples_(std::move(other.samples_)),
      borrowed_(std::exchange(other.borrowed_, nullptr)), metadata_(std::move(other.metadata_)) {
    other.samples_.clear();
    other.metadata_ = {};
}

Image& Image::operator=(Image&& other) noexcept {
    if (this != &other) {
        width_ = std::exchange(other.width_, 0);
        height_ = std::exchange(other.height_, 0);
        channels_ = std::exchange(other.channels_, 0);
        samples_ = std::move(other.samples_);
        borrowed_ = std::exchange(other.borrowed_, nullptr);
        metadata_ = std::move(other.metadata_);
        other.samples_.clear();
        other.metadata_ = {};
    }
    return *this;
}

std::span<float> Image::plane(std::size_t channel) {
    if (channel >= channels_) {
        throw std::out_of_range("image channel out of range");
    }
    return std::span<float>(samples_).subspan(channel * plane_size(), plane_size());
}

std::span<const float> Image::plane(std::size_t channel) const {
    if (channel >= channels_) {
        throw std::out_of_range("image channel out of range");
    }
    return samples().subspan(channel * plane_size(), plane_size());
}

std::size_t Image::index_of(std::size_t x, std::size_t y, std::size_t channel) const {
    if (x >= width_ || y >= height_ || channel >= channels_) {
        throw std::out_of_range("image sample coordinates out of range");
    }
    return (channel * height_ + y) * width_ + x;
}

float& Image::at(std::size_t x, std::size_t y, std::size_t channel) {
    return samples_[index_of(x, y, channel)];
}

float Image::at(std::size_t x, std::size_t y, std::size_t channel) const {
    return samples()[index_of(x, y, channel)];
}

} // namespace starbench
