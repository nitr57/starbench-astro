// SPDX-License-Identifier: GPL-3.0-or-later

// Display conversion (starbench/display.h).
//
// The transfer is the engine's own midtone transfer (processes/midtone_transfer.h), so that a
// display stretch and the stretch processes give the same values. The suggested transfer follows
// the rule of auto_stretch (processes/auto_stretch.cpp, where the rule is derived); both are kept
// in step by a test that compares a display with suggested transfers to the result of
// auto_stretch.

#include "starbench/display.h"

#include "starbench/data_numbers.h"

#include "process/parallel.h"
#include "processes/midtone_transfer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace starbench {

bool DisplayTransfer::valid() const noexcept {
    return std::isfinite(black) && std::isfinite(white) && std::isfinite(midtone) &&
           black < white && midtone > 0.0 && midtone < 1.0 && std::isfinite(low) && low <= 0.0 &&
           std::isfinite(high) && high >= 1.0;
}

namespace {

// --- Suggested transfer -----------------------------------------------------------------------

constexpr DisplayTransfer identity{};

/// The black point of one channel: shadow_clipping noise widths below the median, not below 0;
/// 0 if the MAD gives no noise width.
double black_point(const ChannelStatistics& statistics, double shadow_clipping) {
    if (!(statistics.mad > 0.0)) {
        return 0.0;
    }
    return std::max(0.0, statistics.median -
                             shadow_clipping * mad_to_standard_deviation * statistics.mad);
}

/// The transfer that brings median to target with the given black point, or the identity for a
/// median that cannot or need not be brought there; white is 1, or data_number_full_scale for an
/// image in data numbers.
DisplayTransfer transfer_for(double median, double black, double target, double white) {
    if (!(median > 0.0 && median < white) || median >= target * white || black >= median) {
        return identity;
    }
    const double x = (median - black) / (white - black);
    return DisplayTransfer{
        .black = black, .midtone = detail::midtone_for(x, target), .white = white};
}

/// The white of the display stretch: data_number_full_scale where every measured channel has its
/// median at or above 1 and below it (an image kept in data numbers, see
/// starbench/data_numbers.h), shown as Auto Stretch shows it once scaled to 0 to 1; otherwise 1.
double white_of(std::span<const ChannelStatistics> statistics) {
    bool any = false;
    for (const ChannelStatistics& channel : statistics) {
        if (channel.finite_count == 0) {
            continue;
        }
        if (!(channel.median >= 1.0 && channel.median < data_number_full_scale)) {
            return 1.0;
        }
        any = true;
    }
    return any ? data_number_full_scale : 1.0;
}

/// The number of channels a display shows of so many.
constexpr std::size_t shown_channels_of(std::size_t channels) noexcept {
    return channels >= 3 ? 3 : 1;
}

} // namespace

std::vector<DisplayTransfer>
suggest_display_transfers(std::span<const ChannelStatistics> statistics,
                          const DisplayStretchSettings& settings) {
    if (!(settings.background_target > 0.0 && settings.background_target < 1.0)) {
        throw std::invalid_argument("suggest_display_transfers: the background target must lie "
                                    "between 0 and 1");
    }
    if (!(settings.shadow_clipping >= 0.0 && std::isfinite(settings.shadow_clipping))) {
        throw std::invalid_argument("suggest_display_transfers: the shadow clipping must be a "
                                    "finite number of at least 0");
    }
    const double target = settings.background_target;
    std::vector<DisplayTransfer> transfers(statistics.size(), identity);
    // Only the channels shown are measured: a further one, such as an alpha channel, says nothing
    // about the background.
    const std::span<const ChannelStatistics> shown =
        statistics.first(std::min(statistics.size(), shown_channels_of(statistics.size())));
    const double white = white_of(shown);
    if (settings.link_channels) {
        // As in auto_stretch: the lowest black point, and the mean of the medians to the target.
        double black = white;
        double median_sum = 0.0;
        std::size_t measured = 0;
        for (const ChannelStatistics& channel : shown) {
            if (channel.finite_count == 0) {
                continue;
            }
            if (channel.median >= white) {
                // auto_stretch refuses an image that is not scaled to 0..1.
                return transfers;
            }
            black = std::min(black, black_point(channel, settings.shadow_clipping));
            median_sum += channel.median;
            ++measured;
        }
        if (measured == 0) {
            return transfers;
        }
        const double median = median_sum / static_cast<double>(measured);
        const DisplayTransfer shared = transfer_for(median, black, target, white);
        for (std::size_t c = 0; c < statistics.size(); ++c) {
            if (statistics[c].finite_count != 0) {
                transfers[c] = shared;
            }
        }
        return transfers;
    }
    for (std::size_t c = 0; c < shown.size(); ++c) {
        const ChannelStatistics& channel = shown[c];
        if (channel.finite_count != 0) {
            transfers[c] = transfer_for(
                channel.median, black_point(channel, settings.shadow_clipping), target, white);
        }
    }
    return transfers;
}

