// SPDX-License-Identifier: GPL-3.0-or-later

// adaptive_histogram_equalisation on a GPU device against the CPU reference. The kernels
// compute the tables and repeat the CPU's operations for each sample in its order, so the
// result must have the CPU's bits, every NaN's payload included (against the expected results of
// the NumPy reference, which do not keep payloads, any NaN for NaN), in both ways of the 64-bit
// arithmetic of the prelude: the declared tolerance is 0. The tests run every case of the NumPy
// reference (tests/adaptive_histogram_equalisation_reference.h) and try to break the equality: the
// parameters at their limits (Contrast Limit just above 1 and 10, Amount just above 0 and just
// below 1, Region Size 64, sizes that are no power of two, and 4096, larger than the images),
// samples on the boundaries of the bins of every bin count and next to them, just above 0 and
// just below 1, special values, images smaller than a block and of one pixel, widths that are no
// multiple of the node spacing, both colour modes, a dark noisy colour image whose brightness
// lies below, between and above the limits of with_brightness, and pixels at the limit of the
// colour rule (channels at, just below and above 1, and below 0). The result must not depend on
// the tile size. Where the tables do not fit the device's largest buffer or the memory a process
// may take, the process runs on the CPU, gives the CPU's result and says so; the sizes and the
// decision are checked on their own. They run on every usable device with validation (see
// test_support.h).

#include "adaptive_histogram_equalisation_reference.h"
#include "test_random.h"
#include "test_support.h"

#include "gpu/gpu_common.h"
#include "gpu/tiled_kernel.h"
#include "kernels/equalisation_sums.comp.h"
#include "processes/adaptive_histogram_equalisation_device.h"

#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <numeric>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::GpuDevice;
using starbench::GpuDeviceInfo;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::on_each_device;
using starbench::test::on_each_float64_way;
using starbench::test::TestRandom;
namespace reference = starbench::test::equalisation_reference;

namespace {

const Process& equalisation() {
    const Process* process = starbench::find_process("adaptive_histogram_equalisation");
    REQUIRE(process != nullptr);
    return *process;
}

/// The settings of a run; a region of 0 stands for Region Automatic.
struct Settings {
    std::int64_t region = 256;
    double limit = 2.0;
    double amount = 0.5;
    std::string_view colour = "brightness";
};

std::string settings_text(const Settings& settings) {
    std::ostringstream text;
    text.precision(17);
    text << "region " << settings.region << ", limit " << settings.limit << ", amount "
         << settings.amount << ", " << settings.colour;
    return text.str();
}

ParameterSet parameters_of(const Settings& settings) {
    ParameterSet set = equalisation().default_parameters();
    if (settings.region == 0) {
        set.set("region", std::string("automatic"));
    } else {
        set.set("region_size", settings.region);
    }
    set.set("contrast_limit", settings.limit);
    set.set("amount", settings.amount);
    set.set("colour", std::string(settings.colour));
    REQUIRE_FALSE(equalisation().check(set).has_value());
    return set;
}

/// A test image of the reference, as the CPU test reads it.
Image reference_image(std::string_view name) {
    for (const reference::Input& input : reference::inputs) {
        if (input.name != name) {
            continue;
        }
        Image image(input.width, input.height, input.channels);
        REQUIRE(input.codes.size() == image.samples().size());
        for (std::size_t i = 0; i < input.codes.size(); ++i) {
            const std::int32_t code = input.codes[i];
            float& sample = image.samples()[i];
            if (code == reference::nan_code) {
                sample = std::numeric_limits<float>::quiet_NaN();
            } else if (code == reference::positive_infinity_code) {
                sample = std::numeric_limits<float>::infinity();
            } else if (code == reference::negative_infinity_code) {
                sample = -std::numeric_limits<float>::infinity();
            } else {
                sample = static_cast<float>(code) / 65536.0F;
            }
        }
        return image;
    }
    FAIL("no reference image " << name);
    return {};
}

/// Whether two samples are the same: the same bits, or both NaN (for the expected results of the
/// reference, which do not keep NaN payloads).
bool same(float a, float b) {
    return std::isnan(a) ? std::isnan(b)
                         : std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// How two results differ: the samples whose bits are not the same (the GPU keeps the CPU's bits
/// of every NaN, its payload and quiet bit included), and the largest difference; a NaN against
/// another value counts as infinitely different.
struct Comparison {
    std::size_t differing = 0;
    double largest = 0.0;
};

Comparison compare(const Image& cpu, const Image& gpu) {
    REQUIRE(cpu.width() == gpu.width());
    REQUIRE(cpu.height() == gpu.height());
    REQUIRE(cpu.channels() == gpu.channels());
    CHECK(cpu.metadata() == gpu.metadata());
    Comparison result;
    for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
        const float a = cpu.samples()[i];
        const float b = gpu.samples()[i];
        if (std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b)) {
            continue;
        }
        if (result.differing < 5) {
            UNSCOPED_INFO("sample " << i << ": CPU " << a << " (0x" << std::hex
                                    << std::bit_cast<std::uint32_t>(a) << "), GPU " << b << " (0x"
                                    << std::bit_cast<std::uint32_t>(b) << std::dec << ")");
        }
        ++result.differing;
        const double difference = std::isnan(a) || std::isnan(b)
                                      ? std::numeric_limits<double>::infinity()
                                      : std::abs(static_cast<double>(a) - static_cast<double>(b));
        result.largest = std::max(result.largest, difference);
    }
    return result;
}

/// The context of a run on the device that collects the messages and where the work went.
ExecutionContext device_context(GpuDevice& device, std::vector<std::string>* messages = nullptr,
                                std::size_t max_tile_pixels = 0,
                                starbench::GpuUse* use = nullptr) {
    ExecutionContext context;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_tile_pixels;
    context.gpu.use = use;
    if (messages != nullptr) {
        context.messages = [messages](std::string_view message) {
            messages->emplace_back(message);
        };
    }
    return context;
}

enum class Path { device, host_tables, processor };

Image on_gpu(const Image& input, const ParameterSet& parameters, GpuDevice& device,
             std::vector<std::string>* messages = nullptr, std::size_t max_tile_pixels = 0,
             starbench::GpuUse* use = nullptr, Path expected = Path::device) {
    Image result = input;
    starbench::GpuUse local;
    std::vector<std::string> log;
    auto& where = use ? *use : local;
    auto& notes = messages ? *messages : log;
    starbench::detail::EqualisationProfile profile;
    equalisation().apply(result, parameters,
                         device_context(device, &notes, max_tile_pixels, &where));
    const bool neutral = !equalisation().computes_on_gpu(parameters);
    const bool processor = neutral || expected == Path::processor;
    CHECK(where.device.load() == !processor);
    CHECK(where.processor.load() == processor);
    CHECK(notes.empty() == (neutral || !processor));
    CHECK((profile.batches != 0) == (!neutral && expected == Path::device));
    return result;
}

Image on_cpu(const Image& input, const ParameterSet& parameters) {
    Image result = input;
    equalisation().apply(result, parameters);
    return result;
}

/// Adds count floats on either side of value, value's nearest float included.
void add_neighbours(std::vector<float>& samples, double value, int count) {
    const auto centre = static_cast<float>(value);
    float below = centre;
    float above = centre;
    samples.push_back(centre);
    for (int i = 0; i < count; ++i) {
        below = std::nextafter(below, -std::numeric_limits<float>::infinity());
        above = std::nextafter(above, std::numeric_limits<float>::infinity());
        samples.push_back(below);
        samples.push_back(above);
    }
}

/// A sample from low to high, scaled and rounded as libstdc++ does for a uniform float, so
/// that the images measured before stay.
float uniform(TestRandom& random, float low, float high) {
    return random.unit_float() * (high - low) + low;
}

/// The special bit patterns of the probe values. The first six are one of each class that the
/// smallest images need most: a quiet NaN, 1, +inf, the least positive subnormal, -inf and -0.
/// Then a negative quiet NaN with a payload, two positive signalling NaNs, +0, the largest
/// positive and the least negative subnormal, the least normal, the largest finite floats of
/// either sign, the neighbours of 1, and -1.
constexpr std::array<std::uint32_t, 18> special_bits{
    0x7FC00000U, 0x3F800000U, 0x7F800000U, 1U,          0xFF800000U, 0x80000000U,
    0xFFC00001U, 0x7F800001U, 0x7FBFFFFFU, 0U,          0x007FFFFFU, 0x80000001U,
    0x00800000U, 0x7F7FFFFFU, 0xFF7FFFFFU, 0x3F7FFFFFU, 0x3F800001U, 0xBF800000U};

/// The number of classes at the front of special_bits.
constexpr std::size_t special_classes = 6;

/// Whether the float of these bits belongs to class k of special_bits.
bool in_special_class(std::uint32_t bits, std::size_t k) {
    const float value = std::bit_cast<float>(bits);
    switch (k) {
    case 0:
        return std::isnan(value);
    case 1:
        return value == 1.0F;
    case 2:
        return value == std::numeric_limits<float>::infinity();
    case 3:
        return value > 0.0F && value < std::numeric_limits<float>::min();
    case 4:
        return value == -std::numeric_limits<float>::infinity();
    default:
        return bits == 0x80000000U;
    }
}

