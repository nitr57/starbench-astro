// SPDX-License-Identifier: GPL-3.0-or-later

#include "starbench/image_preview.h"

#include "io/format.h"
#include "io/tiff_format.h"

#include <starbench/colour_filter_array.h>
#include <starbench/process.h>

#include <algorithm>
#include <exception>
#include <span>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#if !defined(STARBENCH_WITH_TIFF)
#error "The build must define STARBENCH_WITH_TIFF to 0 or 1."
#endif

namespace starbench {

namespace {

std::size_t bytes_per_sample(SampleFormat format) noexcept {
    switch (format) {
    case SampleFormat::uint8:
    case SampleFormat::int8:
        return 1;
    case SampleFormat::uint16:
    case SampleFormat::int16:
        return 2;
    case SampleFormat::uint32:
    case SampleFormat::int32:
    case SampleFormat::float32:
        return 4;
    case SampleFormat::uint64:
    case SampleFormat::int64:
    case SampleFormat::float64:
        break;
    }
    return 8;
}

/// The places taken along a side of `size` pixels: count and the first place, every step apart.
struct Places {
    std::size_t count = 1;
    std::size_t first = 0;
};

Places places_along(std::size_t size, std::size_t step, bool mosaic) {
    Places places;
    // A cell of a mosaic needs the pixel after its first; any other place is the middle of its
    // block.
    places.first = mosaic ? 0 : (step - 1) / 2;
    const std::size_t last = mosaic ? size - 2 : size - 1;
    places.count = last >= places.first ? (last - places.first) / step + 1 : 1;
    return places;
}

std::size_t place(const Places& places, std::size_t index, std::size_t step, std::size_t size,
                  bool mosaic) {
    const std::size_t last = mosaic ? size - 2 : size - 1;
    return std::min(places.first + index * step, last);
}

} // namespace

ImagePreviewReader::ImagePreviewReader(const std::filesystem::path& path,
                                       const PreviewOptions& options)
    : path_(path) {
    if (options.longest_side == 0) {
        throw std::invalid_argument("ImagePreviewReader: longest_side must be at least 1");
    }
    rows_ = std::make_unique<ImageRowReader>(path);
    const ImageFileInfo& file = rows_->info();
    std::error_code error;
    file_size_ = std::filesystem::file_size(path, error);
    if (error) {
        file_size_ = 0;
    }
#if STARBENCH_WITH_TIFF
    if (file.format == FileFormat::tiff) {
        try {
            tiff_rows_ = detail::open_tiff_rows(path);
        } catch (const std::exception& problem) {
            throw ImageIoError(path, problem.what());
        }
    }
#endif
    if (file.channels == 1 && file.width >= 2 && file.height >= 2) {
        const CfaReading cfa = read_cfa_pattern(file.metadata, file.channels, file.height, &file);
        mosaic_ = cfa.pattern.has_value() || cfa.unrecognised;
    }
    const std::size_t longest = std::max<std::size_t>({file.width, file.height, 1});
    step_ = std::max<std::size_t>(1, (longest + options.longest_side - 1) / options.longest_side);
    if (mosaic_) {
        step_ = std::max<std::size_t>(2, step_ + step_ % 2);
    }
    if (file.width > 0 && file.height > 0) {
        width_ = places_along(file.width, step_, mosaic_).count;
        height_ = places_along(file.height, step_, mosaic_).count;
    }
}

ImagePreviewReader::ImagePreviewReader(ImagePreviewReader&& other) noexcept = default;
ImagePreviewReader& ImagePreviewReader::operator=(ImagePreviewReader&& other) noexcept = default;
ImagePreviewReader::~ImagePreviewReader() = default;

const ImageFileInfo& ImagePreviewReader::info() const noexcept { return rows_->info(); }

bool ImagePreviewReader::direct() const noexcept {
    return info().format == FileFormat::tiff ? tiff_rows_ != nullptr : rows_->direct();
}

std::uint64_t ImagePreviewReader::bytes_to_read() const noexcept {
    if (!direct()) {
        return file_size_;
    }
    const ImageFileInfo& file = info();
    return std::uint64_t{height_} * (mosaic_ ? 2U : 1U) * file.channels * file.width *
           bytes_per_sample(file.sample_format);
}

std::uint64_t ImagePreviewReader::memory() const noexcept {
    const ImageFileInfo& file = info();
    const std::uint64_t copy = std::uint64_t{width_} * height_ * file.channels * sizeof(float);
    if (!direct()) {
        return std::uint64_t{file.width} * file.height * file.channels * sizeof(float) +
               file.raw_bytes + copy;
    }
    return std::uint64_t{file.width} * file.channels * (mosaic_ ? 2U : 1U) * sizeof(float) + copy;
}

Image ImagePreviewReader::read(const std::atomic<bool>* stop) const {
    const ImageFileInfo& file = info();
    Image copy = Image::uninitialized(width_, height_, file.channels);
    copy.metadata() = file.metadata;
    if (file.width == 0 || file.height == 0 || file.channels == 0) {
        return copy;
    }
    const Places across = places_along(file.width, step_, mosaic_);
    const Places down = places_along(file.height, step_, mosaic_);
    const std::size_t rows = mosaic_ ? 2 : 1;
    const std::size_t width = file.width;
    // Takes the pixels of one output row from `rows` rows of the image, channel after channel.
    const auto take = [&](std::size_t j, const float* source, std::size_t source_rows,
                          std::size_t first_row) {
        for (std::size_t channel = 0; channel < file.channels; ++channel) {
            const float* plane = source + channel * source_rows * width;
            float* target = copy.plane(channel).data() + j * width_;
            for (std::size_t i = 0; i < width_; ++i) {
                const std::size_t x = place(across, i, step_, file.width, mosaic_);
                if (!mosaic_) {
                    target[i] = plane[first_row * width + x];
                    continue;
                }
                const float* top = plane + first_row * width + x;
                const float* bottom = top + width;
                target[i] = static_cast<float>(
                    (static_cast<double>(top[0]) + top[1] + bottom[0] + bottom[1]) / 4.0);
            }
        }
    };
    if (!direct()) {
        ExecutionContext context;
        context.cancel = stop;
        Image whole = load_image(path_, {}, context);
        if (whole.width() != file.width || whole.height() != file.height ||
            whole.channels() != file.channels) {
            throw ImageIoError(path_, "the file no longer holds the image it held when it was "
                                      "opened");
        }
        for (std::size_t j = 0; j < height_; ++j) {
            take(j, whole.samples().data(), file.height,
                 place(down, j, step_, file.height, mosaic_));
        }
        return copy;
    }
    std::vector<float> buffer(file.channels * rows * width);
    for (std::size_t j = 0; j < height_; ++j) {
        if (stop != nullptr && stop->load()) {
            throw ProcessCancelled();
        }
        const std::size_t y = place(down, j, step_, file.height, mosaic_);
        if (tiff_rows_ != nullptr) {
            try {
                tiff_rows_->read(y, rows, buffer);
            } catch (const std::exception& problem) {
                throw ImageIoError(path_, problem.what());
            }
        } else {
            rows_->read_rows(y, rows, buffer);
        }
        take(j, buffer.data(), rows, 0);
    }
    return copy;
}

} // namespace starbench
