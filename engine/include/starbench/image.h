// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

/// Typed value of a header keyword: none (undefined or commentary), logical, integer, real or
/// string.
using HeaderValue = std::variant<std::monostate, bool, std::int64_t, double, std::string>;

/// One header keyword as stored with an image.
///
/// Commentary keywords (COMMENT, HISTORY and the blank name) have no value; their text is held in
/// `comment`.
struct HeaderKeyword {
    std::string name;
    HeaderValue value;
    std::string comment;

    friend bool operator==(const HeaderKeyword&, const HeaderKeyword&) = default;
};

/// The parameters of a display function for one component (see DisplayFunction), with the
/// specification's attribute names.
struct DisplayFunctionChannel {
    /// m: midtones balance, 0 to 1; 0.5 is linear, lower values brighten the midtones.
    double midtones = 0.5;
    /// s: shadows clipping point, 0 to 1; values at or below it give x = 0 (see DisplayFunction).
    double shadows = 0.0;
    /// h: highlights clipping point, s to 1; values at or above it give x = 1.
    double highlights = 1.0;
    /// l: shadows dynamic range expansion, at most 0; below 0, x = 0 is shown as a grey.
    double low = 0.0;
    /// r: highlights dynamic range expansion, at least 1; above 1, x = 1 is shown below white.
    double high = 1.0;

    /// Whether every parameter has its identity value (m 0.5, s 0, h 1, l 0, r 1).
    [[nodiscard]] bool identity() const noexcept;

    friend bool operator==(const DisplayFunctionChannel&, const DisplayFunctionChannel&) = default;
};

/// How an image is meant to be shown on the screen, as an XISF file stores it with an image (the
/// DisplayFunction core element of the XISF Version 1.0 Specification, revision 2, sections
/// 8.5.6 and 11.9). It is display metadata: it never changes the samples. A sample v of a
/// component, in 0..1, is shown as
///
///     x = s if s = h; otherwise 0 for v < s, 1 for v > h, (v - s) / (h - s) between
///         (the clipping function),
///     y = 0, 1/2, 1 for x = 0, m, 1; otherwise ((m - 1) x) / ((2m - 1) x - m)
///         (the midtones transfer function),
///     shown value = (y - l) / (r - l) (the expansion function),
///
/// in this order. For 0 < m < 1 the formula of y gives those three points by itself, and the
/// midtones transfer is the one of DisplayTransfer (starbench/display.h), whose black point,
/// midtone, white point, low and high are s, m, h, l and r of a component. Since l <= 0 and
/// r >= 1, the expansion maps 0..1 into 0..1: it lowers the contrast. A file without the element
/// means the identity; all five attributes are mandatory, so there are no defaults to fill in.
struct DisplayFunction {
    /// The components in the specification's order: red (or the grey of a grey image, for which
    /// green and blue do not apply), green, blue, and the lightness (CIE L*), which applies to a
    /// display of the lightness of a colour image.
    std::array<DisplayFunctionChannel, 4> channels{};
    /// The optional name attribute, any Unicode text (UTF-8); empty when there is none.
    std::string name;

    /// Whether every component is the identity (the name does not count).
    [[nodiscard]] bool identity() const noexcept;

    /// Whether every parameter lies in its range: m, s and h in 0..1 with s not above h, l at
    /// most 0 and r at least 1, all finite. Readers leave out a function that is not valid,
    /// and writers refuse it.
    [[nodiscard]] bool valid() const noexcept;

    friend bool operator==(const DisplayFunction&, const DisplayFunction&) = default;
};

/// Metadata carried with an image.
struct ImageMetadata {
    /// Header keywords in file order. Keywords that only describe how the samples are stored (such
    /// as BITPIX, NAXISn, BZERO or BSCALE in FITS) are not kept here; writers regenerate them.
    std::vector<HeaderKeyword> keywords;

    /// Embedded ICC colour profile as opaque bytes; empty when the image has none.
    std::vector<std::byte> icc_profile;

    /// The display function stored with the image (XISF only; FITS and TIFF have no place for
    /// it). Read as the file has it and written as it is given, the identity too; nothing when
    /// the file has none.
    std::optional<DisplayFunction> display_function;

    friend bool operator==(const ImageMetadata&, const ImageMetadata&) = default;
};

