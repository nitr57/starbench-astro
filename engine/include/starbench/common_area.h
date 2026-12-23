// SPDX-License-Identifier: GPL-3.0-or-later

// The area all frames cover: after registration the frames of a stack do not lie on the same
// part of the sky (dithering, a meridian flip, several nights, field rotation), so the stack has
// borders where only some frames give data, noisier and rejected from fewer samples. This file
// finds the largest upright rectangle of a stack inside which enough of its frames have data,
// records it in the stack's header, reads it back, moves it with the pixels of a geometric
// process, and, for an image that records none, finds the largest rectangle whose pixels all
// hold values from the samples alone. See docs/procedures/common_area.md for the rule and
// the method.
//
// The footprint of a frame on the grid of the result is held row by row as the columns from
// begin to end - 1 that have data: the footprint of a registered frame is the image of the
// frame's rectangle, convex for every similarity, affine map and homography, so a row of it is
// one run of columns. Integration finds each row from the samples of the registered frame (the
// first and the last sample with data), Drizzle Integration from the recorded transformation.

#pragma once

#include <starbench/credit.h>
#include <starbench/image.h>
#include <starbench/registration.h>
#include <starbench/statistics.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

struct GeometryPlan;

/// The share of the frames a pixel must have data from to lie in the area, by default: 90 %.
/// required_frames rounds it to a whole number of frames.
inline constexpr double default_common_area_share = 0.9;

/// Where a frame has data on a grid: per row the columns begin to end - 1 (none where begin and
/// end are equal).
struct FrameFootprint {
    struct Run {
        std::uint32_t begin = 0;
        std::uint32_t end = 0;
    };
    std::vector<Run> rows;
};

/// The number of frames a pixel needs data from for a share of frames counted: the share times
/// frames rounded to the nearest whole number (halves up), at least 1 and at most frames; 0 for
/// no frames. With 10 frames 90 % asks 9, with 8 frames 7, with 5 frames 5 (4.5 rounds up).
[[nodiscard]] std::size_t required_frames(std::size_t frames, double share) noexcept;

/// A frame that limits the area: one whose footprint ends where the rectangle ends.
struct LimitingFrame {
    /// The index of the frame in the list given.
    std::size_t frame = 0;
    /// The pixels just outside the rectangle (those along its four sides, inside the grid, without
    /// the four at its corners) that lie outside the area and where this frame has no data.
    std::uint64_t pixels = 0;
    /// Along which sides of the rectangle those pixels lie.
    bool left = false;
    bool top = false;
    bool right = false;
    bool bottom = false;
};

/// The area all frames cover, by the rule of a share.
struct CommonArea {
    /// The largest upright rectangle of pixels with data from at least required frames; empty
    /// (width and height 0) where no pixel has.
    PixelRectangle rectangle;
    /// The size of the grid.
    std::size_t width = 0;
    std::size_t height = 0;
    /// The frames counted, the share asked and the frames a pixel needs.
    std::size_t frames = 0;
    double share = default_common_area_share;
    std::size_t required = 0;
    /// The pixels with data from at least required frames, of which the rectangle is a part.
    std::uint64_t covered_pixels = 0;
    /// The frames that limit the rectangle most, by LimitingFrame::pixels from the most (equal
    /// counts by index), at most five.
    std::vector<LimitingFrame> limiting;

    [[nodiscard]] bool found() const noexcept {
        return rectangle.width > 0 && rectangle.height > 0;
    }
    /// The share of the grid's pixels the rectangle keeps.
    [[nodiscard]] double kept_share() const noexcept;
};

/// The largest upright rectangle of the grid of width x height pixels inside which at least
/// required_frames(footprints.size(), share) footprints have data at every pixel. Every
/// footprint must have height rows, each within the width. Of rectangles of equal area the one
/// with the topmost, then leftmost corner. Exact: the counts of every pixel and the largest
/// rectangle of the pixels that have enough (the largest rectangle under a histogram, row by
/// row), in time proportional to the pixels and the rows of the footprints. Throws
/// std::invalid_argument for footprints that do not fit the grid or a share outside 0 (excluded)
/// to 1.
[[nodiscard]] CommonArea find_common_area(std::span<const FrameFootprint> footprints,
                                          std::size_t width, std::size_t height,
                                          double share = default_common_area_share);

