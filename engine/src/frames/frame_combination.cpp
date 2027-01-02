// SPDX-License-Identifier: GPL-3.0-or-later

// Combining frames into a master: the mean of every pixel after normalisation and rejection
// (frames/pixel_rejection.cpp), with the frames read a strip of rows at a time.
//
// Normalisation brings every frame to the level of the first before rejection and averaging, by
// the median and the robust standard deviation of each channel (1.4826 x MAD; P. J. Rousseeuw and
// C. Croux, Journal of the American Statistical Association 88 (1993), 1273-1283). Scaling flat
// frames to a common level before they are combined, so that frames taken under changing light
// count alike, is described in S. B. Howell, "Handbook of CCD Astronomy", 2nd edition, Cambridge
// University Press 2006, chapter 4.
//
// Every value that enters the result is computed per pixel from the samples of that pixel and
// from values measured beforehand (the normalisation), always in the same order of frames, so
// that neither the size of the strips nor the number of threads changes a bit of the result.

#include <starbench/frame_combination.h>

#include "frames/acquisition.h"
#include "frames/frame_set.h"
#include "frames/integration_device.h"
#include "frames/integration_frames.h"
#include "frames/large_scale_area.h"
#include "frames/master_overscan.h"
#include "frames/master_row_order.h"
#include "frames/pixel_rejection.h"
#include "io/format.h"
#include "process/parallel.h"
#include "statistics_range.h"
#include <starbench/colour_filter_array.h>

#include <starbench/gpu.h>
#include <starbench/history.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/result_metadata.h>
#include <starbench/statistics.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace starbench {

