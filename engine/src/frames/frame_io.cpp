// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/frame_io.h>

#include "io/format.h"

#include <algorithm>
#include <utility>

namespace starbench {

namespace {

const Image& pixels(const FrameImage& frame) {
    if (!frame.pixels || frame.pixels->empty()) {
        throw ProcessError("an open frame has no pixels");
    }
    return *frame.pixels;
}

LoadOptions options_for(const std::map<std::filesystem::path, RowOrder>& row_orders,
                        const std::filesystem::path& key) {
    LoadOptions options;
    if (const auto it = row_orders.find(key); it != row_orders.end()) {
        options.default_row_order = it->second;
    }
    return options;
}

class MemoryRows final : public detail::RowAccess {
  public:
    explicit MemoryRows(std::shared_ptr<const Image> image) : image_(std::move(image)) {}

    void read(std::size_t first, std::size_t count, std::span<float> out) const override {
        const auto width = image_->width();
        for (std::size_t c = 0; c < image_->channels(); ++c) {
            const auto part = image_->plane(c).subspan(first * width, count * width);
            std::copy(part.begin(), part.end(), out.subspan(c * part.size()).begin());
        }
    }

  private:
    std::shared_ptr<const Image> image_;
};

} // namespace

ImageRowReader::ImageRowReader(std::filesystem::path key, ImageFileInfo info,
                               std::unique_ptr<detail::RowAccess> access)
    : path_(std::move(key)), info_(std::move(info)), access_(std::move(access)) {}

void FrameIO::check_destination() const {
    if (!write_files && !receive) {
        throw ProcessError("choose a destination for the results");
    }
}

ImageFileInfo FrameIO::inspect(const std::filesystem::path& key) const {
    const auto it = images.find(key);
    if (it == images.end()) {
        ImageFileInfo info = inspect_image(key);
        if (const auto order = row_orders.find(key); !info.row_order && order != row_orders.end()) {
            info.row_order = order->second;
        }
        return info;
    }
    const auto& image = pixels(it->second);
    ImageFileInfo info{};
    info.width = image.width();
    info.height = image.height();
    info.channels = image.channels();
    info.metadata = it->second.metadata;
    info.row_order = RowOrder::top_down;
    return info;
}

Image FrameIO::load(const std::filesystem::path& key, const ExecutionContext& context) const {
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const auto it = images.find(key);
    if (it == images.end()) {
        return load_image(key, options_for(row_orders, key), context);
    }
    Image image = pixels(it->second);
    image.metadata() = it->second.metadata;
    return image;
}

const Image& FrameIO::read(const std::filesystem::path& key, Image& storage,
                           const ExecutionContext& context) const {
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    if (const auto it = images.find(key); it != images.end()) {
        return pixels(it->second);
    }
    storage = load_image(key, options_for(row_orders, key), context);
    return storage;
}

ImageRowReader FrameIO::rows(const std::filesystem::path& key) const {
    if (const auto it = images.find(key); it != images.end()) {
        return ImageRowReader(key, inspect(key), std::make_unique<MemoryRows>(it->second.pixels));
    }
    return ImageRowReader(key, options_for(row_orders, key));
}

} // namespace starbench