/// Requires a value of each of count classes among bits, from class first on and round the list.
void require_classes(const std::vector<std::uint32_t>& bits, std::size_t first,
                     std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t k = (first + i) % special_classes;
        CAPTURE(k);
        REQUIRE(std::any_of(bits.begin(), bits.end(),
                            [k](std::uint32_t b) { return in_special_class(b, k); }));
    }
}

/// A positive normal value below 1, which lies inside 0..1 and so is equalised, not copied.
bool is_ordinary(float value) {
    return value >= std::numeric_limits<float>::min() && value < 1.0F;
}

/// Requires what the used probe places of one plane, whose bits these are, must hold. It does
/// not ask probe_values, so that no change there loses a value unseen. The least that a plane
/// holds, more by chance:
/// - from 36 places on: all 18 special patterns. That is every image of the tests but those of
///   7 x 5, 2 x 2 and 1 x 1 pixels; the fewest places a plane are the 45 of 19 x 7 pixels with
///   4 planes, and in a mono or colour image the 387 of 3 x 129 pixels.
/// - from 12 places on, 7 x 5 pixels: each of the six classes.
/// - from 4 places on: two classes, in plane 0 (2 x 2 pixels as mono and colour image) a NaN
///   and 1, in each further plane one class further on. The planes of probe_planes have 2
///   places at 2 x 2 pixels and one class each, which probe_planes checks over all planes.
/// - 1 place, 1 x 1 pixel: a positive normal value below 1, for a pixel that is copied would
///   leave nothing to compute.
void require_specials(const std::vector<std::uint32_t>& bits, std::size_t used,
                      std::size_t plane = 0) {
    CAPTURE(used);
    if (used >= 36) {
        for (const std::uint32_t special : special_bits) {
            CAPTURE(special);
            REQUIRE(std::find(bits.begin(), bits.end(), special) != bits.end());
        }
    } else if (used >= 12) {
        require_classes(bits, 0, special_classes);
    } else if (used >= 4) {
        require_classes(bits, plane, 2);
    } else if (used == 1) {
        const float value = std::bit_cast<float>(bits.at(0));
        CAPTURE(value);
        REQUIRE(is_ordinary(value));
    }
}

/// Values that probe the bins and the special cases: special bits, the ends of 0..1 and the
/// floats next to them, the boundaries k / n of the bins of every bin count (the first and last
/// ones, the middle and others at random) with their neighbours, and random values, evenly and
/// logarithmically towards 0 and 1, in an order that depends on seed.
///
/// An image takes only the first used of them, so some have fixed places there. The places are
/// cut into 18 runs of equal length, or used / 2 where there are fewer than 36. Each run holds
/// one special pattern, and every other one a boundary k / 256, which is one of every bin count.
/// Each further plane starts one pattern further on in the list and has them one place later in
/// their runs, so that one plane is special where another is not. In a coloured image a pattern
/// keeps off the places p with p % 7 == 3, where probe_colour changes one channel. A single place
/// holds the first ordinary value of the order, whatever the seed.
std::vector<float> probe_values(unsigned seed, std::size_t used, std::size_t plane = 0,
                                bool coloured = false) {
    std::vector<float> values;
    for (const std::uint32_t bits : special_bits) {
        values.push_back(std::bit_cast<float>(bits));
    }
    for (const float value : {-1.0F, 2.0F, 1e-45F, 1e-38F, 1e-20F, 1e-7F, 0.5F}) {
        values.push_back(value);
    }
    add_neighbours(values, 0.0, 4);
    add_neighbours(values, 1.0, 4);
    TestRandom random(seed);
    std::vector<std::size_t> boundaries;
    for (const std::uint32_t bins : {256U, 512U, 1024U, 2048U, 4096U}) {
        std::vector<std::uint32_t> chosen{1, 2, bins / 2, bins - 2, bins - 1};
        for (int i = 0; i < 24; ++i) {
            chosen.push_back(1U + static_cast<std::uint32_t>(random.index(bins - 1)));
        }
        for (const std::uint32_t k : chosen) {
            if (bins == 256) {
                boundaries.push_back(values.size());
            }
            add_neighbours(values, static_cast<double>(k) / bins, 2);
        }
    }
    for (int i = 0; i < 600; ++i) {
        values.push_back(static_cast<float>(random.unit()));
        const double fraction = std::pow(10.0, -9.0 * random.unit());
        values.push_back(static_cast<float>(fraction));
        values.push_back(static_cast<float>(1.0 - fraction));
    }
    // Fisher-Yates from the back, by draws the same in every standard library, of the places
    // of the values; then some values go to their fixed places.
    std::vector<std::size_t> order(values.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    for (std::size_t i = order.size(); i > 1; --i) {
        std::swap(order[i - 1], order[random.index(i)]);
    }
    const auto put = [&order](std::size_t value, std::size_t place) {
        std::swap(*std::find(order.begin(), order.end(), value), order[place]);
    };
    used = std::min(used, values.size());
    const std::size_t runs = std::min(special_bits.size(), used / 2);
    for (std::size_t run = 0; run < runs; ++run) {
        const std::size_t start = run * used / runs;
        const std::size_t length = used / runs; // at least 2
        std::size_t place = plane % length;
        if (coloured && (start + place) % 7 == 3) {
            place = (place + 1) % length;
        }
        put((run + plane) % std::max(runs, special_classes), start + place);
        if (run % 2 == 0) {
            // The boundaries chosen at random come first, others in each plane.
            put(boundaries.at(boundaries.size() - 1 - run / 2), start + (place + 1) % length);
        }
    }
    if (used == 1) {
        std::swap(order[0], *std::find_if(order.begin(), order.end(), [&](std::size_t index) {
            return is_ordinary(values[index]);
        }));
    }
    std::vector<float> shuffled;
    shuffled.reserve(order.size());
    for (const std::size_t index : order) {
        shuffled.push_back(values[index]);
    }
    return shuffled;
}

/// The number of pixels finite in one channel and not in another, where a validity taken from
/// the wrong channel shows.
std::size_t mixed_pixels(const Image& image) {
    std::size_t mixed = 0;
    for (std::size_t i = 0; i < image.width() * image.height(); ++i) {
        std::size_t finite = 0;
        for (std::size_t c = 0; c < image.channels(); ++c) {
            finite += std::isfinite(image.plane(c)[i]) ? 1U : 0U;
        }
        mixed += finite > 0 && finite < image.channels() ? 1U : 0U;
    }
    return mixed;
}

/// A mono image of the probe values, repeated, in an order that depends on seed.
Image probe_mono(std::size_t width, std::size_t height, unsigned seed) {
    const std::vector<float> values = probe_values(seed, width * height);
    Image image(width, height, 1);
    std::vector<std::uint32_t> bits;
    for (std::size_t i = 0; i < image.sample_count(); ++i) {
        image.samples()[i] = values[i % values.size()];
        bits.push_back(std::bit_cast<std::uint32_t>(image.samples()[i]));
    }
    require_specials(bits, width * height);
    return image;
}

/// A colour image of grey pixels of the probe values (whose I is the value) and coloured pixels,
/// with a finite sample in one channel; every seventh of these has a NaN or an infinity in the
/// other two.
Image probe_colour(std::size_t width, std::size_t height, unsigned seed) {
    const std::vector<float> values = probe_values(seed, width * height, 0, true);
    Image image(width, height, 3);
    TestRandom random(seed + 1);
    const std::size_t pixels = width * height;
    for (std::size_t i = 0; i < pixels; ++i) {
        float value = values[i % values.size()];
        if (i % 49 == 24) {
            // NaN, +inf and -inf in turn, on a pixel coloured below.
            value = std::bit_cast<float>(special_bits.at(2 * ((i / 49) % 3)));
        }
        for (std::size_t c = 0; c < 3; ++c) {
            image.plane(c)[i] = value;
        }
        if (i % 7 == 3) {
            // A coloured pixel: this value stays in two channels.
            image.plane((i / 7) % 3)[i] = uniform(random, 0.02F, 0.98F);
        }
    }
    // The special patterns in grey pixels, in all three channels.
    std::vector<std::uint32_t> bits;
    for (std::size_t i = 0; i < pixels; ++i) {
        const auto red = std::bit_cast<std::uint32_t>(image.plane(0)[i]);
        if (red == std::bit_cast<std::uint32_t>(image.plane(1)[i]) &&
            red == std::bit_cast<std::uint32_t>(image.plane(2)[i])) {
            bits.push_back(red);
        }
    }
    require_specials(bits, pixels);
    if (pixels >= 25) {
        REQUIRE(mixed_pixels(image) > 0);
    }
    return image;
}

/// A dark colour image as a stretched sky looks before equalisation: a gradient from about 0.002
/// to 0.05 with noise of about 0.003 per channel, a colour cast, faint nebulosity and a few stars,
/// so that I lies below, between and above the limits of with_brightness (2 and 6 times the noise
/// of I), and some pixels below 0.
Image dark_sky(std::size_t width, std::size_t height, unsigned seed) {
    Image image(width, height, 3);
    TestRandom random(seed);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double fx = static_cast<double>(x) / static_cast<double>(width);
            const double fy = static_cast<double>(y) / static_cast<double>(height);
            const double nebula = (fx - 0.3) * (fx - 0.3) + (fy - 0.6) * (fy - 0.6);
            const double sky = 0.002 + 0.048 * fx * fy + 0.02 * std::exp(-nebula / 0.02);
            const std::size_t i = y * width + x;
            const std::array<double, 3> cast{1.1, 1.0, 0.85};
            for (std::size_t c = 0; c < 3; ++c) {
                image.plane(c)[i] = static_cast<float>(sky * cast[c] + 0.003 * random.normal());
            }
        }
    }
    // Stars of a few pixels, some saturated.
    for (int star = 0; star < 12; ++star) {
        const std::size_t cx = random.index(width);
        const std::size_t cy = random.index(height);
        const double peak = star % 3 == 0 ? 1.2 : 0.6;
        for (std::size_t y = cy > 2 ? cy - 2 : 0; y < std::min(height, cy + 3); ++y) {
            for (std::size_t x = cx > 2 ? cx - 2 : 0; x < std::min(width, cx + 3); ++x) {
                const double dx = static_cast<double>(x) - static_cast<double>(cx);
                const double dy = static_cast<double>(y) - static_cast<double>(cy);
                const double light = peak * std::exp(-(dx * dx + dy * dy) / 1.5);
                for (std::size_t c = 0; c < 3; ++c) {
                    float& sample = image.plane(c)[y * width + x];
                    sample = static_cast<float>(static_cast<double>(sample) + light);
                }
            }
        }
    }
    return image;
}

