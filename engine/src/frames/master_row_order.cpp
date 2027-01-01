// SPDX-License-Identifier: GPL-3.0-or-later

// Which way up masters lie (frames/master_row_order.h).
//
// A hot pixel stands out from its neighbours at the same place of the sensor in the dark and in the
// light. So the light is looked at where each hot pixel of the dark lies, and where it would lie
// with the rows turned round. At each of these places the sample is taken as the difference from
// the median of its neighbours, and compared with the sample a few columns beside it. Where no hot
// pixels lie, each of the two is the larger one as often as the other. That is the sign test for
// paired samples (W. J. Dixon and A. M. Mood, "The statistical sign test", Journal of the American
// Statistical Association 41 (1946), 557-566): of n pairs that differ, n+ one way and n- the other,
// (n+ - n-) / sqrt(n) has the mean 0 and the standard deviation 1. The order in which the places
// stand out from those beside them, one way or the other, is the right one: bright ones of a dark
// as well as cold ones of a defect map.
//
// In a calibrated light hot pixels can be holes, where too much was subtracted, have more noise
// than their neighbours, or less, where they were repaired. There the size of the difference
// counts, above or below. The comparison within the row keeps out what differs between the top and
// the bottom of the image, such as more noise towards a bright horizon or, in a raw colour frame,
// another colour.

#include "frames/master_row_order.h"

#include "frames/acquisition.h"
#include "io/format.h"
#include "process/parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include "frames/hot_pixel_strength.h"

namespace starbench::detail {

namespace {

/// Hot pixels stand out from their neighbours by more than this many robust standard deviations.
constexpr double hot_deviations = 10.0;
/// The strongest hot pixels looked up, at most, and the fewest that decide.
constexpr std::size_t most_hot_pixels = 4096;
constexpr std::size_t fewest_hot_pixels = 50;
/// The sign test decides from this many standard deviations: by chance once in 500 million.
constexpr double clear_deviations = 6.0;
/// The place a hot pixel is compared with, in columns to the right or the left: beyond its
/// neighbours, and of its colour in a raw colour frame.
constexpr std::size_t beside = 8;
/// The places of the other order stand out by less than this share of those of the right one.
constexpr double other_share = 0.5;
/// The frames looked at until one tells the order.
constexpr std::size_t most_frames = 5;
/// The neighbours: 2 pixels away, so that in a raw colour frame they have the pixel's own colour.
constexpr std::ptrdiff_t step = 2;
constexpr std::size_t fewest_neighbours = 3;
constexpr std::size_t rows_at_once = 64;
/// Samples above this share of the way from the middle one of their image to the largest may be
/// saturated.
constexpr double saturated_share = 0.9;

/// A plane of samples by rows.
struct Plane {
    std::span<const float> samples;
    std::size_t width = 0;
    std::size_t height = 0;