namespace {

struct NamedRejection {
    FrameRejection value;
    std::string_view identifier;
};

constexpr std::array<NamedRejection, 7> rejections{{
    {FrameRejection::automatic, "automatic"},
    {FrameRejection::none, "none"},
    {FrameRejection::min_max, "min_max"},
    {FrameRejection::percentile_clipping, "percentile_clipping"},
    {FrameRejection::sigma_clipping, "sigma_clipping"},
    {FrameRejection::winsorised_sigma_clipping, "winsorised_sigma_clipping"},
    {FrameRejection::robust_sigma_clipping, "robust_sigma_clipping"},
}};

struct NamedNormalisation {
    FrameNormalisation value;
    std::string_view identifier;
};

constexpr std::array<NamedNormalisation, 4> normalisations{{
    {FrameNormalisation::none, "none"},
    {FrameNormalisation::multiplicative, "multiplicative"},
    {FrameNormalisation::additive, "additive"},
    {FrameNormalisation::additive_with_scaling, "additive_with_scaling"},
}};

// Samples per channel on which the median and the spread of a frame are measured.
constexpr std::size_t statistics_samples = std::size_t{1} << 21U;
// Pixels of a row that are gathered from all frames together when a strip is combined.
constexpr std::size_t tile_width = 64;

/// The rows on which the statistics of a frame are measured: all rows, or evenly spaced ones
/// with at most statistics_samples samples per channel.
std::vector<std::size_t> statistics_rows(std::size_t width, std::size_t height) {
    const std::size_t count =
        std::clamp<std::size_t>(statistics_samples / std::max<std::size_t>(width, 1), 1, height);
    std::vector<std::size_t> rows(count);
    for (std::size_t k = 0; k < count; ++k) {
        rows[k] = (2 * k + 1) * height / (2 * count);
    }
    return rows;
}

/// The median of values (reordered), or NaN for none.
double median_of(std::vector<double>& values) {
    if (values.empty()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const std::size_t n = values.size();
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(n / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double upper = *middle;
    if (n % 2 == 1) {
        return upper;
    }
    return (*std::max_element(values.begin(), middle) + upper) / 2.0;
}

/// A master frame subtracted from every frame, or none.
struct Subtraction {
    std::optional<Image> master;

    [[nodiscard]] double at(std::size_t channel, std::size_t index) const {
        return master ? static_cast<double>(master->plane(channel)[index]) : 0.0;
    }
};

/// The rejection of integrate_frames, on whose device code combine_frames runs, that does the
/// arithmetic of the combiner's (frames/pixel_rejection.cpp).
IntegrationRejection device_rejection(FrameRejection rejection) {
    switch (rejection) {
    case FrameRejection::min_max:
        return IntegrationRejection::min_max;
    case FrameRejection::percentile_clipping:
        return IntegrationRejection::percentile_clipping;
    case FrameRejection::sigma_clipping:
        return IntegrationRejection::sigma_clipping;
    case FrameRejection::winsorised_sigma_clipping:
        return IntegrationRejection::robust_winsorised_sigma_clipping;
    case FrameRejection::robust_sigma_clipping:
        return IntegrationRejection::robust_sigma_clipping;
    case FrameRejection::none:
    case FrameRejection::automatic:
        break;
    }
    return IntegrationRejection::none;
}

bool is_negative_zero(float sample) {
    return std::bit_cast<std::uint32_t>(sample) == std::bit_cast<std::uint32_t>(-0.0F);
}

/// Measures the median and robust standard deviation of every channel of every frame. Frames are
/// measured at once as far as the budget and the threads allow, and the threads left over work
/// within each frame. Without a master to subtract the median and the MAD are selected exactly on
/// those threads (statistics_range.h), which gives the values of median_of, unless a sample is -0
/// (std::nth_element may then pick either zero); otherwise they are measured with median_of.
void measure_frames(const detail::FrameSet& frames, const Subtraction& subtraction,
                    std::size_t memory_budget, std::vector<CombinedFrame>& results,
                    const ExecutionContext& context) {
    const std::size_t width = frames.width();
    const std::size_t channels = frames.channels();
    const bool sites = results.front().median.size() == 4 && channels == 1;
    auto rows = statistics_rows(width, frames.height());
    if (sites && rows.size() < frames.height()) {
        // Sample complete pairs so an even stride cannot miss an entire Bayer row.
        rows.clear();
        for (const auto pair : statistics_rows(width * 2, frames.height() / 2)) {
            rows.push_back(2 * pair);
            rows.push_back(2 * pair + 1);
        }
    }
    // Per frame measured at once: the rows read and one channel of them as doubles.
    const std::size_t bytes_per_frame =
        rows.size() * width * (channels * sizeof(float) + sizeof(double));
    const unsigned threads = std::max(context.thread_count(), 1U);
    ExecutionContext outer = context;
    outer.thread_limit = static_cast<unsigned>(std::clamp<std::size_t>(
        std::min(frames.count(), memory_budget / std::max<std::size_t>(bytes_per_frame, 1)), 1,
        threads));
    ExecutionContext inner;
    inner.thread_limit = std::max(threads / outer.thread_limit, 1U);
    inner.cancel = context.cancel;
    constexpr std::size_t rows_per_block = 8;
    // The working memory of each thread that measures frames (a slot of the outer loop), made
    // once and kept for every frame it measures; within it a row for each slot of the inner loop.
    struct Measuring {
        std::unique_ptr<float[]> samples; // channel c of row k at (c x rows + k) x width
        std::vector<double> values;
        std::vector<std::vector<float>> rows;
    };
    std::vector<Measuring> slots(detail::parallel_slot_count(frames.count(), 1, outer));
    detail::parallel_for_slots(
        frames.count(), 1, outer, [&](std::size_t slot, std::size_t begin, std::size_t end) {
            Measuring& kept = slots[slot];
            if (!kept.samples) {
                kept.samples =
                    std::make_unique_for_overwrite<float[]>(rows.size() * width * channels);
                kept.rows.resize(detail::parallel_slot_count(rows.size(), rows_per_block, inner));
                if (subtraction.master) {
                    // At most every sample, once, rather than growing for every frame.
                    kept.values.reserve(rows.size() * width);
                }
            }
            float* const samples = kept.samples.get();
            std::vector<double>& values = kept.values;
            for (std::size_t frame = begin; frame < end; ++frame) {
                detail::parallel_for_slots(
                    rows.size(), rows_per_block, inner,
                    [&](std::size_t inner_slot, std::size_t first, std::size_t last) {
                        // Every sample is read into it.
                        std::vector<float>& row = kept.rows[inner_slot];
                        row.resize(width * channels);
                        for (std::size_t k = first; k < last; ++k) {
                            frames.read_rows(frame, rows[k], 1, row);
                            for (std::size_t c = 0; c < channels; ++c) {
                                std::copy(row.begin() + static_cast<std::ptrdiff_t>(c * width),
                                          row.begin() +
                                              static_cast<std::ptrdiff_t>((c + 1) * width),
                                          samples + (c * rows.size() + k) * width);
                            }
                        }
                    });
                CombinedFrame& result = results[frame];
                for (std::size_t group = 0; group < result.median.size(); ++group) {
                    const std::size_t c = sites ? 0 : group;
                    const std::span<const float> channel(samples + c * rows.size() * width,
                                                         rows.size() * width);
                    if (!sites && !subtraction.master &&
                        std::none_of(channel.begin(), channel.end(), is_negative_zero)) {
                        const detail::RangeStatistics statistics =
                            detail::range_statistics(channel, -std::numeric_limits<double>::max(),
                                                     std::numeric_limits<double>::max(), inner);
                        result.median[c] = statistics.median;
                        result.noise[c] = mad_to_standard_deviation * statistics.mad;
                        continue;
                    }
                    values.clear();
                    for (std::size_t k = 0; k < rows.size(); ++k) {
                        if (sites && rows[k] % 2 != group / 2) {
                            continue;
                        }
                        for (std::size_t x = sites ? group % 2 : 0; x < width; x += sites ? 2 : 1) {
                            const double value = static_cast<double>(channel[k * width + x]) -
                                                 subtraction.at(c, rows[k] * width + x);
                            if (std::isfinite(value)) {
                                values.push_back(value);
                            }
                        }
                    }
                    const double median = median_of(values);
                    for (double& value : values) {
                        value = std::abs(value - median);
                    }
                    result.median[group] = median;
                    result.noise[group] = mad_to_standard_deviation * median_of(values);
                }
            }
        });
}

/// Sets offset, scale and reference of every frame from the statistics. Throws ProcessError for a
/// frame that cannot be normalised.
void set_normalisation(FrameNormalisation normalisation, std::vector<CombinedFrame>& frames) {
    const CombinedFrame& first = frames.front();
    for (CombinedFrame& frame : frames) {
        for (std::size_t c = 0; c < frame.median.size(); ++c) {
            frame.offset[c] = 0.0;
            frame.scale[c] = 1.0;
            frame.reference[c] = 0.0;
            const double median = frame.median[c];
            const double noise = frame.noise[c];
            const std::string channel =
                frame.median.size() == 1 ? std::string() : " in channel " + std::to_string(c + 1);
            switch (normalisation) {
            case FrameNormalisation::none:
                break;
            case FrameNormalisation::multiplicative:
                if (!(median > 0.0) || !(first.median[c] > 0.0)) {
                    throw ProcessError(
                        "the frame " + detail::path_text(frame.path) + " has the median " +
                        detail::number_text(median) + channel +
                        ", but multiplicative normalisation needs a median above 0 in every "
                        "frame (was the right master subtracted?)");
                }
                frame.scale[c] = first.median[c] / median;
                break;
            case FrameNormalisation::additive:
            case FrameNormalisation::additive_with_scaling:
                if (!std::isfinite(median)) {
                    throw ProcessError("the frame " + detail::path_text(frame.path) +
                                       " has no finite samples" + channel);
                }
                frame.offset[c] = median;
                frame.reference[c] = first.median[c];
                if (normalisation == FrameNormalisation::additive_with_scaling) {
                    if (!(noise > 0.0) || !(first.noise[c] > 0.0)) {
                        throw ProcessError("the frame " + detail::path_text(frame.path) +
                                           " has no measurable spread" + channel +
                                           " (its MAD is 0), which additive normalisation with "
                                           "scaling needs");
                    }
                    frame.scale[c] = first.noise[c] / noise;
                }
                break;
            }
        }
    }
}

std::string sigma_text(const FrameCombinationOptions& options) {
    return "low " + detail::number_text(options.sigma_low) + ", high " +
           detail::number_text(options.sigma_high);
}

/// HISTORY entries that say how the image was made.
std::vector<std::string> history(const FrameCombinationOptions& options,
                                 const FrameCombinationReport& report, std::size_t frames) {
    std::string rejection(frame_rejection_identifier(report.rejection));
    if (report.rejection == FrameRejection::sigma_clipping ||
        report.rejection == FrameRejection::winsorised_sigma_clipping ||
        report.rejection == FrameRejection::robust_sigma_clipping) {
        rejection += " (" + sigma_text(options) + ")";
    } else if (report.rejection == FrameRejection::min_max) {
        rejection += " (low " + std::to_string(options.min_max_low) + ", high " +
                     std::to_string(options.min_max_high) + ")";
    } else if (report.rejection == FrameRejection::percentile_clipping) {
        rejection += " (low " + detail::number_text(options.percentile_low) + ", high " +
                     detail::number_text(options.percentile_high) + ")";
    }
    std::vector<std::string> entries{
        "Starbench combine_frames: mean of " + std::to_string(frames) + " frames",
        "rejection " + rejection,
        "normalisation " + std::string(frame_normalisation_identifier(report.normalisation)),
    };
    if (report.frames.front().scale.size() == 4 && report.rejected_low.size() == 1) {
        entries.emplace_back("normalised each Bayer site independently");
    }
    if (options.large_scale_flats && options.normalisation == FrameNormalisation::multiplicative &&
        report.rejection != FrameRejection::none) {
        entries.emplace_back("large-scale flat rejection, low and high, 2 layers, growth 2");
    }
    if (!options.overscan.empty()) {
        entries.emplace_back("overscan correction before combination (SBOV fields)");
    }
    if (options.subtract) {
        entries.push_back(
            "subtracted from every frame: " + detail::path_text(options.subtract->filename()) +
            detail::row_order_note(options.io, *options.subtract));
    }
    return entries;
}

void check_options(const FrameCombinationOptions& options) {
    const auto check_sigma = [](double value, const char* name) {
        if (!std::isfinite(value) || !(value > 0.0)) {
            throw ParameterError(name, detail::number_text(value) + " is not a positive number");
        }
    };
    check_sigma(options.sigma_low, "sigma_low");
    check_sigma(options.sigma_high, "sigma_high");
    const auto check_share = [](double value, const char* name) {
        if (!std::isfinite(value) || value < 0.0) {
            throw ParameterError(name, detail::number_text(value) + " is not 0 or more");
        }
    };
    check_share(options.percentile_low, "percentile_low");
    check_share(options.percentile_high, "percentile_high");
}

} // namespace

std::string_view frame_rejection_identifier(FrameRejection rejection) noexcept {
    for (const auto& entry : rejections) {
        if (entry.value == rejection) {
            return entry.identifier;
        }
    }
    return "unknown";
}

std::optional<FrameRejection> frame_rejection_from_identifier(std::string_view text) {
    for (const auto& entry : rejections) {
        if (entry.identifier == text) {
            return entry.value;
        }
    }
    return std::nullopt;
}

std::string_view frame_normalisation_identifier(FrameNormalisation normalisation) noexcept {
    for (const auto& entry : normalisations) {
        if (entry.value == normalisation) {
            return entry.identifier;
        }
    }
    return "unknown";
}

std::optional<FrameNormalisation> frame_normalisation_from_identifier(std::string_view text) {
    for (const auto& entry : normalisations) {
        if (entry.identifier == text) {
            return entry.value;
        }
    }
    return std::nullopt;
}

std::size_t frame_memory_budget(std::size_t physical_memory) noexcept {
    constexpr auto largest = static_cast<std::size_t>(
        std::min<std::uint64_t>(std::uint64_t{32} << 30U, std::numeric_limits<std::size_t>::max()));
    if (physical_memory == 0) {
        return least_frame_memory_budget;
    }
    return std::clamp(physical_memory / 4, least_frame_memory_budget, largest);
}

std::size_t default_frame_memory_budget() noexcept {
    return frame_memory_budget(physical_memory());
}

FrameRejection automatic_frame_rejection(std::size_t frame_count,
                                         FrameNormalisation normalisation) noexcept {
    if (frame_count < 3) {
        return FrameRejection::none;
    }
    if (frame_count < 6) {
        // The limits of percentile clipping are shares of a pixel's level: without a
        // normalisation the frames are bias or dark frames, whose level is the camera's offset.
        return normalisation == FrameNormalisation::none ? FrameRejection::min_max
                                                         : FrameRejection::percentile_clipping;
    }
    if (frame_count < 10) {
        return FrameRejection::robust_sigma_clipping;
    }
    return FrameRejection::winsorised_sigma_clipping;
}

FrameCombination combine_frames(std::span<const std::filesystem::path> paths,
                                const FrameCombinationOptions& given,
                                const ExecutionContext& context) {
    check_options(given);
    FrameCombinationOptions options = given;
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    detail::FrameStackClock clock;
    detail::FrameSet frames(paths, options.io);
    const auto overscan = parse_overscan(options.overscan);
    if (overscan) {
        frames.stage_frames(
            options.temporary_directory, options.io,
            [&](Image image, const auto& path) {
                return detail::correct_master_frame(std::move(image), *overscan, path);
            },
            context.part(0, 0.25));
    }
    const std::size_t count = frames.count();
    const std::size_t width = frames.width();
    const std::size_t height = frames.height();
    const std::size_t channels = frames.channels();

    FrameCombinationReport report;
    report.rejection = options.rejection == FrameRejection::automatic
                           ? automatic_frame_rejection(count, options.normalisation)
                           : options.rejection;
    report.normalisation = options.normalisation;
    report.rejected_low.assign(channels, 0);
    report.rejected_high.assign(channels, 0);

    const bool flats = options.normalisation == FrameNormalisation::multiplicative;
    const auto pattern = [&](std::size_t k) {
        const auto& info = frames.reader(k).info();
        auto raw = read_cfa_pattern(info.metadata, channels, info.height, &info).pattern;
        if (raw && overscan) {
            raw = overscan_corrected_pattern(*overscan, info.width, info.height, *raw,
                                             info.format == FileFormat::raw);
        }
        return raw;
    };
    const auto bayer = pattern(0);
    const bool sites = flats && options.cfa_sites && bayer.has_value();
    const std::size_t groups = sites ? 4 : channels;
    const bool expand =
        flats && options.large_scale_flats && report.rejection != FrameRejection::none;
    if (flats && options.cfa_sites) {
        for (std::size_t k = 1; k < count; ++k) {
            if (pattern(k) != bayer) {
                throw ProcessError("Bayer patterns of the flats differ or are missing: " +
                                   detail::path_text(paths[k]));
            }
        }
        if (sites && (width < 2 || height < 2)) {
            throw ProcessError("Bayer flats need at least one complete cell");
        }
    }

    // Remarks about the list: repeated files and settings that differ from the first frame's.
    const detail::AcquisitionSettings first_settings =
        detail::acquisition_settings(frames.reader(0).info().metadata);
    std::set<std::filesystem::path> seen;
    for (std::size_t frame = 0; frame < count; ++frame) {
        const std::filesystem::path normal = paths[frame].lexically_normal();
        if (!seen.insert(normal).second) {
            report.warnings.push_back(detail::path_text(paths[frame]) +
                                      ": the file is in the list more than once");
        }
        if (frame > 0) {
            for (std::string& remark : detail::compare_settings(
                     detail::acquisition_settings(frames.reader(frame).info().metadata),
                     first_settings, detail::path_text(paths[frame]),
                     "the first frame (" + detail::path_text(paths[0]) + ")")) {
                report.warnings.push_back(std::move(remark));
            }
        }
    }

    Subtraction subtraction;
    if (options.subtract) {
        const detail::MasterRows rows{options.subtract, "the master to subtract"};
        if (const auto settled = detail::settle_row_orders(
                options.io, std::span(&rows, 1), paths, detail::HotPixelsIn::raw_frames, context)) {
            for (std::string& warning : detail::row_order_warnings(*settled, "the frames")) {
                report.warnings.push_back(std::move(warning));
            }
        }
        subtraction.master = options.io.load(*options.subtract, detail::reading_context(context));
        if (overscan) {
            subtraction.master = detail::correct_master_frame(std::move(*subtraction.master),
                                                              *overscan, *options.subtract);
        }
        const Image& master = *subtraction.master;
        if (master.width() != width || master.height() != height || master.channels() != channels) {
            throw ProcessError(
                "the master to subtract, " + detail::path_text(*options.subtract) + ", is " +
                detail::size_text(master.width(), master.height(), master.channels()) +
                ", but the frames are " + detail::size_text(width, height, channels));
        }
    }

    // Progress: decoding (if any frame needs it), statistics, then the strips.
    std::size_t indirect = 0;
    for (std::size_t frame = 0; frame < count; ++frame) {
        indirect += frames.reader(frame).direct() ? 0U : 1U;
    }
    const double decoding_end = overscan || indirect > 0 ? 0.25 : 0.0;
    const double statistics_end = decoding_end + 0.05;
    if (!overscan) {
        frames.decode_indirect_frames(options.temporary_directory, options.memory_budget,
                                      context.part(0.0, decoding_end));
    }
    report.decoded_frames = frames.decoded_count();
    clock.mark(&detail::FrameStackTimes::decoding);

    report.frames.resize(count);
    for (std::size_t frame = 0; frame < count; ++frame) {
        CombinedFrame& result = report.frames[frame];
        result.path = paths[frame];
        result.median.assign(groups, 0.0);
        result.noise.assign(groups, 0.0);
        result.offset.assign(groups, 0.0);
        result.scale.assign(groups, 1.0);
        result.reference.assign(groups, 0.0);
    }
    measure_frames(frames, subtraction, options.memory_budget, report.frames,
                   context.part(decoding_end, statistics_end));
    clock.mark(&detail::FrameStackTimes::statistics);
    set_normalisation(report.normalisation, report.frames);

    // The strips: as many rows of all frames as the budget holds, at least one.
    const std::size_t row_bytes = count * channels * width * sizeof(float);
    report.rows_per_strip = std::clamp<std::size_t>(
        options.memory_budget / std::max<std::size_t>(row_bytes, 1), 1, height);
    report.strip_count = (height + report.rows_per_strip - 1) / report.rows_per_strip;

    Image result = Image::uninitialized(width, height, channels);
    const detail::RejectionSettings settings{
        report.rejection,     options.sigma_low,      options.sigma_high,     options.min_max_low,
        options.min_max_high, options.percentile_low, options.percentile_high};
    std::vector<std::uint64_t> frame_low(count * channels, 0);
    std::vector<std::uint64_t> frame_high(count * channels, 0);
    std::uint64_t non_finite = 0;
    std::mutex counts_mutex;

    // The decoded copies of the frames are removed and the strip buffers released while the last
    // strips are combined; the destructor of background waits for them, and that of frames
    // removes the copies after a failure.
    detail::BackgroundTasks background;
    // Two bits per sample, with exclusive ownership of whole rows in the first pass.
    const std::size_t pitch = (width + 3) / 4;
    std::vector<std::vector<std::uint8_t>> masks;
    bool marking = expand;
    if (expand) {
        masks.resize(count * channels);
        for (auto& mask : masks) {
            mask.resize(pitch * height);
        }
    }
    // One pixel: the samples of the frames at column x of row y in channel c, sample(frame) each,
    // into output, with the samples rejected low and high added to low and high per frame and the
    // non-finite ones to skipped.
    struct PixelWork {
        explicit PixelWork(const detail::RejectionSettings& settings, std::size_t frames)
            : combiner(settings), low(frames, 0), high(frames, 0) {
            samples.reserve(frames);
            sources.reserve(frames);
        }
        detail::PixelCombiner combiner;
        std::vector<double> samples;
        std::vector<std::size_t> sources;
        std::vector<detail::SampleFate> fates;
        std::vector<std::uint64_t> low;
        std::vector<std::uint64_t> high;
        std::uint64_t skipped = 0;
    };
    const auto combine_pixel = [&](PixelWork& work, std::size_t c, std::size_t y, std::size_t x,
                                   const auto& sample, float& output) {
        const double subtract = subtraction.at(c, y * width + x);
        const auto group = sites ? CfaPattern::place(x, y) : c;
        work.samples.clear();
        work.sources.clear();
        for (std::size_t frame = 0; frame < count; ++frame) {
            const double value = static_cast<double>(sample(frame)) - subtract;
            if (!std::isfinite(value)) {
                ++work.skipped;
                continue;
            }
            const CombinedFrame& f = report.frames[frame];
            work.samples.push_back((value - f.offset[group]) * f.scale[group] + f.reference[group]);
            work.sources.push_back(frame);
        }
        if (work.samples.empty()) {
            output = std::numeric_limits<float>::quiet_NaN();
            return;
        }
        work.fates.resize(work.samples.size());
        output = static_cast<float>(work.combiner.combine(work.samples, work.fates));
        if (expand) {
            using Fate = detail::SampleFate;
            const auto shift = 2 * (x % 4);
            const auto at = [&](std::size_t i) -> std::uint8_t& {
                return masks[work.sources[i] * channels + c][y * pitch + x / 4];
            };
            if (marking) {
                for (std::size_t i = 0; i < work.fates.size(); ++i) {
                    const auto fate = work.fates[i];
                    const unsigned bits = fate == Fate::kept           ? 0
                                          : fate == Fate::rejected_low ? 1
                                                                       : 2;
                    at(i) |= static_cast<std::uint8_t>(bits << shift);
                }
                return;
            }
            // Never empty a pixel. If all survivors fall in grown areas, keep the first mean.
            std::size_t kept = 0;
            double sum = 0;
            for (std::size_t i = 0; i < work.fates.size(); ++i) {
                if (work.fates[i] == Fate::kept && ((at(i) >> shift) & 3) == 0) {
                    sum += work.samples[i];
                    ++kept;
                }
            }
            if (kept != 0) {
                output = static_cast<float>(sum / static_cast<double>(kept));
                for (std::size_t i = 0; i < work.fates.size(); ++i) {
                    const auto bits = (at(i) >> shift) & 3;
                    if (work.fates[i] == Fate::kept && bits != 0) {
                        work.fates[i] = (bits & 1) ? Fate::rejected_low : Fate::rejected_high;
                    }
                }
            }
        }
        for (std::size_t i = 0; i < work.fates.size(); ++i) {
            if (work.fates[i] == detail::SampleFate::rejected_low) {
                ++work.low[work.sources[i]];
            } else if (work.fates[i] == detail::SampleFate::rejected_high) {
                ++work.high[work.sources[i]];
            }
        }
    };
    // The counts of work, added to the run's (into null) or to into, and cleared.
    const auto add_counts = [&](PixelWork& work, std::size_t c, detail::StripCounts* into) {
        const std::lock_guard lock(counts_mutex);
        for (std::size_t frame = 0; frame < count; ++frame) {
            if (into != nullptr) {
                const std::size_t at = (frame * channels + c) * detail::frame_counters;
                into->frames[at] += work.low[frame];
                into->frames[at + 1] += work.high[frame];
            } else {
                frame_low[frame * channels + c] += work.low[frame];
                frame_high[frame * channels + c] += work.high[frame];
            }
            work.low[frame] = 0;
            work.high[frame] = 0;
        }
        (into != nullptr ? into->non_finite : non_finite) += work.skipped;
        work.skipped = 0;
    };
    // Blocks block_begin to block_end of the strip, one per row of one channel (channel after
    // channel), columns column_begin to column_end, on the CPU.
    const auto combine_blocks = [&](const detail::FrameStrip& strip, std::size_t block_begin,
                                    std::size_t block_end, std::size_t column_begin,
                                    std::size_t column_end) {
        const std::size_t rows = strip.rows();
        PixelWork work(settings, count);
        std::vector<float> tile(count * tile_width);
        std::vector<const float*> frame_rows(count);
        for (std::size_t block = block_begin; block < block_end; ++block) {
            const std::size_t c = block / rows;
            const std::size_t r = block % rows;
            const std::size_t y = strip.first_row() + r;
            const auto output = result.plane(c).subspan(y * width, width);
            for (std::size_t frame = 0; frame < count; ++frame) {
                frame_rows[frame] = strip.row(frame, c, r);
            }
            for (std::size_t x0 = column_begin; x0 < column_end; x0 += tile_width) {
                const std::size_t n = std::min(tile_width, column_end - x0);
                for (std::size_t frame = 0; frame < count; ++frame) {
                    const float* source = frame_rows[frame] + x0;
                    std::copy(source, source + n,
                              tile.begin() + static_cast<std::ptrdiff_t>(frame * tile_width));
                }
                for (std::size_t dx = 0; dx < n; ++dx) {
                    combine_pixel(
                        work, c, y, x0 + dx,
                        [&](std::size_t frame) { return tile[frame * tile_width + dx]; },
                        output[x0 + dx]);
                }
            }
            add_counts(work, c, nullptr);
        }
    };

    // The device, if the context names one that can combine the run exactly, as integrate_frames'
    // none, min/max, percentile clipping, sigma clipping, robust sigma clipping and robust
    // winsorised sigma clipping (the arithmetic of frames/pixel_rejection.cpp) with an average of
    // weight 1.
    IntegrationOptions device_options;
    detail::DeviceIntegrationRun device_run;
    // The device memory of the run, held while device exists and released with it.
    detail::GpuMemoryReservation reservation;
    std::optional<detail::DeviceIntegration> device;
    if (context.gpu.device != nullptr && expand) {
        report.device_note = "Large-scale flat rejection runs on the CPU.";
    } else if (context.gpu.device != nullptr) {
        device_options.rejection = device_rejection(report.rejection);
        device_options.sigma_low = options.sigma_low;
        device_options.sigma_high = options.sigma_high;
        device_options.min_max_low = options.min_max_low;
        device_options.min_max_high = options.min_max_high;
        device_options.percentile_low = options.percentile_low;
        device_options.percentile_high = options.percentile_high;
        device_options.clip_low = true;
        device_options.clip_high = true;
        device_options.range_low = false;
        device_options.range_high = false;
        device_options.rejection_maps = false;
        device_options.map_range_rejection = false;
        device_options.combination = IntegrationCombination::average;
        device_run.options = &device_options;
        device_run.frames = count;
        device_run.channels = channels;
        device_run.width = width;
        device_run.subtract = subtraction.master.has_value();
        device_run.keep_some = true;
        device_run.cfa_sites = sites;
        for (std::size_t c = 0; c < groups; ++c) {
            for (const CombinedFrame& f : report.frames) {
                device_run.parameters.push_back({f.offset[c], f.scale[c], f.reference[c],
                                                 f.offset[c], f.scale[c], f.reference[c], 1.0,
                                                 1.0});
            }
        }
        // What a run may take of the device's memory with none of this program's other runs on
        // it decides whether the device takes part, as the run decides; the memory is then
        // reserved, waiting while other runs of this program hold it.
        const GpuDeviceInfo& info = context.gpu.device->info();
        std::optional<std::string> refusal = detail::device_integration_refusal(
            info, detail::gpu_memory_allowance(*context.gpu.device), device_run,
            context.gpu.max_tile_pixels);
        detail::GpuMemoryAllowance allowance;
        if (!refusal) {
            const detail::DeviceIntegrationMemory memory =
                detail::device_integration_memory(info, device_run, context.gpu.max_tile_pixels);
            reservation = detail::reserve_gpu_memory(context, memory.least, memory.wanted);
            allowance = reservation.allowance();
            if (reservation.granted()) {
                allowance.bytes = reservation.bytes();
            }
            refusal = detail::device_integration_refusal(info, allowance, device_run,
                                                         context.gpu.max_tile_pixels);
        }
        if (refusal) {
            report.device_note = std::move(*refusal);
            // The run leaves the device: other runs may have the memory now.
            reservation.release();
        } else {
            try {
                device.emplace(*context.gpu.device, device_run, context.gpu.max_tile_pixels,
                               allowance);
            } catch (const GpuError& error) {
                report.device_note =
                    "The rejection and combination ran on the CPU: " + std::string(error.what());
                reservation.release();
            }
        }
    }

    clock.mark(&detail::FrameStackTimes::preparation);

    // Without the device the threads combine the strip; with it, the device and the threads
    // share its rows (DeviceIntegration::share). If the device fails, the CPU combines its rows of
    // this strip it had not finished and every strip after it.
    const auto combine = [&](const detail::FrameStrip& strip, const ExecutionContext& part) {
        if (!device) {
            detail::parallel_for(strip.rows() * channels, 1, part,
                                 [&](std::size_t block_begin, std::size_t block_end) {
                                     combine_blocks(strip, block_begin, block_end, 0, width);
                                 });
            return;
        }
        const auto rows_of = [&strip, width](const Image& image) {
            return [&strip, &image, width](std::size_t c, std::size_t r) {
                return image.plane(c).data() + (strip.first_row() + r) * width;
            };
        };
        detail::DeviceStripOutput output;
        output.result = [&](std::size_t c, std::size_t r) {
            return result.plane(c).data() + (strip.first_row() + r) * width;
        };
        if (subtraction.master) {
            output.subtracted = rows_of(*subtraction.master);
        }
        output.on_cpu = [&](std::size_t c,
                            std::span<const std::pair<std::size_t, std::size_t>> pixels,
                            detail::StripCounts& into) {
            PixelWork work(settings, count);
            for (const auto& [r, x] : pixels) {
                const std::size_t y = strip.first_row() + r;
                combine_pixel(
                    work, c, y, x, [&](std::size_t frame) { return strip.row(frame, c, r)[x]; },
                    result.plane(c)[y * width + x]);
            }
            add_counts(work, c, &into);
        };
        const detail::SharedStrip shared = device->share(
            strip, output,
            [&](std::size_t r, std::size_t c, std::size_t column_begin, std::size_t column_end) {
                combine_blocks(strip, c * strip.rows() + r, c * strip.rows() + r + 1, column_begin,
                               column_end);
            },
            part);
        {
            const std::lock_guard lock(counts_mutex);
            for (std::size_t i = 0; i < count * channels; ++i) {
                frame_low[i] += shared.counts.frames[i * detail::frame_counters];
                frame_high[i] += shared.counts.frames[i * detail::frame_counters + 1];
            }
            non_finite += shared.counts.non_finite;
        }
        report.device_rows += shared.device_rows;
        report.device_cpu_pixels = device->pixels_on_cpu();
        if (device->failed()) {
            std::string reason = shared.failure;
            if (reason.ends_with('.')) {
                reason.pop_back();
            }
            report.device_note = "The GPU device " + context.gpu.device->info().name + " failed (" +
                                 reason + "); the CPU combined the rows from " +
                                 std::to_string(strip.first_row() + shared.failed_row + 1) + " on.";
            device.reset();
            reservation.release();
        }
    };
    std::vector<std::size_t> all(count);
    for (std::size_t frame = 0; frame < count; ++frame) {
        all[frame] = frame;
    }
    if (expand) {
        detail::read_strips(
            frames, detail::StripReading{all, 0, height, report.rows_per_strip},
            context.part(statistics_end, 0.4), background, [] {}, combine, clock);
        non_finite = 0;
        marking = false;
        const auto growing = context.part(0.4, 0.6);
        const double steps = 2.0 * static_cast<double>(masks.size());
        for (std::size_t k = 0; k < masks.size(); ++k) {
            auto& mask = masks[k];
            for (unsigned bit : {1U, 2U}) {
                if (context.cancel_requested()) {
                    throw ProcessCancelled();
                }
                // The area joins the marks of its side in a copy, as the rows of the mask are read
                // while those of the area are written.
                auto grown = mask;
                detail::large_scale_area_rows(
                    {.width = width, .height = height}, 2, 2,
                    [&](std::size_t y, std::span<std::uint8_t> rejected) {
                        const auto* marks = mask.data() + y * pitch;
                        for (std::size_t x = 0; x < width; ++x) {
                            rejected[x] = (marks[x / 4] >> (2 * (x % 4)) & bit) != 0 ? 1 : 0;
                        }
                    },
                    [&](std::size_t y, std::span<const std::uint64_t> area) {
                        auto* marks = grown.data() + y * pitch;
                        for (std::size_t x = 0; x < width; ++x) {
                            if ((area[x / 64] >> (x % 64) & 1U) != 0) {
                                marks[x / 4] |= static_cast<std::uint8_t>(bit << (2 * (x % 4)));
                            }
                        }
                    },
                    context);
                mask.swap(grown);
            }
            growing.report_progress(static_cast<double>(2 * (k + 1)) / steps);
        }
    }
    detail::read_strips(
        frames, detail::StripReading{all, 0, height, report.rows_per_strip},
        context.part(expand ? 0.6 : statistics_end, 1.0), background,
        [&frames] { frames.remove_decoded_frames(); }, combine, clock);

    for (std::size_t frame = 0; frame < count; ++frame) {
        for (std::size_t c = 0; c < channels; ++c) {
            report.frames[frame].rejected_low += frame_low[frame * channels + c];
            report.frames[frame].rejected_high += frame_high[frame * channels + c];
            report.rejected_low[c] += frame_low[frame * channels + c];
            report.rejected_high[c] += frame_high[frame * channels + c];
        }
    }
    report.non_finite_samples = non_finite;
    if (report.device_rows > 0) {
        report.device = context.gpu.device->info().name;
    } else if (device) {
        report.device_note = "The CPU combined every row: the GPU device " +
                             context.gpu.device->info().name +
                             " would not have made it faster, by the speeds of both measured on "
                             "the run.";
    }
    device.reset();
    reservation.release();

    // The first frame's metadata, with the number of frames and how they were combined. The
    // astrometric solution follows result_metadata.h: registered frames all have the
    // reference's, which the stack keeps; frames whose solutions differ give a stack without one.
    ImageMetadata metadata = frames.reader(0).info().metadata;
    if (overscan) {
        detail::record_master_overscan(metadata, *overscan);
        std::erase_if(metadata.keywords, [](const auto& k) { return k.name == "PEDESTAL"; });
    }
    if (sites || (overscan && bayer)) {
        std::erase_if(metadata.keywords, [](const auto& k) {
            return k.name == "BAYERPAT" || k.name == "XBAYROFF" || k.name == "YBAYROFF";
        });
        metadata.keywords.push_back(
            {"BAYERPAT", bayer->text(), "CFA pattern from the top left pixel"});
    } else if (!overscan) {
        name_cfa_pattern_as_loaded(metadata, channels, height, frames.reader(0).info());
    }
    std::vector<MetadataSource> headers;
    for (std::size_t frame = 0; frame < count; ++frame) {
        const ImageFileInfo& info = frames.reader(frame).info();
        headers.push_back(
            {&info.metadata, detail::path_text(paths[frame].filename()), info.width, info.height});
    }
    const CarriedSolution carried = carried_solution(headers, result.width(), result.height());
    if (carried.source != std::size_t{0}) {
        remove_world_coordinates(metadata);
        if (carried.source) {
            for (const HeaderKeyword& keyword : headers[*carried.source].metadata->keywords) {
                if (is_world_coordinate_keyword(keyword.name)) {
                    metadata.keywords.push_back(keyword);
                }
            }
        }
    }
    report.warnings.insert(report.warnings.end(), carried.notes.begin(), carried.notes.end());
    std::erase_if(metadata.keywords,
                  [](const HeaderKeyword& keyword) { return keyword.name == "NCOMBINE"; });
    metadata.keywords.push_back(
        {"NCOMBINE", static_cast<std::int64_t>(count), "number of frames combined"});
    for (std::string& entry : history(options, report, count)) {
        metadata.keywords.push_back({"HISTORY", std::monostate{}, std::move(entry)});
    }
    result.metadata() = std::move(metadata);
    context.report_progress(1.0);
    clock.mark(&detail::FrameStackTimes::evaluation);
    return {std::move(result), std::move(report)};
}

} // namespace starbench