std::size_t display_channel_count(const Image& image) noexcept {
    return shown_channels_of(image.channels());
}

// --- Stored display functions -----------------------------------------------------------------

std::vector<DisplayTransfer> display_transfers_of(const DisplayFunction& function,
                                                  std::size_t shown_channels) {
    if (shown_channels != 1 && shown_channels != 3) {
        return {};
    }
    std::vector<DisplayTransfer> transfers;
    for (std::size_t c = 0; c < shown_channels; ++c) {
        const DisplayFunctionChannel& stored = function.channels[c];
        const DisplayTransfer transfer{.black = stored.shadows,
                                       .midtone = stored.midtones,
                                       .white = stored.highlights,
                                       .low = stored.low,
                                       .high = stored.high};
        if (!transfer.valid()) {
            return {};
        }
        transfers.push_back(transfer);
    }
    return transfers;
}

DisplayFunction display_function_of(std::span<const DisplayTransfer> transfers) {
    if (transfers.size() != 1 && transfers.size() != 3) {
        throw std::invalid_argument("display_function_of: one or three transfers are needed");
    }
    DisplayFunction function;
    for (std::size_t c = 0; c < 3; ++c) {
        const DisplayTransfer& transfer = transfers[transfers.size() == 1 ? 0 : c];
        if (!transfer.valid() || transfer.black < 0.0 || transfer.white > 1.0) {
            throw std::invalid_argument("display_function_of: a transfer is not valid or lies "
                                        "outside 0..1");
        }
        function.channels[c] = DisplayFunctionChannel{.midtones = transfer.midtone,
                                                      .shadows = transfer.black,
                                                      .highlights = transfer.white,
                                                      .low = transfer.low,
                                                      .high = transfer.high};
    }
    return function;
}

namespace {

// --- Conversion -------------------------------------------------------------------------------

/// Output rows per block of the parallel loop.
constexpr std::size_t rows_per_block = 8;

/// The span of image pixels [begin, end) along one axis that an output pixel shows, clipped to
/// the image; empty if it lies outside.
struct Span {
    std::size_t begin = 0;
    std::size_t end = 0;
};

/// floor(value) clipped to -1 .. limit + 1, so that it fits an integer whatever the view.
std::int64_t clipped_floor(double value, std::size_t limit) {
    const double floored = std::floor(value);
    const auto high = static_cast<double>(limit) + 1.0;
    if (!(floored > -1.0)) {
        return -1;
    }
    if (floored > high) {
        return static_cast<std::int64_t>(limit) + 1;
    }
    return static_cast<std::int64_t>(floored);
}

Span clip(std::int64_t begin, std::int64_t end, std::size_t limit) {
    const auto size = static_cast<std::int64_t>(limit);
    begin = std::clamp<std::int64_t>(begin, 0, size);
    end = std::clamp<std::int64_t>(end, 0, size);
    if (begin >= end) {
        return {};
    }
    return {static_cast<std::size_t>(begin), static_cast<std::size_t>(end)};
}

/// The image pixels of every output pixel along one axis.
std::vector<Span> spans(std::size_t count, double origin, double scale, std::size_t limit) {
    std::vector<Span> result(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto position = static_cast<double>(i);
        if (scale >= 1.0) {
            const std::int64_t pixel = clipped_floor(origin + (position + 0.5) / scale, limit);
            result[i] = clip(pixel, pixel + 1, limit);
        } else {
            result[i] = clip(clipped_floor(origin + position / scale, limit),
                             clipped_floor(origin + (position + 1.0) / scale, limit), limit);
        }
    }
    return result;
}

/// A channel's transfer: the engine's midtone transfer, with a range expansion if it has one,
/// or clipping to 0..1.
class ChannelTransfer {
  public:
    explicit ChannelTransfer(const std::optional<DisplayTransfer>& transfer) {
        if (transfer && *transfer != identity) {
            transfer_.emplace(transfer->black, transfer->midtone, transfer->white);
            expanded_ = transfer->low != 0.0 || transfer->high != 1.0;
            low_ = transfer->low;
            range_ = transfer->high - transfer->low;
        }
    }

