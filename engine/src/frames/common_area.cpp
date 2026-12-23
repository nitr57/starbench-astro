// SPDX-License-Identifier: GPL-3.0-or-later

// The area all frames cover (starbench/common_area.h). docs/procedures/common_area.md gives the
// rule and the method.
//
// The largest rectangle of the pixels that have enough frames is the largest rectangle under a
// histogram, row after row: the height of a column is the number of rows above, the row
// included, whose pixel has enough frames; a stack of columns of rising height gives, for every
// column as it is taken off, the widest rectangle of its height that ends in the row. This
// meets every rectangle that cannot grow in any direction, the largest among them, in time
// proportional to the pixels.
//
// Sources, no code taken from any. Taken as ideas from Seti Astro Suite Pro (Franklin Marek,
// GPL-3.0, https://github.com/setiastro/setiastrosuitepro,
// src/setiastro/saspro/stacking_suite.py): the share of the frames, the largest rectangle of a
// count of the frames per pixel and the drizzled result cropped alike. Read for comparison: Siril
// (team free-astro, GPL-3.0-or-later, https://gitlab.com/free-astro/siril,
// src/registration/applyreg.c, compute_framing) and DeepSkyStacker (BSD-3-Clause,
// https://github.com/deepskystacker/DSS, DeepSkyStackerKernel/StackingEngine.cpp).
// docs/provenance.md lists every source read.

#include "process/credits.h"

#include <starbench/common_area.h>
#include <starbench/geometry.h>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

constexpr std::array<std::string_view, 9> keyword_names{"CAREAX",   "CAREAY",   "CAREAW",
                                                        "CAREAH",   "CAREANX",  "CAREANY",
                                                        "CAREAFRM", "CAREAREQ", "CAREASHR"};

/// The most frames named as limiting the area.
constexpr std::size_t most_limiting = 5;

/// The share of the picture's pixels that may be 0 in every channel for a border of zeros to
/// count as a border: one in 100 000 (a few pixels where a dark frame took off more than the
/// light, in a linear stack).
constexpr double zero_inside_share = 1e-5;

struct Candidate {
    std::size_t x = 0;
    std::size_t y = 0;
    std::size_t width = 0;
    std::size_t height = 0;
    std::uint64_t area = 0;
};

/// Whether a is better than b: larger, then topmost, then leftmost.
bool better(const Candidate& a, const Candidate& b) {
    if (a.area != b.area) {
        return a.area > b.area;
    }
    if (a.y != b.y) {
        return a.y < b.y;
    }
    return a.x < b.x;
}

/// The largest rectangle under the histogram of one row (row y the bottom), into best.
void histogram_row(const std::vector<std::uint32_t>& heights, std::size_t y,
                   std::vector<std::size_t>& stack, Candidate& best) {
    const std::size_t width = heights.size();
    stack.clear();
    for (std::size_t x = 0; x <= width; ++x) {
        const std::uint32_t h = x < width ? heights[x] : 0U;
        while (!stack.empty() && heights[stack.back()] >= h) {
            const std::uint32_t top = heights[stack.back()];
            stack.pop_back();
            if (top == 0) {
                continue;
            }
            const std::size_t left = stack.empty() ? 0 : stack.back() + 1;
            Candidate candidate{.x = left,
                                .y = y + 1 - top,
                                .width = x - left,
                                .height = top,
                                .area = static_cast<std::uint64_t>(top) * (x - left)};
            if (better(candidate, best)) {
                best = candidate;
            }
        }
        stack.push_back(x);
    }
}

PixelRectangle to_rectangle(const Candidate& c) {
    if (c.area == 0) {
        return {};
    }
    return PixelRectangle{.x = c.x, .y = c.y, .width = c.width, .height = c.height};
}

void check_footprints(std::span<const FrameFootprint> footprints, std::size_t width,
                      std::size_t height) {
    for (const FrameFootprint& footprint : footprints) {
        if (footprint.rows.size() != height) {
            throw std::invalid_argument("find_common_area: a footprint has " +
                                        std::to_string(footprint.rows.size()) +
                                        " rows for a grid of " + std::to_string(height));
        }
        for (const FrameFootprint::Run& run : footprint.rows) {
            if (run.begin > run.end || run.end > width) {
                throw std::invalid_argument("find_common_area: a run lies beyond the grid");
            }
        }
    }
}