/// A colour image whose pixels test the limit of the colour rule: bright saturated colours, a
/// channel at 1, just below it and above it, channels below 0 with I in (0, 1), and pixels whose
/// rise reaches exactly white.
Image colour_limits(std::size_t width, std::size_t height, unsigned seed) {
    Image image(width, height, 3);
    TestRandom random(seed);
    const float below_one = std::nextafter(1.0F, 0.0F);
    const std::array<std::array<float, 3>, 10> kinds{{
        {1.0F, 0.2F, 0.1F},
        {below_one, 0.5F, 0.3F},
        {1.5F, 0.1F, 0.1F},
        {0.99F, 0.01F, 0.01F},
        {-0.2F, 0.6F, 0.7F},
        {0.95F, 0.95F, 0.95F},
        {below_one, below_one, 0.9F},
        {2.0F, -0.5F, 0.2F},
        {0.5F, 0.5F, 0.5F},
        {0.0F, 0.0F, 0.3F},
    }};
    for (std::size_t i = 0; i < width * height; ++i) {
        const auto& kind = kinds[i % kinds.size()];
        for (std::size_t c = 0; c < 3; ++c) {
            // Exact values for half the pixels, varied ones for the others.
            const float varied = kind[c] * (0.9F + 0.2F * random.unit_float());
            image.plane(c)[i] = (i / kinds.size()) % 2 == 0 ? kind[c] : varied;
        }
    }
    return image;
}

/// An image of channels planes of the probe values, each plane in its own order, so that every
/// plane has tables of its own.
Image probe_planes(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image(width, height, channels);
    // Every third sample is a probe place; they take the probe values one after another.
    const std::size_t used = (width * height + 2) / 3;
    std::vector<std::uint32_t> all;
    for (std::size_t c = 0; c < channels; ++c) {
        const std::vector<float> values = probe_values(seed + static_cast<unsigned>(c), used, c);
        // A gradient across the plane, steeper in each further plane, beside the probe values.
        const auto plane = image.plane(c);
        std::vector<std::uint32_t> bits;
        for (std::size_t i = 0; i < plane.size(); ++i) {
            const double x = static_cast<double>(i % width) / static_cast<double>(width);
            if (i % 3 == 0) {
                plane[i] = values[(i / 3) % values.size()];
                bits.push_back(std::bit_cast<std::uint32_t>(plane[i]));
            } else {
                plane[i] = static_cast<float>(std::pow(x, 1.0 + static_cast<double>(c)));
            }
        }
        CAPTURE(c);
        require_specials(bits, used, c);
        all.insert(all.end(), bits.begin(), bits.end());
    }
    if (used >= 2) {
        // Each plane of 2 x 2 pixels has a class of its own: NaN, 1, +inf, a subnormal.
        require_classes(all, 0, std::min(channels, special_classes));
    }
    if (used >= 36 && channels >= 2) {
        REQUIRE(mixed_pixels(image) > 0);
    }
    return image;
}

/// The test images of the extreme test, of width x height pixels.
std::vector<std::pair<std::string, Image>> extreme_images(std::size_t width, std::size_t height,
                                                          unsigned seed) {
    return {{"probe mono", probe_mono(width, height, seed)},
            {"probe colour", probe_colour(width, height, seed + 1)},
            {"dark sky", dark_sky(width, height, seed + 2)},
            {"colour limits", colour_limits(width, height, seed + 3)},
            {"two channels", probe_planes(width, height, 2, seed + 4)},
            {"four channels", probe_planes(width, height, 4, seed + 8)}};
}

/// Settings at the limits of the parameters, for each region.
std::vector<Settings> extreme_settings() {
    const double above_one = std::nextafter(1.0, 2.0);
    const double below_one = std::nextafter(1.0, 0.0);
    const double least = std::numeric_limits<double>::denorm_min();
    const std::vector<std::pair<double, double>> limits_and_amounts{
        {above_one, 1.0}, {1.0 + 1e-9, 0.5}, {2.0, least}, {3.25, 1e-9},
        {10.0, 1.0},      {10.0, below_one}, {2.0, 0.25},
    };
    std::vector<Settings> settings;
    // 256 bins at 64 and 68, 512 at 124 (D = 31, D^2 = 961), 1024 at 128, 2048 at 200, 4096 at
    // 256 and 4096.
    for (const std::int64_t region : {64, 68, 124, 128, 200, 256, 4096, 0}) {
        for (const auto& [limit, amount] : limits_and_amounts) {
            for (const std::string_view colour : {"brightness", "each_channel"}) {
                settings.push_back(
                    Settings{.region = region, .limit = limit, .amount = amount, .colour = colour});
            }
        }
    }
    return settings;
}

} // namespace

TEST_CASE("adaptive_histogram_equalisation declares its GPU tolerance and kernel",
          "[adaptive_histogram_equalisation][gpu]") {
    const auto& gpu = equalisation().declaration().gpu;
    REQUIRE(gpu.has_value());
    CHECK(gpu->tolerance == 0.0);
    // The colour rule divides, so the kernel takes the prelude with division.
    CHECK(starbench::detail::float64_arithmetic("adaptive_histogram_equalisation") ==
          starbench::detail::Float64Arithmetic::with_division);
    CHECK(equalisation().computes_on_gpu(equalisation().default_parameters()));
}

TEST_CASE("adaptive_histogram_equalisation on the GPU matches the reference bit for bit",
          "[adaptive_histogram_equalisation][gpu]") {
    on_each_float64_way([](GpuDevice& device) {
        for (const reference::Case& test : reference::cases) {
            CAPTURE(std::string(test.name));
            const Image input = reference_image(test.input);
            const ParameterSet set =
                parameters_of(Settings{.region = test.region_size,
                                       .limit = test.contrast_limit,
                                       .amount = test.amount,
                                       .colour = test.colour});
            std::vector<std::string> messages;
            const Image result = on_gpu(input, set, device, &messages);
            CHECK(messages.empty());
            REQUIRE(result.samples().size() == test.expected.size());
            std::size_t different = 0;
            for (std::size_t i = 0; i < test.expected.size(); ++i) {
                if (!same(result.samples()[i], test.expected[i])) {
                    ++different;
                }
            }
            CHECK(different == 0);
            CHECK(compare(on_cpu(input, set), result).differing == 0);
        }
    });
}

TEST_CASE("adaptive_histogram_equalisation on the GPU matches the CPU at extreme parameters and "
          "samples",
          "[adaptive_histogram_equalisation][gpu]") {
    // 97 x 61 is no multiple of any node spacing (16 to 64, and 1024 for a region of 4096, which
    // is larger than the image).
    const auto images = extreme_images(97, 61, 41);
    const std::vector<Settings> all = extreme_settings();
    on_each_float64_way([&](GpuDevice& device) {
        double largest = 0.0;
        std::size_t runs = 0;
        for (const auto& [name, image] : images) {
            for (const Settings& settings : all) {
                if (image.channels() != 3 && settings.colour == "each_channel") {
                    continue; // the same computation as Brightness on other than three channels
                }
                CAPTURE(name, settings_text(settings));
                const ParameterSet set = parameters_of(settings);
                std::vector<std::string> messages;
                const Image result = on_gpu(image, set, device, &messages);
                CHECK(messages.empty());
                const Comparison comparison = compare(on_cpu(image, set), result);
                CHECK(comparison.differing == 0);
                largest = std::max(largest, comparison.largest);
                ++runs;
            }
        }
        WARN("adaptive_histogram_equalisation on " << device.info().name << ": " << runs
                                                   << " runs, largest difference " << largest);
    });
}