    /// The value in 0..1, or NaN.
    [[nodiscard]] float operator()(float sample) const {
        if (transfer_) {
            if (expanded_) {
                // With low <= 0 and high >= 1 the result stays in 0..1; NaN stays NaN.
                return static_cast<float>((transfer_->unrounded(sample) - low_) / range_);
            }
            // Without an expansion exactly the midtone transfer, as the processes compute it.
            return (*transfer_)(sample);
        }
        // The identity transfer of the engine gives exactly this: NaN fails both comparisons.
        if (sample <= 0.0F) {
            return 0.0F;
        }
        if (sample >= 1.0F) {
            return 1.0F;
        }
        return sample;
    }

  private:
    std::optional<detail::MidtoneTransfer> transfer_;
    bool expanded_ = false;
    double low_ = 0.0;
    double range_ = 1.0;
};

/// The 8-bit value of a value in 0..1.
std::uint32_t to_8_bits(double value) { return static_cast<std::uint32_t>(value * 255.0 + 0.5); }

} // namespace

void render_display(const Image& image, const DisplayView& view,
                    std::span<const DisplayTransfer> transfers, const DisplayBuffer& buffer,
                    std::uint32_t outside_colour, const ExecutionContext& context) {
    if (buffer.stride < buffer.width) {
        throw std::invalid_argument("render_display: the stride is smaller than the width");
    }
    if (buffer.height > 0 && buffer.width > 0 &&
        (buffer.height - 1 >
             (std::numeric_limits<std::size_t>::max() - buffer.width) / buffer.stride ||
         buffer.pixels.size() < (buffer.height - 1) * buffer.stride + buffer.width)) {
        throw std::invalid_argument("render_display: the buffer is too small for its size");
    }
    if (!(view.scale > 0.0 && std::isfinite(view.scale)) || !std::isfinite(view.left) ||
        !std::isfinite(view.top)) {
        throw std::invalid_argument("render_display: the scale must be above 0, and the view "
                                    "finite");
    }
    const std::size_t shown = display_channel_count(image);
    if (!transfers.empty() && transfers.size() != shown) {
        throw std::invalid_argument("render_display: give no transfer or one per shown channel");
    }
    if (!std::all_of(transfers.begin(), transfers.end(),
                     [](const DisplayTransfer& transfer) { return transfer.valid(); })) {
        throw std::invalid_argument("render_display: a transfer is not valid");
    }
    if (buffer.width == 0 || buffer.height == 0) {
        return;
    }
    if (image.empty()) {
        for (std::size_t row = 0; row < buffer.height; ++row) {
            std::fill_n(buffer.pixels.begin() + static_cast<std::ptrdiff_t>(row * buffer.stride),
                        buffer.width, outside_colour);
        }
        return;
    }

    const std::vector<Span> columns = spans(buffer.width, view.left, view.scale, image.width());
    const std::vector<Span> rows = spans(buffer.height, view.top, view.scale, image.height());
    std::vector<ChannelTransfer> channel_transfers;
    for (std::size_t c = 0; c < shown; ++c) {
        channel_transfers.emplace_back(transfers.empty() ? std::nullopt
                                                         : std::optional(transfers[c]));
    }
    std::vector<const float*> planes;
    for (std::size_t c = 0; c < shown; ++c) {
        planes.push_back(image.plane(c).data());
    }
    const std::size_t width = image.width();
    const bool averaging = view.scale < 1.0;

    const std::size_t blocks = (buffer.height + rows_per_block - 1) / rows_per_block;
    detail::parallel_for(blocks, 1, context, [&](std::size_t block, std::size_t /*end*/) {
        // Sums and counts of one output row, per shown channel.
        std::vector<double> sums(averaging ? buffer.width * shown : 0);
        std::vector<std::size_t> counts(averaging ? buffer.width * shown : 0);
        const std::size_t first_row = block * rows_per_block;
        const std::size_t last_row = std::min(buffer.height, first_row + rows_per_block);
        for (std::size_t j = first_row; j < last_row; ++j) {
            const auto out = buffer.pixels.subspan(j * buffer.stride, buffer.width);
            const Span rows_of_pixel = rows[j];
            if (rows_of_pixel.begin == rows_of_pixel.end) {
                std::fill(out.begin(), out.end(), outside_colour);
                continue;
            }
            if (!averaging) {
                const std::size_t y = rows_of_pixel.begin;
                for (std::size_t i = 0; i < buffer.width; ++i) {
                    const Span columns_of_pixel = columns[i];
                    if (columns_of_pixel.begin == columns_of_pixel.end) {
                        out[i] = outside_colour;
                        continue;
                    }
                    const std::size_t index = y * width + columns_of_pixel.begin;
                    std::uint32_t pixel = 0xFF000000U;
                    bool no_value = false;
                    for (std::size_t c = 0; c < shown; ++c) {
                        const float value = channel_transfers[c](planes[c][index]);
                        if (std::isnan(value)) {
                            no_value = true;
                            break;
                        }
                        const std::uint32_t level = to_8_bits(static_cast<double>(value));
                        pixel |= shown == 1 ? level * 0x010101U : level << (16U - 8U * c);
                    }
                    out[i] = no_value ? display_no_value_colour : pixel;
                }
                continue;
            }
            // Area averaging: sum over the image rows of the output row, each row left to right.
            std::fill(sums.begin(), sums.end(), 0.0);
            std::fill(counts.begin(), counts.end(), std::size_t{0});
            for (std::size_t c = 0; c < shown; ++c) {
                const ChannelTransfer& transfer = channel_transfers[c];
                double* const channel_sums = sums.data() + c * buffer.width;
                std::size_t* const channel_counts = counts.data() + c * buffer.width;
                for (std::size_t y = rows_of_pixel.begin; y < rows_of_pixel.end; ++y) {
                    if (context.cancel_requested()) {
                        throw ProcessCancelled();
                    }
                    const float* const row = planes[c] + y * width;
                    for (std::size_t i = 0; i < buffer.width; ++i) {
                        const Span columns_of_pixel = columns[i];
                        // The row's part of the mean is summed first, then added.
                        double sum = 0.0;
                        std::size_t count = 0;
                        for (std::size_t x = columns_of_pixel.begin; x < columns_of_pixel.end;
                             ++x) {
                            const float value = transfer(row[x]);
                            if (!std::isnan(value)) {
                                sum += static_cast<double>(value);
                                ++count;
                            }
                        }
                        channel_sums[i] += sum;
                        channel_counts[i] += count;
                    }
                }
            }
            for (std::size_t i = 0; i < buffer.width; ++i) {
                if (columns[i].begin == columns[i].end) {
                    out[i] = outside_colour;
                    continue;
                }
                std::uint32_t pixel = 0xFF000000U;
                bool no_value = false;
                for (std::size_t c = 0; c < shown; ++c) {
                    const std::size_t count = counts[c * buffer.width + i];
                    if (count == 0) {
                        no_value = true;
                        break;
                    }
                    const std::uint32_t level =
                        to_8_bits(sums[c * buffer.width + i] / static_cast<double>(count));
                    pixel |= shown == 1 ? level * 0x010101U : level << (16U - 8U * c);
                }
                out[i] = no_value ? display_no_value_colour : pixel;
            }
        }
    });
}

void display_values(const DisplayTransfer& transfer, std::span<const float> samples,
                    std::span<float> values) {
    if (!transfer.valid()) {
        throw std::invalid_argument("display_values: the transfer is not valid");
    }
    if (values.size() != samples.size()) {
        throw std::invalid_argument("display_values: give one value for each sample");
    }
    const ChannelTransfer channel_transfer{std::optional(transfer)};
    std::transform(samples.begin(), samples.end(), values.begin(), channel_transfer);
}

} // namespace starbench