/// The counts of the frames with data in row y.
void row_counts(std::span<const FrameFootprint> footprints, std::size_t y,
                std::vector<std::int32_t>& difference, std::vector<std::uint32_t>& counts) {
    std::fill(difference.begin(), difference.end(), 0);
    for (const FrameFootprint& footprint : footprints) {
        const FrameFootprint::Run run = footprint.rows[y];
        if (run.begin < run.end) {
            ++difference[run.begin];
            --difference[run.end];
        }
    }
    std::int32_t running = 0;
    for (std::size_t x = 0; x < counts.size(); ++x) {
        running += difference[x];
        counts[x] = static_cast<std::uint32_t>(running);
    }
}

bool covers(const FrameFootprint& footprint, std::size_t x, std::size_t y) {
    const FrameFootprint::Run run = footprint.rows[y];
    return x >= run.begin && x < run.end;
}

/// The frames that lack data at the pixels just outside the rectangle that lie outside the area.
std::vector<LimitingFrame> limiting_frames(std::span<const FrameFootprint> footprints,
                                           const PixelRectangle& r, std::size_t width,
                                           std::size_t height, std::size_t required) {
    std::vector<LimitingFrame> frames(footprints.size());
    for (std::size_t i = 0; i < frames.size(); ++i) {
        frames[i].frame = i;
    }
    // side: 0 left, 1 top, 2 right, 3 bottom.
    const auto look = [&](std::size_t x, std::size_t y, int side) {
        std::size_t count = 0;
        for (const FrameFootprint& footprint : footprints) {
            count += covers(footprint, x, y) ? 1U : 0U;
        }
        if (count >= required) {
            return;
        }
        for (std::size_t i = 0; i < footprints.size(); ++i) {
            if (covers(footprints[i], x, y)) {
                continue;
            }
            LimitingFrame& frame = frames[i];
            ++frame.pixels;
            frame.left = frame.left || side == 0;
            frame.top = frame.top || side == 1;
            frame.right = frame.right || side == 2;
            frame.bottom = frame.bottom || side == 3;
        }
    };
    if (r.x > 0) {
        for (std::size_t y = r.y; y < r.y + r.height; ++y) {
            look(r.x - 1, y, 0);
        }
    }
    if (r.y > 0) {
        for (std::size_t x = r.x; x < r.x + r.width; ++x) {
            look(x, r.y - 1, 1);
        }
    }
    if (r.x + r.width < width) {
        for (std::size_t y = r.y; y < r.y + r.height; ++y) {
            look(r.x + r.width, y, 2);
        }
    }
    if (r.y + r.height < height) {
        for (std::size_t x = r.x; x < r.x + r.width; ++x) {
            look(x, r.y + r.height, 3);
        }
    }
    std::erase_if(frames, [](const LimitingFrame& frame) { return frame.pixels == 0; });
    std::stable_sort(
        frames.begin(), frames.end(),
        [](const LimitingFrame& a, const LimitingFrame& b) { return a.pixels > b.pixels; });
    if (frames.size() > most_limiting) {
        frames.resize(most_limiting);
    }
    return frames;
}

struct OutlinePoint {
    double x = 0.0;
    double y = 0.0;
};