TEST_CASE("adaptive_histogram_equalisation on the GPU matches the CPU on small and odd images",
          "[adaptive_histogram_equalisation][gpu]") {
    // One pixel, images smaller than a block of the node grid, thin strips, an image that is a
    // multiple of the node spacing (16 at a region of 64) and one that is one more.
    const std::vector<std::pair<std::size_t, std::size_t>> sizes{
        {1, 1}, {7, 5}, {3, 129}, {257, 3}, {64, 64}, {65, 17}, {2, 2}};
    on_each_float64_way([&](GpuDevice& device) {
        for (const auto& [width, height] : sizes) {
            for (const auto& [name, image] : extreme_images(width, height, 7)) {
                for (const Settings& settings :
                     {Settings{.region = 64, .limit = 10.0, .amount = 1.0},
                      Settings{.region = 64, .limit = 3.0, .amount = 1.0, .colour = "each_channel"},
                      Settings{.region = 256, .limit = 2.0, .amount = 0.5},
                      Settings{.region = 0, .limit = 4.0, .amount = 0.7}}) {
                    CAPTURE(width, height, name, settings_text(settings));
                    const ParameterSet set = parameters_of(settings);
                    Image cpu = image;
                    try {
                        equalisation().apply(cpu, set);
                    } catch (const starbench::ProcessError& error) {
                        // A few pixels of a star are no stretched image (assumes_unit_range):
                        // the GPU implementation refuses them in the same words.
                        Image gpu = image;
                        CHECK_THROWS_MATCHES(
                            equalisation().apply(gpu, set, device_context(device)),
                            starbench::ProcessError, Catch::Matchers::Message(error.what()));
                        CHECK(starbench::test::identical(gpu, image));
                        continue;
                    }
                    CHECK(compare(cpu, on_gpu(image, set, device)).differing == 0);
                }
            }
        }
    });
}

TEST_CASE("adaptive_histogram_equalisation on the GPU keeps special values and neutral settings "
          "as the CPU does",
          "[adaptive_histogram_equalisation][gpu]") {
    on_each_float64_way([](GpuDevice& device) {
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            Image image = starbench::test::varied_image(57, 41, channels, 3);
            starbench::test::add_special_values(image, 4);
            for (const std::string_view colour : {"brightness", "each_channel"}) {
                CAPTURE(channels, colour);
                const ParameterSet set =
                    parameters_of(Settings{.region = 64, .limit = 3.0, .amount = 1.0,
                                           .colour = colour});
                const Image cpu = on_cpu(image, set);
                const Image gpu = on_gpu(image, set, device);
                CHECK(compare(cpu, gpu).differing == 0);
                // Samples outside (0, 1) keep their bits with Each channel, the NaN payload and
                // the sign of a zero included.
                if (colour == "each_channel") {
                    for (std::size_t i = 0; i < image.sample_count(); ++i) {
                        const float value = image.samples()[i];
                        if (!(value > 0.0F && value < 1.0F)) {
                            CHECK(std::bit_cast<std::uint32_t>(gpu.samples()[i]) ==
                                  std::bit_cast<std::uint32_t>(value));
                        }
                    }
                }
                // Neutral settings return the image bit for bit, on the CPU: the device is not
                // used.
                for (const Settings& neutral :
                     {Settings{.region = 64, .limit = 1.0, .amount = 1.0, .colour = colour},
                      Settings{.region = 64, .limit = 3.0, .amount = 0.0, .colour = colour}}) {
                    const ParameterSet neutral_set = parameters_of(neutral);
                    CHECK_FALSE(equalisation().computes_on_gpu(neutral_set));
                    starbench::GpuUse use;
                    CHECK(starbench::test::identical(
                        on_gpu(image, neutral_set, device, nullptr, 0, &use), image));
                    CHECK(use.processor.load());
                    CHECK_FALSE(use.device.load());
                }
            }
        }
    });
}

TEST_CASE("adaptive_histogram_equalisation on the GPU keeps the bits of every NaN",
          "[adaptive_histogram_equalisation][gpu]") {
    // Pixels with NaN of several payloads, a signalling NaN and infinities beside finite samples:
    // with Brightness the whole pixel keeps its bits, with Each channel the sample does.
    constexpr std::array<std::uint32_t, 6> specials{0x7F800001U, 0xFFC00001U, 0x7FBFFFFFU,
                                                    0x7FC00123U, 0x7F800000U, 0xFF800000U};
    Image image = dark_sky(29, 23, 13);
    for (std::size_t c = 0; c < 3; ++c) {
        const auto plane = image.plane(c);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            if (i % 5 == c) {
                plane[i] = std::bit_cast<float>(specials[(i / 5 + c) % specials.size()]);
            } else {
                // Lift the sky into the middle of 0..1, where every finite sample changes.
                plane[i] = 0.3F + plane[i];
            }
        }
    }
    on_each_float64_way([&](GpuDevice& device) {
        for (const std::string_view colour : {"brightness", "each_channel"}) {
            CAPTURE(colour);
            const ParameterSet set = parameters_of(
                Settings{.region = 64, .limit = 4.0, .amount = 1.0, .colour = colour});
            const Image cpu = on_cpu(image, set);
            std::vector<std::string> messages;
            starbench::GpuUse use;
            const Image gpu = on_gpu(image, set, device, &messages, 0, &use);
            // Computed on the device, not left to the CPU without a word.
            CHECK(messages.empty());
            CHECK(use.device.load());
            CHECK_FALSE(use.processor.load());
            CHECK(compare(cpu, gpu).differing == 0);
            std::size_t kept = 0;
            for (std::size_t i = 0; i < image.width() * image.height(); ++i) {
                bool valid = true;
                for (std::size_t c = 0; c < 3; ++c) {
                    valid = valid && std::isfinite(image.plane(c)[i]);
                }
                for (std::size_t c = 0; c < 3; ++c) {
                    const float value = image.plane(c)[i];
                    if (colour == "brightness" ? !valid : !std::isfinite(value)) {
                        CHECK(std::bit_cast<std::uint32_t>(gpu.plane(c)[i]) ==
                              std::bit_cast<std::uint32_t>(value));
                        CHECK(std::bit_cast<std::uint32_t>(cpu.plane(c)[i]) ==
                              std::bit_cast<std::uint32_t>(value));
                        ++kept;
                    }
                }
            }
            CHECK(kept > 0);
        }
    });
}

TEST_CASE("adaptive_histogram_equalisation on the GPU rounds as the CPU in cases that tell the "
          "order of its operations",
          "[adaptive_histogram_equalisation][gpu]") {
    // One-pixel images whose result changes in the last bit if the final blend is fused (first
    // case), if the four contributions of each axis are added in pairs (second), or if the sum
    // of the channels is multiplied by a rounded 1/3 without correction (third, red channel).
    struct Rounding {
        std::array<float, 3> pixel;
        std::size_t channels;
        Settings settings;
        std::uint32_t expected;
    };
    const std::array<Rounding, 3> cases{{
        {{std::ldexp(1.0F, -13), 0.0F, 0.0F},
         1,
         Settings{.region = 64, .limit = 4.0, .amount = 0.3333336909612021},
         0x39800004U},
        {{29.0F * std::ldexp(1.0F, -17), 0.0F, 0.0F},
         1,
         Settings{.region = 68, .limit = 2.0, .amount = 0.3750000657706425},
         0x399F8001U},
        {{5.0F * std::ldexp(1.0F, -17), 0.0F, 0.0F},
         3,
         Settings{.region = 64, .limit = 2.0, .amount = 0.5000000476837159},
         0x38700001U},
    }};
    for (const Rounding& test : cases) {
        CAPTURE(test.channels, settings_text(test.settings));
        Image image(1, 1, test.channels);
        for (std::size_t c = 0; c < test.channels; ++c) {
            image.plane(c)[0] = test.pixel[c];
        }
        const ParameterSet set = parameters_of(test.settings);
        const Image cpu = on_cpu(image, set);
        CHECK(std::bit_cast<std::uint32_t>(cpu.plane(0)[0]) == test.expected);
        on_each_float64_way([&](GpuDevice& device) {
            std::vector<std::string> messages;
            starbench::GpuUse use;
            const Image gpu = on_gpu(image, set, device, &messages, 0, &use);
            // Computed on the device, not left to the CPU without a word.
            CHECK(messages.empty());
            CHECK(use.device.load());
            CHECK_FALSE(use.processor.load());
            CHECK(std::bit_cast<std::uint32_t>(gpu.plane(0)[0]) == test.expected);
            CHECK(compare(cpu, gpu).differing == 0);
        });
    }
}

TEST_CASE("adaptive_histogram_equalisation fills all planes across GPU transfer blocks",
          "[adaptive_histogram_equalisation][gpu]") {
    // At W = 256 the three planes together cross the 8 MiB boundary inside the last plane.
    // An entirely invalid patch leaves some regions empty, including at the image edge.
    Image image = starbench::test::varied_image(769, 575, 3, 83);
    for (std::size_t y = 0; y < 256; ++y) {
        for (std::size_t x = 0; x < 256; ++x) {
            image.at(x, y, 2) = std::bit_cast<float>(0x7F800123U);
        }
    }
    const ParameterSet set = parameters_of(Settings{.colour = "each_channel"});
    const Image cpu = on_cpu(image, set);
    on_each_float64_way([&](GpuDevice& device) {
        std::vector<std::string> messages;
        starbench::GpuUse use;
        const Image gpu = on_gpu(image, set, device, &messages, 100000, &use);
        CHECK(messages.empty());
        CHECK(use.device.load());
        CHECK_FALSE(use.processor.load());
        CHECK(compare(cpu, gpu).differing == 0);
        // Keep exercising the transfer of host tables across staging blocks as well.
        const auto plan = starbench::detail::equalisation_plan(769, 575, 3, 3, 256, 100000);
        auto allowance = starbench::detail::gpu_memory_allowance(device);
        allowance.bytes = plan.least - 1;
        starbench::detail::fix_gpu_memory_allowance(device, allowance);
        const auto hybrid = on_gpu(image, set, device, nullptr, 100000, nullptr, Path::host_tables);
        starbench::detail::fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(compare(cpu, hybrid).differing == 0);
    });
}

