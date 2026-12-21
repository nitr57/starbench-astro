// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/calibration.h>

namespace starbench::detail {

/// Check the correction recorded by a master, if any. Older masters use the size convention.
void check_master_overscan(const Image& image, const std::optional<Overscan>& requested);
void record_master_overscan(ImageMetadata& metadata, const Overscan& overscan);
Image correct_master_frame(Image image, const Overscan& overscan,
                           const std::filesystem::path& path);

} // namespace starbench::detail