/// The run of grid row y (pixel centres at (X + 0.5) / scale) inside the convex outline.
FrameFootprint::Run outline_run(const std::vector<OutlinePoint>& outline, double row, double scale,
                                std::size_t grid_width) {
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    const std::size_t n = outline.size();
    for (std::size_t i = 0; i < n; ++i) {
        const OutlinePoint& p = outline[i];
        const OutlinePoint& q = outline[(i + 1) % n];
        if (row < std::min(p.y, q.y) || row > std::max(p.y, q.y)) {
            continue;
        }
        if (p.y == q.y) {
            low = std::min({low, p.x, q.x});
            high = std::max({high, p.x, q.x});
            continue;
        }
        const double x = p.x + (row - p.y) * (q.x - p.x) / (q.y - p.y);
        low = std::min(low, x);
        high = std::max(high, x);
    }
    if (!(low <= high)) {
        return {};
    }
    // Columns X with low <= (X + 0.5) / scale <= high.
    const double first = std::ceil(low * scale - 0.5);
    const double last = std::floor(high * scale - 0.5);
    const auto w = static_cast<double>(grid_width);
    const double begin = std::clamp(first, 0.0, w);
    const double end = std::clamp(last + 1.0, 0.0, w);
    if (!(begin < end)) {
        return {};
    }
    return FrameFootprint::Run{static_cast<std::uint32_t>(begin), static_cast<std::uint32_t>(end)};
}

std::string pixels_text(const PixelRectangle& r) {
    return std::to_string(r.width) + " x " + std::to_string(r.height) + " pixels from (" +
           std::to_string(r.x) + ", " + std::to_string(r.y) + ")";
}

std::string percent_text(double share) {
    const double tenths = std::round(share * 1000.0) / 10.0;
    std::string text = std::to_string(tenths);
    // std::to_string writes six decimals in the C locale; keep one.
    const std::size_t point = text.find('.');
    if (point != std::string::npos && point + 2 < text.size()) {
        text.resize(point + 2);
    }
    return text + " %";
}

std::optional<std::int64_t> integer_keyword(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name != name) {
            continue;
        }
        if (const auto* value = std::get_if<std::int64_t>(&keyword.value)) {
            return *value;
        }
        if (const auto* value = std::get_if<double>(&keyword.value)) {
            if (std::isfinite(*value) && *value == std::floor(*value) && std::abs(*value) < 1e15) {
                return static_cast<std::int64_t>(*value);
            }
        }
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<double> real_keyword(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name != name) {
            continue;
        }
        if (const auto* value = std::get_if<double>(&keyword.value)) {
            return *value;
        }
        if (const auto* value = std::get_if<std::int64_t>(&keyword.value)) {
            return static_cast<double>(*value);
        }
        return std::nullopt;
    }
    return std::nullopt;
}

/// The record as written, without the check against an image size.
struct RawRecord {
    RecordedCommonArea area;
    std::size_t width = 0;
    std::size_t height = 0;
};

std::optional<RawRecord> raw_record(const ImageMetadata& metadata) {
    std::array<std::int64_t, 8> values{};
    for (std::size_t i = 0; i < 8; ++i) {
        const auto value = integer_keyword(metadata, keyword_names[i]);
        if (!value || *value < 0) {
            return std::nullopt;
        }
        values[i] = *value;
    }
    const auto share = real_keyword(metadata, keyword_names[8]);
    if (!share || !(*share > 0.0 && *share <= 1.0)) {
        return std::nullopt;
    }
    const auto size = [&](std::size_t i) { return static_cast<std::size_t>(values[i]); };
    RawRecord record;
    record.area.rectangle =
        PixelRectangle{.x = size(0), .y = size(1), .width = size(2), .height = size(3)};
    record.width = size(4);
    record.height = size(5);
    record.area.frames = size(6);
    record.area.required = size(7);
    record.area.share = *share;
    const PixelRectangle& r = record.area.rectangle;
    if (r.width == 0 || r.height == 0 || r.x + r.width > record.width ||
        r.y + r.height > record.height) {
        return std::nullopt;
    }
    return record;
}