    /// The sample less the median of its neighbours; NaN without enough finite ones.
    [[nodiscard]] double residual(std::size_t x, std::size_t y) const {
        const double centre = samples[y * width + x];
        // In rising order.
        std::array<double, 8> values{};
        std::size_t count = 0;
        for (std::ptrdiff_t dy = -step; dy <= step; dy += step) {
            for (std::ptrdiff_t dx = -step; dx <= step; dx += step) {
                const std::ptrdiff_t nx = static_cast<std::ptrdiff_t>(x) + dx;
                const std::ptrdiff_t ny = static_cast<std::ptrdiff_t>(y) + dy;
                if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 ||
                    nx >= static_cast<std::ptrdiff_t>(width) ||
                    ny >= static_cast<std::ptrdiff_t>(height)) {
                    continue;
                }
                const double value =
                    samples[static_cast<std::size_t>(ny) * width + static_cast<std::size_t>(nx)];
                if (std::isfinite(value)) {
                    std::size_t place = count++;
                    for (; place > 0 && values[place - 1] > value; --place) {
                        values[place] = values[place - 1];
                    }
                    values[place] = value;
                }
            }
        }
        if (!std::isfinite(centre) || count < fewest_neighbours) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        return centre - 0.5 * (values[(count - 1) / 2] + values[count / 2]);
    }
};

struct HotPixel {
    double residual = 0.0;
    std::size_t x = 0;
    std::size_t y = 0;
};

/// A number that scatters with the place, another one for each (multiplicative hashing with the
/// golden ratio; D. E. Knuth, The Art of Computer Programming 3, section 6.4).
std::uint64_t scattered(const HotPixel& pixel) {
    return ((static_cast<std::uint64_t>(pixel.y) << 32U) ^ pixel.x) * 0x9e3779b97f4a7c15U;
}

/// The order by strength. Equal ones, as in a defect map, in an order that does not depend on the
/// threads and takes them from the whole image.
bool stronger(const HotPixel& a, const HotPixel& b) {
    if (a.residual != b.residual) {
        return a.residual > b.residual;
    }
    return scattered(a) < scattered(b);
}

/// Keeps the strongest hot pixels, at most most_hot_pixels of them, in no order.
void keep_strongest(std::vector<HotPixel>& pixels) {
    if (pixels.size() > most_hot_pixels) {
        std::nth_element(pixels.begin(),
                         pixels.begin() + static_cast<std::ptrdiff_t>(most_hot_pixels),
                         pixels.end(), stronger);
        pixels.resize(most_hot_pixels);
    }
}

/// Those with samples up to brightest only.
std::vector<HotPixel> hot_pixels(const Plane& dark, const ExecutionContext& context,
                                 double brightest = std::numeric_limits<double>::infinity());

/// The middle value, the upper one of an even number; values must not be empty.
double upper_middle(std::vector<double>& values) {
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

/// The level above which samples may be saturated (saturated_share). The middle sample is that of
/// at most about a million, evenly spaced.
double saturation_limit(std::span<const float> samples) {
    const std::size_t every = std::max<std::size_t>(1, samples.size() / 1000003);
    std::vector<double> some;
    some.reserve(samples.size() / every + 1);
    float largest = -std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (std::isfinite(samples[i])) {
            largest = std::max(largest, samples[i]);
            if (i % every == 0) {
                some.push_back(samples[i]);
            }
        }
    }
    if (some.empty()) {
        return largest;
    }
    const double level = upper_middle(some);
    return level + saturated_share * (static_cast<double>(largest) - level);
}

} // namespace

DarkHotPixels dark_hot_pixels(const Image& dark, const ExecutionContext& context) {
    DarkHotPixels found{dark.width(), dark.height(), dark.channels(), {}, false};
    if (dark.empty()) {
        return found;
    }
    // Left out before the strongest are chosen: a warm sensor can have more saturated pixels than
    // are kept.
    const double limit = saturation_limit(dark.samples());
    for (std::size_t c = 0; c < dark.channels(); ++c) {
        for (const HotPixel& pixel :
             hot_pixels({dark.plane(c), dark.width(), dark.height()}, context, limit)) {
            found.pixels.push_back({pixel.x, pixel.y, c, pixel.residual});
        }
    }
    found.enough = found.pixels.size() >= fewest_hot_pixels;
    return found;
}