TEST_CASE("adaptive_histogram_equalisation on the GPU does not depend on the tile size",
          "[adaptive_histogram_equalisation][gpu]") {
    on_each_float64_way([](GpuDevice& device) {
        for (const auto& [width, height, limits] :
             {std::tuple{97, 61,
                         std::vector<std::size_t>{97 * 61 / 3, 40 * 30, 13 * 11, 50,
                                                  std::numeric_limits<std::size_t>::max()}},
              std::tuple{23, 19, std::vector<std::size_t>{23 * 19 / 2, 7, 1}}}) {
            const auto w = static_cast<std::size_t>(width);
            const auto h = static_cast<std::size_t>(height);
            for (const auto& [name, image] : extreme_images(w, h, 3)) {
                for (const Settings& settings :
                     {Settings{.region = 64, .limit = 4.0, .amount = 1.0},
                      Settings{.region = 68, .limit = 2.0, .amount = 0.5,
                               .colour = "each_channel"}}) {
                    CAPTURE(width, height, name, settings_text(settings));
                    const ParameterSet set = parameters_of(settings);
                    const Image whole = on_gpu(image, set, device);
                    CHECK(compare(on_cpu(image, set), whole).differing == 0);
                    for (const std::size_t limit : limits) {
                        CAPTURE(limit);
                        CHECK(starbench::test::identical(on_gpu(image, set, device, nullptr, limit),
                                                         whole));
                    }
                }
            }
        }
    });
}

TEST_CASE("adaptive_histogram_equalisation names the bytes of its tables on a GPU device",
          "[adaptive_histogram_equalisation]") {
    using starbench::detail::adaptive_histogram_equalisation_device_bytes;
    // 9 words for each column and row, and (ceil(width / D) + 3) (ceil(height / D) + 3) nodes of
    // n + 1 floats per plane: D = 64 and n = 4096 at a region of 256, D = 16 and n = 256 at 64.
    CHECK(adaptive_histogram_equalisation_device_bytes(6000, 4000, 1, 256) ==
          4 * (9 * 10000 + std::uint64_t{97} * 66 * 4097));
    CHECK(adaptive_histogram_equalisation_device_bytes(6000, 4000, 1, 256) == 105275976);
    CHECK(adaptive_histogram_equalisation_device_bytes(6000, 4000, 3, 256) == 315107928);
    CHECK(adaptive_histogram_equalisation_device_bytes(6000, 4000, 1, 64) == 98671752);
    // 512 bins at 124 (D = 31, D^2 = 961), 4096 at 4096 (D = 1024).
    CHECK(adaptive_histogram_equalisation_device_bytes(6000, 4000, 1, 124) == 54124452);
    CHECK(adaptive_histogram_equalisation_device_bytes(6000, 4000, 1, 4096) == 1392444);
    // One pixel: 4 x 4 nodes of 257 floats.
    CHECK(adaptive_histogram_equalisation_device_bytes(1, 1, 1, 64) == 4 * (18 + 16 * 257));
    // About a float per pixel and plane between 64 and 256.
    CHECK(adaptive_histogram_equalisation_device_bytes(9576, 6388, 1, 256) == 258833196);
    // Sizes no device can hold give the largest number rather than one that wrapped around.
    constexpr std::size_t huge = std::numeric_limits<std::size_t>::max() / 2;
    CHECK(adaptive_histogram_equalisation_device_bytes(huge, huge, 3, 64) ==
          std::numeric_limits<std::uint64_t>::max());
    // Also where the places fit and only the tables do not: (2^28 + 3)^2 nodes of 257 floats.
    constexpr std::size_t side = std::size_t{1} << 32U;
    CHECK(adaptive_histogram_equalisation_device_bytes(side, side, 1, 64) ==
          std::numeric_limits<std::uint64_t>::max());
    CHECK(adaptive_histogram_equalisation_device_bytes(std::numeric_limits<std::size_t>::max(),
                                                       std::numeric_limits<std::size_t>::max(),
                                                       1, 64) ==
          std::numeric_limits<std::uint64_t>::max());
}

TEST_CASE("adaptive_histogram_equalisation limits the work of a tile on a GPU device",
          "[adaptive_histogram_equalisation]") {
    using starbench::detail::adaptive_histogram_equalisation_tile_limit;
    using starbench::detail::adaptive_histogram_equalisation_tile_samples;
    using starbench::detail::preferred_tile_pixels;
    constexpr std::size_t samples = adaptive_histogram_equalisation_tile_samples;
    // The device's choice stays for up to three planes and is lowered for more.
    CHECK(adaptive_histogram_equalisation_tile_limit(1, 0) == 0);
    CHECK(adaptive_histogram_equalisation_tile_limit(3, 0) == 0);
    CHECK(samples / 3 == preferred_tile_pixels);
    CHECK(adaptive_histogram_equalisation_tile_limit(4, 0) == samples / 4);
    // A request above the limit is lowered to it, one at or below it stays.
    CHECK(adaptive_histogram_equalisation_tile_limit(1, samples + 1) == samples);
    CHECK(adaptive_histogram_equalisation_tile_limit(1, samples) == samples);
    CHECK(adaptive_histogram_equalisation_tile_limit(3, samples) == samples / 3);
    CHECK(adaptive_histogram_equalisation_tile_limit(
              3, std::numeric_limits<std::size_t>::max()) == samples / 3);
    CHECK(adaptive_histogram_equalisation_tile_limit(3, 1000) == 1000);
    CHECK(adaptive_histogram_equalisation_tile_limit(16, 1) == 1);
}

TEST_CASE("adaptive_histogram_equalisation chooses the CPU by the size of its tables",
          "[adaptive_histogram_equalisation]") {
    using starbench::detail::adaptive_histogram_equalisation_device_bytes;
    using starbench::detail::adaptive_histogram_equalisation_on_processor;
    using starbench::detail::gpu_memory_allowance;
    const std::uint64_t gib = std::uint64_t{1} << 30U;
    const std::uint64_t mib = std::uint64_t{1} << 20U;
    const auto device_with = [](std::uint64_t memory, std::uint64_t largest_buffer) {
        GpuDeviceInfo info;
        info.name = "Test Device";
        info.device_local_memory = memory;
        info.max_buffer_size = largest_buffer;
        info.max_work_groups = {65535, 65535, 65535};
        return info;
    };
    const GpuDeviceInfo card = device_with(20 * gib, 4 * gib);
    const GpuDeviceInfo software = device_with(64 * gib, 128 * mib);
    const auto free_gib = [&](double free) {
        return gpu_memory_allowance(20 * gib, static_cast<std::uint64_t>(free * gib));
    };
    // 6000 x 4000 at a region of 256: 100.4 MiB for one plane, 300.5 MiB for three.
    CHECK_FALSE(
        adaptive_histogram_equalisation_on_processor(card, free_gib(19), 6000, 4000, 3, 3, 256)
            .has_value());
    CHECK_FALSE(
        adaptive_histogram_equalisation_on_processor(software, free_gib(19), 6000, 4000, 3, 1, 256)
            .has_value());
    const auto narrow =
        adaptive_histogram_equalisation_on_processor(software, free_gib(19), 6000, 4000, 3, 3, 256);
    REQUIRE(narrow.has_value());
    CHECK(*narrow == "Adaptive Histogram Equalisation ran on the processor: the GPU device Test "
                     "Device allows buffers of at most 128.0 MiB, and the tables of an image of "
                     "6000 x 4000 pixels with a region of 256 pixels need 300.5 MiB.");
    // At the largest buffer exactly, and one word beyond it.
    const std::uint64_t bytes = adaptive_histogram_equalisation_device_bytes(6000, 4000, 1, 256);
    CHECK_FALSE(adaptive_histogram_equalisation_on_processor(device_with(20 * gib, bytes),
                                                             free_gib(19), 6000, 4000, 1, 1, 256)
                    .has_value());
    CHECK(adaptive_histogram_equalisation_on_processor(device_with(20 * gib, bytes - 4),
                                                       free_gib(19), 6000, 4000, 1, 1, 256)
              .has_value());
    // What a process may take: the tables and a tile of one pixel in and out.
    const starbench::detail::GpuMemoryAllowance exact{
        .bytes = bytes + 2 * 3 * 4, .device_memory = 20 * gib, .free = std::nullopt, .held = 0};
    CHECK_FALSE(adaptive_histogram_equalisation_on_processor(card, exact, 6000, 4000, 3, 1, 256)
                    .has_value());
    starbench::detail::GpuMemoryAllowance short_by_one = exact;
    short_by_one.bytes -= 1;
    CHECK(adaptive_histogram_equalisation_on_processor(card, short_by_one, 6000, 4000, 3, 1, 256)
              .has_value());
    // Less free than the reserve of 2 GiB: nothing fits.
    const auto full =
        adaptive_histogram_equalisation_on_processor(card, free_gib(1.5), 6000, 4000, 1, 1, 256);
    REQUIRE(full.has_value());
    CHECK(*full == "Adaptive Histogram Equalisation ran on the processor: the GPU device Test "
                   "Device had 1.5 GiB of memory free, of which a process may take 0 bytes, and "
                   "the tables of an image of 6000 x 4000 pixels with a region of 256 pixels need "
                   "100.4 MiB.");
}