/// The largest upright rectangle of the pixels whose mask value is not 0 (width x height, row by
/// row), the topmost then leftmost of equal ones; empty where no value is set.
[[nodiscard]] PixelRectangle largest_rectangle(std::span<const std::uint8_t> mask,
                                               std::size_t width, std::size_t height);

/// The run of a row of a frame on the grid from its samples: from the first to the last column
/// whose samples hold data in every channel (finite and, with a low limit, above it, as the
/// range rejection of Integration keeps them). channel_rows holds one row of width samples per
/// channel. Samples without data between the first and the last (a defect, a pixel at 0) do not
/// cut the run.
[[nodiscard]] FrameFootprint::Run footprint_run(std::span<const float* const> channel_rows,
                                                std::size_t width,
                                                std::optional<double> low_limit) noexcept;

/// The footprint of a registered frame of frame_width x frame_height pixels on a grid of
/// grid_width x grid_height pixels that is the reference's grid scaled by scale (1 for the
/// reference's own grid, the drizzle scale for a drizzle's output): the pixels whose centre,
/// mapped to the reference by 1 / scale and into the frame by the transformation, lies within
/// the frame's rectangle shrunk by margin pixels at every side. For a similarity, an affine map
/// and a homography the outline is the frame's four corners mapped back; with a distortion
/// model, points every 8 pixels along the frame's edges. Throws std::invalid_argument for
/// sizes of 0 or a scale that is not above 0.
[[nodiscard]] FrameFootprint frame_footprint(const FrameTransform& transform,
                                             std::size_t frame_width, std::size_t frame_height,
                                             std::size_t grid_width, std::size_t grid_height,
                                             double scale = 1.0, double margin = 0.0);

// --- The record in the header ----------------------------------------------------------------

/// The header keywords of the record: CAREAX, CAREAY (the rectangle's top left pixel, counted from
/// 0 at the top left of the image as Crop counts Left and Top), CAREAW, CAREAH (its width and
/// height), CAREANX, CAREANY (the size of the image it belongs to), CAREAFRM (the frames
/// counted), CAREAREQ (the frames every pixel of it has data from) and CAREASHR (the share asked).
[[nodiscard]] bool is_common_area_keyword(std::string_view name) noexcept;

/// Removes the record.
void remove_common_area(ImageMetadata& metadata);

/// Writes the record of an area that was found for an image of the area's size, replacing any
/// record; removes the record for an area not found.
void write_common_area(ImageMetadata& metadata, const CommonArea& area);

/// A record read from a header.
struct RecordedCommonArea {
    PixelRectangle rectangle;
    std::size_t frames = 0;
    std::size_t required = 0;
    double share = 0.0;
};

/// The record of the header for an image of width x height pixels; nothing where the header has
/// none, where it is incomplete or does not fit (another image size, a rectangle beyond it).
[[nodiscard]] std::optional<RecordedCommonArea>
read_common_area(const ImageMetadata& metadata, std::size_t width, std::size_t height);

/// Moves the record with the pixels of a geometric plan (starbench/geometry.h): a crop shifts it
/// and cuts it to the result; a map that keeps rows and columns upright (quarter turns, mirror
/// images, a scale) maps its corners, keeping only whole pixels of the result; any other map
/// (a turn by another angle) removes it, since the area is no upright rectangle of the result.
/// width and height are those of the image before the plan: a record of another image size, which
/// read_common_area does not take, is removed.
void move_common_area(ImageMetadata& metadata, std::size_t width, std::size_t height,
                      const GeometryPlan& plan);

// --- What Crop takes -------------------------------------------------------------------------

/// The pixels without a value that the search from the samples treats as outside the picture.
enum class EmptyBorder {
    /// No pixel at the edge is without a value: there is nothing to crop.
    none,
    /// NaN or infinite samples, as registration, Integration, Drizzle Integration and Join Fields
    /// leave them.
    not_a_number,
    /// Pixels exactly 0 in every channel, as other programs leave the borders of registered
    /// frames, where the picture itself has no such pixel.
    zero,
};