std::optional<HotPixelStrength> hot_pixel_strength(const DarkHotPixels& dark, const Image& light) {
    if (!dark.enough || dark.width != light.width() || dark.height != light.height() ||
        dark.channels != light.channels()) {
        return std::nullopt;
    }
    const double limit = saturation_limit(light.samples());
    std::vector<double> ratios;
    for (const DarkHotPixel& pixel : dark.pixels) {
        const Plane plane{light.plane(pixel.channel), light.width(), light.height()};
        const double ratio = plane.residual(pixel.x, pixel.y) / pixel.residual;
        if (std::isfinite(ratio) && plane.samples[pixel.y * light.width() + pixel.x] <= limit) {
            ratios.push_back(ratio);
        }
    }
    if (ratios.size() < fewest_hot_pixels) {
        return std::nullopt;
    }
    HotPixelStrength strength;
    strength.ratio = upper_middle(ratios);
    for (double& ratio : ratios) {
        ratio = std::abs(ratio - strength.ratio);
    }
    // The standard error of a median is sqrt(pi / 2) times that of a mean.
    strength.error = 1.2533141373155 * 1.482602218505602 * upper_middle(ratios) /
                     std::sqrt(static_cast<double>(ratios.size()));
    return strength;
}

namespace {

/// The hot pixels of a plane of the dark whose mirrored place is not hot as well (as in a hot
/// column, which lies the same in both orders), the strongest of them.
std::vector<HotPixel> hot_pixels(const Plane& dark, const ExecutionContext& context,
                                 double brightest) {
    // The spread of the residuals, from at most about a million of them, evenly spaced.
    const std::size_t count = dark.width * dark.height;
    const std::size_t every = std::max<std::size_t>(1, count / 1000003);
    std::vector<double> spread;
    spread.reserve(count / every + 1);
    for (std::size_t i = 0; i < count; i += every) {
        const double value = dark.residual(i % dark.width, i / dark.width);
        if (std::isfinite(value)) {
            spread.push_back(std::abs(value));
        }
    }
    if (spread.empty()) {
        return {};
    }
    const auto middle = spread.begin() + static_cast<std::ptrdiff_t>(spread.size() / 2);
    std::nth_element(spread.begin(), middle, spread.end());
    const double limit = hot_deviations * 1.482602218505602 * *middle;

    const std::size_t blocks = (dark.height + rows_at_once - 1) / rows_at_once;
    std::vector<std::vector<HotPixel>> found(blocks);
    parallel_for(blocks, 1, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t block = begin; block < end; ++block) {
            const std::size_t last = std::min(dark.height, (block + 1) * rows_at_once);
            for (std::size_t y = block * rows_at_once; y < last; ++y) {
                for (std::size_t x = 0; x < dark.width; ++x) {
                    const double value = dark.residual(x, y);
                    if (value > limit && dark.samples[y * dark.width + x] <= brightest &&
                        !(dark.residual(x, dark.height - 1 - y) > limit)) {
                        found[block].push_back({value, x, y});
                    }
                }
            }
            // A dark of whole numbers and little noise has a limit of 0, which many samples pass.
            keep_strongest(found[block]);
        }
    });
    std::vector<HotPixel> pixels;
    for (const std::vector<HotPixel>& part : found) {
        pixels.insert(pixels.end(), part.begin(), part.end());
    }
    keep_strongest(pixels);
    return pixels;
}

} // namespace

namespace {

/// The hot pixels of each channel of a dark.
struct DarkPixels {
    std::size_t width = 0;
    std::size_t height = 0;
    std::vector<std::vector<HotPixel>> channels;
    /// Whether there are enough of them to decide.
    bool enough = false;
};

DarkPixels pixels_of(const Image& dark, const ExecutionContext& context) {
    DarkPixels found{dark.width(), dark.height(), {}, false};
    std::size_t count = 0;
    for (std::size_t c = 0; !dark.empty() && c < dark.channels(); ++c) {
        found.channels.push_back(hot_pixels({dark.plane(c), dark.width(), dark.height()}, context));
        count += found.channels.back().size();
    }
    found.enough = count >= fewest_hot_pixels;
    return found;
}

/// The sign test of samples against those beside them.
struct SignTest {
    std::size_t larger = 0;
    std::size_t smaller = 0;