TEST_CASE("adaptive_histogram_equalisation runs on the CPU where the device has too little memory "
          "free",
          "[adaptive_histogram_equalisation][gpu]") {
    using starbench::detail::fail_gpu_buffer_allocations;
    using starbench::detail::fix_gpu_memory_allowance;
    const Image image = dark_sky(97, 61, 5);
    const ParameterSet set = parameters_of(Settings{.region = 64, .limit = 3.0, .amount = 1.0});
    const Image cpu = on_cpu(image, set);
    on_each_device([&](GpuDevice& device) {
        // Nothing free when the process decides: it says so, runs on the CPU and compiles
        // nothing.
        fix_gpu_memory_allowance(
            device, starbench::detail::gpu_memory_allowance(device.info().device_local_memory, 0));
        std::vector<std::string> full;
        starbench::GpuUse use;
        const Image on_full = on_gpu(image, set, device, &full, 0, &use, Path::processor);
        fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(compare(cpu, on_full).differing == 0);
        REQUIRE(full.size() == 1);
        CHECK_THAT(full.front(), ContainsSubstring("Adaptive Histogram Equalisation ran on the "
                                                   "processor"));
        CHECK_THAT(full.front(), ContainsSubstring(device.info().name));
        CHECK_THAT(full.front(), ContainsSubstring("had 0 bytes of memory free, of which a "
                                                   "process may take 0 bytes, and the tables"));
        CHECK(use.processor.load());
        CHECK_FALSE(use.device.load());
        CHECK(device.compiled_kernel_count() == 0);
        // Enough free when it decides, but the driver refuses the buffers afterwards (another
        // program took the memory meanwhile): it runs on the CPU all the same.
        // The progress goes on from the end of device preparation, never
        // back, up to 1: the reports before the message of the refusal reach 0.6, and the CPU
        // reports at least one fraction between that and 1.
        fail_gpu_buffer_allocations(device, true);
        std::vector<std::string> refused;
        starbench::GpuUse refused_use;
        std::vector<double> fractions;
        std::optional<std::size_t> before_message;
        Image after_refusal = image;
        ExecutionContext refusing = device_context(device, nullptr, 0, &refused_use);
        refusing.progress = [&fractions](double fraction) { fractions.push_back(fraction); };
        refusing.messages = [&](std::string_view message) {
            refused.emplace_back(message);
            before_message = fractions.size();
        };
        equalisation().apply(after_refusal, set, refusing);
        fail_gpu_buffer_allocations(device, false);
        REQUIRE(before_message.has_value());
        REQUIRE(*before_message > 0);
        REQUIRE(*before_message < fractions.size());
        const double reached = fractions[*before_message - 1];
        CHECK(reached >= 0.6);
        CHECK(std::is_sorted(fractions.begin(), fractions.end()));
        CHECK(fractions.back() == 1.0);
        CHECK(std::any_of(fractions.begin() + static_cast<std::ptrdiff_t>(*before_message),
                          fractions.end(), [reached](double fraction) {
                              return fraction > reached && fraction < 1.0;
                          }));
        CHECK(compare(cpu, after_refusal).differing == 0);
        REQUIRE(refused.size() == 1);
        CHECK_THAT(refused.front(), ContainsSubstring("Adaptive Histogram Equalisation ran on the "
                                                      "processor"));
        CHECK(refused_use.processor.load());
        // With the memory there, the device computes it.
        starbench::GpuUse device_use;
        const Image on_device = on_gpu(image, set, device, nullptr, 0, &device_use);
        CHECK(compare(cpu, on_device).differing == 0);
        CHECK(device_use.device.load());
        CHECK_FALSE(device_use.processor.load());
    });
}

TEST_CASE("adaptive_histogram_equalisation runs on the CPU where its tables do not fit a buffer",
          "[adaptive_histogram_equalisation][gpu]") {
    using starbench::detail::adaptive_histogram_equalisation_device_bytes;
    on_each_device([](GpuDevice& device) {
        // Tables of three planes one row of blocks larger than the largest buffer; only devices
        // with small buffers (such as lavapipe, 128 MiB) are tested, so that the image stays
        // small enough.
        const std::uint64_t largest = device.info().max_buffer_size;
        if (largest > (std::uint64_t{256} << 20U)) {
            return;
        }
        const std::size_t width = 4096;
        std::size_t height = 16;
        while (adaptive_histogram_equalisation_device_bytes(width, height, 3, 64) <= largest) {
            height += 16;
        }
        const Image image = dark_sky(width, height, 9);
        const ParameterSet set = parameters_of(
            Settings{.region = 64, .limit = 2.0, .amount = 1.0, .colour = "each_channel"});
        std::vector<std::string> messages;
        const Image result = on_gpu(image, set, device, &messages, 0, nullptr, Path::processor);
        CHECK(compare(on_cpu(image, set), result).differing == 0);
        REQUIRE(messages.size() == 1);
        CHECK_THAT(messages.front(), ContainsSubstring("ran on the processor"));
        CHECK_THAT(messages.front(), ContainsSubstring("buffers of at most"));
        // With Brightness the one plane of I fits, and the device computes it.
        const ParameterSet brightness =
            parameters_of(Settings{.region = 64, .limit = 2.0, .amount = 1.0});
        std::vector<std::string> none;
        CHECK(compare(on_cpu(image, brightness), on_gpu(image, brightness, device, &none))
                  .differing == 0);
        CHECK(none.empty());
    });
}

TEST_CASE("adaptive_histogram_equalisation plans all device buffers and bounds each submission",
          "[adaptive_histogram_equalisation]") {
    using starbench::detail::equalisation_plan;
    constexpr std::size_t gib = 1U << 30U;
    GpuDeviceInfo device;
    device.max_buffer_size = 4 * gib;
    auto allowance = starbench::detail::gpu_memory_allowance(20 * gib, std::nullopt);
    for (const std::size_t region : {64U, 124U, 128U, 200U, 256U, 1024U, 4096U}) {
        const auto plan = equalisation_plan(15000, 10000, 3, 3, region, 0);
        const auto d = region / 4;
        const auto n = std::min<std::size_t>(4096, std::bit_floor(d * d));
        const auto bx = (15000 + d - 1) / d;
        const auto by = (10000 + d - 1) / d;
        CHECK(plan.fits(device, allowance));
        CHECK(plan.image == 1800000000U);
        CHECK(plan.blocks == 12 * bx * by * n);
        CHECK(plan.tables == 4 * (9 * 25000 + 3 * (bx + 3) * (by + 3) * (n + 1)));
        CHECK(plan.scratch == 4 * (n + 4) * std::min(plan.node_batch, 3 * (bx + 3) * (by + 3)));
        CHECK(plan.least == plan.image + plan.tables + plan.blocks + plan.scratch);
        CHECK(plan.wanted == plan.image + plan.tables +
                                 std::max<std::uint64_t>(plan.blocks + plan.scratch, 12U << 24U));
        CHECK(plan.node_batch * n <= (1U << 22U));
        CHECK(plan.block_batch * d * d <= (1U << 22U));
        CHECK(plan.block_batch > 0);
        CHECK(plan.node_batch > 0);
        CHECK(plan.place_batch == (1U << 18U));
        auto exact = allowance;
        exact.bytes = plan.least;
        CHECK(plan.fits(device, exact));
        --exact.bytes;
        CHECK_FALSE(plan.fits(device, exact));
    }
    const auto bright = equalisation_plan(6000, 4000, 3, 1, 256, 7);
    REQUIRE(bright.image > bright.tables);
    device.max_buffer_size = bright.image;
    CHECK(bright.fits(device, allowance));
    device.max_buffer_size -= 4;
    CHECK_FALSE(bright.fits(device, allowance));
    constexpr auto huge = std::numeric_limits<std::size_t>::max();
    const auto saturated = equalisation_plan(huge, huge, huge, huge, 64, huge);
    CHECK(saturated.least == std::numeric_limits<std::uint64_t>::max());
    CHECK(saturated.wanted == saturated.least);
    CHECK_FALSE(saturated.fits(device, allowance));
}