void write_record(ImageMetadata& metadata, const RawRecord& record) {
    remove_common_area(metadata);
    const auto integer = [](std::size_t value) { return static_cast<std::int64_t>(value); };
    const PixelRectangle& r = record.area.rectangle;
    auto& k = metadata.keywords;
    k.push_back({"CAREAX", integer(r.x), "area all frames cover: left column, from 0"});
    k.push_back({"CAREAY", integer(r.y), "area all frames cover: top row, from 0"});
    k.push_back({"CAREAW", integer(r.width), "area all frames cover: width in pixels"});
    k.push_back({"CAREAH", integer(r.height), "area all frames cover: height in pixels"});
    k.push_back({"CAREANX", integer(record.width), "width of the image the area belongs to"});
    k.push_back({"CAREANY", integer(record.height), "height of the image the area belongs to"});
    k.push_back({"CAREAFRM", integer(record.area.frames), "frames counted for the area"});
    k.push_back({"CAREAREQ", integer(record.area.required),
                 "frames every pixel of the area has data from"});
    k.push_back({"CAREASHR", record.area.share, "share of the frames asked for the area"});
}

bool finite_pixel(const Image& image, std::size_t index) {
    for (std::size_t c = 0; c < image.channels(); ++c) {
        if (!std::isfinite(image.plane(c)[index])) {
            return false;
        }
    }
    return true;
}

bool zero_pixel(const Image& image, std::size_t index) {
    for (std::size_t c = 0; c < image.channels(); ++c) {
        if (image.plane(c)[index] != 0.0F) {
            return false;
        }
    }
    return true;
}

/// Marks in outside (value 1) the pixels of empty joined to the image's edge, 8-neighbourhood.
void fill_from_edge(const std::vector<std::uint8_t>& empty, std::size_t width, std::size_t height,
                    std::vector<std::uint8_t>& outside) {
    std::vector<std::size_t> queue;
    const auto push = [&](std::size_t index) {
        if (empty[index] != 0 && outside[index] == 0) {
            outside[index] = 1;
            queue.push_back(index);
        }
    };
    for (std::size_t x = 0; x < width; ++x) {
        push(x);
        push((height - 1) * width + x);
    }
    for (std::size_t y = 0; y < height; ++y) {
        push(y * width);
        push(y * width + width - 1);
    }
    while (!queue.empty()) {
        const std::size_t index = queue.back();
        queue.pop_back();
        const std::size_t x = index % width;
        const std::size_t y = index / width;
        for (std::size_t ny = y > 0 ? y - 1 : 0; ny <= std::min(y + 1, height - 1); ++ny) {
            for (std::size_t nx = x > 0 ? x - 1 : 0; nx <= std::min(x + 1, width - 1); ++nx) {
                push(ny * width + nx);
            }
        }
    }
}

} // namespace

std::size_t required_frames(std::size_t frames, double share) noexcept {
    if (frames == 0) {
        return 0;
    }
    const double wanted = std::floor(share * static_cast<double>(frames) + 0.5);
    if (!(wanted >= 1.0)) {
        return 1;
    }
    return std::min(frames, static_cast<std::size_t>(wanted));
}

double CommonArea::kept_share() const noexcept {
    if (width == 0 || height == 0) {
        return 0.0;
    }
    return static_cast<double>(rectangle.width) * static_cast<double>(rectangle.height) /
           (static_cast<double>(width) * static_cast<double>(height));
}

CommonArea find_common_area(std::span<const FrameFootprint> footprints, std::size_t width,
                            std::size_t height, double share) {
    if (!(share > 0.0 && share <= 1.0)) {
        throw std::invalid_argument("find_common_area: the share must lie above 0 and at most 1");
    }
    check_footprints(footprints, width, height);
    CommonArea area;
    area.width = width;
    area.height = height;
    area.frames = footprints.size();
    area.share = share;
    area.required = required_frames(footprints.size(), share);
    if (area.frames == 0 || width == 0 || height == 0) {
        return area;
    }
    std::vector<std::int32_t> difference(width + 1, 0);
    std::vector<std::uint32_t> counts(width, 0);
    std::vector<std::uint32_t> heights(width, 0);
    std::vector<std::size_t> stack;
    stack.reserve(width + 1);
    Candidate best;
    for (std::size_t y = 0; y < height; ++y) {
        row_counts(footprints, y, difference, counts);
        for (std::size_t x = 0; x < width; ++x) {
            if (counts[x] >= area.required) {
                ++heights[x];
                ++area.covered_pixels;
            } else {
                heights[x] = 0;
            }
        }
        histogram_row(heights, y, stack, best);
    }
    area.rectangle = to_rectangle(best);
    if (area.found()) {
        area.limiting = limiting_frames(footprints, area.rectangle, width, height, area.required);
    }
    return area;
}

