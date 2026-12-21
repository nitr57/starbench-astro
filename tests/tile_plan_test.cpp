// SPDX-License-Identifier: GPL-3.0-or-later

// Tile plans and the copying of tiles (internal interface). Plans are checked against their
// properties and against a straightforward implementation of the planning rule that builds every
// split part by part.

#include "tiling/tile_plan.h"

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using starbench::ExecutionContext;
using starbench::Image;
using starbench::detail::gather_tile;
using starbench::detail::gather_tile_part;
using starbench::detail::plan_tiles;
using starbench::detail::scatter_tile;
using starbench::detail::scatter_tile_part;
using starbench::detail::smallest_tile_limit;
using starbench::detail::Tile;
using starbench::detail::tile_buffer_size;
using starbench::detail::TilePlan;
using starbench::detail::TilePlanRequest;
using starbench::detail::TileRect;
using Sizes = std::initializer_list<std::size_t>;

namespace {

constexpr std::size_t mebi = std::size_t{1} << 20U;

std::string describe(const TilePlanRequest& request) {
    return std::to_string(request.width) + "x" + std::to_string(request.height) + ", margin " +
           std::to_string(request.margin) + ", limit " + std::to_string(request.max_padded_pixels);
}

std::string describe(const TileRect& rect) {
    return "(" + std::to_string(rect.x) + ", " + std::to_string(rect.y) + ", " +
           std::to_string(rect.width) + "x" + std::to_string(rect.height) + ")";
}

/// The range [begin, end) of an axis of the given extent grown by margin on both sides and
/// clipped to the axis, as [first, last).
struct Range {
    std::size_t first;
    std::size_t last;
};

Range grown(std::size_t begin, std::size_t end, std::size_t margin, std::size_t extent) {
    return {begin >= margin ? begin - margin : 0, extent - end >= margin ? end + margin : extent};
}

/// The expected padded rectangle of a core.
TileRect expected_padded(const TileRect& core, const TilePlanRequest& request) {
    const Range x = grown(core.x, core.x + core.width, request.margin, request.width);
    const Range y = grown(core.y, core.y + core.height, request.margin, request.height);
    return {x.first, y.first, x.last - x.first, y.last - y.first};
}

/// Checks the structure of a plan by looking at its tiles only: the cores form a grid of
/// columns × rows in order (top to bottom, left to right) that covers the image without gaps or
/// overlaps; core sizes differ by at most one per axis; every padded rectangle is its core grown
/// by the margin and clipped to the image and has at most max_padded_pixels pixels; and the
/// plan's own totals agree with its tiles. Returns the first problem found, or an empty string.
std::string plan_problem(const TilePlan& plan) {
    const TilePlanRequest& request = plan.request();
    const std::size_t columns = plan.columns();
    const std::size_t rows = plan.rows();
    if (columns == 0 || rows == 0 || plan.size() != columns * rows) {
        return "bad grid size";
    }
    // Columns from the first row of tiles, rows from the first column.
    std::vector<TileRect> column_cores;
    for (std::size_t column = 0; column < columns; ++column) {
        column_cores.push_back(plan.tile(column).core);
    }
    std::vector<TileRect> row_cores;
    for (std::size_t row = 0; row < rows; ++row) {
        row_cores.push_back(plan.tile(row * columns).core);
    }
    std::size_t x = 0;
    std::size_t smallest_width = request.width;
    std::size_t largest_width = 0;
    for (const TileRect& core : column_cores) {
        if (core.x != x || core.width == 0) {
            return "columns do not follow each other at " + describe(core);
        }
        x += core.width;
        smallest_width = std::min(smallest_width, core.width);
        largest_width = std::max(largest_width, core.width);
    }
    std::size_t y = 0;
    std::size_t smallest_height = request.height;
    std::size_t largest_height = 0;
    for (const TileRect& core : row_cores) {
        if (core.y != y || core.height == 0) {
            return "rows do not follow each other at " + describe(core);
        }
        y += core.height;
        smallest_height = std::min(smallest_height, core.height);
        largest_height = std::max(largest_height, core.height);
    }
    if (x != request.width || y != request.height) {
        return "the cores do not end at the edges of the image";
    }
    if (largest_width - smallest_width > 1 || largest_height - smallest_height > 1) {
        return "core sizes differ by more than one";
    }

    std::uint64_t copied = 0;
    std::size_t largest_padded = 0;
    for (std::size_t index = 0; index < plan.size(); ++index) {
        const Tile tile = plan.tile(index);
        const TileRect& column = column_cores[index % columns];
        const TileRect& row = row_cores[index / columns];
        if (tile.core != TileRect{column.x, row.y, column.width, row.height}) {
            return "tile " + std::to_string(index) + " is out of order: " + describe(tile.core);
        }
        if (tile.padded != expected_padded(tile.core, request)) {
            return "tile " + std::to_string(index) + " has the padded rectangle " +
                   describe(tile.padded) + " for the core " + describe(tile.core);
        }
        if (tile.padded.pixel_count() > request.max_padded_pixels) {
            return "tile " + std::to_string(index) + " exceeds the limit";
        }
        copied += tile.padded.pixel_count();
        largest_padded = std::max(largest_padded, tile.padded.pixel_count());
    }
    if (copied != plan.copied_pixels() || largest_padded != plan.largest_padded_pixels()) {
        return "the totals of the plan do not match its tiles";
    }
    return {};
}

/// Counts for every pixel how many cores contain it; returns whether every count is 1.
bool cores_cover_each_pixel_once(const TilePlan& plan) {
    const std::size_t width = plan.request().width;
    std::vector<int> counts(width * plan.request().height, 0);
    for (const Tile& tile : plan.tiles()) {
        for (std::size_t y = tile.core.y; y < tile.core.y + tile.core.height; ++y) {
            for (std::size_t x = tile.core.x; x < tile.core.x + tile.core.width; ++x) {
                ++counts[y * width + x];
            }
        }
    }
    return std::all_of(counts.begin(), counts.end(), [](int count) { return count == 1; });
}

/// One axis split part by part, as the planning rule describes it: parts whose sizes differ by
/// at most one, larger parts first, each grown by the margin and clipped to the axis.
struct NaiveSplit {
    std::size_t largest = 0; // largest padded length
    std::uint64_t sum = 0;   // sum of the padded lengths
};

NaiveSplit naive_split(std::size_t extent, std::size_t parts, std::size_t margin) {
    NaiveSplit split;
    std::size_t begin = 0;
    for (std::size_t i = 0; i < parts; ++i) {
        const std::size_t size = extent / parts + (i < extent % parts ? 1 : 0);
        const Range padded = grown(begin, begin + size, margin, extent);
        split.largest = std::max(split.largest, padded.last - padded.first);
        split.sum += padded.last - padded.first;
        begin += size;
    }
    return split;
}

/// All splits of an axis, index = number of parts (index 0 unused).
std::vector<NaiveSplit> all_splits(std::size_t extent, std::size_t margin) {
    std::vector<NaiveSplit> splits(extent + 1);
    for (std::size_t parts = 1; parts <= extent; ++parts) {
        splits[parts] = naive_split(extent, parts, margin);
    }
    return splits;
}

struct Shape {
    std::size_t columns = 0;
    std::size_t rows = 0;
    std::uint64_t copied = 0;
    std::uint64_t tiles = 0;
};

/// The planning rule of plan_tiles, implemented directly from its description in the header.
Shape reference_shape(const TilePlanRequest& request) {
    const auto horizontal = all_splits(request.width, request.margin);
    const auto vertical = all_splits(request.height, request.margin);
    const std::size_t limit = request.max_padded_pixels;

    // The smallest feasible number of rows for a padded width, or 0.
    const auto rows_for = [&](std::size_t padded_width) -> std::size_t {
        for (std::size_t rows = 1; rows <= request.height; ++rows) {
            if (padded_width * vertical[rows].largest <= limit) {
                return rows;
            }
        }
        return 0;
    };
    const auto shape = [&](std::size_t columns) {
        Shape result;
        result.rows = rows_for(horizontal[columns].largest);
        if (result.rows != 0) {
            result.columns = columns;
            result.copied = horizontal[columns].sum * vertical[result.rows].sum;
            result.tiles = columns * result.rows;
        }
        return result;
    };

    Shape best;
    std::size_t record = std::numeric_limits<std::size_t>::max();
    for (std::size_t columns = 1; columns <= request.width; ++columns) {
        if (horizontal[columns].largest >= record) {
            continue; // not smaller than with fewer columns
        }
        record = horizontal[columns].largest;
        const Shape candidate = shape(columns);
        if (candidate.rows != 0 &&
            (best.rows == 0 || candidate.copied < best.copied ||
             (candidate.copied == best.copied && candidate.tiles < best.tiles))) {
            best = candidate;
        }
        if (candidate.rows == 1) {
            break;
        }
    }
    const Shape strips = shape(1);
    if (strips.rows != 0 && strips.copied * 8 <= best.copied * 9 &&
        strips.tiles * 8 <= best.tiles * 9) {
        best = strips;
    }
    return best;
}

/// The fewest pixels any feasible grid of balanced splits with at most the given numbers of
/// columns and rows copies.
std::uint64_t fewest_copied(const TilePlanRequest& request, std::size_t most_columns,
                            std::size_t most_rows) {
    std::vector<NaiveSplit> horizontal;
    for (std::size_t columns = 1; columns <= std::min(most_columns, request.width); ++columns) {
        horizontal.push_back(naive_split(request.width, columns, request.margin));
    }
    std::vector<NaiveSplit> vertical;
    for (std::size_t rows = 1; rows <= std::min(most_rows, request.height); ++rows) {
        vertical.push_back(naive_split(request.height, rows, request.margin));
    }
    std::uint64_t fewest = std::numeric_limits<std::uint64_t>::max();
    for (const NaiveSplit& columns : horizontal) {
        for (const NaiveSplit& rows : vertical) {
            if (std::uint64_t{columns.largest} * rows.largest <= request.max_padded_pixels) {
                fewest = std::min(fewest, columns.sum * rows.sum);
            }
        }
    }
    return fewest;
}

} // namespace