    void add(double sample, double other) {
        larger += sample > other ? 1U : 0U;
        smaller += other > sample ? 1U : 0U;
    }
    /// In standard deviations, above 0 where the samples are mostly the larger ones; 0 for too few.
    [[nodiscard]] double deviations() const {
        const std::size_t count = larger + smaller;
        return count < fewest_hot_pixels
                   ? 0.0
                   : (static_cast<double>(larger) - static_cast<double>(smaller)) /
                         std::sqrt(static_cast<double>(count));
    }
};

std::optional<RowOrder> row_order_in(const DarkPixels& dark, const Image& light, HotPixelsIn kind) {
    if (!dark.enough || dark.width != light.width() || dark.height != light.height() ||
        dark.channels.size() != light.channels()) {
        return std::nullopt;
    }
    SignTest as_it_lies;
    SignTest turned;
    for (std::size_t c = 0; c < dark.channels.size(); ++c) {
        const Plane plane{light.plane(c), light.width(), light.height()};
        const auto value = [&](std::size_t x, std::size_t y) {
            const double residual = plane.residual(x, y);
            return kind == HotPixelsIn::raw_frames ? residual : std::abs(residual);
        };
        for (const HotPixel& pixel : dark.channels[c]) {
            // To the right or the left as it comes, so that a slope of the noise along the row
            // evens out.
            const bool fits_right = pixel.x + beside < light.width();
            const bool fits_left = pixel.x >= beside;
            if (!fits_right && !fits_left) {
                continue;
            }
            const bool right = fits_right && (!fits_left || ((scattered(pixel) >> 40U) & 1U) != 0);
            const std::size_t x = right ? pixel.x + beside : pixel.x - beside;
            const std::size_t mirrored = light.height() - 1 - pixel.y;
            as_it_lies.add(value(pixel.x, pixel.y), value(x, pixel.y));
            turned.add(value(pixel.x, mirrored), value(x, mirrored));
        }
    }
    const auto decide = [](double here, double there) -> std::optional<RowOrder> {
        if (here >= clear_deviations && there < other_share * here) {
            return RowOrder::top_down;
        }
        if (there >= clear_deviations && here < other_share * there) {
            return RowOrder::bottom_up;
        }
        return std::nullopt;
    };
    const double here = as_it_lies.deviations();
    const double there = turned.deviations();
    if (kind == HotPixelsIn::calibrated_frames && std::max(here, there) >= clear_deviations) {
        // Places further off than those beside them can only be defects. Closer ones are repaired,
        // and that may have been done with the same master the wrong way up.
        return decide(std::max(here, 0.0), std::max(there, 0.0));
    }
    return decide(std::abs(here), std::abs(there));
}

} // namespace

std::optional<RowOrder> row_order_by_hot_pixels(const Image& dark, const Image& light,
                                                HotPixelsIn kind, const ExecutionContext& context) {
    return row_order_in(pixels_of(dark, context), light, kind);
}

namespace {

/// The masters whose files do not record their order and that have no entry in io.row_orders, each
/// once.
std::vector<MasterRows> unrecorded_masters(const FrameIO& io, std::span<const MasterRows> masters) {
    std::vector<MasterRows> found;
    for (const MasterRows& master : masters) {
        if (!master.path || io.row_orders.contains(*master.path) ||
            std::any_of(found.begin(), found.end(),
                        [&](const MasterRows& other) { return other.path == master.path; })) {
            continue;
        }
        try {
            if (!io.inspect(*master.path).row_order) {
                found.push_back(master);
            }
        } catch (const ImageIoError&) {
            continue; // Loading the master says what is wrong with it.
        }
    }
    return found;
}

/// Writes the order that a master's hot pixels showed, else the one in which the frame is stored,
/// else from the top. look_up finds the order of a master with hot pixels in the frames.
template <typename LookUp>
std::optional<SettledRowOrders> settle(FrameIO& io, std::span<const MasterRows> masters,
                                       const LookUp& look_up, std::optional<RowOrder> stored) {
    SettledRowOrders settled;
    settled.order = stored.value_or(RowOrder::top_down);
    for (const MasterRows& master : masters) {
        if (master.hot_pixels_of.empty()) {
            continue;
        }
        if (const std::optional<RowOrder> measured = look_up(*master.path)) {
            settled.order = *measured;
            settled.hot_pixels_of = master.hot_pixels_of;
            break;
        }
    }
    for (const MasterRows& master : masters) {
        settled.files.push_back(*master.path);
        io.row_orders[*master.path] = settled.order;
    }
    return settled;
}

} // namespace

