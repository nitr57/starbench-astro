// SPDX-License-Identifier: GPL-3.0-or-later

// Which way up masters lie whose files do not say it.

#pragma once

#include <starbench/frame_io.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace starbench::detail {

/// The frames in which hot pixels are looked up: as the camera gave them, where hot pixels are
/// brighter than their neighbours and cold ones darker, or perhaps calibrated already, where they
/// can be either and can have more or less noise. The first is the more sensitive question.
enum class HotPixelsIn { raw_frames, calibrated_frames };

/// Whether the rows of the master dark lie as those of the frames (top_down) or turned round
/// (bottom_up), found from the hot pixels: they are at the same places of the sensor in both. The
/// frames are looked at one after the other until one tells, or all so far together. All images are
/// taken as loaded with their first row at the top. Nothing where the hot pixels do not tell:
/// frames of other sizes, fewer than 50 hot pixels of the dark whose mirrored place is not hot as
/// well, or frames that show them clearly in neither order. Units do not matter, so the dark may
/// hold its bias or not and may be in data numbers. A dark of one channel serves frames of several.
/// A defect map serves as a dark, with cold pixels too. The result is the same with any number of
/// threads. Throws ProcessCancelled.
[[nodiscard]] std::optional<RowOrder> row_order_by_hot_pixels(const Image& dark,
                                                              std::span<const Image> frames,
                                                              HotPixelsIn kind,
                                                              const ExecutionContext& context);

/// A master whose rows are to be settled.
struct MasterRows {
    std::optional<std::filesystem::path> path;
    /// How a warning names it if its hot pixels decide, such as "the master dark"; empty for a
    /// master that shows none.
    std::string hot_pixels_of;
};

/// Why the order settled in calibrated frames may be wrong.
enum class RowOrderDoubt {
    none,
    /// The master has enough hot pixels to tell, but they do not show. Calibrated frames are mostly
    /// written from the top, whatever the order of the raw ones was, so the order in which they are
    /// stored says little of the master.
    hidden,
    /// Only pixels repaired before show it: the order in which the master was used then.
    repaired,
};

/// What settle_row_orders found.
struct SettledRowOrders {
    RowOrder order = RowOrder::top_down;
    /// The master whose hot pixels decided it; empty where it is the order in which the frame is
    /// stored.
    std::string hot_pixels_of;
    /// Why the order may be wrong, in calibrated frames.
    RowOrderDoubt doubt = RowOrderDoubt::none;
    /// The files that do not record their order, in the order given.
    std::vector<std::filesystem::path> files;
};

/// Settles in which order the rows of the masters are read whose files do not record it (FITS files
/// without ROWORDER, as some programs write them), in io.row_orders; those with an entry there keep
/// it. A master the wrong way up subtracts its hot pixels and divides by its dust shadows at
/// mirrored places. The hot pixels of the first of these files that has any decide, looked up in
/// the first frames that can be read, five raw or twenty calibrated ones
/// (row_order_by_hot_pixels); the others follow it, as they are most likely of the same program.
/// Where none tells, the masters are taken to be stored as the first of the frames is: a program
/// that does not know the keyword combines the rows as they come. Files that cannot be read are
/// left to the code that loads them. Nothing where there is nothing to settle. Throws
/// ProcessCancelled.
[[nodiscard]] std::optional<SettledRowOrders>
settle_row_orders(FrameIO& io, std::span<const MasterRows> masters,
                  std::span<const std::filesystem::path> frames, HotPixelsIn kind,
                  const ExecutionContext& context);

/// The same for one frame in memory, which does not tell how its file was stored: where the hot
/// pixels do not decide, the masters are read from the top.
[[nodiscard]] std::optional<SettledRowOrders>
settle_row_orders(FrameIO& io, std::span<const MasterRows> masters, const Image& frame,
                  HotPixelsIn kind, const ExecutionContext& context);

/// A warning for each file that is read from the bottom up or whose order is doubtful. frames names
/// the frames, as in "the lights".
[[nodiscard]] std::vector<std::string> row_order_warnings(const SettledRowOrders& settled,
                                                          const std::string& frames);

/// For HISTORY: ", rows read from the bottom up" if io.row_orders says so of the file, else empty.
[[nodiscard]] std::string row_order_note(const FrameIO& io, const std::filesystem::path& path);

} // namespace starbench::detail