TEST_CASE("tile plans of small images have every property, exhaustively", "[tiling]") {
    std::size_t plans = 0;
    std::size_t failures = 0;
    std::string first_failure;
    double worst_ratio = 1.0;
    for (std::size_t width = 1; width <= 11; ++width) {
        for (std::size_t height = 1; height <= 11; ++height) {
            for (const std::size_t margin : Sizes{0, 1, 2, 3, 4, 7, 40}) {
                const std::uint64_t smallest = smallest_tile_limit(width, height, margin);
                const std::size_t limit_end = width * height + 3;
                for (std::size_t limit = smallest; limit <= limit_end; ++limit) {
                    const TilePlanRequest request{width, height, margin, limit};
                    const TilePlan plan = plan_tiles(request);
                    ++plans;
                    std::string problem = plan_problem(plan);
                    if (problem.empty() && !cores_cover_each_pixel_once(plan)) {
                        problem = "a pixel is not in exactly one core";
                    }
                    const Shape expected = reference_shape(request);
                    if (problem.empty() &&
                        (plan.columns() != expected.columns || plan.rows() != expected.rows)) {
                        problem = std::to_string(plan.columns()) + "x" +
                                  std::to_string(plan.rows()) + " tiles instead of " +
                                  std::to_string(expected.columns) + "x" +
                                  std::to_string(expected.rows);
                    }
                    if (problem.empty() && limit >= width * height && plan.size() != 1) {
                        problem = "more than one tile although the image fits";
                    }
                    // However the rule chose, no grid copies much less.
                    const std::uint64_t fewest = fewest_copied(request, width, height);
                    worst_ratio = std::max(worst_ratio, static_cast<double>(plan.copied_pixels()) /
                                                            static_cast<double>(fewest));
                    if (problem.empty() && plan.copied_pixels() * 8 > fewest * 9) {
                        problem = "copies " + std::to_string(plan.copied_pixels()) +
                                  " pixels where " + std::to_string(fewest) + " are possible";
                    }
                    if (!problem.empty()) {
                        ++failures;
                        if (first_failure.empty()) {
                            first_failure = describe(request) + ": " + problem;
                        }
                    }
                }
                if (smallest > 1) {
                    CHECK_THROWS_AS(plan_tiles({width, height, margin, smallest - 1}),
                                    std::invalid_argument);
                }
            }
        }
    }
    INFO(first_failure);
    INFO("worst ratio of copied pixels to the fewest possible: " << worst_ratio);
    CHECK(plans > 10000);
    CHECK(failures == 0);
}