std::optional<SettledRowOrders> settle_row_orders(FrameIO& io, std::span<const MasterRows> masters,
                                                  std::span<const std::filesystem::path> frames,
                                                  HotPixelsIn kind,
                                                  const ExecutionContext& context) {
    const std::vector<MasterRows> unrecorded = unrecorded_masters(io, masters);
    std::vector<std::filesystem::path> readable;
    std::optional<RowOrder> stored;
    for (auto frame = frames.begin();
         !unrecorded.empty() && frame != frames.end() && readable.size() < most_frames; ++frame) {
        try {
            const std::optional<RowOrder> order = io.inspect(*frame).row_order;
            stored = readable.empty() ? order : stored;
            readable.push_back(*frame);
        } catch (const ImageIoError&) {
            continue; // Reported with its frame.
        }
    }
    if (readable.empty()) {
        return std::nullopt;
    }
    const ExecutionContext quiet = reading_context(context);
    const auto look_up = [&](const std::filesystem::path& path) {
        std::optional<RowOrder> measured;
        try {
            const DarkPixels dark = pixels_of(io.load(path, quiet), quiet);
            for (auto frame = readable.begin(); dark.enough && !measured && frame != readable.end();
                 ++frame) {
                try {
                    Image storage;
                    measured = row_order_in(dark, io.read(*frame, storage, quiet), kind);
                } catch (const ImageIoError&) {
                    continue; // Reported with its frame.
                }
            }
        } catch (const ImageIoError&) {
            measured.reset(); // Loading the masters says what is wrong with it.
        }
        return measured;
    };
    return settle(io, unrecorded, look_up, stored);
}

std::optional<SettledRowOrders> settle_row_orders(FrameIO& io, std::span<const MasterRows> masters,
                                                  const Image& frame, HotPixelsIn kind,
                                                  const ExecutionContext& context) {
    const std::vector<MasterRows> unrecorded = unrecorded_masters(io, masters);
    if (unrecorded.empty()) {
        return std::nullopt;
    }
    const ExecutionContext quiet = reading_context(context);
    const auto look_up = [&](const std::filesystem::path& path) -> std::optional<RowOrder> {
        try {
            return row_order_by_hot_pixels(io.load(path, quiet), frame, kind, quiet);
        } catch (const ImageIoError&) {
            return std::nullopt; // Loading the masters says what is wrong with it.
        }
    };
    return settle(io, unrecorded, look_up, std::nullopt);
}

std::vector<std::string> row_order_warnings(const SettledRowOrders& settled,
                                            const std::string& frames) {
    std::vector<std::string> warnings;
    if (settled.order != RowOrder::bottom_up) {
        return warnings;
    }
    for (const std::filesystem::path& file : settled.files) {
        warnings.push_back(
            "the rows of " + path_text(file) + " are read from the bottom up, as " +
            (settled.hot_pixels_of.empty()
                 ? "those of " + frames + " are stored"
                 : "the hot pixels of " + settled.hot_pixels_of + " lie in " + frames) +
            ": the file does not record their order (ROWORDER)");
    }
    return warnings;
}

std::string row_order_note(const FrameIO& io, const std::filesystem::path& path) {
    const auto order = io.row_orders.find(path);
    return order != io.row_orders.end() && order->second == RowOrder::bottom_up
               ? ", rows read from the bottom up"
               : "";
}

} // namespace starbench::detail