PixelRectangle largest_rectangle(std::span<const std::uint8_t> mask, std::size_t width,
                                 std::size_t height) {
    if (mask.size() != width * height) {
        throw std::invalid_argument("largest_rectangle: the mask does not have width x height "
                                    "values");
    }
    std::vector<std::uint32_t> heights(width, 0);
    std::vector<std::size_t> stack;
    stack.reserve(width + 1);
    Candidate best;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            heights[x] = mask[y * width + x] != 0 ? heights[x] + 1 : 0;
        }
        histogram_row(heights, y, stack, best);
    }
    return to_rectangle(best);
}

FrameFootprint::Run footprint_run(std::span<const float* const> channel_rows, std::size_t width,
                                  std::optional<double> low_limit) noexcept {
    const auto has_data = [&](std::size_t x) {
        for (const float* row : channel_rows) {
            const float v = row[x];
            if (!std::isfinite(v) || (low_limit && !(static_cast<double>(v) > *low_limit))) {
                return false;
            }
        }
        return true;
    };
    std::size_t begin = 0;
    while (begin < width && !has_data(begin)) {
        ++begin;
    }
    if (begin == width) {
        return {};
    }
    std::size_t end = width;
    while (end > begin && !has_data(end - 1)) {
        --end;
    }
    return FrameFootprint::Run{static_cast<std::uint32_t>(begin), static_cast<std::uint32_t>(end)};
}

FrameFootprint frame_footprint(const FrameTransform& transform, std::size_t frame_width,
                               std::size_t frame_height, std::size_t grid_width,
                               std::size_t grid_height, double scale, double margin) {
    if (frame_width == 0 || frame_height == 0 || grid_width == 0 || grid_height == 0 ||
        !(scale > 0.0) || !(margin >= 0.0)) {
        throw std::invalid_argument("frame_footprint: sizes must be above 0, the scale above 0");
    }
    FrameFootprint footprint;
    footprint.rows.resize(grid_height);
    const double left = margin;
    const double top = margin;
    const double right = static_cast<double>(frame_width) - margin;
    const double bottom = static_cast<double>(frame_height) - margin;
    if (!(left < right && top < bottom)) {
        return footprint;
    }
    // The frame's outline, clockwise, mapped back to the reference.
    std::vector<OutlinePoint> frame_points;
    const double step = transform.distortion ? 8.0 : std::numeric_limits<double>::infinity();
    const auto edge = [&](OutlinePoint from, OutlinePoint to) {
        const double length = std::hypot(to.x - from.x, to.y - from.y);
        const auto pieces =
            std::isfinite(step)
                ? std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(length / step)))
                : std::size_t{1};
        for (std::size_t i = 0; i < pieces; ++i) {
            const double t = static_cast<double>(i) / static_cast<double>(pieces);
            frame_points.push_back({from.x + t * (to.x - from.x), from.y + t * (to.y - from.y)});
        }
    };
    edge({left, top}, {right, top});
    edge({right, top}, {right, bottom});
    edge({right, bottom}, {left, bottom});
    edge({left, bottom}, {left, top});
    std::vector<OutlinePoint> outline;
    outline.reserve(frame_points.size());
    bool mapped = true;
    for (const OutlinePoint& p : frame_points) {
        const auto back = transform.invert(p.x, p.y);
        if (!back) {
            mapped = false;
            break;
        }
        outline.push_back({(*back)[0], (*back)[1]});
    }
    if (mapped) {
        for (std::size_t y = 0; y < grid_height; ++y) {
            const double row = (static_cast<double>(y) + 0.5) / scale;
            footprint.rows[y] = outline_run(outline, row, scale, grid_width);
        }
        return footprint;
    }
    // The outline cannot be mapped back: every pixel through the transformation.
    for (std::size_t y = 0; y < grid_height; ++y) {
        const double ry = (static_cast<double>(y) + 0.5) / scale;
        std::size_t begin = grid_width;
        std::size_t end = 0;
        for (std::size_t x = 0; x < grid_width; ++x) {
            const auto q = transform.apply((static_cast<double>(x) + 0.5) / scale, ry);
            if (q[0] >= left && q[0] <= right && q[1] >= top && q[1] <= bottom) {
                begin = std::min(begin, x);
                end = x + 1;
            }
        }
        if (begin < end) {
            footprint.rows[y] = {static_cast<std::uint32_t>(begin),
                                 static_cast<std::uint32_t>(end)};
        }
    }
    return footprint;
}