TEST_CASE("tile plans of larger odd sizes follow the rule", "[tiling]") {
    // Sizes where the margin is comparable to the parts, so that clipping at the edges decides.
    std::size_t failures = 0;
    std::string first_failure;
    for (const std::size_t width : Sizes{1, 2, 17, 61, 100, 129}) {
        for (const std::size_t height : Sizes{1, 3, 31, 64, 97}) {
            for (const std::size_t margin : Sizes{0, 1, 5, 16, 33}) {
                const std::size_t smallest = smallest_tile_limit(width, height, margin);
                for (const std::size_t limit :
                     Sizes{smallest, smallest + 1, smallest * 2 - 1, smallest * 3, smallest * 7 + 5,
                           width * height / 3 + 1, width * height / 2, width * height - 1,
                           width * height, width * height * 4}) {
                    if (limit < smallest) {
                        continue;
                    }
                    const TilePlanRequest request{width, height, margin, limit};
                    const TilePlan plan = plan_tiles(request);
                    std::string problem = plan_problem(plan);
                    const Shape expected = reference_shape(request);
                    if (problem.empty() &&
                        (plan.columns() != expected.columns || plan.rows() != expected.rows)) {
                        problem = std::to_string(plan.columns()) + "x" +
                                  std::to_string(plan.rows()) + " tiles instead of " +
                                  std::to_string(expected.columns) + "x" +
                                  std::to_string(expected.rows);
                    }
                    if (problem.empty() && !cores_cover_each_pixel_once(plan)) {
                        problem = "a pixel is not in exactly one core";
                    }
                    if (!problem.empty()) {
                        ++failures;
                        if (first_failure.empty()) {
                            first_failure = describe(request) + ": " + problem;
                        }
                    }
                }
            }
        }
    }
    INFO(first_failure);
    CHECK(failures == 0);
}

TEST_CASE("tile plans depend only on the request", "[tiling]") {
    const TilePlanRequest request{1234, 777, 9, 40000};
    const TilePlan first = plan_tiles(request);
    const TilePlan second = plan_tiles(request);
    CHECK(first.tiles() == second.tiles());
    CHECK(first.columns() == second.columns());
    CHECK(first.rows() == second.rows());
}

TEST_CASE("a tile plan has one tile when the image fits", "[tiling]") {
    const std::size_t margin = GENERATE(as<std::size_t>{}, 0, 1, 64, 100000);
    const TilePlan plan = plan_tiles({300, 200, margin, 60000});
    REQUIRE(plan.size() == 1);
    const Tile tile = plan.tile(0);
    CHECK(tile.core == TileRect{0, 0, 300, 200});
    CHECK(tile.padded == TileRect{0, 0, 300, 200});
    CHECK(plan.copied_pixels() == 60000);
}