namespace detail {

/// Allocator that leaves trivially constructible elements uninitialised when a container creates
/// them without a value. It lets an image be created without first writing zeros to memory that
/// the caller is about to overwrite (see Image::uninitialized).
template <typename T> class DefaultInitAllocator {
  public:
    using value_type = T;

    DefaultInitAllocator() noexcept = default;
    template <typename U> DefaultInitAllocator(const DefaultInitAllocator<U>& /*other*/) noexcept {}

    [[nodiscard]] T* allocate(std::size_t count) { return std::allocator<T>().allocate(count); }
    void deallocate(T* pointer, std::size_t count) noexcept {
        std::allocator<T>().deallocate(pointer, count);
    }

    template <typename U> void construct(U* pointer) { ::new (static_cast<void*>(pointer)) U; }
    template <typename U, typename... Arguments>
    void construct(U* pointer, Arguments&&... arguments) {
        ::new (static_cast<void*>(pointer)) U(std::forward<Arguments>(arguments)...);
    }

    friend bool operator==(const DefaultInitAllocator& /*a*/,
                           const DefaultInitAllocator& /*b*/) noexcept {
        return true;
    }
};

class ImageWithMetadata;

} // namespace detail

/// An image held in memory.
///
/// Samples are 32-bit floating point and stored planar: one contiguous plane per channel, the
/// planes consecutive in a single buffer. Within a plane, rows are stored top row first and each
/// row from left to right. The nominal sample range is 0 to 1; values outside it and NaN are
/// allowed and are never clamped by this class.
class Image {
  public:
    /// Creates an empty image (no samples, all dimensions zero).
    Image() = default;

    /// Creates an image with all samples set to zero.
    ///
    /// Throws std::invalid_argument if a dimension is zero and std::length_error if the number of
    /// samples cannot be represented.
    Image(std::size_t width, std::size_t height, std::size_t channels);

    /// Creates an image whose samples have indeterminate values. The caller must write every
    /// sample before reading any. For code that fills the whole image anyway, this saves writing
    /// zeros first, and lets the threads that fill the image touch its memory first.
    ///
    /// Throws like the constructor above.
    [[nodiscard]] static Image uninitialized(std::size_t width, std::size_t height,
                                             std::size_t channels);

    /// A copy holds its own samples.
    Image(const Image& other);
    Image& operator=(const Image& other);
    Image(Image&& other) noexcept;
    Image& operator=(Image&& other) noexcept;
    ~Image() = default;

    [[nodiscard]] std::size_t width() const noexcept { return width_; }
    [[nodiscard]] std::size_t height() const noexcept { return height_; }
    [[nodiscard]] std::size_t channels() const noexcept { return channels_; }

    /// Number of samples in one plane (width × height).
    [[nodiscard]] std::size_t plane_size() const noexcept { return width_ * height_; }

    /// Number of samples in all planes.
    [[nodiscard]] std::size_t sample_count() const noexcept { return plane_size() * channels_; }

    [[nodiscard]] bool empty() const noexcept { return sample_count() == 0; }

    /// Samples of one channel. Throws std::out_of_range for an invalid channel.
    [[nodiscard]] std::span<float> plane(std::size_t channel);
    [[nodiscard]] std::span<const float> plane(std::size_t channel) const;

    /// All samples, plane after plane.
    [[nodiscard]] std::span<float> samples() noexcept { return samples_; }
    [[nodiscard]] std::span<const float> samples() const noexcept {
        return {borrowed_ != nullptr ? borrowed_ : samples_.data(), sample_count()};
    }

    /// One sample; x counts from the left, y from the top. Throws std::out_of_range if a coordinate
    /// is outside the image.
    [[nodiscard]] float& at(std::size_t x, std::size_t y, std::size_t channel = 0);
    [[nodiscard]] float at(std::size_t x, std::size_t y, std::size_t channel = 0) const;

    [[nodiscard]] ImageMetadata& metadata() noexcept { return metadata_; }
    [[nodiscard]] const ImageMetadata& metadata() const noexcept { return metadata_; }

  private:
    // Makes images that read the samples of another one, and gives them out as const only.
    friend class detail::ImageWithMetadata;

    struct Uninitialized {};
    struct Borrowed {};
    Image(std::size_t width, std::size_t height, std::size_t channels, Uninitialized tag);
    Image(const Image& source, const ImageMetadata& metadata, Borrowed tag);

    [[nodiscard]] std::size_t index_of(std::size_t x, std::size_t y, std::size_t channel) const;

    std::size_t width_ = 0;
    std::size_t height_ = 0;
    std::size_t channels_ = 0;
    std::vector<float, detail::DefaultInitAllocator<float>> samples_;
    /// The samples of another image that this one reads instead of its own, which are none then;
    /// null for every image but that of a detail::ImageWithMetadata.
    const float* borrowed_ = nullptr;
    ImageMetadata metadata_;
};

} // namespace starbench