TEST_CASE("adaptive_histogram_equalisation matches every device table word and clipping level",
          "[adaptive_histogram_equalisation][gpu]") {
    on_each_float64_way([](GpuDevice& device) {
        std::size_t compared = 0;
        const auto check = [&](const Image& image, const Settings& settings,
                               std::optional<double> clip = {}, bool several = false) {
            CAPTURE(settings_text(settings), image.width(), image.height(), image.channels());
            const auto region = static_cast<std::size_t>(settings.region);
            const auto expected = starbench::detail::equalisation_cpu_tables(
                image, region, settings.limit, settings.colour == "brightness");
            const auto set = parameters_of(settings);
            Image gpu = image;
            starbench::GpuUse use;
            std::vector<std::string> messages;
            starbench::detail::EqualisationProfile profile(true);
            equalisation().apply(gpu, set, device_context(device, &messages, 0, &use));
            REQUIRE(use.device.load());
            REQUIRE_FALSE(use.processor.load());
            REQUIRE(messages.empty());
            REQUIRE(profile.batches >= (several ? 2U : 1U));
            REQUIRE(profile.words.size() == expected.size());
            const auto mismatch =
                std::mismatch(expected.begin(), expected.end(), profile.words.begin());
            if (mismatch.first != expected.end()) {
                FAIL("word " << mismatch.first - expected.begin() << ": CPU " << std::hex
                             << *mismatch.first << ", device " << *mismatch.second);
            }
            compared += expected.size();
            if (clip) {
                REQUIRE(profile.clips.size() == 16);
                for (double actual : profile.clips) {
                    CHECK(std::bit_cast<std::uint64_t>(actual) ==
                          std::bit_cast<std::uint64_t>(*clip));
                }
            }
            CHECK(compare(on_cpu(image, set), gpu).differing == 0);
        };

        // One block, hence the same histogram at all 16 nodes. At S = 556 / 256 the two
        // peaks of 16 and sixteen counts of 3 leave exactly 2. Just below that, forty more
        // bins must go. Compare the double itself against the sorted, one-at-a-time rule.
        Image tied(16, 16, 1);
        std::array<int, 256> heights{};
        std::size_t pixel = 0;
        for (std::size_t i = 0; i < 154; ++i) {
            heights[i] = i < 2 ? 16 : i < 18 ? 3 : i < 58 ? 2 : 1;
            for (int j = 0; j < heights[i]; ++j) {
                tied.samples()[pixel++] = static_cast<float>((i * 73 + 19) % 256) / 256.0F;
            }
        }
        REQUIRE(pixel == tied.sample_count());
        constexpr double tie = 556.0 / 256.0;
        for (double s : {std::nextafter(1.0, 2.0), 1.0000001, std::nextafter(tie, 1.0), tie,
                         std::nextafter(tie, 3.0), 10.0}) {
            double level = s;
            int prefix = 0;
            for (std::size_t k = 0; heights[k] > level; ++k) {
                prefix += heights[k];
                level = (s * 256.0 - prefix) / static_cast<double>(255 - k);
            }
            check(tied, {.region = 64, .limit = s}, level);
        }
        // C just below the maximum bin. Removing it can leave a rounded P equal to C.
        Image peak(16, 16, 1);
        for (std::size_t i = 0; i < 256; ++i) {
            peak.samples()[i] = static_cast<float>(std::max<std::size_t>(1, i)) / 256.0F;
        }
        for (double s : {std::nextafter(2.0, 1.0), 2.0, std::nextafter(2.0, 3.0)}) {
            check(peak, {.region = 64, .limit = s}, s);
        }
        Image full(31, 31, 1);
        for (std::size_t i = 0; i < full.sample_count(); ++i) {
            full.samples()[i] = static_cast<float>(i % 512) / 512.0F;
        }
        check(full, {.region = 124, .limit = 1.0000001});
        check(full, {.region = 124, .limit = 10.0});
        check(probe_planes(69, 33, 2, 1), {.region = 128, .limit = 3.25});
        check(probe_planes(19, 7, 4, 2), {.region = 200, .limit = 2.1});
        check(probe_colour(81, 67, 13), {.region = 256, .limit = 1.0000001});
        check(probe_colour(97, 61, 11), {.region = 1024, .limit = 10.0});
        Image holes = probe_planes(193, 81, 3, 33);
        std::fill_n(holes.plane(1).begin(), 193 * 35, std::bit_cast<float>(0x7F800123U));
        check(holes, {.region = 64, .limit = 1.75});
        check(holes, {.region = 64, .limit = 2.0, .colour = "each_channel"});
        // One occupied bin. The central window counts exactly 2^24, the maximum total.
        Image single(4096, 4096, 1);
        std::fill(single.samples().begin(), single.samples().end(), 0.25F);
        check(single, {.region = 4096, .limit = 10.0});
        // Cross both submission bounds and reuse the partial sums across plane boundaries.
        check(starbench::test::varied_image(1537, 945, 3, 19),
              {.region = 256, .limit = 2.0, .colour = "each_channel"}, {}, true);
        using starbench::detail::Float64Arithmetic;
        const auto way = [&](Float64Arithmetic arithmetic) {
            return starbench::detail::float64_way_name(
                starbench::detail::float64_way(device, arithmetic));
        };
        // float64_way_name says "native" or "native without division" itself.
        WARN("Compared " << compared << " table words on " << device.info().name
                         << " (kernels that divide: " << way(Float64Arithmetic::with_division)
                         << "; the sums: " << way(Float64Arithmetic::without_division) << ")");
    });
}

TEST_CASE("adaptive_histogram_equalisation stops between device passes and releases the buffers",
          "[adaptive_histogram_equalisation][gpu]") {
    const auto input = probe_planes(131, 79, 2, 7);
    const auto set = parameters_of({.region = 128});
    on_each_device([&](GpuDevice& device) {
        const auto plan = starbench::detail::equalisation_plan(131, 79, 2, 2, 128, 0);
        auto allowance = starbench::detail::gpu_memory_allowance(device);
        allowance.bytes = plan.least;
        starbench::detail::fix_gpu_memory_allowance(device, allowance);
        // The bytes of the device's buffers that exist.
        const auto allocated = [&device] {
            const auto& ledger = starbench::detail::memory_ledger(device);
            const std::lock_guard lock(ledger->mutex);
            return ledger->allocated;
        };
        const std::uint64_t before = allocated();
        // Upload, weights, blocks, nodes, sums, tables. Each boundary must give cancellation
        // a chance before the next submission. Reuse exactly the same reservation each time.
        for (std::size_t stop = 1; stop <= 6; ++stop) {
            CAPTURE(stop);
            auto image = input;
            std::atomic<bool> cancel = false;
            std::vector<double> fractions;
            std::vector<std::string> messages;
            auto context = device_context(device, &messages);
            context.cancel = &cancel;
            context.progress = [&](double f) {
                if (f > 0) {
                    fractions.push_back(f);
                    cancel = fractions.size() >= stop;
                }
            };
            starbench::detail::EqualisationProfile profile;
            CHECK_THROWS_AS(equalisation().apply(image, set, context), starbench::ProcessCancelled);
            CHECK(allocated() == before);
            CHECK(fractions.size() == stop);
            CHECK(std::is_sorted(fractions.begin(), fractions.end()));
            CHECK(messages.empty());
            CHECK(starbench::test::identical(image, input));
            CHECK(profile.batches == (stop == 6 ? 1U : 0U));
        }
        CHECK(compare(on_cpu(input, set), on_gpu(input, set, device)).differing == 0);
    });
}

TEST_CASE("adaptive_histogram_equalisation shrinks output tiles before leaving the device",
          "[adaptive_histogram_equalisation][gpu]") {
    const auto input = dark_sky(771, 389, 21);
    const auto set = parameters_of({.region = 1024});
    const auto cpu = on_cpu(input, set);
    const auto plan = starbench::detail::equalisation_plan(771, 389, 3, 1, 1024, 0);
    REQUIRE(plan.least < plan.wanted);
    on_each_float64_way([&](GpuDevice& device) {
        auto allowance = starbench::detail::gpu_memory_allowance(device);
        allowance.bytes = plan.least;
        starbench::detail::fix_gpu_memory_allowance(device, allowance);
        for (const bool refuse_output : {false, true}) {
            CAPTURE(refuse_output);
            auto result = input;
            std::vector<std::string> messages;
            starbench::GpuUse use;
            auto context = device_context(device, &messages, 0, &use);
            std::vector<double> fractions;
            context.progress = [&](double f) {
                fractions.push_back(f);
                if (refuse_output && f >= 0.6) {
                    starbench::detail::fail_gpu_buffer_allocations(device, true);
                }
            };
            starbench::detail::EqualisationProfile profile;
            equalisation().apply(result, set, context);
            starbench::detail::fail_gpu_buffer_allocations(device, false);
            CHECK(profile.batches == 1);
            CHECK(use.device.load() == !refuse_output);
            CHECK(use.processor.load() == refuse_output);
            CHECK(messages.size() == (refuse_output ? 1U : 0U));
            CHECK(std::is_sorted(fractions.begin(), fractions.end()));
            REQUIRE_FALSE(fractions.empty());
            CHECK(fractions.back() == 1.0);
            CHECK(std::any_of(fractions.begin(), fractions.end(),
                              [](double f) { return f > 0.6 && f < 1.0; }));
            CHECK(compare(cpu, result).differing == 0);
        }
        // One byte less: the device can still compute the samples with the host's tables.
        --allowance.bytes;
        starbench::detail::fix_gpu_memory_allowance(device, allowance);
        const auto mixed = on_gpu(input, set, device, nullptr, 0, nullptr, Path::host_tables);
        CHECK(compare(cpu, mixed).differing == 0);
        starbench::detail::fix_gpu_memory_allowance(device, std::nullopt);
    });
}