bool is_common_area_keyword(std::string_view name) noexcept {
    return std::find(keyword_names.begin(), keyword_names.end(), name) != keyword_names.end();
}

void remove_common_area(ImageMetadata& metadata) {
    std::erase_if(metadata.keywords, [](const HeaderKeyword& keyword) {
        return is_common_area_keyword(keyword.name);
    });
}

void write_common_area(ImageMetadata& metadata, const CommonArea& area) {
    if (!area.found()) {
        remove_common_area(metadata);
        return;
    }
    RawRecord record;
    record.area.rectangle = area.rectangle;
    record.area.frames = area.frames;
    record.area.required = area.required;
    record.area.share = area.share;
    record.width = area.width;
    record.height = area.height;
    write_record(metadata, record);
}

std::optional<RecordedCommonArea> read_common_area(const ImageMetadata& metadata, std::size_t width,
                                                   std::size_t height) {
    const auto record = raw_record(metadata);
    if (!record || record->width != width || record->height != height) {
        return std::nullopt;
    }
    return record->area;
}

void move_common_area(ImageMetadata& metadata, std::size_t width, std::size_t height,
                      const GeometryPlan& plan) {
    const bool any =
        std::any_of(metadata.keywords.begin(), metadata.keywords.end(),
                    [](const HeaderKeyword& k) { return is_common_area_keyword(k.name); });
    if (!any) {
        return;
    }
    auto record = raw_record(metadata);
    const auto& m = plan.to_result.matrix;
    const bool upright = (m[1] == 0.0 && m[2] == 0.0) || (m[0] == 0.0 && m[3] == 0.0);
    if (!record || record->width != width || record->height != height || !upright) {
        remove_common_area(metadata);
        return;
    }
    const PixelRectangle& r = record->area.rectangle;
    const PixelPosition a = plan.to_result({static_cast<double>(r.x), static_cast<double>(r.y)});
    const PixelPosition b =
        plan.to_result({static_cast<double>(r.x + r.width), static_cast<double>(r.y + r.height)});
    // Whole pixels of the result inside the mapped rectangle, within the result.
    constexpr double room = 1e-9;
    const double x0 = std::max(0.0, std::ceil(std::min(a.x, b.x) - room));
    const double y0 = std::max(0.0, std::ceil(std::min(a.y, b.y) - room));
    const double x1 =
        std::min(static_cast<double>(plan.width), std::floor(std::max(a.x, b.x) + room));
    const double y1 =
        std::min(static_cast<double>(plan.height), std::floor(std::max(a.y, b.y) + room));
    if (!(x0 < x1 && y0 < y1)) {
        remove_common_area(metadata);
        return;
    }
    record->area.rectangle = PixelRectangle{.x = static_cast<std::size_t>(x0),
                                            .y = static_cast<std::size_t>(y0),
                                            .width = static_cast<std::size_t>(x1 - x0),
                                            .height = static_cast<std::size_t>(y1 - y0)};
    record->width = plan.width;
    record->height = plan.height;
    write_record(metadata, *record);
}