TEST_CASE("tile plans prefer full-width strips unless margins dominate", "[tiling]") {
    SECTION("strips when they copy hardly more") {
        // A strip of 1000 rows with 8 rows of margin on either side fits 10^7 pixels.
        const TilePlan plan = plan_tiles({9576, 6388, 8, 10'000'000});
        CHECK(plan.columns() == 1);
        CHECK(plan_problem(plan).empty());
        CHECK(plan.tile(0).padded.width == 9576);
    }
    SECTION("a grid when strips would be thin compared with their margins") {
        // With 1 Mi pixels a full-width strip has at most 109 rows, fewer than an inner strip of
        // one row with 64 rows of margin on either side: strips are impossible. With 4 Mi pixels
        // strips of at most 438 rows would have cores of about 305 rows and copy about 40 % more
        // than the image; the grid copies about 11 % more.
        CHECK(plan_tiles({9576, 6388, 64, mebi}).columns() > 1);
        const TilePlan plan = plan_tiles({9576, 6388, 64, 4 * mebi});
        CHECK(plan.columns() > 1);
        CHECK(plan_problem(plan).empty());
        CHECK(static_cast<double>(plan.copied_pixels()) < 1.12 * 9576.0 * 6388.0);
    }
    SECTION("no margin: strips whenever they need few more tiles") {
        const TilePlan plan = plan_tiles({9576, 6388, 0, mebi});
        CHECK(plan.columns() == 1);
        CHECK(plan.copied_pixels() == std::uint64_t{9576} * 6388);
    }
}

TEST_CASE("tile plans of typical images copy little more than necessary", "[tiling]") {
    // A 26-megapixel and a 61-megapixel sensor.
    const std::size_t width = GENERATE(as<std::size_t>{}, 6248, 9576);
    const std::size_t height = width == 6248 ? 4176 : 6388;
    const std::size_t margin = GENERATE(as<std::size_t>{}, 0, 8, 64, 512);
    const std::size_t limit = GENERATE(1 * mebi, 4 * mebi, 16 * mebi, 64 * mebi, 256 * mebi);
    const TilePlanRequest request{width, height, margin, limit};
    CAPTURE(width, height, margin, limit);

    if (limit < smallest_tile_limit(width, height, margin)) {
        // Only a margin of 512 with 1 Mi pixels: 1025 × 1025 pixels are needed.
        CHECK(margin == 512);
        CHECK(limit == mebi);
        CHECK_THROWS_AS(plan_tiles(request), std::invalid_argument);
        return;
    }
    const TilePlan plan = plan_tiles(request);
    INFO(plan_problem(plan));
    CHECK(plan_problem(plan).empty());
    CAPTURE(plan.columns(), plan.rows(), plan.copied_pixels());

    const std::uint64_t pixels = std::uint64_t{width} * height;
    if (margin == 0) {
        CHECK(plan.copied_pixels() == pixels);
    }
    if (limit >= pixels) {
        CHECK(plan.size() == 1);
    }
    // No grid of up to 128 × 128 tiles, which includes the best ones here, copies much less.
    const std::uint64_t fewest = fewest_copied(request, 128, 128);
    CHECK((plan.copied_pixels() <= fewest || plan.copied_pixels() - fewest <= fewest / 8));
    // The tiles are not much smaller than the limit allows: halving the number of tiles in
    // either direction would not fit.
    if (plan.size() > 1) {
        const std::uint64_t ideal_tiles = (pixels + limit - 1) / limit;
        CAPTURE(ideal_tiles);
        if (margin <= 64) {
            CHECK(plan.size() <= 2 * ideal_tiles + 2);
        }
    }
}

TEST_CASE("tile plans of a very large image", "[tiling]") {
    if constexpr (sizeof(std::size_t) < 8) {
        SKIP("needs a 64-bit std::size_t");
    }
    const std::size_t side = 200'000;
    const std::size_t margin = GENERATE(as<std::size_t>{}, 0, 64, 512);
    const std::size_t limit = GENERATE(mebi, 16 * mebi, 256 * mebi);
    const TilePlanRequest request{side, side, margin, limit};
    CAPTURE(margin, limit);
    if (margin == 512 && limit == mebi) {
        CHECK_THROWS_AS(plan_tiles(request), std::invalid_argument);
        return;
    }
    const TilePlan plan = plan_tiles(request);
    CAPTURE(plan.columns(), plan.rows(), plan.copied_pixels());
    INFO(plan_problem(plan));
    CHECK(plan_problem(plan).empty());
    const std::uint64_t pixels = std::uint64_t{side} * side;
    CHECK(plan.copied_pixels() >= pixels);
    CHECK(static_cast<double>(plan.copied_pixels()) <
          (margin == 0 ? 1.0 : (margin == 64 ? 1.4 : 2.5)) * static_cast<double>(pixels) + 1.0);
}

