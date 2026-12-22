// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/image.h>

namespace starbench::detail {

/// The samples of an image with other metadata, without a copy of the samples: what a process
/// reads where a document keeps the samples and the header apart. It reads the samples of the
/// source, which must outlive it and must not change while it exists. A copy of image() is an
/// ordinary image with samples of its own.
class ImageWithMetadata {
  public:
    ImageWithMetadata(const Image& source, const ImageMetadata& metadata)
        : image_(source, metadata, Image::Borrowed{}) {}

    ImageWithMetadata(const ImageWithMetadata&) = delete;
    ImageWithMetadata& operator=(const ImageWithMetadata&) = delete;
    ImageWithMetadata(ImageWithMetadata&&) = delete;
    ImageWithMetadata& operator=(ImageWithMetadata&&) = delete;
    ~ImageWithMetadata() = default;

    [[nodiscard]] const Image& image() const noexcept { return image_; }

  private:
    const Image image_;
};

} // namespace starbench::detail