SampleArea find_area_with_values(const Image& image) {
    SampleArea result;
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    const std::size_t pixels = width * height;
    if (pixels == 0) {
        result.refusal = "The image has no pixels.";
        return result;
    }
    std::vector<std::uint8_t> empty(pixels, 0);
    for (std::size_t i = 0; i < pixels; ++i) {
        empty[i] = finite_pixel(image, i) ? 0U : 1U;
    }
    const auto edge_has = [&](const std::vector<std::uint8_t>& mask) {
        for (std::size_t x = 0; x < width; ++x) {
            if (mask[x] != 0 || mask[(height - 1) * width + x] != 0) {
                return true;
            }
        }
        for (std::size_t y = 0; y < height; ++y) {
            if (mask[y * width] != 0 || mask[y * width + width - 1] != 0) {
                return true;
            }
        }
        return false;
    };
    result.border = EmptyBorder::not_a_number;
    // With a border of zeros: which of the empty pixels are 0 and not without a finite value.
    std::vector<std::uint8_t> zero;
    if (!edge_has(empty)) {
        zero.assign(pixels, 0);
        for (std::size_t i = 0; i < pixels; ++i) {
            zero[i] = (empty[i] == 0 && zero_pixel(image, i)) ? 1U : 0U;
        }
        result.border = edge_has(zero) ? EmptyBorder::zero : EmptyBorder::none;
        for (std::size_t i = 0; i < pixels; ++i) {
            empty[i] |= zero[i];
        }
    }
    if (result.border == EmptyBorder::none) {
        result.rectangle = PixelRectangle{.x = 0, .y = 0, .width = width, .height = height};
        return result;
    }
    std::vector<std::uint8_t> outside(pixels, 0);
    fill_from_edge(empty, width, height, outside);
    // Zeros inside the picture, not joined to the edge.
    std::uint64_t inside_zeros = 0;
    for (std::size_t i = 0; i < zero.size(); ++i) {
        inside_zeros += zero[i] != 0 && outside[i] == 0 ? 1U : 0U;
    }
    // The holes inside: each found once, outside where larger than the largest kept hole.
    std::vector<std::uint8_t> seen = outside;
    std::vector<std::size_t> queue;
    std::vector<std::size_t> hole;
    std::size_t most_zeros_in_hole = 0;
    for (std::size_t start = 0; start < pixels; ++start) {
        if (empty[start] == 0 || seen[start] != 0) {
            continue;
        }
        hole.clear();
        queue.assign(1, start);
        seen[start] = 1;
        while (!queue.empty()) {
            const std::size_t index = queue.back();
            queue.pop_back();
            hole.push_back(index);
            const std::size_t x = index % width;
            const std::size_t y = index / width;
            for (std::size_t ny = y > 0 ? y - 1 : 0; ny <= std::min(y + 1, height - 1); ++ny) {
                for (std::size_t nx = x > 0 ? x - 1 : 0; nx <= std::min(x + 1, width - 1); ++nx) {
                    const std::size_t next = ny * width + nx;
                    if (empty[next] != 0 && seen[next] == 0) {
                        seen[next] = 1;
                        queue.push_back(next);
                    }
                }
            }
        }
        if (!zero.empty()) {
            const auto zeros = static_cast<std::size_t>(std::count_if(
                hole.begin(), hole.end(), [&](std::size_t index) { return zero[index] != 0; }));
            most_zeros_in_hole = std::max(most_zeros_in_hole, zeros);
        }
        if (hole.size() > largest_kept_hole) {
            for (const std::size_t index : hole) {
                outside[index] = 1;
            }
        } else {
            result.kept_empty_pixels += hole.size();
        }
    }
    for (const std::uint8_t value : outside) {
        result.outside_pixels += value;
    }
    const std::uint64_t picture = pixels - result.outside_pixels;
    if (result.border == EmptyBorder::zero) {
        // Zeros inside the picture: a border of zeros cannot be told from black sky.
        if (most_zeros_in_hole > largest_kept_hole ||
            static_cast<double>(inside_zeros) >
                zero_inside_share * static_cast<double>(std::max<std::uint64_t>(picture, 1))) {
            result.refusal = "The image has pixels of exactly 0 inside the picture too, so its "
                             "black border cannot be told from black sky. Crop it by hand.";
            result.rectangle = {};
            return result;
        }
    }
    if (picture == 0) {
        result.refusal = "No pixel of the image holds a value.";
        return result;
    }
    std::vector<std::uint8_t> mask(pixels);
    for (std::size_t i = 0; i < pixels; ++i) {
        mask[i] = outside[i] == 0 ? 1U : 0U;
    }
    result.rectangle = largest_rectangle(mask, width, height);
    return result;
}

