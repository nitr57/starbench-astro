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
#include <utility>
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
/// The frames looked at, at most, until they tell the order. In calibrated ones the hot pixels show
/// much less.
constexpr std::size_t most_raw_frames = 5;
constexpr std::size_t most_calibrated_frames = 20;
/// The hot pixels looked up in one column, at most.
constexpr std::size_t most_in_column = 5;
/// Places further off than those beside them by this many standard deviations may be defects.
constexpr double sign_of_defects = 3.0;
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
        std::vector<HotPixel> strongest =
            hot_pixels({dark.plane(c), dark.width(), dark.height()}, context);
        // The samples of a column have its pattern in common, so a partly hot column would count as
        // many independent places that it is not.
        std::sort(strongest.begin(), strongest.end(), stronger);
        std::vector<std::size_t> in_column(dark.width());
        std::erase_if(strongest,
                      [&](const HotPixel& pixel) { return ++in_column[pixel.x] > most_in_column; });
        found.channels.push_back(std::move(strongest));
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

/// The differences from their neighbours of the samples where a hot pixel lies and beside it, for
/// the order of the file and for the turned one; with their signs and without, each added up over
/// the channels of a frame, or over frames. NaN where one of them is not finite.
struct Differences {
    std::array<double, 4> with_sign{};
    std::array<double, 4> without{};
};

/// The order whose places stand out by z standard deviations, if the other one does by much less.
std::optional<RowOrder> clear_order(double here, double there) {
    if (here >= clear_deviations && there < other_share * here) {
        return RowOrder::top_down;
    }
    if (there >= clear_deviations && here < other_share * there) {
        return RowOrder::bottom_up;
    }
    return std::nullopt;
}

/// The sign tests of both orders, with the signs of the differences or without.
std::pair<double, double> deviations_of(std::span<const Differences> places, bool with_sign) {
    SignTest as_it_lies;
    SignTest turned;
    for (const Differences& place : places) {
        const std::array<double, 4>& values = with_sign ? place.with_sign : place.without;
        as_it_lies.add(values[0], values[1]);
        turned.add(values[2], values[3]);
    }
    return {as_it_lies.deviations(), turned.deviations()};
}

/// The order that defects tell: in raw frames by the signs first, which is the more sensitive
/// question but fails where a defect map has as many cold pixels as hot ones; then, and in
/// calibrated frames, as places further off than those beside them.
std::optional<RowOrder> order_of_defects(std::span<const Differences> places, HotPixelsIn kind) {
    if (kind == HotPixelsIn::raw_frames) {
        const auto [here, there] = deviations_of(places, true);
        if (const auto order = clear_order(std::abs(here), std::abs(there))) {
            return order;
        }
    }
    const auto [here, there] = deviations_of(places, false);
    return clear_order(std::max(here, 0.0), std::max(there, 0.0));
}

/// The order of places closer than those beside them, as repaired pixels are, if neither order
/// shows a sign of defects.
std::optional<RowOrder> order_of_repairs(std::span<const Differences> places) {
    const auto [here, there] = deviations_of(places, false);
    return std::max(here, there) < sign_of_defects
               ? clear_order(std::max(-here, 0.0), std::max(-there, 0.0))
               : std::nullopt;
}

/// Looks the hot pixels of a dark up in one frame after the other.
class RowOrderSearch {
  public:
    RowOrderSearch(DarkPixels dark, HotPixelsIn kind) : dark_(std::move(dark)), kind_(kind) {
        std::size_t count = 0;
        for (const std::vector<HotPixel>& channel : dark_.channels) {
            count += channel.size();
        }
        sums_.resize(count);
    }