TEST_CASE("tile plans at the limits of size arithmetic", "[tiling]") {
    const std::size_t maximum = std::numeric_limits<std::size_t>::max();

    SECTION("an image whose pixel count cannot be represented") {
        CHECK_THROWS_AS(plan_tiles({maximum, 2, 0, mebi}), std::length_error);
        CHECK_THROWS_AS(plan_tiles({maximum / 2 + 1, maximum / 2 + 1, 0, maximum}),
                        std::length_error);
    }
    SECTION("a margin and a limit far beyond the image") {
        const TilePlan plan = plan_tiles({5, 3, maximum, maximum});
        CHECK(plan.size() == 1);
        CHECK(plan.copied_pixels() == 15);
        CHECK(smallest_tile_limit(5, 3, maximum) == 15);
    }
    SECTION("a very long single row") {
        if constexpr (sizeof(std::size_t) < 8) {
            SKIP("needs a 64-bit std::size_t");
        }
        const std::size_t width = std::size_t{1} << (sizeof(std::size_t) < 8 ? 20U : 40U);
        const TilePlan plan = plan_tiles({width, 1, 3, std::size_t{1} << 28U});
        CHECK(plan.rows() == 1);
        CHECK(plan.columns() == 4097); // 2^40 / 4097 + 6 <= 2^28 < 2^40 / 4096 + 6
        CHECK(plan.largest_padded_pixels() <= std::size_t{1} << 28U);
        CHECK(plan.copied_pixels() == width + 6 * 4096);
        const Tile last = plan.tile(plan.size() - 1);
        CHECK(last.core.x + last.core.width == width);
        CHECK(last.padded.x + last.padded.width == width);
    }
    SECTION("smallest_tile_limit saturates") {
        CHECK(smallest_tile_limit(maximum, maximum, maximum) ==
              std::numeric_limits<std::uint64_t>::max());
        CHECK(smallest_tile_limit(1000, 1000, 2) == 25);
        CHECK(smallest_tile_limit(1000, 3, 2) == 15);
    }
}

TEST_CASE("tile plans reject impossible requests", "[tiling]") {
    CHECK_THROWS_AS(plan_tiles({0, 10, 0, 100}), std::invalid_argument);
    CHECK_THROWS_AS(plan_tiles({10, 0, 0, 100}), std::invalid_argument);
    CHECK_THROWS_AS(plan_tiles({10, 10, 0, 0}), std::invalid_argument);
    CHECK_THROWS_AS(plan_tiles({100, 100, 8, 288}), std::invalid_argument);
    CHECK_NOTHROW(plan_tiles({100, 100, 8, 289}));
    CHECK_NOTHROW(plan_tiles({10, 10, 0, 1}));
    try {
        (void)plan_tiles({100, 100, 8, 288});
        FAIL("no exception");
    } catch (const std::invalid_argument& error) {
        const std::string message = error.what();
        CHECK(message.find("288") != std::string::npos);
        CHECK(message.find("289") != std::string::npos);
    }
    const TilePlan plan = plan_tiles({10, 10, 0, 10});
    CHECK_THROWS_AS(plan.tile(plan.size()), std::out_of_range);
}

// --- Copying ---------------------------------------------------------------------------------

namespace {

/// Whether a buffer holds exactly (bit for bit) the rectangle of the image.
bool buffer_matches(const Image& image, const TileRect& rect, std::span<const float> buffer) {
    std::size_t index = 0;
    for (std::size_t channel = 0; channel < image.channels(); ++channel) {
        for (std::size_t y = rect.y; y < rect.y + rect.height; ++y) {
            for (std::size_t x = rect.x; x < rect.x + rect.width; ++x) {
                if (std::bit_cast<std::uint32_t>(image.at(x, y, channel)) !=
                    std::bit_cast<std::uint32_t>(buffer[index])) {
                    return false;
                }
                ++index;
            }
        }
    }
    return index == buffer.size();
}

/// An image with special values at its corners and edges: NaN with payloads (quiet and
/// signalling), infinities, -0, subnormal and extreme numbers.
Image special_image(std::size_t width, std::size_t height, std::size_t channels) {
    Image image = starbench::test::varied_image(width, height, channels, 7);
    const std::vector<float> specials{
        std::bit_cast<float>(std::uint32_t{0x7fc12345}), // quiet NaN with payload
        std::bit_cast<float>(std::uint32_t{0x7f800001}), // signalling NaN
        std::bit_cast<float>(std::uint32_t{0xffc00007}), // negative NaN with payload
        std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),
        -0.0F,
        std::numeric_limits<float>::denorm_min(),
        -std::numeric_limits<float>::max(),
    };
    std::size_t next = 0;
    for (std::size_t channel = 0; channel < channels; ++channel) {
        for (const std::size_t x : {std::size_t{0}, width / 2, width - 1}) {
            for (const std::size_t y : {std::size_t{0}, height / 2, height - 1}) {
                image.at(x, y, channel) = specials[next++ % specials.size()];
            }
        }
    }
    return image;
}

ExecutionContext with_threads(unsigned threads) {
    ExecutionContext context;
    context.thread_limit = threads;
    return context;
}

