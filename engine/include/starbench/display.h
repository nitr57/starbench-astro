// SPDX-License-Identifier: GPL-3.0-or-later

// Display conversion: a rectangle of an image, at a given scale, turned into 8-bit pixels for the
// screen, and the display stretch that makes a linear image visible.
//
// The conversion shows sample values as they are: there is no colour management. Values are
// mapped to 8 bits per channel with 0 as black and 1 as full brightness, after an optional
// display transfer per channel. The display transfer only changes what is drawn; the image is
// never changed.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/statistics.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace starbench {

/// Colour of a pixel without a value: magenta, 0xFFFF00FF. A pixel is drawn in this colour when
/// one of its shown channels has no sample with a value (only NaN) in the area of the pixel.
/// Stretched deep-sky images practically never contain full red and blue without any green, so
/// the colour stands out.
inline constexpr std::uint32_t display_no_value_colour = 0xFFFF00FFU;

/// The display transfer of one channel: black point, midtone and white point with the midtone
/// transfer function of the processes midtone_stretch and auto_stretch, then a range expansion
/// from low to high,
///
///     x = (v - black) * (1 / (white - black)), clipped to 0..1,
///     f(x) = ((m - 1) x) / ((2m - 1) x - m),
///     shown value = (f(x) - low) / (high - low),
///
/// computed in double precision and rounded once to float. A sample at or below the black point
/// gives f = 0 and one at or above the white point f = 1 (also for infinities); NaN stays NaN.
/// The defaults are the identity on 0..1.
///
/// The range expansion is that of a display function stored in an XISF file
/// (display_transfers_of). With low at most 0 and high at least 1 it maps 0..1 into 0..1: a low
/// below 0 shows black as the grey -low / (high - low), a high above 1 shows white as
/// (1 - low) / (high - low), so the picture has less contrast. The program's own transfers
/// (suggest_display_transfers) have none: low 0 and high 1, which is computed as the transfer
/// alone, so that those values are exactly what the midtone transfer gives. The expansion is
/// part of the transfer rather than a value beside it so that whatever takes the transfers of a
/// view (its picture, a thumbnail, the colour of a paint tool) shows the same.
struct DisplayTransfer {
    double black = 0.0;
    double midtone = 0.5;
    double white = 1.0;
    double low = 0.0;
    double high = 1.0;

    /// Whether black < white, 0 < midtone < 1, low <= 0 and high >= 1, all finite.
    [[nodiscard]] bool valid() const noexcept;

    friend bool operator==(const DisplayTransfer&, const DisplayTransfer&) = default;
};

/// Settings of the display stretch suggested for a linear image; the defaults are those of the
/// auto_stretch process.
struct DisplayStretchSettings {
    /// Brightness the background (the median) should have, between 0 and 1 exclusive.
    double background_target = 0.25;
    /// Distance of the black point below the median, in noise widths (1.4826 MAD); at least 0.
    double shadow_clipping = 2.8;
    /// One transfer for all channels (keeps the colour balance) or one per channel.
    bool link_channels = true;

    friend bool operator==(const DisplayStretchSettings&, const DisplayStretchSettings&) = default;
};

/// The stronger settings of the display stretch, for looking for faint structure and gradients in
/// the background of a linear image: the background brighter (0.4) and the black point nearer to
/// it (2 noise widths below the median). Near the background the transfer rises by about
/// t (1 - t) / c of the range per noise width, for target t and clipping c: 0.12 here against
/// 0.067 with the defaults, so that a gradient or a faint cloud shows with nearly twice the
/// contrast, while about 2 % of the background's samples are shown black (0.3 % with the
/// defaults). Both lie within the ranges of the auto_stretch process, which gives the same
/// picture with them.
inline constexpr DisplayStretchSettings strong_display_stretch{
    .background_target = 0.4, .shadow_clipping = 2.0, .link_channels = true};

/// The display transfer of each channel that makes a linear image visible, from its statistics
/// (one entry per channel, as image_statistics gives them).
///
/// The rule is that of auto_stretch: the black point lies shadow_clipping noise widths below the
/// median (not below 0; at 0 for a MAD of 0), and the midtone brings the median to
/// background_target. With linked channels, the black point is the lowest of the channels' own
/// black points and the mean of the channels' medians is brought to the target; unlinked, each
/// channel by its own median and MAD, and each of the cases below is decided for each channel by
/// itself (a channel can keep the identity while the others are stretched). A display of the
/// image with these transfers looks exactly like the result of auto_stretch with the same
/// settings shown without a transfer.
///
/// Only the channels a display shows (display_channel_count) are measured. A further channel,
/// such as an alpha channel, does not count for any of this; linked it gets the common transfer,
/// unlinked the identity, as auto_stretch treats it.
///
/// Where auto_stretch would leave the image unchanged or stop with a message, the transfer is the
/// identity, because a display cannot refuse to show an image: for a background already at or
/// above the target (an image that was stretched before), at or below 0, or at or above 1, when
/// the black point reaches the median, and for a channel without any finite sample. An image kept
/// in data numbers (every shown channel with a finite sample has its median at or above 1 and below
/// data_number_full_scale, see starbench/data_numbers.h) is shown as the image scaled to 0 to 1
/// would be: the medians, black points and white are taken in data numbers, with white at
/// data_number_full_scale.
///
/// Throws std::invalid_argument if a setting is outside its range.
[[nodiscard]] std::vector<DisplayTransfer>
suggest_display_transfers(std::span<const ChannelStatistics> statistics,
                          const DisplayStretchSettings& settings = {});