    /// The order if the defects in this frame tell it, or those in all frames so far together.
    std::optional<RowOrder> look_at(const Image& frame) {
        if (!dark_.enough || dark_.width != frame.width() || dark_.height != frame.height() ||
            (dark_.channels.size() != frame.channels() && dark_.channels.size() != 1)) {
            return std::nullopt;
        }
        const std::vector<Differences> places = differences_in(frame);
        if (const auto order = order_of_defects(places, kind_)) {
            return order;
        }
        // Together: of each place the sum over the frames, each in units of its typical difference.
        // So a place counts once however many frames there are, and what the frames have in common
        // beside the hot pixels decides nothing.
        std::vector<double> typical;
        for (const Differences& place : places) {
            if (std::isfinite(place.without[1])) {
                typical.push_back(place.without[1]);
            }
        }
        if (typical.size() < fewest_hot_pixels) {
            return std::nullopt;
        }
        const auto middle = typical.begin() + static_cast<std::ptrdiff_t>(typical.size() / 2);
        std::nth_element(typical.begin(), middle, typical.end());
        if (!(*middle > 0.0)) {
            return std::nullopt;
        }
        for (std::size_t n = 0; n < places.size(); ++n) {
            if (!std::isfinite(places[n].with_sign[0])) {
                continue;
            }
            for (std::size_t k = 0; k < 4; ++k) {
                sums_[n].with_sign[k] += places[n].with_sign[k] / *middle;
                sums_[n].without[k] += places[n].without[k] / *middle;
            }
        }
        return ++frames_ > 1 ? order_of_defects(sums_, kind_) : std::nullopt;
    }

    /// Whether the dark has enough hot pixels to tell.
    [[nodiscard]] bool can_tell() const { return dark_.enough; }

    /// After the last frame: the order that repaired pixels tell. It is the one in which the master
    /// was used before, right or wrong.
    [[nodiscard]] std::optional<RowOrder> order_used_before() const {
        return kind_ == HotPixelsIn::calibrated_frames ? order_of_repairs(sums_) : std::nullopt;
    }

  private:
    [[nodiscard]] std::vector<Differences> differences_in(const Image& frame) const {
        std::vector<Differences> places;
        places.reserve(sums_.size());
        for (std::size_t c = 0; c < dark_.channels.size(); ++c) {
            // A dark of one channel serves every channel of the frame.
            const std::size_t last = dark_.channels.size() == 1 ? frame.channels() : c + 1;
            for (const HotPixel& pixel : dark_.channels[c]) {
                Differences& place = places.emplace_back();
                // To the right or the left as it comes, so that a slope of the noise along the row
                // evens out.
                const bool fits_right = pixel.x + beside < frame.width();
                const bool fits_left = pixel.x >= beside;
                const bool right =
                    fits_right && (!fits_left || ((scattered(pixel) >> 40U) & 1U) != 0);
                const std::size_t x = right ? pixel.x + beside : pixel.x - beside;
                const std::size_t mirrored = frame.height() - 1 - pixel.y;
                bool finite = fits_right || fits_left;
                for (std::size_t channel = c; finite && channel < last; ++channel) {
                    const Plane plane{frame.plane(channel), frame.width(), frame.height()};
                    const std::array<double, 4> values{
                        plane.residual(pixel.x, pixel.y), plane.residual(x, pixel.y),
                        plane.residual(pixel.x, mirrored), plane.residual(x, mirrored)};
                    for (std::size_t k = 0; k < 4; ++k) {
                        finite = finite && std::isfinite(values[k]);
                        place.with_sign[k] += values[k];
                        place.without[k] += std::abs(values[k]);
                    }
                }
                if (!finite) {
                    place.with_sign.fill(std::numeric_limits<double>::quiet_NaN());
                    place.without.fill(std::numeric_limits<double>::quiet_NaN());
                }
            }
        }
        return places;
    }

    DarkPixels dark_;
    HotPixelsIn kind_;
    std::vector<Differences> sums_;
    std::size_t frames_ = 0;
};

} // namespace