/// The process of the simulated tiled pass: the sum of the samples of the window of
/// (2 margin + 1)² pixels around a pixel, clipped to the image, taken row by row from the top
/// and from the left, so that the order of the additions is the same for the whole image and
/// for a tile. The samples come from a rectangle `held` of one channel; ok is cleared if the
/// window reaches outside it.
float window_sum(std::span<const float> plane, const TileRect& held, std::size_t image_width,
                 std::size_t image_height, std::size_t x, std::size_t y, std::size_t margin,
                 bool& ok) {
    const std::size_t left = x >= margin ? x - margin : 0;
    const std::size_t top = y >= margin ? y - margin : 0;
    const std::size_t right = std::min(x + margin + 1, image_width);
    const std::size_t bottom = std::min(y + margin + 1, image_height);
    if (left < held.x || top < held.y || right > held.x + held.width ||
        bottom > held.y + held.height) {
        ok = false;
        return 0.0F;
    }
    float sum = 0.0F;
    for (std::size_t row = top; row < bottom; ++row) {
        for (std::size_t column = left; column < right; ++column) {
            sum += plane[(row - held.y) * held.width + (column - held.x)];
        }
    }
    return sum;
}

} // namespace

TEST_CASE("gather and scatter copy tiles exactly", "[tiling]") {
    const std::size_t channels = GENERATE(as<std::size_t>{}, 1, 3);
    const std::size_t width = GENERATE(as<std::size_t>{}, 1, 7, 33);
    const std::size_t height = GENERATE(as<std::size_t>{}, 1, 5, 18);
    const unsigned threads = GENERATE(1U, 0U);
    CAPTURE(channels, width, height, threads);
    const ExecutionContext context = with_threads(threads);
    const Image image = special_image(width, height, channels);

    // Rectangles at the corners and edges, in the middle, of full width and full height.
    std::vector<TileRect> rects{{0, 0, width, height},
                                {0, 0, 1, 1},
                                {width - 1, height - 1, 1, 1},
                                {0, height / 2, width, height - height / 2},
                                {width / 2, 0, width - width / 2, height},
                                {width / 3, height / 3, width - width / 3, 1}};
    if (width > 2 && height > 2) {
        rects.push_back({1, 1, width - 2, height - 2});
    }
    for (const TileRect& rect : rects) {
        CAPTURE(describe(rect));
        std::vector<float> buffer(tile_buffer_size(rect, channels));
        gather_tile(image, rect, buffer, context);
        CHECK(buffer_matches(image, rect, buffer));

        // Back into an image of other values: exactly the rectangle changes.
        Image target(width, height, channels);
        std::fill(target.samples().begin(), target.samples().end(), -5.0F);
        scatter_tile(buffer, rect, rect, target, context);
        bool ok = true;
        for (std::size_t c = 0; c < channels; ++c) {
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    const bool in = x >= rect.x && x < rect.x + rect.width && y >= rect.y &&
                                    y < rect.y + rect.height;
                    const float expected = in ? image.at(x, y, c) : -5.0F;
                    ok = ok && std::bit_cast<std::uint32_t>(target.at(x, y, c)) ==
                                   std::bit_cast<std::uint32_t>(expected);
                }
            }
        }
        CHECK(ok);
    }
}

TEST_CASE("gather and scatter of every tile reproduce the image", "[tiling]") {
    const std::size_t channels = GENERATE(as<std::size_t>{}, 1, 3);
    const std::size_t margin = GENERATE(as<std::size_t>{}, 0, 1, 4, 11);
    const std::size_t width = GENERATE(as<std::size_t>{}, 23, 64);
    const std::size_t height = GENERATE(as<std::size_t>{}, 17, 40);
    const int limit_kind = GENERATE(0, 1, 2);
    CAPTURE(channels, margin, width, height, limit_kind);
    const Image image = special_image(width, height, channels);
    // From the smallest possible limit to one where the image fits.
    const std::size_t smallest = smallest_tile_limit(width, height, margin);
    const std::size_t max_padded =
        limit_kind == 0 ? smallest : (limit_kind == 1 ? smallest * 4 + 3 : width * height);
    const TilePlan plan = plan_tiles({width, height, margin, max_padded});
    CAPTURE(plan.columns(), plan.rows());

    SECTION("round trip") {
        Image copy(width, height, channels);
        std::fill(copy.samples().begin(), copy.samples().end(), 1234.0F);
        std::vector<float> buffer;
        for (const Tile& tile : plan.tiles()) {
            buffer.resize(tile_buffer_size(tile.padded, channels));
            gather_tile(image, tile.padded, buffer);
            scatter_tile(buffer, tile.padded, tile.core, copy);
        }
        copy.metadata() = image.metadata();
        CHECK(starbench::test::identical(copy, image));
    }

    SECTION("a simulated tiled pass gives the result of the whole image") {
        const TileRect whole{0, 0, width, height};
        Image expected(width, height, channels);
        bool ok = true;
        for (std::size_t c = 0; c < channels; ++c) {
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    expected.at(x, y, c) =
                        window_sum(image.plane(c), whole, width, height, x, y, margin, ok);
                }
            }
        }
        REQUIRE(ok);

        Image result(width, height, channels);
        std::fill(result.samples().begin(), result.samples().end(), -1.0F);
        std::vector<float> input;
        std::vector<float> output;
        for (const Tile& tile : plan.tiles()) {
            const TileRect& held = tile.padded;
            const std::size_t plane_size = held.pixel_count();
            input.resize(tile_buffer_size(held, channels));
            gather_tile(image, held, input, with_threads(2));
            // Only the core of the output is computed; the rest stays at a value that would
            // show if it were scattered.
            output.assign(input.size(), 999.0F);
            for (std::size_t c = 0; c < channels; ++c) {
                const std::span<const float> plane(input.data() + c * plane_size, plane_size);
                for (std::size_t y = tile.core.y; y < tile.core.y + tile.core.height; ++y) {
                    for (std::size_t x = tile.core.x; x < tile.core.x + tile.core.width; ++x) {
                        output[c * plane_size + (y - held.y) * held.width + (x - held.x)] =
                            window_sum(plane, held, width, height, x, y, margin, ok);
                    }
                }
            }
            scatter_tile(output, held, tile.core, result, with_threads(2));
        }
        CHECK(ok); // every window lay inside the padded rectangle
        CHECK(starbench::test::identical(result, expected));
    }
}

