// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/image_io.h>

#include <functional>
#include <map>
#include <memory>

namespace starbench {

/// A composed render with the header of its document at the same instant.
struct FrameImage {
    std::shared_ptr<const Image> pixels;
    ImageMetadata metadata;
};

/// Per-run frame sources and destinations. Files keep their absolute paths. Give each
/// snapshot a distinct relative key with a useful filename. Only exact keys match.
/// Populate before starting work. No global registry or GUI objects cross threads.
struct FrameIO {
    std::map<std::filesystem::path, FrameImage> images;

    /// The order in which the rows of a FITS file without ROWORDER are read; top-down where it has
    /// no entry. Files that record their order, and other formats, are read as they say.
    std::map<std::filesystem::path, RowOrder> row_orders;

    /// Batch results can go to disk, the receiver or both. The receiver takes ownership
    /// of floating point pixels. It can run concurrently for different input indices.
    /// The name suggests a result name, never a promise that a file exists.
    bool write_files = true;
    std::function<void(std::size_t, const std::filesystem::path&, Image)> receive;

    void check_destination() const;
    [[nodiscard]] ImageFileInfo inspect(const std::filesystem::path& key) const;
    /// Independent, editable image including its document header.
    [[nodiscard]] Image load(const std::filesystem::path& key,
                             const ExecutionContext& context = {}) const;
    /// Borrow a render without copying pixels. File inputs are owned by storage.
    /// Use inspect for the document header of a snapshot.
    [[nodiscard]] const Image& read(const std::filesystem::path& key, Image& storage,
                                    const ExecutionContext& context = {}) const;
    /// Direct access to rows, including for large stacks of open images.
    [[nodiscard]] ImageRowReader rows(const std::filesystem::path& key) const;
};

} // namespace starbench