CropArea crop_area(const Image& image) {
    CropArea area;
    if (const auto record = read_common_area(image.metadata(), image.width(), image.height())) {
        area.source = CropAreaSource::record;
        area.rectangle = record->rectangle;
        area.record = record;
        return area;
    }
    area.source = CropAreaSource::samples;
    SampleArea samples = find_area_with_values(image);
    area.rectangle = samples.rectangle;
    area.refusal = samples.refusal;
    area.samples = std::move(samples);
    return area;
}

ParameterSet crop_parameters(const PixelRectangle& rectangle) {
    const Process* crop = find_process("crop");
    if (crop == nullptr) {
        throw std::logic_error("crop_parameters: the process crop is missing");
    }
    ParameterSet parameters = crop->default_parameters();
    parameters.set("mode", std::string("rectangle"));
    parameters.set("left", static_cast<std::int64_t>(rectangle.x));
    parameters.set("top", static_cast<std::int64_t>(rectangle.y));
    parameters.set("width", static_cast<std::int64_t>(rectangle.width));
    parameters.set("height", static_cast<std::int64_t>(rectangle.height));
    return parameters;
}

Image cropped_to(const Image& image, const PixelRectangle& rectangle,
                 const ExecutionContext& context) {
    Image result = image;
    find_process("crop")->apply(result, crop_parameters(rectangle), context);
    return result;
}

void crop_to_area(std::span<Image* const> images, const PixelRectangle& rectangle,
                  const ExecutionContext& context) {
    ExecutionContext quiet;
    quiet.cancel = context.cancel;
    quiet.thread_limit = context.thread_limit;
    for (Image* image : images) {
        if (rectangle.x == 0 && rectangle.y == 0 && rectangle.width == image->width() &&
            rectangle.height == image->height()) {
            continue;
        }
        image->metadata().keywords.push_back(
            {"HISTORY", std::monostate{},
             "cropped to the area all frames cover: " + pixels_text(rectangle)});
        find_process("crop")->apply(*image, crop_parameters(rectangle), quiet);
    }
}

std::string common_area_text(const CommonArea& area, std::span<const std::string> names) {
    const std::string frames =
        std::to_string(area.required) + " of the " + std::to_string(area.frames) + " frames";
    if (!area.found()) {
        return "No pixel has data from at least " + frames +
               ", so the stack records no area all "
               "frames cover.";
    }
    std::string text = "The area all frames cover (at least " + frames +
                       " at every pixel): " + pixels_text(area.rectangle) + ", " +
                       percent_text(area.kept_share()) + " of the stack.";
    if (!area.limiting.empty()) {
        text += " Limited most by ";
        for (std::size_t i = 0; i < area.limiting.size(); ++i) {
            const LimitingFrame& frame = area.limiting[i];
            if (i > 0) {
                text += i + 1 == area.limiting.size() ? " and " : ", ";
            }
            text += frame.frame < names.size() ? names[frame.frame]
                                               : "frame " + std::to_string(frame.frame + 1);
            std::vector<std::string> sides;
            if (frame.left) {
                sides.emplace_back("left");
            }
            if (frame.top) {
                sides.emplace_back("top");
            }
            if (frame.right) {
                sides.emplace_back("right");
            }
            if (frame.bottom) {
                sides.emplace_back("bottom");
            }
            text += " (";
            for (std::size_t s = 0; s < sides.size(); ++s) {
                text += (s > 0 ? ", " : "") + sides[s];
            }
            text += ")";
        }
        text += ".";
    }
    return text;
}

std::vector<Credit> common_area_credits() {
    return {detail::seti_astro_suite_pro_credit(CreditKind::idea, "Stacking Suite",
                                                "area a share of the frames covers, as the largest "
                                                "rectangle of a count per pixel")};
}

} // namespace starbench