TEST_CASE("gather and scatter of large tiles use several threads with the same result",
          "[tiling]") {
    // 3 × 2053 × 1031 samples: several copy blocks per channel, and blocks that span the end of
    // one channel and the start of the next.
    const Image image = starbench::test::varied_image(2053, 1031, 3, 3);
    const TileRect full_width{0, 5, 2053, 1020};
    const TileRect inner{7, 3, 2031, 1027};
    for (const TileRect& rect : {full_width, inner}) {
        CAPTURE(describe(rect));
        std::vector<float> single(tile_buffer_size(rect, 3));
        gather_tile(image, rect, single, with_threads(1));
        CHECK(buffer_matches(image, rect, single));
        for (const unsigned threads : {2U, 4U, 0U}) {
            CAPTURE(threads);
            std::vector<float> buffer(single.size(), 0.0F);
            gather_tile(image, rect, buffer, with_threads(threads));
            CHECK(std::memcmp(buffer.data(), single.data(), buffer.size() * sizeof(float)) == 0);

            Image target(2053, 1031, 3);
            scatter_tile(buffer, rect, rect, target, with_threads(threads));
            std::vector<float> back(single.size());
            gather_tile(target, rect, back, with_threads(1));
            CHECK(std::memcmp(back.data(), single.data(), back.size() * sizeof(float)) == 0);
        }
    }
}

TEST_CASE("tiles copied in parts give what gather and scatter give", "[tiling]") {
    const std::size_t channels = GENERATE(as<std::size_t>{}, 1, 3);
    const std::size_t width = GENERATE(as<std::size_t>{}, 1, 7, 33);
    const std::size_t height = GENERATE(as<std::size_t>{}, 1, 5, 18);
    CAPTURE(channels, width, height);
    const Image image = special_image(width, height, channels);
    std::vector<TileRect> rects{{0, 0, width, height},
                                {0, 0, 1, 1},
                                {0, height / 2, width, height - height / 2},
                                {width / 2, 0, width - width / 2, height},
                                {width / 3, height / 3, width - width / 3, 1}};
    if (width > 2 && height > 2) {
        rects.push_back({1, 1, width - 2, height - 2});
    }
    for (const TileRect& rect : rects) {
        CAPTURE(describe(rect));
        const std::size_t size = tile_buffer_size(rect, channels);
        std::vector<float> whole(size);
        gather_tile(image, rect, whole);
        // Parts of every length from 1 to beyond a plane, which start and end anywhere in a row.
        for (const std::size_t part_size : {std::size_t{1}, std::size_t{2}, std::size_t{5},
                                            rect.width + 1, rect.pixel_count() + 3, size}) {
            CAPTURE(part_size);
            std::vector<float> parts(size, -7.0F);
            Image target(width, height, channels);
            std::fill(target.samples().begin(), target.samples().end(), -5.0F);
            for (std::size_t first = 0; first < size; first += part_size) {
                const std::size_t count = std::min(part_size, size - first);
                gather_tile_part(image, rect, first, std::span(parts).subspan(first, count));
                scatter_tile_part(std::span<const float>(whole).subspan(first, count), first, rect,
                                  target);
            }
            CHECK(std::memcmp(parts.data(), whole.data(), size * sizeof(float)) == 0);
            std::vector<float> back(size);
            gather_tile(target, rect, back);
            CHECK(std::memcmp(back.data(), whole.data(), size * sizeof(float)) == 0);
            // Nothing outside the rectangle changed.
            std::size_t changed_outside = 0;
            for (std::size_t c = 0; c < channels; ++c) {
                for (std::size_t y = 0; y < height; ++y) {
                    for (std::size_t x = 0; x < width; ++x) {
                        const bool in = x >= rect.x && x < rect.x + rect.width && y >= rect.y &&
                                        y < rect.y + rect.height;
                        changed_outside += !in && target.at(x, y, c) != -5.0F ? 1U : 0U;
                    }
                }
            }
            CHECK(changed_outside == 0);
        }
    }
}