TEST_CASE("adaptive_histogram_equalisation builds every constant word in submissions of any size",
          "[adaptive_histogram_equalisation][gpu]") {
    // Submissions start at column, row, block and node offsets other than 0 only on large images
    // (2^18 columns and rows, 2^22 / D^2 blocks, 2^22 / n nodes per submission). Lowered batch
    // sizes split small images the same way. Every word of the constant buffer, the places of the
    // columns and rows included, must be the CPU's.
    struct Case {
        Image image;
        Settings settings;
    };
    const std::vector<Case> cases{
        {probe_planes(41, 19, 2, 5), {.region = 64, .limit = 2.5, .colour = "each_channel"}},
        {probe_colour(29, 37, 7), {.region = 128, .limit = 3.0}},
    };
    on_each_float64_way([&](GpuDevice& device) {
        for (const auto& [image, settings] : cases) {
            CAPTURE(settings_text(settings), image.channels());
            const auto region = static_cast<std::size_t>(settings.region);
            const bool brightness = settings.colour == "brightness";
            const std::size_t planes = brightness && image.channels() == 3 ? 1 : image.channels();
            const std::size_t bins =
                std::clamp<std::size_t>(std::bit_floor(region * region / 16), 256, 4096);
            const std::size_t step = region / 4;
            const std::size_t nodes = ((image.width() + step - 1) / step + 3) *
                                      ((image.height() + step - 1) / step + 3) * planes;
            auto plan = starbench::detail::equalisation_plan(
                image.width(), image.height(), image.channels(), planes, region, 0);
            plan.place_batch = 5;
            plan.block_batch = 2;
            plan.node_batch = 3;
            const auto expected = starbench::detail::equalisation_cpu_constants(
                image, region, settings.limit, brightness);
            REQUIRE(expected.size() * sizeof(float) == plan.tables);
            // As the process does: the plan fits, and the reservation is held until the buffers
            // are read and gone (declared first, destroyed last).
            const ExecutionContext context = device_context(device);
            REQUIRE(plan.fits(device.info(), starbench::detail::gpu_memory_allowance(device)));
            const starbench::detail::GpuMemoryReservation memory =
                starbench::detail::reserve_gpu_memory(context, plan.least, plan.wanted);
            REQUIRE(memory.granted());
            starbench::detail::EqualisationProfile profile;
            const auto buffers = starbench::detail::equalisation_buffers(
                image, plan, planes, step, bins, settings.limit,
                9 * (image.width() + image.height()), context);
            CHECK(profile.batches == (nodes + 2) / 3);
            std::vector<std::uint32_t> words(expected.size());
            starbench::detail::read_buffer(
                buffers.tables, 0, words.size(),
                [&](std::size_t first, std::span<const float> part) {
                    std::memcpy(words.data() + first, part.data(), part.size_bytes());
                });
            const auto mismatch = std::mismatch(expected.begin(), expected.end(), words.begin());
            if (mismatch.first != expected.end()) {
                FAIL("word " << mismatch.first - expected.begin() << " of " << expected.size()
                             << ": CPU " << std::hex << *mismatch.first << ", device "
                             << *mismatch.second);
            }
        }
    });
}

TEST_CASE("equalisation_sums leaves the tables and scratch beyond its batch alone",
          "[adaptive_histogram_equalisation][gpu]") {
    // Two nodes, so 62 of the 64 invocations of the group have no node. Tables and scratch hold
    // 64 nodes; the words of the two nodes that the kernel writes, and all words of the others,
    // start as a pattern that any write changes (the others' flags would select full
    // equalisation, their sums would be written).
    constexpr std::uint32_t bins = 256;
    constexpr std::uint32_t stride = bins + 1;
    constexpr std::uint32_t state = bins + 4;
    constexpr std::uint32_t nodes = 64;
    constexpr std::uint32_t pattern = 0x5A5A5A5AU;
    std::vector<std::uint32_t> tables(nodes * stride, pattern);
    std::vector<std::uint32_t> scratch(nodes * state, pattern);
    const auto put_double = [&](std::uint32_t node, std::uint32_t word, double value) {
        const auto bits = std::bit_cast<std::uint64_t>(value);
        scratch[node * state + word] = static_cast<std::uint32_t>(bits);
        scratch[node * state + word + 1] = static_cast<std::uint32_t>(bits >> 32U);
    };
    // Node 0: a count in every bin, full equalisation (flags = N without the limit bit). Its
    // heights stand in words 1 .. n of the table (the last is not read), its sums go into the
    // table (high words) and into the scratch after its five words of state (low words).
    std::vector<std::int32_t> full(bins, 1);
    tables[0] = 0;
    std::copy(full.begin(), full.end(), tables.begin() + 1);
    scratch[0] = bins;
    put_double(0, 1, 2.0);
    put_double(0, 3, 0.0);
    // Node 1: limited, with a clipping level and a raise that are no whole numbers (the kernel
    // takes them as given), so that every prefix is fractional from the first bin on.
    std::vector<std::int32_t> limited(bins);
    for (std::uint32_t k = 0; k < bins; ++k) {
        limited[k] = static_cast<std::int32_t>((k * 37U) % 11U) + (k % 50U == 3U ? 400 : 0);
    }
    std::int64_t total = 0;
    for (const std::int32_t h : limited) {
        total += h;
    }
    const double limit = 2.3;
    const double cap = limit * static_cast<double>(total) / static_cast<double>(bins);
    const double clip = 7.0 / 3.0;
    const double raise = cap - clip;
    REQUIRE(clip != std::floor(clip));
    REQUIRE(raise != std::floor(raise));
    tables[stride] = 0;
    std::copy(limited.begin(), limited.end(), tables.begin() + stride + 1);
    scratch[state] = static_cast<std::uint32_t>(total) | 0x80000000U;
    put_double(1, 1, clip);
    put_double(1, 3, raise);
    // The CPU's sums: in the order of the bins, both additions rounded (node_table).
    const auto expected = [&](const std::vector<std::int32_t>& counts, bool limited_branch,
                              double level, double added) {
        std::vector<double> sums(bins);
        double sum = 0.0;
        std::int64_t whole = 0;
        for (std::uint32_t k = 0; k < bins; ++k) {
            if (limited_branch) {
                sum += std::min(static_cast<double>(counts[k]), level) + added;
                sums[k] = sum;
            } else {
                whole += counts[k];
                sums[k] = static_cast<double>(whole);
            }
        }
        return sums;
    };
    const auto put = [](starbench::GpuBuffer& buffer, const std::vector<std::uint32_t>& words) {
        starbench::detail::write_buffer(buffer, 0, words.size(),
                                        [&](std::size_t first, std::span<float> part) {
                                            std::memcpy(part.data(), words.data() + first,
                                                        part.size_bytes());
                                        });
    };
    const auto get = [](const starbench::GpuBuffer& buffer, std::size_t count) {
        std::vector<std::uint32_t> words(count);
        starbench::detail::read_buffer(buffer, 0, count,
                                       [&](std::size_t first, std::span<const float> part) {
                                           std::memcpy(words.data() + first, part.data(),
                                                       part.size_bytes());
                                       });
        return words;
    };
    const std::array<std::vector<double>, 2> sums{expected(full, false, 0.0, 0.0),
                                                  expected(limited, true, clip, raise)};
    on_each_float64_way([&](GpuDevice& device) {
        const starbench::GpuKernel kernel = starbench::detail::create_tile_kernel(
            device, "equalisation_sums", starbench::kernels::equalisation_sums);
        starbench::GpuBuffer table_buffer = device.create_buffer(tables.size());
        starbench::GpuBuffer scratch_buffer = device.create_buffer(scratch.size());
        put(table_buffer, tables);
        put(scratch_buffer, scratch);
        const std::array<std::uint32_t, 4> parameters{0, bins, 0, 2};
        kernel.run({&table_buffer, &scratch_buffer}, starbench::gpu_parameter_bytes(parameters),
                   {starbench::gpu_group_count(2, 64)});
        const auto table_words = get(table_buffer, tables.size());
        const auto scratch_words = get(scratch_buffer, scratch.size());
        for (std::uint32_t node = 0; node < 2; ++node) {
            CAPTURE(node);
            const std::uint32_t* table = table_words.data() + node * stride;
            const std::uint32_t* work = scratch_words.data() + node * state;
            // The sum of the first k bins as a double: high word in the table, low word after
            // the state; m[0] stays, m[n] is 1.
            CHECK(table[0] == 0U);
            for (std::uint32_t k = 1; k < bins; ++k) {
                CAPTURE(k);
                const auto bits = std::bit_cast<std::uint64_t>(sums[node][k - 1]);
                CHECK(table[k] == static_cast<std::uint32_t>(bits >> 32U));
                CHECK(work[4 + k] == static_cast<std::uint32_t>(bits));
            }
            CHECK(table[bins] == 0x3F800000U);
        }
        CHECK(std::all_of(table_words.begin() + 2 * stride, table_words.end(),
                          [](std::uint32_t word) { return word == pattern; }));
        CHECK(std::all_of(scratch_words.begin() + 2 * state, scratch_words.end(),
                          [](std::uint32_t word) { return word == pattern; }));
    });
}