/// Number of channels a display shows of an image: 3 (red, green, blue: the first three
/// channels) for an image with 3 or more channels, otherwise 1 (the first channel, as grey).
[[nodiscard]] std::size_t display_channel_count(const Image& image) noexcept;

/// The display transfers that show a stored display function (starbench/image.h), one per shown
/// channel (shown_channels, 1 or 3): component i of the function for channel i, with black point
/// s, midtone m, white point h and range expansion from l to r, so that the picture is the one
/// the function describes.
///
/// The lightness component is left out: it applies to a display of the lightness of a colour
/// image, which this display does not have. Empty if a shown component cannot be a valid
/// transfer, or if shown_channels is not 1 or 3. The specification allows such components,
/// none of which shows anything of the image: equal clipping points (every sample is shown
/// alike), and a midtones balance of 0 or 1 (every sample is shown at one of two levels, and
/// the cases of the midtones transfer function contradict each other at 0 or at 1).
[[nodiscard]] std::vector<DisplayTransfer> display_transfers_of(const DisplayFunction& function,
                                                                std::size_t shown_channels);

/// The display function that records the transfers of a display (one for grey, three for
/// colour): s, m, h, l and r of each from black point, midtone, white point, low and high. One
/// transfer goes to the first three components, since a grey image is shown alike in each; the
/// lightness component is the identity. display_transfers_of gives the transfers back exactly.
/// Throws std::invalid_argument for another number of transfers or a transfer that is not valid
/// or whose black or white point lies outside 0..1.
[[nodiscard]] DisplayFunction display_function_of(std::span<const DisplayTransfer> transfers);

/// Where the output pixels lie over the image.
///
/// Output pixel (i, j) covers the area of the image from x = left + i / scale to
/// left + (i + 1) / scale and from y = top + j / scale to top + (j + 1) / scale, in image pixel
/// units with (0, 0) the top left corner of the image.
struct DisplayView {
    /// Image coordinates of the top left corner of output pixel (0, 0).
    double left = 0.0;
    double top = 0.0;
    /// Output pixels per image pixel; above 0 and finite. 1 shows every image pixel as one output
    /// pixel.
    double scale = 1.0;
};

/// The caller's pixel buffer: rows of 32-bit pixels 0xAARRGGBB as native integers (alpha always
/// 0xFF), stride pixels apart. This is the layout of QImage::Format_RGB32 and of the usual 32-bit
/// "BGRA" or "XRGB" frame buffers of little-endian machines, so it can be shown without a copy.
struct DisplayBuffer {
    std::span<std::uint32_t> pixels;
    std::size_t width = 0;
    std::size_t height = 0;
    /// Pixels from the start of one row to the start of the next; at least width.
    std::size_t stride = 0;
};

/// Converts the part of the image under the view into the buffer.
///
/// - **Channels.** A mono image (and one with two channels) is shown in grey from its first
///   channel; an image with three or more channels in colour from its first three.
/// - **Transfer.** transfers is empty (samples are only clipped to 0..1), or has one transfer
///   per shown channel (display_channel_count), each valid.
/// - **Zooming in** (scale >= 1): each output pixel shows the image pixel that contains the
///   centre of its area, x = floor(left + (i + 0.5) / scale) and likewise for y (nearest
///   neighbour).
/// - **Zooming out** (scale < 1): each output pixel shows the mean of the image pixels x from
///   floor(left + i / scale) to floor(left + (i + 1) / scale) - 1 and likewise for y (area
///   averaging; every image pixel counts in exactly one output pixel). Each sample is
///   transferred first and the transferred values are averaged, so that a reduced view has the
///   brightness and the noise impression of the full-size view. Samples without a value (NaN)
///   are left out of the mean; if a channel has none with a value, the pixel is drawn in
///   display_no_value_colour.
/// - **8 bits.** A value v in 0..1 becomes floor(v * 255 + 0.5), with v first clipped to 0..1
///   when there is no transfer. Infinities count as 0 or 1.
/// - **Outside.** Output pixels whose image pixels lie outside the image (in part, when zooming
///   out: then only the inside ones count) get outside_colour if none is inside.
///
/// Rows are converted in parallel on context.thread_count() threads; cancellation (throws
/// ProcessCancelled) and progress are honoured. The result does not depend on the number of
/// threads.
///
/// Throws std::invalid_argument if the buffer is too small for width, height and stride, if
/// the scale is not above 0 and finite, or if the transfers do not fit the image. An empty image
/// fills the buffer with outside_colour.
void render_display(const Image& image, const DisplayView& view,
                    std::span<const DisplayTransfer> transfers, const DisplayBuffer& buffer,
                    std::uint32_t outside_colour = 0xFF000000U,
                    const ExecutionContext& context = {});

/// The values that render_display takes of samples under a transfer before it converts them to
/// 8 bits: each in 0..1, NaN for a sample without a value; the identity transfer clips to 0..1.
/// Computed exactly as render_display computes them, so that a picture drawn from some of an
/// image's samples (a quick preview of part of an image) matches render_display where it shows
/// the same samples. values must be as long as samples and may be the same memory.
///
/// Throws std::invalid_argument if the transfer is not valid or the lengths differ.
void display_values(const DisplayTransfer& transfer, std::span<const float> samples,
                    std::span<float> values);

} // namespace starbench