TEST_CASE("copies of parts of tiles reject parts outside the tile", "[tiling]") {
    Image image(10, 8, 3);
    const TileRect rect{6, 6, 4, 2};
    std::vector<float> part(5);
    CHECK_NOTHROW(gather_tile_part(image, rect, 19, part));
    CHECK_NOTHROW(scatter_tile_part(part, 19, rect, image));
    CHECK_THROWS_AS(gather_tile_part(image, rect, 20, part), std::invalid_argument);
    CHECK_THROWS_AS(scatter_tile_part(part, 20, rect, image), std::invalid_argument);
    CHECK_THROWS_AS(gather_tile_part(image, rect, std::numeric_limits<std::size_t>::max(), part),
                    std::invalid_argument);
    CHECK_THROWS_AS(gather_tile_part(image, TileRect{7, 6, 4, 2}, 0, part), std::invalid_argument);
    CHECK_THROWS_AS(scatter_tile_part(part, 0, TileRect{0, 0, 0, 2}, image), std::invalid_argument);
}

TEST_CASE("gather and scatter reject wrong arguments", "[tiling]") {
    Image image(10, 8, 3);
    const std::size_t maximum = std::numeric_limits<std::size_t>::max();
    std::vector<float> buffer(3 * 4 * 2);
    const TileRect rect{6, 6, 4, 2};

    CHECK_NOTHROW(gather_tile(image, rect, buffer));
    CHECK_NOTHROW(scatter_tile(buffer, rect, rect, image));

    SECTION("rectangles outside the image or empty") {
        for (const TileRect& bad :
             {TileRect{7, 6, 4, 2}, TileRect{6, 7, 4, 2}, TileRect{10, 0, 1, 1},
              TileRect{0, 8, 1, 1}, TileRect{maximum, 0, 2, 1}, TileRect{1, 0, maximum, 1},
              TileRect{0, 0, 0, 2}, TileRect{0, 0, 3, 0}}) {
            CAPTURE(describe(bad));
            std::vector<float> fitting(3 * std::min<std::size_t>(bad.pixel_count(), 1000));
            CHECK_THROWS_AS(gather_tile(image, bad, fitting), std::invalid_argument);
            CHECK_THROWS_AS(scatter_tile(fitting, bad, bad, image), std::invalid_argument);
        }
    }
    SECTION("a buffer of the wrong size") {
        std::vector<float> small(buffer.size() - 1);
        std::vector<float> large(buffer.size() + 1);
        CHECK_THROWS_AS(gather_tile(image, rect, small), std::invalid_argument);
        CHECK_THROWS_AS(gather_tile(image, rect, large), std::invalid_argument);
        CHECK_THROWS_AS(scatter_tile(small, rect, rect, image), std::invalid_argument);
        CHECK_THROWS_AS(scatter_tile(large, rect, rect, image), std::invalid_argument);
    }
    SECTION("a core outside the buffer rectangle or empty") {
        CHECK_THROWS_AS(scatter_tile(buffer, rect, TileRect{5, 6, 2, 2}, image),
                        std::invalid_argument);
        CHECK_THROWS_AS(scatter_tile(buffer, rect, TileRect{6, 5, 2, 2}, image),
                        std::invalid_argument);
        CHECK_THROWS_AS(scatter_tile(buffer, rect, TileRect{8, 6, 3, 2}, image),
                        std::invalid_argument);
        CHECK_THROWS_AS(scatter_tile(buffer, rect, TileRect{6, 7, 1, 2}, image),
                        std::invalid_argument);
        CHECK_THROWS_AS(scatter_tile(buffer, rect, TileRect{6, 6, 0, 2}, image),
                        std::invalid_argument);
        CHECK_NOTHROW(scatter_tile(buffer, rect, TileRect{9, 7, 1, 1}, image));
    }
    SECTION("a buffer that overlaps the image") {
        const std::span<float> inside = image.samples().subspan(100, buffer.size());
        CHECK_THROWS_AS(gather_tile(image, rect, inside), std::invalid_argument);
        CHECK_THROWS_AS(scatter_tile(inside, rect, rect, image), std::invalid_argument);
    }
    SECTION("an empty image") {
        Image empty;
        CHECK_THROWS_AS(gather_tile(empty, TileRect{0, 0, 1, 1}, std::span<float>(buffer)),
                        std::invalid_argument);
    }
    SECTION("buffer sizes") {
        CHECK(tile_buffer_size(rect, 3) == 24);
        CHECK(tile_buffer_size(TileRect{0, 0, 0, 5}, 3) == 0);
        CHECK_THROWS_AS(tile_buffer_size(TileRect{0, 0, maximum, 2}, 1), std::length_error);
        CHECK_THROWS_AS(tile_buffer_size(TileRect{0, 0, maximum / 2, 1}, 3), std::length_error);
    }
}