std::optional<RowOrder> row_order_by_hot_pixels(const Image& dark, std::span<const Image> frames,
                                                HotPixelsIn kind, const ExecutionContext& context) {
    RowOrderSearch search(pixels_of(dark, context), kind);
    std::optional<RowOrder> order;
    for (auto frame = frames.begin(); !order && frame != frames.end(); ++frame) {
        order = search.look_at(*frame);
    }
    return order ? order : search.order_used_before();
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
            // Only FITS files can lack the record; a TIFF file has it in its orientation.
            if (const ImageFileInfo info = io.inspect(*master.path);
                info.format == FileFormat::fits && !info.row_order) {
                found.push_back(master);
            }
        } catch (const ImageIoError&) {
            continue; // Loading the master says what is wrong with it.
        }
    }
    return found;
}

/// What a master's hot pixels say.
struct Answer {
    std::optional<RowOrder> order;
    RowOrderDoubt doubt = RowOrderDoubt::none;
};

/// The answer after the last frame, in which the defects told an order or not.
Answer answer_of(const RowOrderSearch& search, std::optional<RowOrder> order, HotPixelsIn kind) {
    if (order || !search.can_tell() || kind == HotPixelsIn::raw_frames) {
        return {order, RowOrderDoubt::none};
    }
    if (const auto before = search.order_used_before()) {
        return {before, RowOrderDoubt::repaired};
    }
    return {std::nullopt, RowOrderDoubt::hidden};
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
        const Answer answer = look_up(*master.path);
        if (answer.order) {
            settled.order = *answer.order;
            settled.hot_pixels_of = master.hot_pixels_of;
            settled.doubt = answer.doubt;
            break;
        }
        if (answer.doubt != RowOrderDoubt::none) {
            settled.doubt = answer.doubt;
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
    const std::size_t most =
        kind == HotPixelsIn::raw_frames ? most_raw_frames : most_calibrated_frames;
    std::vector<std::filesystem::path> readable;
    std::optional<RowOrder> stored;
    for (auto frame = frames.begin();
         !unrecorded.empty() && frame != frames.end() && readable.size() < most; ++frame) {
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
        try {
            RowOrderSearch search(pixels_of(io.load(path, quiet), quiet), kind);
            std::optional<RowOrder> order;
            for (auto frame = readable.begin();
                 search.can_tell() && !order && frame != readable.end(); ++frame) {
                try {
                    Image storage;
                    order = search.look_at(io.read(*frame, storage, quiet));
                } catch (const ImageIoError&) {
                    continue; // Reported with its frame.
                }
            }
            return answer_of(search, order, kind);
        } catch (const ImageIoError&) {
            return Answer{}; // Loading the masters says what is wrong with it.
        }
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
    const auto look_up = [&](const std::filesystem::path& path) {
        try {
            RowOrderSearch search(pixels_of(io.load(path, quiet), quiet), kind);
            const std::optional<RowOrder> order = search.look_at(frame);
            return answer_of(search, order, kind);
        } catch (const ImageIoError&) {
            return Answer{}; // Loading the masters says what is wrong with it.
        }
    };
    return settle(io, unrecorded, look_up, std::nullopt);
}

std::vector<std::string> row_order_warnings(const SettledRowOrders& settled,
                                            const std::string& frames) {
    std::vector<std::string> warnings;
    const bool from_below = settled.order == RowOrder::bottom_up;
    for (const std::filesystem::path& file : settled.files) {
        if (settled.doubt != RowOrderDoubt::none) {
            warnings.push_back("the file " + path_text(file) +
                               " does not record the order of its rows (ROWORDER), and " +
                               (settled.doubt == RowOrderDoubt::hidden
                                    ? "its hot pixels do not show in " + frames
                                    : "only pixels repaired before show it in " + frames) +
                               ": its rows are read from the " +
                               (from_below ? "bottom up" : "top down") +
                               ", which may be the wrong way up");
        } else if (from_below) {
            warnings.push_back(
                "the rows of " + path_text(file) + " are read from the bottom up, as " +
                (settled.hot_pixels_of.empty()
                     ? "those of " + frames + " are stored"
                     : "the hot pixels of " + settled.hot_pixels_of + " lie in " + frames) +
                ": the file does not record their order (ROWORDER)");
        }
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
