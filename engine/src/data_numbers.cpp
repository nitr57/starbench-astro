// SPDX-License-Identifier: GPL-3.0-or-later

// Images in data numbers (starbench/data_numbers.h).
//
// Other programs: Siril (GPL-3.0-or-later, https://gitlab.com/free-astro/siril, file
// src/io/image_format_fits.c) divides the samples of a floating-point FITS file by 65535 when
// its largest sample, which takes the place of the DATAMAX keyword in the files of other
// programs, is above 10, and by 255 only those of a file stored in 8 bits. Seti Astro Suite Pro
// (GPL-3.0, https://github.com/setiastro/setiastrosuitepro) divides by the largest sample when it
// opens a file, if that is above 1. No code was taken from either. Here the factor is fixed, as
// in Siril, so that the zero point and the linearity are kept: scaling a file by its extremes
// would move its zero point with its darkest sample. The rule is Starbench's own, the median and
// not the largest sample or a keyword: one hot pixel, a saturated star or an HDR composition with
// bright stars above 1 does not scale an image, and DATAMAX is written by some programs as the
// largest sample and by others as the full scale.

#include <starbench/data_numbers.h>

#include "process/parallel.h"
#include "statistics_range.h"
#include "text/number_text.h"

#include <array>
#include <atomic>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <variant>

namespace starbench {

namespace {

constexpr std::size_t samples_per_count = std::size_t{1} << 16;

struct Counts {
    std::uint64_t finite = 0;
    std::uint64_t above_one = 0;
};

Counts count_samples(std::span<const float> samples, const ExecutionContext& context) {
    std::atomic<std::uint64_t> finite{0};
    std::atomic<std::uint64_t> above{0};
    ExecutionContext quiet = context;
    quiet.progress = {};
    detail::parallel_for(samples.size(), samples_per_count, quiet,
                         [&](std::size_t begin, std::size_t end) {
                             std::uint64_t f = 0;
                             std::uint64_t a = 0;
                             for (std::size_t i = begin; i < end; ++i) {
                                 const float sample = samples[i];
                                 if (std::isfinite(sample)) {
                                     ++f;
                                     a += sample > 1.0F ? 1 : 0;
                                 }
                             }
                             finite += f;
                             above += a;
                         });
    return {finite.load(), above.load()};
}

double median_of(std::span<const float> samples, const ExecutionContext& context) {
    ExecutionContext quiet = context;
    quiet.progress = {};
    const detail::RangeStatistics statistics = detail::range_statistics(
        samples, -std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), quiet);
    return statistics.count == 0 ? 0.0 : statistics.median;
}

/// Whole numbers from 100 up, four digits below.
std::string median_text(double value) {
    if (std::abs(value) >= 100.0) {
        return detail::integer_text(std::llround(value));
    }
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(4) << value;
    return stream.str();
}

/// "the image", "the red channel" or "channel 4".
std::string channel_name(std::size_t channel, std::size_t channels) {
    if (channels == 1) {
        return "the image";
    }
    if (channels == 3) {
        static constexpr std::array<const char*, 3> colours{"red", "green", "blue"};
        return std::string("the ") + colours[channel] + " channel";
    }
    return "channel " + std::to_string(channel + 1);
}

} // namespace

bool in_data_numbers(std::span<const float> samples, const ExecutionContext& context) {
    const Counts counts = count_samples(samples, context);
    return data_numbers_by_count(counts.finite, counts.above_one);
}

DataNumberScaling scale_data_numbers(Image& image, const ExecutionContext& context) {
    DataNumberScaling scaling;
    if (!in_data_numbers(image.samples(), context)) {
        return scaling;
    }
    scaling.median = median_of(image.samples(), context);
    scaling.factor = 1.0 / data_number_full_scale;
    const double factor = scaling.factor;
    ExecutionContext quiet = context;
    quiet.progress = {};
    const std::span<float> samples = image.samples();
    // As calibration multiplies: in double precision, rounded once.
    detail::parallel_for(
        samples.size(), samples_per_count, quiet, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                samples[i] = static_cast<float>(static_cast<double>(samples[i]) * factor);
            }
        });
    for (HeaderKeyword& keyword : image.metadata().keywords) {
        if (keyword.name != "DATAMIN" && keyword.name != "DATAMAX") {
            continue;
        }
        if (const auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
            keyword.value = static_cast<double>(*integer) * factor;
        } else if (const auto* real = std::get_if<double>(&keyword.value)) {
            keyword.value = *real * factor;
        }
    }
    image.metadata().keywords.push_back({"HISTORY", std::monostate{},
                                         "Starbench: data numbers divided by " +
                                             detail::shortest_real_text(data_number_full_scale) +
                                             " to 0..1"});
    return scaling;
}

std::string data_number_notice(std::string_view name, const DataNumberScaling& scaling) {
    return std::string(name) + " stored its samples as data numbers (median " +
           median_text(scaling.median) + "); they were divided by " +
           detail::shortest_real_text(data_number_full_scale) + " to the range 0 to 1.";
}

void require_unit_range(const Image& image, std::string_view process_label,
                        const ExecutionContext& context) {
    const std::size_t channels = image.channels();
    for (std::size_t c = 0; c < channels; ++c) {
        const std::span<const float> plane = image.plane(c);
        if (in_data_numbers(plane, context)) {
            throw ProcessError(detail::unit_range_refusal(process_label, channel_name(c, channels),
                                                          median_of(plane, context)));
        }
    }
}

namespace detail {

std::string unit_range_refusal(std::string_view process_label, std::string_view subject,
                               double median) {
    std::ostringstream number;
    number.imbue(std::locale::classic());
    number << std::setprecision(6) << median;
    return std::string(process_label) + ": " + std::string(subject) + " (median " + number.str() +
           ") is at or above 1, the brightness of white: the image is not scaled to the range 0 "
           "to 1. Files that store raw counts as floating-point numbers look like this; open the "
           "file again with data numbers scaled to 0 to 1 (the program, starbench-cli and "
           "load_image do so unless told not to), or scale the image to 0 to 1, before applying " +
           std::string(process_label) + ".";
}

} // namespace detail

} // namespace starbench