/// The largest rectangle whose pixels all hold values, from the samples alone.
struct SampleArea {
    /// The rectangle; the whole image with EmptyBorder::none; empty where refused.
    PixelRectangle rectangle;
    EmptyBorder border = EmptyBorder::none;
    /// Why the search refused, in a sentence; empty otherwise.
    std::string refusal;
    /// The pixels counted as outside the picture: joined to the image's edge by pixels without a
    /// value (8-neighbourhood), or in a hole of more than largest_kept_hole of them.
    std::uint64_t outside_pixels = 0;
    /// Pixels without a value inside the picture (small holes, such as defects) that the
    /// rectangle may hold.
    std::uint64_t kept_empty_pixels = 0;
};

/// The largest hole of pixels without a value inside the picture that the search keeps.
inline constexpr std::size_t largest_kept_hole = 64;

/// The search from the samples: pixels with a NaN or infinite sample in any channel are without
/// a value; where no pixel at the edge is, pixels exactly 0 in every channel are too, if at most
/// one in 100000 pixels of the picture inside their border is 0 and no hole holds more than
/// largest_kept_hole of them (otherwise zeros cannot be told from black sky, and the search
/// refuses). Pixels without a value joined to the edge, and holes of
/// more than largest_kept_hole pixels, lie outside; the result is the largest upright rectangle
/// of the rest. A stack shows by its samples only where no frame has data, not where fewer frames
/// have: the record of Integration says that.
[[nodiscard]] SampleArea find_area_with_values(const Image& image);

/// Where the rectangle Crop takes comes from.
enum class CropAreaSource {
    /// The record of Integration or Drizzle Integration in the header.
    record,
    /// The samples (find_area_with_values).
    samples,
};

/// The rectangle that Crop's "To the area all frames cover" takes for an image.
struct CropArea {
    PixelRectangle rectangle;
    CropAreaSource source = CropAreaSource::record;
    /// With a record: the record. With the samples: the search.
    std::optional<RecordedCommonArea> record;
    std::optional<SampleArea> samples;
    /// Why there is no rectangle to take, in a sentence; empty where there is one.
    std::string refusal;

    [[nodiscard]] bool usable() const noexcept { return refusal.empty(); }
    /// Whether the rectangle is the whole image, so that cropping changes nothing.
    [[nodiscard]] bool whole_image(std::size_t width, std::size_t height) const noexcept {
        return rectangle.x == 0 && rectangle.y == 0 && rectangle.width == width &&
               rectangle.height == height;
    }
};

/// The rectangle for an image: its record where it has one that fits it, otherwise the search
/// from the samples.
[[nodiscard]] CropArea crop_area(const Image& image);

/// The parameters of Crop (mode "rectangle") that keep the rectangle: Crop as a step of its own,
/// which a history keeps, undoes and replays without the record.
[[nodiscard]] ParameterSet crop_parameters(const PixelRectangle& rectangle);

/// The image cropped to the rectangle by Crop with crop_parameters: the samples copied, the
/// astrometric solution, the pixel size keywords and the record moved as Crop moves them.
[[nodiscard]] Image cropped_to(const Image& image, const PixelRectangle& rectangle,
                               const ExecutionContext& context = {});

/// Crops images of one size, a stack and its companions (rejection maps, a weight map), each
/// as cropped_to does, with a HISTORY entry that says so; nothing for the whole image. The
/// context's cancellation is asked; its progress is not reported.
void crop_to_area(std::span<Image* const> images, const PixelRectangle& rectangle,
                  const ExecutionContext& context = {});

/// A sentence for a report: the rectangle, the share of the image it keeps, the frames counted
/// and asked, and the frames that limit it (named by names, one per frame given).
[[nodiscard]] std::string common_area_text(const CommonArea& area,
                                           std::span<const std::string> names);

/// The credits of Integration for the area: asking for a share of the frames in place of all of
/// them, and the largest rectangle of a count of the frames per pixel, are ideas of Seti Astro
/// Suite Pro's stacking. Drizzle Integration has its own (drizzle_credits in starbench/drizzle.h).
[[nodiscard]] std::vector<Credit> common_area_credits();

} // namespace starbench
