// SPDX-License-Identifier: GPL-3.0-or-later

// Integration of registered frames (starbench/integration.h): statistics, noise and weights of
// the frames, the two normalisations, then the frames read a strip of rows at a time and every
// pixel rejected and combined (frames/integration_pixel.cpp), and the result evaluated.
//
// Sources: normalisation by location and scale against a reference frame (S. B. Howell, "Handbook
// of CCD Astronomy", 2nd edition, Cambridge University Press 2006, chapter 4; the scale and zero
// options of the help text "imcombine" of the National Optical Astronomy Observatory), with the
// normalisation of the samples that the rejection judges kept apart from that of the samples
// combined, as the reference documentation of the tool ImageIntegration of PixInsight describes
// it (Pleiades Astrophoto, generated 2014-02-18, section "Image Normalization", cited with its
// address in integration_pixel.cpp). Inverse-variance weights, which give the mean of least
// variance: P. R. Bevington and D. K. Robinson, "Data Reduction and Error Analysis for the
// Physical Sciences", 3rd edition, McGraw-Hill 2003, chapter 4. The effective noise reduction
// is the ratio of the reference frame's noise to the result's, with the result's scaled to the
// reference's level (the same documentation, section "Quality Assessment"). Multiplicative
// normalisation with scaling, k v m_0 / m_i with k = s_0 / s_i: the same documentation, section
// "Image Normalization", equation 39 (read 2026-12-11 in the copy of 2024-02-28 at
// https://web.archive.org). Large-scale rejection is named, with layers and growth for low and
// high values, in J. Conejero, "PixInsight 1.8.5 Released", PixInsight Forum, 2017-08-03,
// https://pixinsight.com/forum/index.php?threads/pixinsight-1-8-5-released.10883/, without a
// description of the method: the smoothing of each frame's rejection map by starlet layers, the
// threshold at one half and the growth in steps of 2^(layers - 1) pixels are Starbench's.
//
// Every value that enters the result is computed per pixel from the samples of that pixel and
// from values measured beforehand, always in the order of the frames, so that neither the size
// of the strips nor the number of threads changes a bit of the result. Averaged sigma clipping
// adds the factor of each row from the samples of the whole row of the frames (also with a
// region), in a fixed order of the columns; strips hold whole rows, so it does not depend on
// them either.

#include <starbench/integration.h>
#include <starbench/star_measurement.h>

#include "frames/acquisition.h"
#include "frames/frame_set.h"
#include "frames/integration_device.h"
#include "frames/integration_frames.h"
#include "frames/integration_pixel.h"
#include "frames/large_scale_area.h"
#include "frames/normalisation_model.h"
#include "multiscale/noise_estimate.h"
#include "multiscale/plane_filters.h"
#include "process/parallel.h"
#include "statistics_range.h"

#include <starbench/colour_filter_array.h>
#include <starbench/flux_scale.h>
#include <starbench/image_io.h>
#include <starbench/psf_signal.h>
#include <starbench/result_metadata.h>
#include <starbench/statistics.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <tuple>
#include <utility>

namespace starbench {

namespace {

template <typename Value> struct Named {
    Value value;
    std::string_view identifier;
};

constexpr std::array<Named<IntegrationCombination>, 4> combinations{{
    {IntegrationCombination::average, "average"},
    {IntegrationCombination::median, "median"},
    {IntegrationCombination::minimum, "minimum"},
    {IntegrationCombination::maximum, "maximum"},
}};

constexpr std::array<Named<IntegrationNormalisation>, 6> normalisations{{
    {IntegrationNormalisation::none, "none"},
    {IntegrationNormalisation::additive, "additive"},
    {IntegrationNormalisation::multiplicative, "multiplicative"},
    {IntegrationNormalisation::additive_with_scaling, "additive_with_scaling"},
    {IntegrationNormalisation::multiplicative_with_scaling, "multiplicative_with_scaling"},
    {IntegrationNormalisation::local, "local"},
}};

constexpr std::array<Named<ScaleEstimator>, 3> estimators{{
    {ScaleEstimator::mad, "mad"},
    {ScaleEstimator::average_absolute_deviation, "average_absolute_deviation"},
    {ScaleEstimator::biweight_midvariance, "biweight_midvariance"},
}};

constexpr std::array<Named<IntegrationWeighting>, 9> weightings{{
    {IntegrationWeighting::none, "none"},
    {IntegrationWeighting::exposure_time, "exposure_time"},
    {IntegrationWeighting::keyword, "keyword"},
    {IntegrationWeighting::noise, "noise"},
    {IntegrationWeighting::snr, "snr"},
    {IntegrationWeighting::psf_signal, "psf_signal"},
    {IntegrationWeighting::psf_snr, "psf_snr"},
    {IntegrationWeighting::formula, "formula"},
    {IntegrationWeighting::stored, "stored"},
}};

constexpr std::array<Named<IntegrationRejection>, 11> rejections{{
    {IntegrationRejection::none, "none"},
    {IntegrationRejection::min_max, "min_max"},
    {IntegrationRejection::percentile_clipping, "percentile_clipping"},
    {IntegrationRejection::sigma_clipping, "sigma_clipping"},
    {IntegrationRejection::winsorised_sigma_clipping, "winsorised_sigma_clipping"},
    {IntegrationRejection::averaged_sigma_clipping, "averaged_sigma_clipping"},
    {IntegrationRejection::sensor_noise_clipping, "sensor_noise_clipping"},
    {IntegrationRejection::robust_sigma_clipping, "robust_sigma_clipping"},
    {IntegrationRejection::robust_winsorised_sigma_clipping, "robust_winsorised_sigma_clipping"},
    {IntegrationRejection::linear_fit_clipping, "linear_fit_clipping"},
    {IntegrationRejection::generalised_esd, "generalised_esd"},
}};

constexpr std::array<Named<WeightOvershoot>, 3> overshoots{{
    {WeightOvershoot::none, "none"},
    {WeightOvershoot::median, "median"},
    {WeightOvershoot::leave_out, "leave_out"},
}};

template <typename Table, typename Value>
std::string_view name_in(const Table& table, Value value) noexcept {
    for (const auto& entry : table) {
        if (entry.value == value) {
            return entry.identifier;
        }
    }
    return "unknown";
}

template <typename Table>
auto value_in(const Table& table,
              std::string_view text) -> std::optional<decltype(table.front().value)> {
    for (const auto& entry : table) {
        if (entry.identifier == text) {
            return entry.value;
        }
    }
    return std::nullopt;
}

template <typename Table> std::vector<std::string_view> names_in(const Table& table) {
    std::vector<std::string_view> names;
    for (const auto& entry : table) {
        names.push_back(entry.identifier);
    }
    return names;
}

// Samples per channel on which the location and the scale of a frame are measured.
constexpr std::size_t statistics_samples = std::size_t{1} << 21U;
// Samples per channel of the band of rows on which the noise of a frame is measured, and the
// fewest rows of the band.
constexpr std::size_t noise_samples = std::size_t{1} << 22U;
constexpr std::size_t least_noise_rows = 32;
// Pixels of a row that are gathered from all frames together when a strip is combined.
constexpr std::size_t tile_width = 64;
// The smooth background that the scale of a frame leaves out (frame_spread): cells along the
// longer side of the frame, cells at least this many pixels across, and the fewest samples of a
// cell on the statistics rows whose median counts (fewer, and the cell is filled from its
// neighbours).
constexpr std::size_t background_cells = 8;
constexpr std::size_t least_background_cell = 64;
constexpr std::size_t least_cell_samples = 32;
// Rounds of the fit of that background, each to the residuals of the one before.
constexpr std::size_t background_rounds = 3;
// The noise of one pixel (frame_spread): residuals beyond this many noise widths from their
// median are left out, in this many rounds.
constexpr double pixel_noise_clip = 3.0;
constexpr int pixel_noise_rounds = 2;
// A frame whose weight is more than this many times the median weight is named in the warnings.
constexpr double dominant_weight = 3.0;
// The fewest frames with a weight among which a weight can overshoot (WeightOvershoot).
constexpr std::size_t least_overshoot_frames = 4;

/// The working memory of the rejection and combination of pixels, one per thread.
struct PixelWork {
    PixelWork(const detail::PixelRejectionSettings& settings, std::size_t frames,
              std::span<const double> esd_critical)
        : rejector(settings, esd_critical) {
        judged.reserve(frames);
        combined.reserve(frames);
        sources.reserve(frames);
    }

    detail::PixelRejector rejector;
    std::vector<double> judged;
    std::vector<double> combined;
    std::vector<double> sample_weights;
    std::vector<double> range_kept;
    std::vector<double> scratch;
    std::vector<std::size_t> sources;
    std::vector<detail::SampleFate> fates;
    std::vector<detail::SensorSample> sensor;
};

/// The rows on which the statistics of a frame are measured: all rows, or evenly spaced ones with
/// at most statistics_samples samples per channel. The fingerprints in the local normalisation data
/// are of these rows (local_frame_fingerprint), so they are part of that file format.
std::vector<std::size_t> statistics_rows(std::size_t width, std::size_t height) {
    const std::size_t count =
        std::clamp<std::size_t>(statistics_samples / std::max<std::size_t>(width, 1), 1, height);
    std::vector<std::size_t> rows(count);
    for (std::size_t k = 0; k < count; ++k) {
        rows[k] = (2 * k + 1) * height / (2 * count);
    }
    return rows;
}

/// The band of rows on which the noise is measured: first row and number of rows.
std::pair<std::size_t, std::size_t> noise_band(std::size_t width, std::size_t height) {
    const std::size_t rows = std::min(
        height, std::max(least_noise_rows, noise_samples / std::max<std::size_t>(width, 1)));
    return {(height - rows) / 2, rows};
}

using detail::SampleRange;

/// The location and scale of samples (reordered).
std::pair<double, double> location_and_scale(std::vector<double>& values, ScaleEstimator estimator,
                                             std::vector<double>& deviations) {
    const double median = detail::median_in_place(values);
    return {median, detail::scale_of(estimator, values, median, deviations)};
}

bool is_negative_zero(float sample) {
    return std::bit_cast<std::uint32_t>(sample) == std::bit_cast<std::uint32_t>(-0.0F);
}

/// The location and scale of the samples the range keeps, the same, bit for bit, as
/// location_and_scale of those samples as doubles in their order. The median and the MAD are
/// exact order statistics, which no order of the samples changes: for the MAD they are selected
/// on the context's threads (statistics_range.h). The other estimators sum over the samples in
/// the order std::nth_element leaves them, and among samples that hold both zeros the median may
/// be either (they compare equal), so these are measured as location_and_scale measures them,
/// with values and deviations as working memory.
std::pair<double, double>
sample_location_and_scale(std::span<const float> samples, const SampleRange& range,
                          ScaleEstimator estimator, std::vector<double>& values,
                          std::vector<double>& deviations, const ExecutionContext& context) {
    if (estimator == ScaleEstimator::mad &&
        std::none_of(samples.begin(), samples.end(), is_negative_zero)) {
        const detail::RangeStatistics statistics =
            detail::range_statistics(samples, range.lower(), range.upper(), context);
        return {statistics.median,
                statistics.count < 2 ? 0.0 : mad_to_standard_deviation * statistics.mad};
    }
    values.clear();
    for (const float sample : samples) {
        const auto value = static_cast<double>(sample);
        if (range.keeps(value)) {
            values.push_back(value);
        }
    }
    return location_and_scale(values, estimator, deviations);
}

/// The location of the samples the range keeps, the same, bit for bit, as the location of
/// sample_location_and_scale.
double sample_location(std::span<const float> samples, const SampleRange& range,
                       ScaleEstimator estimator, std::vector<double>& values,
                       const ExecutionContext& context) {
    if (estimator == ScaleEstimator::mad &&
        std::none_of(samples.begin(), samples.end(), is_negative_zero)) {
        return detail::range_median(samples, range.lower(), range.upper(), context).median;
    }
    values.clear();
    for (const float sample : samples) {
        const auto value = static_cast<double>(sample);
        if (range.keeps(value)) {
            values.push_back(value);
        }
    }
    return detail::median_in_place(values);
}

/// The scale of a frame without its smooth background, and the noise of one of its pixels.
struct FrameSpread {
    double scale = 0.0;
    double pixel_noise = 0.0;
};

/// The 1.4826 MAD of values about their median, recomputed without the values beyond
/// pixel_noise_clip of it, pixel_noise_rounds times; values is reordered and shortened.
double clipped_noise(std::vector<double>& values, std::vector<double>& deviations) {
    double noise = 0.0;
    for (int round = 0; round <= pixel_noise_rounds && values.size() >= 2; ++round) {
        const double centre = detail::median_in_place(values);
        deviations.resize(values.size());
        for (std::size_t i = 0; i < values.size(); ++i) {
            deviations[i] = std::abs(values[i] - centre);
        }
        noise = mad_to_standard_deviation * detail::median_in_place(deviations);
        if (!(noise > 0.0) || round == pixel_noise_rounds) {
            break;
        }
        const double limit = pixel_noise_clip * noise;
        std::erase_if(values, [&](double value) { return !(std::abs(value - centre) <= limit); });
    }
    return noise;
}

/// The values of a line of cells extended by two on each side, so that a quadratic sequence
/// goes on as the same quadratic (v(-1) = 3 v(0) - 3 v(1) + v(2), and so on outwards); a line of
/// two cells goes on linearly, one of a single cell as a constant.
std::vector<double> extended_cells(std::span<const double> cells) {
    const std::size_t n = cells.size();
    std::vector<double> extended(n + 4);
    std::copy(cells.begin(), cells.end(), extended.begin() + 2);
    for (int side = 0; side < 2; ++side) {
        for (int step = 0; step < 2; ++step) {
            // The cell just outside, from the three (two, one) next to it inwards.
            const auto at = [&](std::size_t inwards) {
                return side == 0 ? extended[2 - static_cast<std::size_t>(step) + inwards]
                                 : extended[n + 1 + static_cast<std::size_t>(step) - inwards];
            };
            double value = at(0);
            if (n >= 3) {
                value = 3.0 * at(0) - 3.0 * at(1) + at(2);
            } else if (n == 2) {
                value = 2.0 * at(0) - at(1);
            }
            (side == 0 ? extended[1 - static_cast<std::size_t>(step)]
                       : extended[n + 2 + static_cast<std::size_t>(step)]) = value;
        }
    }
    return extended;
}

/// The cubic convolution interpolation of R. G. Keys (IEEE Transactions on Acoustics, Speech,
/// and Signal Processing 29 (1981), 1153; a = -1/2) between the centres of cells: the four
/// weights of the position of pixel index (of length pixels, split into cells cells) and the
/// first of the cells of extended_cells they apply to. It reproduces a quadratic of the cell
/// values exactly, also beyond the outer cell centres.
struct CubicTaps {
    std::size_t first = 0;
    std::array<double, 4> weights{};

    /// The weights sum to 1; the value is formed from the differences to the second cell, so
    /// that equal cells give their value exactly and a constant frame keeps a spread of 0.
    [[nodiscard]] double at(std::span<const double> extended) const {
        const double base = extended[first + 1];
        return base +
               (weights[0] * (extended[first] - base) + weights[2] * (extended[first + 2] - base) +
                weights[3] * (extended[first + 3] - base));
    }
};

CubicTaps cubic_taps(std::size_t index, std::size_t pixels, std::size_t cells) {
    // In cells, from the centre of the first: the centre of cell i is at (i + 0.5) pixels / cells.
    const double position = (static_cast<double>(index) + 0.5) * static_cast<double>(cells) /
                                static_cast<double>(pixels) -
                            0.5;
    const double whole = std::floor(position);
    const double f = position - whole;
    CubicTaps taps;
    // Cell whole - 1 is extended index whole + 1, at least 0 for whole >= -1.
    taps.first = static_cast<std::size_t>(whole + 1.0);
    const double f2 = f * f;
    const double f3 = f2 * f;
    taps.weights = {0.5 * (-f3 + 2.0 * f2 - f), 0.5 * (3.0 * f3 - 5.0 * f2 + 2.0),
                    0.5 * (-3.0 * f3 + 4.0 * f2 + f), 0.5 * (f3 - f2)};
    return taps;
}

/// The spread of a frame (or of the result) from the samples of its statistics rows (row k of
/// samples is row rows[k] of a plane of width x height): the frame's smooth background is taken
/// off first, so that a gradient, which carries no signal, does not count as spread. The
/// background interpolates the medians of the samples the range keeps in a grid of cells,
/// background_cells along the longer side and at least least_background_cell pixels across
/// (holes filled by fill_cells of frames/normalisation_model.h), by cubic convolution along the
/// rows and the columns (cubic_taps); it follows a gradient of any strength and a curvature
/// over the frame, while stars, nebulae smaller than a cell and the noise stay in the
/// residuals. scale is the estimator's scale of the residuals about their median; with
/// pixel_noise, also the noise of one pixel: the clipped MAD of the residuals (clipped_noise),
/// which unlike the starlet estimate counts the smoothing of resampled frames. values and
/// deviations are working memory.
FrameSpread frame_spread(std::span<const float> samples, std::span<const std::size_t> rows,
                         std::size_t width, std::size_t height, const SampleRange& range,
                         ScaleEstimator estimator, bool pixel_noise, std::vector<double>& values,
                         std::vector<double>& deviations, const ExecutionContext& context) {
    const std::size_t longest = std::max(width, height);
    const std::size_t across =
        std::clamp<std::size_t>(longest / least_background_cell, 1, background_cells);
    const auto cells_along = [&](std::size_t length) {
        return std::clamp<std::size_t>((length * across + longest / 2) / longest, 1,
                                       std::max<std::size_t>(length, 1));
    };
    const detail::CellGrid grid{width, height, cells_along(width), cells_along(height)};
    // The spread of the samples as they are, as sample_location_and_scale measures it: for a
    // frame of one cell, whose background is a constant, and for one whose cells hold too few
    // samples for a background.
    const auto plain = [&] {
        FrameSpread spread;
        spread.scale =
            sample_location_and_scale(samples, range, estimator, values, deviations, context)
                .second;
        if (pixel_noise) {
            values.clear();
            for (const float sample : samples) {
                const auto value = static_cast<double>(sample);
                if (range.keeps(value)) {
                    values.push_back(value);
                }
            }
            spread.pixel_noise = clipped_noise(values, deviations);
        }
        return spread;
    };
    if (grid.count() == 1) {
        return plain();
    }
    FrameSpread spread;
    const std::size_t columns = grid.columns;
    std::vector<std::size_t> cell_of_column(width);
    std::vector<CubicTaps> column_taps(width);
    for (std::size_t x = 0; x < width; ++x) {
        cell_of_column[x] = grid.column_of(x);
        column_taps[x] = cubic_taps(x, width, columns);
    }
    // The background at the samples of the statistics rows the range keeps, in their order:
    // per row, the extended cells of each cell column interpolated to the row, then along it.
    std::vector<double> background(grid.count(), 0.0);
    const auto for_each_residual = [&](const auto& use) {
        std::vector<std::vector<double>> cell_columns(columns);
        std::vector<double> line(grid.rows);
        for (std::size_t column = 0; column < columns; ++column) {
            for (std::size_t row = 0; row < grid.rows; ++row) {
                line[row] = background[row * columns + column];
            }
            cell_columns[column] = extended_cells(line);
        }
        std::vector<double> across_row(columns);
        for (std::size_t k = 0; k < rows.size(); ++k) {
            const CubicTaps row_taps = cubic_taps(rows[k], height, grid.rows);
            for (std::size_t column = 0; column < columns; ++column) {
                across_row[column] = row_taps.at(cell_columns[column]);
            }
            const std::vector<double> extended = extended_cells(across_row);
            const std::size_t first = grid.row_of(rows[k]) * columns;
            for (std::size_t x = 0; x < width; ++x) {
                const auto value = static_cast<double>(samples[k * width + x]);
                if (range.keeps(value)) {
                    use(first + cell_of_column[x], value - column_taps[x].at(extended));
                }
            }
        }
    };
    // Where the residuals of each cell lie in deviations, cell after cell.
    std::vector<std::size_t> starts(grid.count() + 1, 0);
    for_each_residual([&](std::size_t cell, double) { ++starts[cell + 1]; });
    for (std::size_t cell = 0; cell < grid.count(); ++cell) {
        starts[cell + 1] += starts[cell];
    }
    // The background starts at 0; each round adds the medians of the residuals of the cells
    // (filled where a cell has too few), so that from the second round on a slope or a curvature
    // within a cell, which the first round's medians take as they come, no longer shifts them.
    for (std::size_t round = 0; round < background_rounds; ++round) {
        deviations.resize(starts.back());
        std::vector<std::size_t> next(starts.begin(), starts.end() - 1);
        for_each_residual(
            [&](std::size_t cell, double residual) { deviations[next[cell]++] = residual; });
        detail::CellValues cells;
        cells.grid = grid;
        cells.values.assign(grid.count(), 0.0);
        cells.valid.assign(grid.count(), 0);
        for (std::size_t cell = 0; cell < grid.count(); ++cell) {
            const std::size_t count = starts[cell + 1] - starts[cell];
            if (count > 0 && count >= std::min(least_cell_samples, starts.back())) {
                cells.values[cell] = detail::median_in_place(
                    std::span<double>(deviations).subspan(starts[cell], count));
                cells.valid[cell] = 1;
            }
        }
        if (!detail::fill_cells(cells)) {
            return plain();
        }
        for (std::size_t cell = 0; cell < grid.count(); ++cell) {
            background[cell] += cells.values[cell];
        }
    }
    values.clear();
    for_each_residual([&](std::size_t, double residual) { values.push_back(residual); });
    const double centre = detail::median_in_place(values);
    spread.scale = detail::scale_of(estimator, values, centre, deviations);
    if (pixel_noise) {
        spread.pixel_noise = clipped_noise(values, deviations);
    }
    return spread;
}

/// The threads of a measurement of several frames: frames measured at once (outer), at most
/// at_once, and the threads that work on each of them (inner), so that frames fewer than the
/// threads still occupy all of them. inner has neither progress nor messages.
struct FrameThreads {
    ExecutionContext outer;
    ExecutionContext inner;
};

FrameThreads frame_threads(const ExecutionContext& context, std::size_t frames,
                           std::size_t at_once) {
    const unsigned threads = std::max(context.thread_count(), 1U);
    const auto outer =
        static_cast<unsigned>(std::clamp<std::size_t>(std::min(frames, at_once), 1, threads));
    FrameThreads split;
    split.outer = context;
    split.outer.thread_limit = outer;
    split.inner.thread_limit = std::max(threads / outer, 1U);
    split.inner.cancel = context.cancel;
    return split;
}

/// The noise of one plane of size width x height (a band of a frame or the result): the estimate
/// of multiscale/noise_estimate.h on the samples the range keeps.
double plane_noise(std::span<const float> plane, std::size_t width, std::size_t height,
                   const SampleRange& range, const ExecutionContext& context,
                   detail::NoiseWorkspace* workspace = nullptr) {
    const detail::PlaneSize size{.width = width, .height = height};
    // Whether the range keeps any sample, and every one; the mask of the samples it keeps is
    // made only if not every one.
    constexpr std::size_t samples_per_block = std::size_t{1} << 16U;
    std::atomic<bool> any{false};
    std::atomic<bool> all{true};
    detail::parallel_for(plane.size(), samples_per_block, context.part(0.0, 0.05),
                         [&](std::size_t begin, std::size_t end) {
                             std::size_t kept = 0;
                             for (std::size_t i = begin; i < end; ++i) {
                                 kept += range.keeps(static_cast<double>(plane[i])) ? 1U : 0U;
                             }
                             if (kept > 0) {
                                 any.store(true, std::memory_order_relaxed);
                             }
                             if (kept < end - begin) {
                                 all.store(false, std::memory_order_relaxed);
                             }
                         });
    if (!any.load()) {
        return 0.0;
    }
    std::vector<std::uint8_t, detail::DefaultInitAllocator<std::uint8_t>> usable;
    if (!all.load()) {
        usable.resize(plane.size());
        detail::parallel_for(plane.size(), samples_per_block, context.part(0.05, 0.1),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     usable[i] = range.keeps(static_cast<double>(plane[i])) ? 1 : 0;
                                 }
                             });
    }
    return detail::noise_sigma(plane, size, usable, context.part(0.1, 1.0), workspace);
}

/// NOISE00, NOISE01, ...: the keyword of the noise of a channel.
std::string noise_keyword_name(std::size_t channel) {
    return std::string(channel < 10 ? "NOISE0" : "NOISE") + std::to_string(channel);
}

/// The value of a NOISEnn keyword of the channel, if the header has one that is positive.
std::optional<double> noise_keyword(const ImageMetadata& metadata, std::size_t channel) {
    const std::optional<double> value =
        detail::numeric_keyword(metadata, noise_keyword_name(channel));
    if (value && std::isfinite(*value) && *value > 0.0) {
        return value;
    }
    return std::nullopt;
}

bool is_noise_keyword(const std::string& name) {
    return name.size() == 7 && name.compare(0, 5, "NOISE") == 0 &&
           std::isdigit(static_cast<unsigned char>(name[5])) != 0 &&
           std::isdigit(static_cast<unsigned char>(name[6])) != 0;
}

void check_options(const IntegrationOptions& options, std::size_t count, std::size_t width,
                   std::size_t height) {
    const auto positive = [](double value, const char* name) {
        if (!std::isfinite(value) || !(value > 0.0)) {
            throw ParameterError(name, detail::number_text(value) + " is not a positive number");
        }
    };
    const auto not_negative = [](double value, const char* name) {
        if (!std::isfinite(value) || value < 0.0) {
            throw ParameterError(name, detail::number_text(value) + " is not 0 or more");
        }
    };
    positive(options.sigma_low, "sigma_low");
    positive(options.sigma_high, "sigma_high");
    not_negative(options.percentile_low, "percentile_low");
    not_negative(options.percentile_high, "percentile_high");
    positive(options.sensor_gain, "sensor_gain");
    not_negative(options.sensor_read_noise, "sensor_read_noise");
    not_negative(options.sensor_scale_noise, "sensor_scale_noise");
    positive(options.sensor_full_scale, "sensor_full_scale");
    positive(options.linear_fit_low, "linear_fit_low");
    positive(options.linear_fit_high, "linear_fit_high");
    const auto between = [](double value, double lowest, double highest, const char* name) {
        if (!std::isfinite(value) || value < lowest || value > highest) {
            throw ParameterError(name, detail::number_text(value) + " is not from " +
                                           detail::number_text(lowest) + " to " +
                                           detail::number_text(highest));
        }
    };
    if (options.winsorisation_cutoff != 0.0) {
        between(options.winsorisation_cutoff, 1.0, 50.0, "winsorisation_cutoff");
    }
    if (!(options.esd_outliers > 0.0) || !(options.esd_outliers <= 1.0)) {
        throw ParameterError("esd_outliers", detail::number_text(options.esd_outliers) +
                                                 " is not a share above 0 to 1");
    }
    if (!(options.esd_significance > 0.0) || !(options.esd_significance < 1.0)) {
        throw ParameterError("esd_significance", detail::number_text(options.esd_significance) +
                                                     " is not from above 0 to below 1");
    }
    between(options.esd_low_relaxation, 1.0, 10.0, "esd_low_relaxation");
    between(static_cast<double>(options.large_scale_low_layers), 1.0, 6.0,
            "large_scale_low_layers");
    between(static_cast<double>(options.large_scale_high_layers), 1.0, 6.0,
            "large_scale_high_layers");
    between(static_cast<double>(options.large_scale_low_growth), 0.0, 8.0,
            "large_scale_low_growth");
    between(static_cast<double>(options.large_scale_high_growth), 0.0, 8.0,
            "large_scale_high_growth");
    if (!std::isfinite(options.minimum_weight) || options.minimum_weight < 0.0 ||
        options.minimum_weight >= 1.0) {
        throw ParameterError("minimum_weight", detail::number_text(options.minimum_weight) +
                                                   " is not from 0 to below 1");
    }
    between(options.weight_overshoot_limit, 2.0, 1000.0, "weight_overshoot_limit");
    if (!(options.common_area_share > 0.0) || !(options.common_area_share <= 1.0)) {
        throw ParameterError("common_area_share", detail::number_text(options.common_area_share) +
                                                      " is not a share above 0 to 1");
    }
    if (!std::isfinite(options.range_low_limit) || !std::isfinite(options.range_high_limit)) {
        throw ParameterError("range_low_limit and range_high_limit must be numbers");
    }
    if (options.range_low && options.range_high &&
        !(options.range_low_limit < options.range_high_limit)) {
        throw ParameterError("the range rejection's low limit (" +
                             detail::number_text(options.range_low_limit) +
                             ") must lie below its high limit (" +
                             detail::number_text(options.range_high_limit) + ")");
    }
    if (options.weighting == IntegrationWeighting::formula) {
        (void)WeightFormula(options.weight_formula);
    }
    if (options.weighting == IntegrationWeighting::keyword && options.weight_keyword.empty()) {
        throw ParameterError("weight_keyword", "weights from a keyword need the keyword's name");
    }
    if (!options.reference_highest_weight && options.reference_frame >= count) {
        throw ParameterError("reference_frame", std::to_string(options.reference_frame) +
                                                    " is not an index into the " +
                                                    std::to_string(count) + " frames");
    }
    if (options.region) {
        const IntegrationRegion& r = *options.region;
        if (r.width == 0 || r.height == 0 || r.x >= width || r.y >= height ||
            r.width > width - r.x || r.height > height - r.y) {
            throw ParameterError(
                "region", "the rectangle at " + std::to_string(r.x) + ", " + std::to_string(r.y) +
                              " of " + std::to_string(r.width) + " x " + std::to_string(r.height) +
                              " pixels does not lie inside the frames of " + std::to_string(width) +
                              " x " + std::to_string(height) + " pixels");
        }
    }
}

std::string channel_text(std::size_t channels, std::size_t c) {
    return channels == 1 ? std::string() : " in channel " + std::to_string(c + 1);
}

/// Sets the offset, scale and reference of one normalisation of every frame against the
/// reference. Throws ProcessError for a frame that cannot be normalised. With local_given the
/// normalisation local is replaced for every frame by its local normalisation data, so a frame
/// without a measurable spread, which the global form in its place would need, is no error.
void set_normalisation(IntegrationNormalisation normalisation, std::size_t reference,
                       std::vector<IntegratedFrame>& frames, bool output,
                       bool local_given = false) {
    const IntegratedFrame& first = frames[reference];
    for (IntegratedFrame& frame : frames) {
        const std::size_t channels = frame.location.size();
        auto& offsets = output ? frame.output_offset : frame.rejection_offset;
        auto& scales = output ? frame.output_scale : frame.rejection_scale;
        auto& references = output ? frame.output_reference : frame.rejection_reference;
        offsets.assign(channels, 0.0);
        scales.assign(channels, 1.0);
        references.assign(channels, 0.0);
        for (std::size_t c = 0; c < channels; ++c) {
            const double m = frame.location[c];
            const double s = frame.scale[c];
            const std::string where = channel_text(channels, c);
            // Of the frame and the reference the one that cannot be normalised.
            const auto no_median = [&] {
                const IntegratedFrame& wrong = m > 0.0 ? first : frame;
                return ProcessError("the frame " + detail::path_text(wrong.path) +
                                    " has the median " + detail::number_text(wrong.location[c]) +
                                    where +
                                    ", but multiplicative normalisation needs a median above "
                                    "0 in every frame");
            };
            const auto no_spread = [&] {
                const IntegratedFrame& wrong = s > 0.0 ? first : frame;
                return ProcessError("the frame " + detail::path_text(wrong.path) +
                                    " has no measurable spread" + where +
                                    ", which normalisation with scaling needs");
            };
            switch (normalisation) {
            case IntegrationNormalisation::none:
                break;
            case IntegrationNormalisation::multiplicative:
                if (!(m > 0.0) || !(first.location[c] > 0.0)) {
                    throw no_median();
                }
                scales[c] = first.location[c] / m;
                break;
            case IntegrationNormalisation::multiplicative_with_scaling:
                if (!(m > 0.0) || !(first.location[c] > 0.0)) {
                    throw no_median();
                }
                if (!(s > 0.0) || !(first.scale[c] > 0.0)) {
                    throw no_spread();
                }
                // k v m_0 / m_i, k = s_0 / s_i, in this order of operations.
                scales[c] = (first.scale[c] / s) * (first.location[c] / m);
                break;
            case IntegrationNormalisation::additive:
            case IntegrationNormalisation::additive_with_scaling:
            // Local normalisation replaces this where the plan applies it; where data are
            // missing and the run falls back, additive with scaling.
            case IntegrationNormalisation::local:
                if (!std::isfinite(m)) {
                    throw ProcessError("the frame " + detail::path_text(frame.path) +
                                       " has no samples to measure" + where);
                }
                offsets[c] = m;
                references[c] = first.location[c];
                if (normalisation != IntegrationNormalisation::additive) {
                    if (!(s > 0.0) || !(first.scale[c] > 0.0)) {
                        if (local_given && normalisation == IntegrationNormalisation::local) {
                            break;
                        }
                        throw no_spread();
                    }
                    scales[c] = first.scale[c] / s;
                }
                break;
            }
        }
    }
}

/// The local normalisation of a run: the data of each frame, checked against the frames, and
/// which frames are left out for data marked invalid. Where data are missing and the run falls
/// back to the global normalisation, neither side is local, but the marks still count.
struct LocalPlan {
    bool rejection = false;
    bool output = false;
    std::vector<std::shared_ptr<const LocalNormalisationData>> data;
    std::vector<std::uint8_t> invalid;
    std::string reference;
    detail::CellGrid grid;

    [[nodiscard]] bool active() const noexcept { return rejection || output; }
    /// Whether the data of a frame count for the run: their map, or their mark alone.
    [[nodiscard]] bool uses(std::size_t frame) const {
        return active() || (!invalid.empty() && invalid[frame] != 0);
    }
};

/// Checks the local normalisation data of the options against the frames. Throws ParameterError
/// for a list of another length and ProcessError for data that do not fit (the message names the
/// frame and what differs).
LocalPlan local_plan(const IntegrationOptions& options,
                     std::span<const std::filesystem::path> paths, std::size_t width,
                     std::size_t height, std::size_t channels, std::vector<std::string>& warnings) {
    LocalPlan plan;
    const std::vector<std::shared_ptr<const LocalNormalisationData>>& given =
        options.local_normalisation;
    const bool chosen = options.rejection_normalisation == IntegrationNormalisation::local ||
                        options.output_normalisation == IntegrationNormalisation::local;
    // With local chosen as a normalisation the choices say which sides are local, otherwise the
    // switches.
    const bool rejection = chosen
                               ? options.rejection_normalisation == IntegrationNormalisation::local
                               : options.local_rejection;
    const bool output = chosen ? options.output_normalisation == IntegrationNormalisation::local
                               : options.local_output;
    if (given.empty() && chosen) {
        if (options.local_fallback) {
            warnings.push_back("no local normalisation data: every frame is normalised "
                               "globally, additive with scaling in place of local");
            return plan;
        }
        throw ProcessError("the normalisation local needs the frames' local normalisation data; "
                           "normalise the frames locally first, or allow the global "
                           "normalisation where data are missing");
    }
    if (given.empty() || (!rejection && !output)) {
        return plan;
    }
    if (given.size() != paths.size()) {
        throw ParameterError("local_normalisation",
                             "holds data for " + std::to_string(given.size()) +
                                 " frames, but there are " + std::to_string(paths.size()));
    }
    std::vector<std::string> missing;
    for (std::size_t frame = 0; frame < paths.size(); ++frame) {
        if (!given[frame]) {
            missing.push_back(detail::path_text(paths[frame]));
        }
    }
    if (!missing.empty()) {
        std::string names = missing.front();
        if (missing.size() > 1) {
            names += " and " + std::to_string(missing.size() - 1) + " more";
        }
        if (options.local_fallback) {
            warnings.push_back("no local normalisation data for " + names +
                               ": every frame is normalised globally");
            plan.data = given;
            for (const auto& data : given) {
                plan.invalid.push_back(data && !data->valid ? 1 : 0);
            }
            return plan;
        }
        throw ProcessError("there are no local normalisation data for " + names +
                           "; normalise the frames locally first, or allow the global "
                           "normalisation where data are missing");
    }
    const LocalNormalisationData& first = *given.front();
    for (std::size_t frame = 0; frame < paths.size(); ++frame) {
        const LocalNormalisationData& data = *given[frame];
        const std::string name = detail::path_text(paths[frame]);
        if (data.width != width || data.height != height || data.channels != channels) {
            throw ProcessError("the local normalisation data of " + name + " are for " +
                               std::to_string(data.width) + " x " + std::to_string(data.height) +
                               " pixels with " + std::to_string(data.channels) +
                               " channel(s), but the frames have " + std::to_string(width) + " x " +
                               std::to_string(height) + " pixels with " + std::to_string(channels));
        }
        if (data.frame != detail::path_text(paths[frame].filename())) {
            throw ProcessError("the local normalisation data given for " + name + " are those of " +
                               data.frame);
        }
        if (data.reference_identity != first.reference_identity) {
            throw ProcessError(
                "the frames were normalised locally to different references: " + name + " to " +
                data.reference + ", " + detail::path_text(paths.front()) + " to " +
                first.reference + "; normalise them together");
        }
        if (data.columns != first.columns || data.rows != first.rows) {
            throw ProcessError("the local normalisation data of " + name +
                               " have another grid than those of " +
                               detail::path_text(paths.front()) + "; normalise them together");
        }
        // Data handed over directly, which no file reader has checked.
        if (const std::string problem = detail::local_data_problem(data); !problem.empty()) {
            throw ProcessError("the local normalisation data of " + name + " " + problem);
        }
    }
    plan.rejection = rejection;
    plan.output = output;
    plan.data = given;
    plan.reference = first.reference;
    plan.grid = detail::CellGrid{width, height, first.columns, first.rows};
    plan.invalid.assign(paths.size(), 0);
    std::size_t valid = 0;
    for (std::size_t frame = 0; frame < paths.size(); ++frame) {
        plan.invalid[frame] = given[frame]->valid ? 0 : 1;
        valid += given[frame]->valid ? 1U : 0U;
    }
    if (valid == 0) {
        throw ProcessError("the local normalisation data of every frame are marked invalid");
    }
    return plan;
}

/// The warning that the local normalisation data of the frames marked in other_samples were made
/// from other samples than the frames hold; none where no frame is marked.
std::optional<std::string> other_samples_warning(std::span<const std::uint8_t> other_samples,
                                                 std::span<const std::filesystem::path> paths) {
    const auto first = std::find(other_samples.begin(), other_samples.end(), 1);
    if (first == other_samples.end()) {
        return std::nullopt;
    }
    const auto marked = std::count(other_samples.begin(), other_samples.end(), 1);
    std::string names =
        detail::path_text(paths[static_cast<std::size_t>(first - other_samples.begin())]);
    if (marked > 1) {
        names += " and " + std::to_string(marked - 1) + " more";
    }
    return "the local normalisation data of " + names + " were made from other samples than the " +
           (marked > 1 ? "frames hold" : "frame holds") +
           " now, as after another registration under the same name; they count all the same: "
           "normalise the frames locally again";
}

/// Replaces one normalisation of every frame with valid data by the local map's k (v - C), to
/// which the offsets B(x, y) are added sample by sample.
void set_local_normalisation(const LocalPlan& plan, std::vector<IntegratedFrame>& frames,
                             bool output) {
    for (std::size_t frame = 0; frame < frames.size(); ++frame) {
        if (plan.invalid[frame] != 0) {
            continue;
        }
        const LocalNormalisationData& data = *plan.data[frame];
        IntegratedFrame& f = frames[frame];
        (output ? f.output_offset : f.rejection_offset) = data.bias;
        (output ? f.output_scale : f.rejection_scale) = data.brightness;
        (output ? f.output_reference : f.rejection_reference).assign(data.channels, 0.0);
    }
}

/// The exposure of one of the frames a file's data come from, in seconds: DIT, else what a
/// single frame gives as EXPTIME or EXPOSURE; nothing for an integration of frames of several
/// exposures, which has TEXPTIME and no DIT.
std::optional<double> single_exposure(const ImageMetadata& metadata) {
    if (auto exposure = detail::numeric_keyword(metadata, "DIT")) {
        return exposure;
    }
    if (detail::numeric_keyword(metadata, "TEXPTIME")) {
        return std::nullopt;
    }
    if (auto exposure = detail::numeric_keyword(metadata, "EXPTIME")) {
        return exposure;
    }
    return detail::numeric_keyword(metadata, "EXPOSURE");
}

/// The weight of every frame and channel before it is related to the reference. Throws
/// ProcessError for a frame that cannot be weighted.
std::vector<std::vector<double>> raw_weights(const IntegrationOptions& options,
                                             const std::vector<IntegratedFrame>& frames,
                                             const detail::FrameSet& set) {
    std::vector<std::vector<double>> weights;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const IntegratedFrame& frame = frames[i];
        const std::size_t channels = frame.location.size();
        std::vector<double> w(channels, 1.0);
        const ImageMetadata& metadata = set.reader(i).info().metadata;
        if (options.weighting == IntegrationWeighting::stored) {
            w = image_weights(metadata, channels);
            if (w.empty() && set.channels() == 1) {
                // A colour mosaic that is drizzled: its weight is that of each of its colours.
                if (const auto mosaic = image_weights(metadata, 1); !mosaic.empty()) {
                    w.assign(channels, mosaic[0]);
                }
            }
            if (w.empty()) {
                throw ProcessError(detail::path_text(frame.path) +
                                   ": missing or invalid image weights");
            }
        }
        const auto header_value = [&](std::optional<double> value, const std::string& what) {
            if (!value || !std::isfinite(*value) || !(*value > 0.0)) {
                throw ProcessError("the frame " + detail::path_text(frame.path) +
                                   " has no positive " + what + ", which its weight needs");
            }
            return *value;
        };
        for (std::size_t c = 0; c < channels; ++c) {
            switch (options.weighting) {
            case IntegrationWeighting::formula:
                w[c] = frame.formula_weights.at(c);
                break;
            case IntegrationWeighting::stored:
            case IntegrationWeighting::none:
                break;
            case IntegrationWeighting::exposure_time:
                // The exposure the frame's data stand for: the total of an integration.
                w[c] = header_value(detail::total_exposure(metadata),
                                    "exposure time (TEXPTIME, EXPTIME or EXPOSURE)");
                break;
            case IntegrationWeighting::keyword:
                w[c] = header_value(detail::numeric_keyword(metadata, options.weight_keyword),
                                    "value of the keyword " + options.weight_keyword);
                break;
            case IntegrationWeighting::noise:
            case IntegrationWeighting::snr: {
                const double noise = frame.noise[c];
                if (!(noise > 0.0) || !std::isfinite(noise)) {
                    throw ProcessError("the frame " + detail::path_text(frame.path) +
                                       " has no measurable noise" + channel_text(channels, c) +
                                       ", which its weight needs");
                }
                if (options.weighting == IntegrationWeighting::noise) {
                    const double k = frame.output_scale[c] * noise;
                    w[c] = 1.0 / (k * k);
                } else {
                    w[c] = (frame.scale[c] * frame.scale[c]) / (noise * noise);
                    if (!(w[c] > 0.0)) {
                        throw ProcessError("the frame " + detail::path_text(frame.path) +
                                           " has no measurable spread" + channel_text(channels, c) +
                                           ", which its signal-to-noise weight needs");
                    }
                }
                break;
            }
            case IntegrationWeighting::psf_signal:
            case IntegrationWeighting::psf_snr:
                // 0 for a frame without stars, which the minimum weight leaves out.
                w[c] = options.weighting == IntegrationWeighting::psf_signal
                           ? frame.psf_signal_weight.at(c)
                           : frame.psf_snr.at(c);
                break;
            }
        }
        weights.push_back(std::move(w));
    }
    if (options.weighting == IntegrationWeighting::psf_signal ||
        options.weighting == IntegrationWeighting::psf_snr) {
        const std::size_t channels = weights.front().size();
        for (std::size_t c = 0; c < channels; ++c) {
            if (std::none_of(weights.begin(), weights.end(),
                             [c](const std::vector<double>& w) { return w[c] > 0.0; })) {
                throw ProcessError("no frame has a PSF signal" + channel_text(channels, c) +
                                   " (no stars were measured, or no noise), which the " +
                                   std::string(identifier(options.weighting)) + " weights need");
            }
        }
    }
    return weights;
}

/// The PSF signal of every frame from its keywords, where every channel has them. Estimates of
/// different methods do not mix: where the frames name different profiles (PSFSGTYP, none named
/// counting as a profile of its own, and a frame without the keywords as psf_signal_profile, with
/// which it is measured), the PSF signals of a profile other than psf_signal_profile are set
/// aside, so that the frames are measured anew where the weights need it. Returns the frames set
/// aside.
std::vector<std::size_t> read_psf_signal_keywords(const detail::FrameSet& frames,
                                                  std::vector<IntegratedFrame>& results) {
    std::set<std::string> profiles;
    for (std::size_t frame = 0; frame < results.size(); ++frame) {
        if (std::optional<PsfSignal> signal =
                read_psf_signal(frames.reader(frame).info().metadata, frames.channels())) {
            profiles.insert(signal->profile);
            results[frame].psf_signal = std::move(*signal);
            results[frame].psf_signal_source = NoiseSource::keyword;
        } else {
            profiles.emplace(psf_signal_profile);
        }
    }
    std::vector<std::size_t> set_aside;
    if (profiles.size() < 2) {
        return set_aside;
    }
    for (std::size_t frame = 0; frame < results.size(); ++frame) {
        IntegratedFrame& result = results[frame];
        if (result.psf_signal_source == NoiseSource::keyword &&
            result.psf_signal.profile != psf_signal_profile) {
            result.psf_signal = {};
            result.psf_signal_source = NoiseSource::none;
            set_aside.push_back(frame);
        }
    }
    return set_aside;
}

/// The PSF signal of the frames listed, measured on the whole frames.
void measure_psf_signals(const detail::FrameSet& frames, const std::vector<std::size_t>& which,
                         std::size_t memory_budget, std::vector<IntegratedFrame>& results,
                         const ExecutionContext& context) {
    if (which.empty()) {
        context.report_progress(1.0);
        return;
    }
    const std::size_t width = frames.width();
    const std::size_t height = frames.height();
    const std::size_t channels = frames.channels();
    // The frame, and per channel a plane and the scratch of the star measurement.
    const std::size_t bytes_per_frame = width * height * (channels + 4) * sizeof(float);
    const FrameThreads threads = frame_threads(
        context, which.size(), memory_budget / std::max<std::size_t>(bytes_per_frame, 1));
    constexpr std::size_t rows_per_block = 32;
    // The slices each thread reads, made once per slot of the two loops and kept for every frame.
    // The loop over the frames reports the progress, on the calling thread.
    std::vector<std::vector<std::vector<float>>> slices(
        detail::parallel_slot_count(which.size(), 1, threads.outer));
    detail::parallel_for_slots(
        which.size(), 1, threads.outer, [&](std::size_t slot, std::size_t begin, std::size_t end) {
            std::vector<std::vector<float>>& kept = slices[slot];
            if (channels != 1) {
                kept.resize(detail::parallel_slot_count(height, rows_per_block, threads.inner));
            }
            for (std::size_t k = begin; k < end; ++k) {
                const std::size_t frame = which[k];
                Image image = Image::uninitialized(width, height, channels);
                detail::parallel_for_slots(
                    height, rows_per_block, threads.inner,
                    [&](std::size_t inner, std::size_t first, std::size_t last) {
                        if (channels == 1) {
                            frames.read_rows(
                                frame, first, last - first,
                                image.plane(0).subspan(first * width, (last - first) * width));
                            return;
                        }
                        // A slice of several channels is contiguous only in the temporary.
                        std::vector<float>& slice = kept[inner];
                        slice.resize((last - first) * width * channels);
                        frames.read_rows(frame, first, last - first, slice);
                        for (std::size_t c = 0; c < channels; ++c) {
                            std::copy(slice.begin() +
                                          static_cast<std::ptrdiff_t>(c * (last - first) * width),
                                      slice.begin() + static_cast<std::ptrdiff_t>(
                                                          (c + 1) * (last - first) * width),
                                      image.plane(c).begin() +
                                          static_cast<std::ptrdiff_t>(first * width));
                        }
                    });
                results[frame].psf_signal = measure_psf_signal(image, {}, threads.inner);
                results[frame].psf_signal_source = NoiseSource::measured;
            }
        });
}

/// psf_signal_weight and psf_snr of every frame that has a PSF signal and noise.
void set_psf_weights(std::vector<IntegratedFrame>& results) {
    for (IntegratedFrame& frame : results) {
        frame.psf_signal_weight.clear();
        frame.psf_snr.clear();
        const std::size_t channels = frame.psf_signal.channels.size();
        if (frame.psf_signal_source == NoiseSource::none || frame.noise.size() != channels ||
            frame.noise_source == NoiseSource::none) {
            continue;
        }
        for (std::size_t c = 0; c < channels; ++c) {
            frame.psf_signal_weight.push_back(
                psf_signal_weight(frame.psf_signal.channels[c], frame.noise[c]));
            frame.psf_snr.push_back(
                starbench::psf_snr(frame.psf_signal.channels[c], frame.noise[c]));
        }
    }
}

/// Each frame's weight in each channel against the highest weight of the channel.
std::vector<std::vector<double>> against_highest(const std::vector<std::vector<double>>& weights) {
    std::vector<std::vector<double>> relative = weights;
    const std::size_t channels = weights.front().size();
    for (std::size_t c = 0; c < channels; ++c) {
        double highest = 0.0;
        for (const auto& w : weights) {
            highest = std::max(highest, w[c]);
        }
        for (auto& w : relative) {
            w[c] = highest > 0 ? w[c] / highest : 0.0;
        }
    }
    return relative;
}

std::string rejection_text(const IntegrationOptions& options) {
    std::string text(identifier(options.rejection));
    const auto pair = [](double low, double high) {
        return " (low " + detail::number_text(low) + ", high " + detail::number_text(high) + ")";
    };
    switch (options.rejection) {
    case IntegrationRejection::none:
        return text;
    case IntegrationRejection::min_max:
        text += " (low " + std::to_string(options.min_max_low) + ", high " +
                std::to_string(options.min_max_high) + ")";
        break;
    case IntegrationRejection::percentile_clipping:
        text += pair(options.percentile_low, options.percentile_high);
        break;
    case IntegrationRejection::sensor_noise_clipping:
        text += pair(options.sigma_low, options.sigma_high) + ", gain " +
                detail::number_text(options.sensor_gain) + " e-/DN" +
                (options.sensor_gain_from_header ? " (EGAIN)" : "") + ", read noise " +
                detail::number_text(options.sensor_read_noise) + " e-, scale noise " +
                detail::number_text(options.sensor_scale_noise) + ", full scale " +
                detail::number_text(options.sensor_full_scale) + " DN";
        break;
    case IntegrationRejection::linear_fit_clipping:
        text += pair(options.linear_fit_low, options.linear_fit_high);
        break;
    case IntegrationRejection::generalised_esd:
        text += " (outliers " + detail::number_text(options.esd_outliers) + ", significance " +
                detail::number_text(options.esd_significance) + ", low relaxation " +
                detail::number_text(options.esd_low_relaxation) + ")";
        break;
    case IntegrationRejection::winsorised_sigma_clipping:
        text += pair(options.sigma_low, options.sigma_high);
        text += options.winsorisation_cutoff > 0.0
                    ? ", cutoff " + detail::number_text(options.winsorisation_cutoff)
                    : std::string(", no cutoff");
        break;
    default:
        text += pair(options.sigma_low, options.sigma_high);
        break;
    }
    if (!options.clip_low) {
        text += ", nothing rejected low";
    }
    if (!options.clip_high) {
        text += ", nothing rejected high";
    }
    return text;
}

/// HISTORY entries for the methods of the options.
std::vector<std::string> method_history(const IntegrationOptions& options) {
    std::vector<std::string> entries;
    entries.push_back(
        "output normalisation " + std::string(identifier(options.output_normalisation)) +
        ", rejection normalisation " + std::string(identifier(options.rejection_normalisation)));
    entries.push_back("scale estimator " + std::string(identifier(options.scale_estimator)));
    std::string weights = "weights " + std::string(identifier(options.weighting));
    if (options.weighting == IntegrationWeighting::formula) {
        weights += " (" + options.weight_formula + ")";
    }
    if (options.weighting == IntegrationWeighting::keyword) {
        weights += " (" + options.weight_keyword + ")";
    }
    weights += ", minimum weight " + detail::number_text(options.minimum_weight);
    if (options.weight_overshoot != WeightOvershoot::none) {
        weights +=
            ", weights above " + detail::number_text(options.weight_overshoot_limit) +
            " times the upper quartile " +
            (options.weight_overshoot == WeightOvershoot::median ? "made the median" : "left out");
    }
    entries.push_back(weights);
    entries.push_back("rejection " + rejection_text(options));
    for (const bool low : {true, false}) {
        if (low ? options.large_scale_low : options.large_scale_high) {
            entries.push_back(std::string("large-scale rejection ") + (low ? "low" : "high") +
                              " (layers " +
                              std::to_string(low ? options.large_scale_low_layers
                                                 : options.large_scale_high_layers) +
                              ", growth " +
                              std::to_string(low ? options.large_scale_low_growth
                                                 : options.large_scale_high_growth) +
                              ")");
        }
    }
    if (options.range_low || options.range_high) {
        std::string range = "range rejection";
        if (options.range_low) {
            range += " at or below " + detail::number_text(options.range_low_limit);
        }
        if (options.range_high) {
            range += std::string(options.range_low ? " and" : "") + " at or above " +
                     detail::number_text(options.range_high_limit);
        }
        entries.push_back(range);
    }
    return entries;
}

/// Whether the frame was left out because its weight overshot (WeightOvershoot::leave_out).
bool left_out_for_overshoot(const IntegratedFrame& frame, const IntegrationOptions& options) {
    return !frame.included && frame.weight_overshoot &&
           options.weight_overshoot == WeightOvershoot::leave_out;
}

/// HISTORY entries that say how the image was made.
std::vector<std::string> history(const IntegrationReport& report) {
    const IntegrationOptions& options = report.options;
    std::vector<std::string> entries;
    entries.push_back(
        "Starbench integrate_frames: " + std::string(identifier(options.combination)) + " of " +
        std::to_string(report.included) + " frames");
    const auto invalid = static_cast<std::size_t>(
        std::count_if(report.frames.begin(), report.frames.end(), [](const IntegratedFrame& frame) {
            return frame.invalid_local_normalisation;
        }));
    const auto overshot = static_cast<std::size_t>(std::count_if(
        report.frames.begin(), report.frames.end(),
        [&](const IntegratedFrame& frame) { return left_out_for_overshoot(frame, options); }));
    if (report.included + invalid + overshot < report.frames.size()) {
        entries.push_back(
            std::to_string(report.frames.size() - report.included - invalid - overshot) +
            " frames left out by the minimum weight");
    }
    if (overshot > 0) {
        entries.push_back(std::to_string(overshot) +
                          " frames left out for weights far above the others'");
    }
    if (invalid > 0) {
        entries.push_back(std::to_string(invalid) +
                          " frames left out, their local normalisation data marked invalid");
    }
    entries.push_back("reference frame " +
                      detail::path_text(report.frames[report.reference].path.filename()));
    std::vector<std::string> methods = method_history(options);
    entries.push_back(std::move(methods.front()));
    if (report.local_rejection || report.local_output) {
        const char* where = report.local_rejection && report.local_output
                                ? "the rejection and the result"
                                : (report.local_rejection ? "the rejection" : "the result");
        entries.push_back(std::string("local normalisation for ") + where + ", reference " +
                          report.local_reference);
    }
    for (std::size_t k = 1; k < methods.size(); ++k) {
        entries.push_back(std::move(methods[k]));
    }
    if (options.region) {
        entries.push_back("region at " + std::to_string(report.region.x) + ", " +
                          std::to_string(report.region.y) + " of " +
                          std::to_string(report.region.width) + " x " +
                          std::to_string(report.region.height) + " pixels");
    }
    if (!report.noise.empty()) {
        const bool propagated = options.combination == IntegrationCombination::average ||
                                options.combination == IntegrationCombination::median;
        entries.emplace_back(propagated
                                 ? "noise NOISEnn: propagated from the frames' noise, weights, "
                                   "normalisation and kept samples; MNOISEnn: measured on the "
                                   "result"
                                 : "noise NOISEnn and MNOISEnn: measured on the result");
    }
    return entries;
}

/// Measures the location and scale of every channel of every frame, and with pixel_noise the
/// noise of one pixel (frame_spread). Of the rows it reads it also takes the fingerprint of each
/// frame whose data in local hold one, and sets other_samples where the two differ.
void measure_frames(const detail::FrameSet& frames, const SampleRange& range,
                    ScaleEstimator estimator, bool pixel_noise, std::size_t memory_budget,
                    std::vector<IntegratedFrame>& results, const LocalPlan& local,
                    std::vector<std::uint8_t>& other_samples, const ExecutionContext& context) {
    const std::size_t width = frames.width();
    const std::size_t channels = frames.channels();
    const std::vector<std::size_t> rows = statistics_rows(width, frames.height());
    // Per frame measured at once: the rows read, one channel of them as doubles and their
    // deviations.
    const std::size_t bytes_per_frame =
        rows.size() * width * (channels * sizeof(float) + 2 * sizeof(double));
    const FrameThreads threads = frame_threads(
        context, frames.count(), memory_budget / std::max<std::size_t>(bytes_per_frame, 1));
    constexpr std::size_t rows_per_block = 8;
    // The working memory of each thread that measures frames (a slot of the outer loop), made
    // once and kept for every frame it measures; within it a row for each slot of the inner loop.
    struct Measuring {
        std::unique_ptr<float[]> samples; // channel c of row k at (c x rows + k) x width
        std::vector<double> values;
        std::vector<double> deviations;
        std::vector<std::vector<float>> rows;
    };
    std::vector<Measuring> slots(detail::parallel_slot_count(frames.count(), 1, threads.outer));
    detail::parallel_for_slots(
        frames.count(), 1, threads.outer,
        [&](std::size_t slot, std::size_t begin, std::size_t end) {
            Measuring& kept = slots[slot];
            if (!kept.samples) {
                kept.samples =
                    std::make_unique_for_overwrite<float[]>(rows.size() * width * channels);
                if (channels != 1) {
                    kept.rows.resize(
                        detail::parallel_slot_count(rows.size(), rows_per_block, threads.inner));
                }
                // At most every sample, once, rather than growing for every frame.
                kept.values.reserve(rows.size() * width);
                kept.deviations.reserve(rows.size() * width);
            }
            float* const samples = kept.samples.get();
            std::vector<double>& values = kept.values;
            for (std::size_t frame = begin; frame < end; ++frame) {
                detail::parallel_for_slots(
                    rows.size(), rows_per_block, threads.inner,
                    [&](std::size_t inner, std::size_t first, std::size_t last) {
                        if (channels == 1) {
                            for (std::size_t k = first; k < last; ++k) {
                                frames.read_rows(frame, rows[k], 1,
                                                 std::span(samples + k * width, width));
                            }
                            return;
                        }
                        // A row of several channels needs separating into planes.
                        std::vector<float>& row = kept.rows[inner];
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
                if (local.uses(frame) && !local.data[frame]->frame_fingerprint.empty()) {
                    const std::string fingerprint = detail::local_frame_fingerprint(
                        width, frames.height(), channels, [&](std::size_t c, std::size_t k) {
                            return std::span<const float>(samples + (c * rows.size() + k) * width,
                                                          width);
                        });
                    other_samples[frame] =
                        fingerprint != local.data[frame]->frame_fingerprint ? 1 : 0;
                }
                IntegratedFrame& result = results[frame];
                if (pixel_noise) {
                    result.pixel_noise.assign(channels, 0.0);
                }
                for (std::size_t c = 0; c < channels; ++c) {
                    const std::span<const float> plane(samples + c * rows.size() * width,
                                                       rows.size() * width);
                    result.location[c] =
                        sample_location(plane, range, estimator, values, threads.inner);
                    const FrameSpread spread =
                        frame_spread(plane, rows, width, frames.height(), range, estimator,
                                     pixel_noise, values, kept.deviations, threads.inner);
                    result.scale[c] = spread.scale;
                    if (pixel_noise) {
                        result.pixel_noise[c] = spread.pixel_noise;
                    }
                }
            }
        });
}

/// Measures the noise of the frames listed, on the band of rows in their middle.
void measure_noise(const detail::FrameSet& frames, const std::vector<std::size_t>& which,
                   const SampleRange& range, std::size_t memory_budget,
                   std::vector<IntegratedFrame>& results, const ExecutionContext& context) {
    if (which.empty()) {
        context.report_progress(1.0);
        return;
    }
    const std::size_t width = frames.width();
    const std::size_t channels = frames.channels();
    const auto [first_row, rows] = noise_band(width, frames.height());
    // The band of every channel, and per channel two planes, the mask and the scratch.
    const std::size_t bytes_per_frame = rows * width * (channels * sizeof(float) + 13);
    const FrameThreads threads = frame_threads(
        context, which.size(), memory_budget / std::max<std::size_t>(bytes_per_frame, 1));
    constexpr std::size_t rows_per_block = 32;
    // The working memory of each thread that measures frames (a slot of the outer loop), made
    // once and kept for every frame it measures: the band, a slice for each slot of the inner
    // loop that reads it, and the noise estimate's.
    struct Measuring {
        std::unique_ptr<float[]> band;
        std::vector<std::vector<float>> slices;
        detail::NoiseWorkspace noise;
    };
    std::vector<Measuring> slots(detail::parallel_slot_count(which.size(), 1, threads.outer));
    detail::parallel_for_slots(
        which.size(), 1, threads.outer, [&](std::size_t slot, std::size_t begin, std::size_t end) {
            Measuring& kept = slots[slot];
            if (!kept.band) {
                kept.band = std::make_unique_for_overwrite<float[]>(rows * width * channels);
                if (channels != 1) {
                    kept.slices.resize(
                        detail::parallel_slot_count(rows, rows_per_block, threads.inner));
                }
            }
            float* const band = kept.band.get();
            for (std::size_t k = begin; k < end; ++k) {
                const std::size_t frame = which[k];
                // Read by the inner threads, a slice of rows of every channel each.
                detail::parallel_for_slots(
                    rows, rows_per_block, threads.inner,
                    [&](std::size_t inner, std::size_t first, std::size_t last) {
                        if (channels == 1) {
                            frames.read_rows(
                                frame, first_row + first, last - first,
                                std::span(band + first * width, (last - first) * width));
                            return;
                        }
                        // A slice of several channels is contiguous only in the temporary.
                        std::vector<float>& slice = kept.slices[inner];
                        slice.resize((last - first) * width * channels);
                        frames.read_rows(frame, first_row + first, last - first, slice);
                        for (std::size_t c = 0; c < channels; ++c) {
                            std::copy(slice.begin() +
                                          static_cast<std::ptrdiff_t>(c * (last - first) * width),
                                      slice.begin() + static_cast<std::ptrdiff_t>(
                                                          (c + 1) * (last - first) * width),
                                      band + (c * rows + first) * width);
                        }
                    });
                for (std::size_t c = 0; c < channels; ++c) {
                    results[frame].noise[c] =
                        plane_noise(std::span<const float>(band + c * rows * width, rows * width),
                                    width, rows, range, threads.inner, &kept.noise);
                }
                results[frame].noise_source = NoiseSource::measured;
            }
        });
}

/// The weight protection of the options (WeightOvershoot) applied to the raw weights of every
/// frame and channel: in each channel, among the frames whose weight is positive and finite (at
/// least least_overshoot_frames of them), a weight above weight_overshoot_limit times their upper
/// quartile (interpolated between the sorted weights at 3/4 of their ranks) overshoots; it
/// becomes the median of those weights, or its frame weighs 0 in every channel. Returns per frame
/// whether a weight of it overshot. The ratios of the raw weights do not depend on the reference,
/// so neither does which ones overshoot.
std::vector<std::uint8_t> protect_from_overshoot(const IntegrationOptions& options,
                                                 std::vector<std::vector<double>>& weights) {
    std::vector<std::uint8_t> overshot(weights.size(), 0);
    if (options.weight_overshoot == WeightOvershoot::none || weights.empty()) {
        return overshot;
    }
    const std::size_t channels = weights.front().size();
    std::vector<double> sorted;
    for (std::size_t c = 0; c < channels; ++c) {
        sorted.clear();
        for (const std::vector<double>& w : weights) {
            if (w[c] > 0.0 && std::isfinite(w[c])) {
                sorted.push_back(w[c]);
            }
        }
        if (sorted.size() < least_overshoot_frames) {
            continue;
        }
        std::sort(sorted.begin(), sorted.end());
        const auto at = [&](double rank) {
            const auto below = static_cast<std::size_t>(std::floor(rank));
            const double share = rank - static_cast<double>(below);
            return below + 1 < sorted.size()
                       ? sorted[below] + share * (sorted[below + 1] - sorted[below])
                       : sorted[below];
        };
        const double last = static_cast<double>(sorted.size() - 1);
        const double upper_quartile = at(0.75 * last);
        const double median = at(0.5 * last);
        const double limit = options.weight_overshoot_limit * upper_quartile;
        for (std::size_t frame = 0; frame < weights.size(); ++frame) {
            if (weights[frame][c] > limit && std::isfinite(weights[frame][c])) {
                overshot[frame] = 1;
                if (options.weight_overshoot == WeightOvershoot::median) {
                    weights[frame][c] = median;
                }
            }
        }
    }
    if (options.weight_overshoot == WeightOvershoot::leave_out) {
        for (std::size_t frame = 0; frame < weights.size(); ++frame) {
            if (overshot[frame] != 0) {
                weights[frame].assign(weights[frame].size(), 0.0);
            }
        }
    }
    return overshot;
}

/// The normalisations and weights of the frames against the reference, with the local
/// normalisation of the plan (detail::weigh_integration_frames).
detail::FrameWeighing weigh_frames(const IntegrationOptions& options,
                                   std::vector<IntegratedFrame>& results,
                                   const detail::FrameSet& frames, const LocalPlan& local) {
    const std::size_t count = results.size();
    const auto normalise = [&](IntegrationNormalisation normalisation, std::size_t to,
                               bool output) {
        const bool local_side = output ? local.output : local.rejection;
        set_normalisation(normalisation, to, results, output,
                          local_side && !options.local_fallback);
        if (local_side) {
            set_local_normalisation(local, results, output);
        }
    };
    std::vector<std::uint8_t> overshot(count, 0);
    const auto weigh = [&] {
        std::vector<std::vector<double>> raw = raw_weights(options, results, frames);
        for (std::size_t frame = 0; frame < local.invalid.size(); ++frame) {
            if (local.invalid[frame] != 0) {
                raw[frame].assign(raw[frame].size(), 0.0);
                results[frame].invalid_local_normalisation = true;
            }
        }
        overshot = protect_from_overshoot(options, raw);
        return raw;
    };
    // The reference the weights are first computed with does not change the order of the
    // weights, so the frame of the highest weight does not depend on it.
    std::size_t reference = options.reference_highest_weight ? 0 : options.reference_frame;
    if (!options.reference_highest_weight && !local.invalid.empty() &&
        local.invalid[reference] != 0) {
        throw ProcessError("the reference frame " + detail::path_text(results[reference].path) +
                           " is left out, its local normalisation data are marked invalid: " +
                           local.data[reference]->invalid_reason);
    }
    if (options.reference_highest_weight && !local.invalid.empty()) {
        // The weights are first computed against a frame that takes part.
        while (local.invalid[reference] != 0) {
            ++reference;
        }
    }
    normalise(options.output_normalisation, reference, true);
    std::vector<std::vector<double>> weights = weigh();
    if (options.reference_highest_weight) {
        const auto relative = against_highest(weights);
        double best = -1.0;
        for (std::size_t frame = 0; frame < count; ++frame) {
            double mean = 0.0;
            for (const double w : relative[frame]) {
                mean += w;
            }
            mean /= static_cast<double>(relative[frame].size());
            if (mean > best) {
                best = mean;
                reference = frame;
            }
        }
        normalise(options.output_normalisation, reference, true);
        weights = weigh();
    }
    normalise(options.rejection_normalisation, reference, false);

    // Which frames reach the minimum weight in every channel; the weights against the highest of
    // each channel do not depend on the reference.
    const auto relative = against_highest(weights);
    std::vector<std::uint8_t> included(count, 1);
    for (std::size_t frame = 0; frame < count; ++frame) {
        for (const double w : relative[frame]) {
            if (w < options.minimum_weight ||
                ((options.weighting == IntegrationWeighting::formula ||
                  options.weighting == IntegrationWeighting::stored) &&
                 w == 0)) {
                included[frame] = 0;
            }
        }
        if (results[frame].invalid_local_normalisation) {
            included[frame] = 0;
        }
        if (overshot[frame] != 0 && options.weight_overshoot == WeightOvershoot::leave_out) {
            included[frame] = 0;
        }
    }
    // A reference without weight in a channel cannot be what the weights are related to.
    const auto weighs_everywhere = [](const std::vector<double>& frame_weights) {
        return std::all_of(frame_weights.begin(), frame_weights.end(),
                           [](double w) { return w > 0.0 && std::isfinite(w); });
    };
    if (!weighs_everywhere(weights[reference])) {
        included[reference] = 0;
    }
    detail::FrameWeighing weighing;
    if (included[reference] == 0) {
        // The reference asked for is left out like any other frame; the frame of the highest
        // weight (as reference_highest_weight finds it) among those that take part and weigh
        // above zero in every channel replaces it.
        std::optional<std::size_t> best;
        double best_mean = -1.0;
        bool any_included = false;
        for (std::size_t frame = 0; frame < count; ++frame) {
            if (included[frame] == 0) {
                continue;
            }
            any_included = true;
            if (!weighs_everywhere(weights[frame])) {
                continue;
            }
            double mean = 0.0;
            for (const double w : relative[frame]) {
                mean += w;
            }
            mean /= static_cast<double>(relative[frame].size());
            if (mean > best_mean) {
                best_mean = mean;
                best = frame;
            }
        }
        if (!best && !any_included) {
            throw ProcessError("no frame reaches the minimum weight (" +
                               detail::number_text(options.minimum_weight) +
                               " of the highest) in every channel");
        }
        if (!best) {
            throw ProcessError("no frame that takes part weighs above zero in every channel, "
                               "which the reference must");
        }
        weighing.replaced_reference = reference;
        reference = *best;
        normalise(options.output_normalisation, reference, true);
        weights = weigh();
        normalise(options.rejection_normalisation, reference, false);
        if (!weighs_everywhere(weights[reference])) {
            throw ProcessError("no frame that takes part weighs above zero in every channel, "
                               "which the reference must");
        }
    }
    weighing.reference = reference;
    for (std::size_t frame = 0; frame < count; ++frame) {
        IntegratedFrame& result = results[frame];
        for (std::size_t c = 0; c < result.location.size(); ++c) {
            result.weight[c] = weights[frame][c] / weights[reference][c];
        }
        result.included = included[frame] != 0;
        result.weight_overshoot = overshot[frame] != 0;
        if (result.included) {
            weighing.used.push_back(frame);
        }
    }
    return weighing;
}

/// The noise of the sensor model of the options at a level in data units (a sample of 1 is the
/// full scale), as PixelRejector::sensor_noise computes it.
double sensor_model_noise(const IntegrationOptions& options, double level) {
    const double scale = options.sensor_full_scale;
    const double read = options.sensor_read_noise / options.sensor_gain;
    const double signal = std::max(level, 0.0) * scale;
    const double relative = options.sensor_scale_noise * signal;
    return std::sqrt(read * read + signal / options.sensor_gain + relative * relative) / scale;
}

/// A number above 0 to three significant digits; 0 stays.
double to_three_digits(double value) {
    if (!(value > 0.0)) {
        return 0.0;
    }
    const double unit = std::pow(10.0, std::floor(std::log10(value)) - 2.0);
    return std::round(value / unit) * unit;
}

/// The gain from EGAIN of the frames and the read noise their measured noise allows with it
/// (IntegrationOptions::sensor_gain_from_header), written into the options. Without a frame that
/// records its gain the options keep theirs, and a warning says so.
void take_gain_from_header(IntegrationOptions& options, const detail::FrameSet& frames,
                           const std::vector<IntegratedFrame>& measured,
                           std::vector<std::string>& warnings) {
    std::vector<double> gains;
    for (std::size_t frame = 0; frame < measured.size(); ++frame) {
        const auto gain = detail::numeric_keyword(frames.reader(frame).info().metadata, "EGAIN");
        if (gain && *gain > 0.0) {
            gains.push_back(*gain);
        }
    }
    if (gains.empty()) {
        options.sensor_gain_from_header = false;
        warnings.push_back("sensor noise clipping: no frame records its gain (EGAIN), so the gain "
                           "given counts, " +
                           detail::number_text(options.sensor_gain) + " e-/DN");
        return;
    }
    const auto [lowest, highest] = std::minmax_element(gains.begin(), gains.end());
    const double low = *lowest;
    const double high = *highest;
    options.sensor_gain = detail::median_in_place(gains);
    if (gains.size() < measured.size() || high > low * 1.01) {
        warnings.push_back("sensor noise clipping: " + std::to_string(gains.size()) + " of the " +
                           std::to_string(measured.size()) +
                           " frames record their gain (EGAIN), from " + detail::number_text(low) +
                           " to " + detail::number_text(high) +
                           " e-/DN; the median counts for all, " +
                           detail::number_text(options.sensor_gain) + " e-/DN");
    }
    // In electrons: the variance measured at the median of the frame less that of its light.
    std::vector<double> left;
    for (const IntegratedFrame& frame : measured) {
        for (std::size_t c = 0; c < frame.location.size(); ++c) {
            const double to_electrons = options.sensor_full_scale * options.sensor_gain;
            const double noise = frame.pixel_noise[c] * to_electrons;
            const double light = std::max(frame.location[c], 0.0) * to_electrons;
            const double relative = options.sensor_scale_noise * light;
            const double variance = noise * noise - light - relative * relative;
            if (noise > 0.0 && std::isfinite(variance)) {
                left.push_back(std::max(variance, 0.0));
            }
        }
    }
    if (!left.empty()) {
        options.sensor_read_noise = std::min(
            options.sensor_read_noise, to_three_digits(std::sqrt(detail::median_in_place(left))));
    }
}

/// Each frame's sensor_excess: the noise of one pixel measured on it over the model's noise at
/// its median (1 where either is not a positive number). A warning names the range where the
/// two differ by more than a factor of two, which points to settings of the sensor that do not
/// fit the frames.
void set_sensor_excess(const IntegrationOptions& options, std::vector<IntegratedFrame>& frames,
                       std::vector<std::string>& warnings) {
    double lowest = std::numeric_limits<double>::infinity();
    double highest = 0.0;
    for (IntegratedFrame& frame : frames) {
        frame.sensor_excess.assign(frame.location.size(), 1.0);
        for (std::size_t c = 0; c < frame.location.size(); ++c) {
            const double model = sensor_model_noise(options, frame.location[c]);
            const double measured = frame.pixel_noise[c];
            const double excess =
                model > 0.0 && std::isfinite(model) && measured > 0.0 ? measured / model : 0.0;
            if (std::isfinite(excess) && excess > 0.0) {
                frame.sensor_excess[c] = excess;
                lowest = std::min(lowest, excess);
                highest = std::max(highest, excess);
            }
        }
    }
    if (highest > 2.0 || lowest < 0.5) {
        const auto rounded = [](double value) {
            return detail::number_text(std::round(value * 100.0) / 100.0);
        };
        warnings.push_back("sensor noise clipping: the noise measured on the frames is " +
                           rounded(lowest) + " to " + rounded(highest) +
                           " times the noise of the sensor model at their median; the model's "
                           "noise is scaled to the measured one, but the gain, read noise and "
                           "full scale given may not fit the frames");
    }
}

/// A moment of DATE-OBS: seconds since 1970-01-01T00:00:00 and the digits of its fraction of a
/// second as written.
struct ObservationMoment {
    double seconds = 0.0;
    std::size_t decimals = 0;
};

/// The moment of an ISO 8601 date and time as FITS writes DATE-OBS ("2024-03-01T22:15:30" or
/// "2024-03-01T22:15:30.25"); nothing for a date without a time of day or other text. Some
/// programs add what ISO 8601 allows and FITS does not: a "Z", or an offset from universal time
/// ("+01:00", "+0100", "+01"), which is taken off so that the moment is universal time.
std::optional<ObservationMoment> observation_moment(std::string_view text) {
    while (!text.empty() && text.back() == ' ') {
        text.remove_suffix(1);
    }
    double offset = 0.0;
    if (text.size() > 19 && (text.back() == 'Z' || text.back() == 'z')) {
        text.remove_suffix(1);
    } else if (const std::size_t sign = text.find_last_of("+-");
               sign != std::string_view::npos && sign >= 19) {
        const std::string_view zone = text.substr(sign + 1);
        const bool colon = zone.size() == 5 && zone[2] == ':';
        if (!colon && zone.size() != 2 && zone.size() != 4) {
            return std::nullopt;
        }
        int hours = 0;
        int minutes = 0;
        for (std::size_t i = 0; i < zone.size(); ++i) {
            if (colon && i == 2) {
                continue;
            }
            if (std::isdigit(static_cast<unsigned char>(zone[i])) == 0) {
                return std::nullopt;
            }
            (i < 2 ? hours : minutes) = (i < 2 ? hours : minutes) * 10 + (zone[i] - '0');
        }
        if (hours > 23 || minutes > 59) {
            return std::nullopt;
        }
        offset = (text[sign] == '-' ? -1.0 : 1.0) * (hours * 3600.0 + minutes * 60.0);
        text = text.substr(0, sign);
    }
    if (text.size() < 19 || text[4] != '-' || text[7] != '-' || text[10] != 'T' ||
        text[13] != ':' || text[16] != ':') {
        return std::nullopt;
    }
    const auto field = [&](std::size_t at, std::size_t digits) -> std::optional<int> {
        int value = 0;
        for (std::size_t i = at; i < at + digits; ++i) {
            if (std::isdigit(static_cast<unsigned char>(text[i])) == 0) {
                return std::nullopt;
            }
            value = value * 10 + (text[i] - '0');
        }
        return value;
    };
    const auto year = field(0, 4);
    const auto month = field(5, 2);
    const auto day = field(8, 2);
    const auto hour = field(11, 2);
    const auto minute = field(14, 2);
    const auto second = field(17, 2);
    if (!year || !month || !day || !hour || !minute || !second || *hour > 23 || *minute > 59 ||
        *second > 60) {
        return std::nullopt;
    }
    const std::chrono::year_month_day date{std::chrono::year{*year},
                                           std::chrono::month{static_cast<unsigned>(*month)},
                                           std::chrono::day{static_cast<unsigned>(*day)}};
    if (!date.ok()) {
        return std::nullopt;
    }
    ObservationMoment moment;
    double fraction = 0.0;
    if (text.size() > 19) {
        if (text[19] != '.' || text.size() == 20) {
            return std::nullopt;
        }
        double unit = 0.1;
        for (std::size_t i = 20; i < text.size(); ++i) {
            if (std::isdigit(static_cast<unsigned char>(text[i])) == 0) {
                return std::nullopt;
            }
            fraction += unit * (text[i] - '0');
            unit /= 10.0;
        }
        moment.decimals = text.size() - 20;
    }
    const auto days = std::chrono::sys_days{date}.time_since_epoch().count();
    moment.seconds = static_cast<double>(days) * 86400.0 + *hour * 3600.0 + *minute * 60.0 +
                     *second + fraction - offset;
    return moment;
}

/// A moment as FITS writes DATE-OBS, with the given digits of a second's fraction (at most 6).
std::string moment_text(double seconds, std::size_t decimals) {
    decimals = std::min<std::size_t>(decimals, 6);
    std::int64_t unit = 1;
    for (std::size_t i = 0; i < decimals; ++i) {
        unit *= 10;
    }
    const auto ticks = static_cast<std::int64_t>(std::llround(seconds * static_cast<double>(unit)));
    const std::int64_t per_day = 86400 * unit;
    const std::int64_t days = ticks >= 0 ? ticks / per_day : -((-ticks + per_day - 1) / per_day);
    std::int64_t rest = ticks - days * per_day;
    const std::chrono::year_month_day date{
        std::chrono::sys_days{std::chrono::days{static_cast<int>(days)}}};
    const std::int64_t fraction = rest % unit;
    rest /= unit;
    std::array<char, 40> buffer{};
    std::snprintf(buffer.data(), buffer.size(), "%04d-%02u-%02uT%02d:%02d:%02d",
                  static_cast<int>(date.year()), static_cast<unsigned>(date.month()),
                  static_cast<unsigned>(date.day()), static_cast<int>(rest / 3600),
                  static_cast<int>(rest / 60 % 60), static_cast<int>(rest % 60));
    std::string text(buffer.data());
    if (decimals > 0) {
        std::snprintf(buffer.data(), buffer.size(), ".%0*lld", static_cast<int>(decimals),
                      static_cast<long long>(fraction));
        text += buffer.data();
    }
    return text;
}

/// Keywords of the start of an observation, which an integration takes from its earliest frame
/// (write_observation_keywords).
bool is_start_keyword(const std::string& name) {
    return name == "DATE-OBS" || name == "DATE-BEG" || name == "DATE-LOC" || name == "MJD-OBS" ||
           name == "MJD-BEG" || name == "TIME-OBS";
}

/// What an integration's header says about the observation, in place of the reference frame's
/// values (the ESO Science Data Products Standard, issue 8, defines the same for a stack of
/// exposures: EXPTIME and TEXPTIME the sum of their exposures, DIT the exposure of each where
/// all have the same, the start that of the earliest and the end that of the latest; DATE-END is
/// the FITS Standard 4.0's keyword of the end of an observation, section 9.4):
/// - EXPTIME and TEXPTIME the total exposure of the frames used, where each gives one (its own
///   TEXPTIME, EXPTIME or EXPOSURE), and DIT their exposure where they all have the same (their
///   own DIT where they are integrations); EXPOSURE is removed. TEXPTIME tells a reader that
///   EXPTIME is a total also where no DIT says so;
/// - the time keywords of the frame of the earliest DATE-OBS in place of the reference's
///   (DATE-OBS, DATE-BEG, DATE-LOC, MJD-OBS, MJD-BEG, TIME-OBS, as far as it has them), and
///   DATE-END the latest DATE-OBS plus its frame's exposure, where every frame gives both;
/// - none of the measurements of a single frame: the PSF signal (PSFFLXnn and the others of
///   psf_signal_keywords), DATE-AVG, MJD-AVG, MJD-END and TELAPSE.
void write_observation_keywords(ImageMetadata& metadata,
                                std::span<const ImageMetadata* const> headers) {
    std::vector<std::optional<double>> exposures;
    std::vector<std::optional<double>> singles;
    std::vector<std::optional<ObservationMoment>> moments;
    // The end a frame gives itself, as an integration does (DATE-END), and the dark times.
    std::vector<std::optional<ObservationMoment>> ends;
    std::vector<std::optional<double>> dark_times;
    for (const ImageMetadata* header : headers) {
        exposures.push_back(detail::total_exposure(*header));
        singles.push_back(single_exposure(*header));
        dark_times.push_back(detail::numeric_keyword(*header, "DARKTIME"));
        std::optional<ObservationMoment> given_end;
        for (const HeaderKeyword& keyword : header->keywords) {
            if (keyword.name == "DATE-END") {
                if (const auto* text = std::get_if<std::string>(&keyword.value)) {
                    given_end = observation_moment(*text);
                }
                break;
            }
        }
        ends.push_back(given_end);
        std::optional<ObservationMoment> moment;
        for (const HeaderKeyword& keyword : header->keywords) {
            if (keyword.name == "DATE-OBS") {
                if (const auto* text = std::get_if<std::string>(&keyword.value)) {
                    moment = observation_moment(*text);
                }
                break;
            }
        }
        moments.push_back(moment);
    }
    const bool all_exposures = std::all_of(exposures.begin(), exposures.end(), [](const auto& e) {
        return e && std::isfinite(*e) && *e >= 0.0;
    });
    const bool all_moments =
        std::all_of(moments.begin(), moments.end(), [](const auto& m) { return m.has_value(); });
    // The dark time of the reference holds for the result only where every frame has the same.
    const bool one_dark_time =
        std::all_of(dark_times.begin(), dark_times.end(),
                    [&](const auto& time) { return time == dark_times.front(); });
    std::erase_if(metadata.keywords, [&](const HeaderKeyword& keyword) {
        return (keyword.name == "DARKTIME" && !one_dark_time) || keyword.name == "EXPTIME" ||
               keyword.name == "EXPOSURE" || keyword.name == "DIT" || keyword.name == "TEXPTIME" ||
               is_psf_signal_keyword(keyword.name) ||
               (all_moments && is_start_keyword(keyword.name)) || keyword.name == "DATE-AVG" ||
               keyword.name == "MJD-AVG" || keyword.name == "DATE-END" ||
               keyword.name == "MJD-END" || keyword.name == "TELAPSE";
    });
    const std::string frames =
        std::to_string(headers.size()) + (headers.size() == 1 ? " frame" : " frames");
    if (all_exposures && !headers.empty()) {
        double total = 0.0;
        for (const auto& exposure : exposures) {
            total += *exposure;
        }
        metadata.keywords.push_back(
            {"EXPTIME", total, "[s] total exposure time of the frames combined"});
        metadata.keywords.push_back(
            {"TEXPTIME", total, "[s] total exposure time of the frames combined"});
        const std::optional<double> first = singles.front();
        if (first && std::all_of(singles.begin(), singles.end(),
                                 [&](const auto& single) { return single && *single == *first; })) {
            metadata.keywords.push_back({"DIT", *first, "[s] exposure time of each frame"});
        }
    }
    if (all_moments && !headers.empty()) {
        std::size_t earliest = 0;
        for (std::size_t k = 1; k < moments.size(); ++k) {
            if (moments[k]->seconds < moments[earliest]->seconds) {
                earliest = k;
            }
        }
        for (const HeaderKeyword& keyword : headers[earliest]->keywords) {
            if (is_start_keyword(keyword.name)) {
                metadata.keywords.push_back(keyword);
            }
        }
        if (all_exposures) {
            double end = -std::numeric_limits<double>::infinity();
            std::size_t decimals = 0;
            for (std::size_t k = 0; k < moments.size(); ++k) {
                // A frame that is an integration says when its last exposure ended; a single
                // frame ends its exposure after its start.
                const bool given = ends[k] && ends[k]->seconds >= moments[k]->seconds;
                const double frame_end =
                    given ? ends[k]->seconds : moments[k]->seconds + *exposures[k];
                end = std::max(end, frame_end);
                decimals = std::max(decimals, given ? ends[k]->decimals : moments[k]->decimals);
                // An exposure with a fraction of a second is not rounded away.
                if (!given && *exposures[k] != std::floor(*exposures[k])) {
                    decimals = std::max<std::size_t>(decimals, 3);
                }
            }
            metadata.keywords.push_back(
                {"DATE-END", moment_text(end, decimals), "end of the last frame's exposure (UTC)"});
        }
    }
}

} // namespace

namespace detail {

std::vector<std::string> dominant_weight_warnings(IntegrationWeighting weighting,
                                                  const std::vector<IntegratedFrame>& frames,
                                                  const std::vector<std::size_t>& used,
                                                  std::size_t channels,
                                                  std::span<const std::filesystem::path> paths) {
    std::vector<std::string> warnings;
    if (used.size() < 3 || (!detail::integration_weights_need_noise(weighting) &&
                            weighting != IntegrationWeighting::formula)) {
        return warnings;
    }
    std::vector<double> medians(channels);
    std::vector<double> weights(used.size());
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t k = 0; k < used.size(); ++k) {
            weights[k] = frames[used[k]].weight[c];
        }
        medians[c] = detail::median_in_place(weights);
    }
    for (const std::size_t frame : used) {
        double largest = 0.0;
        std::size_t where = 0;
        for (std::size_t c = 0; c < channels; ++c) {
            const double ratio = frames[frame].weight[c] / medians[c];
            if (std::isfinite(ratio) && ratio > largest) {
                largest = ratio;
                where = c;
            }
        }
        if (largest > dominant_weight) {
            warnings.push_back(
                detail::path_text(paths[frame]) + ": its weight is " +
                detail::number_text(std::round(largest * 10.0) / 10.0) +
                " times the median weight of the frames" + channel_text(channels, where) +
                ", so it makes up much of the result; check it for clouds, a gradient or a noise "
                "keyword (NOISE00, ...) that does not fit");
        }
    }
    return warnings;
}

std::optional<std::string> replaced_reference_warning(
    const IntegrationOptions& options, const std::vector<IntegratedFrame>& frames,
    const FrameWeighing& weighing, std::span<const std::filesystem::path> paths) {
    if (!weighing.replaced_reference) {
        return std::nullopt;
    }
    const std::size_t replaced = *weighing.replaced_reference;
    return "the reference frame " + detail::path_text(paths[replaced]) +
           (frames[replaced].weight_overshoot
                ? " has a weight that overshoots"
                : " has a weight below the minimum weight (" +
                      detail::number_text(options.minimum_weight) + " of the highest)") +
           " and is left out; the frame of the highest weight, " +
           detail::path_text(paths[weighing.reference]) + ", is the reference instead";
}

std::optional<std::string> remove_frame_flux_scale(ImageMetadata& metadata) {
    if (!holds_flux_scale(metadata)) {
        return std::nullopt;
    }
    remove_flux_scale(metadata);
    return "the flux calibration in the header of the reference frame (PHOTZP and the keywords "
           "with it) holds for that frame, not for the stack, and is not kept; calibrate the "
           "stack instead";
}

std::optional<std::string> earlier_profile_warning(const std::vector<IntegratedFrame>& frames,
                                                   const std::vector<std::size_t>& used) {
    // Frames that all name one earlier profile keep their values, which are of one method; the
    // present profile's vary less from frame to frame.
    if (std::none_of(used.begin(), used.end(), [&](std::size_t frame) {
            const IntegratedFrame& f = frames[frame];
            return f.psf_signal_source == NoiseSource::keyword &&
                   f.psf_signal.profile != psf_signal_profile;
        })) {
        return std::nullopt;
    }
    return "the PSF signal in the headers of the frames was measured with an earlier profile "
           "(PSFSGTYP not " +
           std::string(psf_signal_profile) +
           "), whose weights vary more from frame to frame than those of the present one. "
           "Calibrating mono frames again, or debayering colour frames again, writes the present "
           "one.";
}

FrameWeighing weigh_integration_frames(const IntegrationOptions& options,
                                       std::vector<IntegratedFrame>& results,
                                       const FrameSet& frames) {
    return weigh_frames(options, results, frames, LocalPlan{});
}

std::vector<std::string> weight_overshoot_warnings(const IntegrationOptions& options,
                                                   const std::vector<IntegratedFrame>& frames,
                                                   std::span<const std::filesystem::path> paths) {
    std::vector<std::string> warnings;
    for (std::size_t frame = 0; frame < frames.size(); ++frame) {
        if (frames[frame].weight_overshoot) {
            warnings.push_back(
                detail::path_text(paths[frame]) + ": its weight is more than " +
                detail::number_text(options.weight_overshoot_limit) +
                " times the upper quartile of the weights of the frames, so it " +
                (options.weight_overshoot == WeightOvershoot::median
                     ? std::string("counts with the median weight instead")
                     : std::string("is left out")) +
                "; check it for clouds, a gradient or a noise keyword (NOISE00, ...) that does not "
                "fit");
        }
    }
    return warnings;
}

SampleRange sample_range(const IntegrationOptions& options) {
    return {options.range_low, options.range_low_limit, options.range_high,
            options.range_high_limit};
}

std::vector<std::size_t> integration_statistics_rows(std::size_t width, std::size_t height) {
    return statistics_rows(width, height);
}

std::pair<std::size_t, std::size_t> integration_noise_band(std::size_t width, std::size_t height) {
    return noise_band(width, height);
}

std::pair<double, double>
integration_frame_statistics(std::span<const float> samples, std::span<const std::size_t> rows,
                             std::size_t width, std::size_t height, const SampleRange& range,
                             ScaleEstimator estimator, std::vector<double>& values,
                             std::vector<double>& deviations, const ExecutionContext& context) {
    const double location = sample_location(samples, range, estimator, values, context);
    return {location, frame_spread(samples, rows, width, height, range, estimator, false, values,
                                   deviations, context)
                          .scale};
}

double integration_plane_noise(std::span<const float> plane, std::size_t width, std::size_t height,
                               const SampleRange& range, const ExecutionContext& context) {
    return plane_noise(plane, width, height, range, context);
}

void measure_integration_noise(const FrameSet& frames, const std::vector<std::size_t>& which,
                               const SampleRange& range, std::size_t memory_budget,
                               std::vector<IntegratedFrame>& results,
                               const ExecutionContext& context) {
    measure_noise(frames, which, range, memory_budget, results, context);
}

std::string integration_noise_keyword_name(std::size_t channel) {
    return noise_keyword_name(channel);
}

std::optional<double> integration_noise_keyword(const ImageMetadata& metadata,
                                                std::size_t channel) {
    return noise_keyword(metadata, channel);
}

bool is_integration_noise_keyword(const std::string& name) { return is_noise_keyword(name); }

void write_integration_observation(ImageMetadata& metadata,
                                   std::span<const ImageMetadata* const> frames) {
    write_observation_keywords(metadata, frames);
}

void prepare_formula_weights(const IntegrationOptions& options, const FrameSet& frames,
                             std::vector<IntegratedFrame>& results,
                             const ExecutionContext& context) {
    if (options.weighting != IntegrationWeighting::formula) {
        return;
    }
    const WeightFormula formula(options.weight_formula);
    ExecutionContext inner = context;
    inner.progress = {};
    for (std::size_t k = 0; k < results.size(); ++k) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        auto& frame = results[k];
        FrameMeasures values;
        if (const auto it = options.measures.find(frame.path.lexically_normal());
            it != options.measures.end()) {
            values = it->second;
        } else if (formula.needs_stars()) {
            Image image = Image::uninitialized(frames.width(), frames.height(), frames.channels());
            frames.read_rows(k, 0, frames.height(), image.samples());
            const auto stars = measure_stars(image, {}, inner);
            values.stars = static_cast<double>(stars.candidates);
            values.fwhm = stars.median_fwhm;
            values.eccentricity = stars.median_eccentricity;
            values.background = stars.background;
            values.noise = stars.noise;
        }
        values.exposure =
            total_exposure(frames.reader(k).info().metadata).value_or(FrameMeasures::missing);
        for (std::size_t c = 0; c < frame.location.size(); ++c) {
            if (formula.needs_psf()) {
                values.psf_signal = frame.psf_signal_weight.at(c);
                values.snr = frame.psf_snr.at(c);
            }
            const double weight = formula.evaluate(values);
            if (!std::isfinite(weight) || weight < 0) {
                throw ProcessError(detail::path_text(frame.path) +
                                   ": the weight formula needs available measures and a finite, "
                                   "non-negative result");
            }
            frame.formula_weights.push_back(weight);
        }
    }
}

bool integration_weights_need_noise(IntegrationWeighting weighting) {
    return weighting == IntegrationWeighting::noise || weighting == IntegrationWeighting::snr ||
           weighting == IntegrationWeighting::psf_signal ||
           weighting == IntegrationWeighting::psf_snr;
}

bool integration_weights_need_psf_signal(IntegrationWeighting weighting) {
    return weighting == IntegrationWeighting::psf_signal ||
           weighting == IntegrationWeighting::psf_snr;
}

void read_integration_psf_signal(const FrameSet& frames, std::vector<IntegratedFrame>& results) {
    // The frames whose PSF signal of another profile is set aside are measured anew by the
    // caller, as those without the keywords.
    static_cast<void>(read_psf_signal_keywords(frames, results));
}

void measure_integration_psf_signal(const FrameSet& frames, const std::vector<std::size_t>& which,
                                    std::size_t memory_budget,
                                    std::vector<IntegratedFrame>& results,
                                    const ExecutionContext& context) {
    measure_psf_signals(frames, which, memory_budget, results, context);
}

void set_integration_psf_weights(std::vector<IntegratedFrame>& results) {
    set_psf_weights(results);
}

void check_integration_options(const IntegrationOptions& options, std::size_t count,
                               std::size_t width, std::size_t height) {
    check_options(options, count, width, height);
}

std::string integration_rejection_text(const IntegrationOptions& options) {
    return rejection_text(options);
}

std::vector<std::string> integration_method_history(const IntegrationOptions& options) {
    return method_history(options);
}

} // namespace detail

std::string_view identifier(IntegrationCombination value) noexcept {
    return name_in(combinations, value);
}
std::string_view identifier(IntegrationNormalisation value) noexcept {
    return name_in(normalisations, value);
}
std::string_view identifier(ScaleEstimator value) noexcept { return name_in(estimators, value); }
std::string_view identifier(IntegrationWeighting value) noexcept {
    return name_in(weightings, value);
}
std::string_view identifier(IntegrationRejection value) noexcept {
    return name_in(rejections, value);
}
std::string_view identifier(WeightOvershoot value) noexcept { return name_in(overshoots, value); }
std::optional<IntegrationCombination> integration_combination_from(std::string_view text) {
    return value_in(combinations, text);
}
std::optional<IntegrationNormalisation> integration_normalisation_from(std::string_view text) {
    return value_in(normalisations, text);
}
std::optional<ScaleEstimator> scale_estimator_from(std::string_view text) {
    return value_in(estimators, text);
}
std::optional<IntegrationWeighting> integration_weighting_from(std::string_view text) {
    return value_in(weightings, text);
}
std::optional<IntegrationRejection> integration_rejection_from(std::string_view text) {
    return value_in(rejections, text);
}
std::optional<WeightOvershoot> weight_overshoot_from(std::string_view text) {
    return value_in(overshoots, text);
}
std::vector<std::string_view> integration_combination_identifiers() {
    return names_in(combinations);
}
std::vector<std::string_view> integration_normalisation_identifiers() {
    return names_in(normalisations);
}
std::vector<std::string_view> scale_estimator_identifiers() { return names_in(estimators); }
std::vector<std::string_view> integration_weighting_identifiers() { return names_in(weightings); }
std::vector<std::string_view> integration_rejection_identifiers() { return names_in(rejections); }
std::vector<std::string_view> weight_overshoot_identifiers() { return names_in(overshoots); }

std::size_t integration_memory(std::size_t width, std::size_t height, std::size_t channels,
                               const IntegrationOptions& options, unsigned threads) {
    std::size_t result_width = width;
    std::size_t result_height = height;
    if (options.region) {
        result_width = options.region->width;
        result_height = options.region->height;
    }
    const std::size_t plane = result_width * result_height * channels * sizeof(float);
    const std::size_t images = plane * (options.rejection_maps ? 3 : 1);
    const std::size_t statistics_rows_count =
        std::clamp<std::size_t>(statistics_samples / std::max<std::size_t>(width, 1), 1, height);
    const std::size_t statistics =
        statistics_rows_count * width * (channels * sizeof(float) + 2 * sizeof(double));
    const std::size_t noise_rows = noise_band(width, height).second;
    const std::size_t noise = noise_rows * width * (channels * sizeof(float) + 13);
    return images + std::max<std::size_t>(threads, 1) * std::max(statistics, noise);
}

namespace {

/// integrate_frames, with kept_spread (if not null) of the result's size: per pixel and channel
/// the standard deviation of the samples kept (detail::kept_deviation of the samples after the
/// output normalisation) and their number.
Integration integrate(std::span<const std::filesystem::path> paths, const IntegrationOptions& given,
                      const ExecutionContext& context, detail::KeptSpread* kept_spread,
                      bool measure_statistics) {
    // The gain and read noise of the sensor may come from the frames (take_gain_from_header).
    IntegrationOptions options = given;
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    detail::FrameStackClock clock;
    detail::FrameSet frames(paths, options.io);
    const std::size_t count = frames.count();
    const std::size_t width = frames.width();
    const std::size_t height = frames.height();
    const std::size_t channels = frames.channels();
    check_options(options, count, width, height);

    Integration integration;
    IntegrationReport& report = integration.report;
    report.options = options;
    report.options.io = {};
    report.region = options.region.value_or(IntegrationRegion{0, 0, width, height});
    const IntegrationRegion region = report.region;
    const LocalPlan local_maps =
        local_plan(options, paths, width, height, channels, report.warnings);
    report.local_rejection = local_maps.rejection;
    report.local_output = local_maps.output;
    report.local_reference = local_maps.reference;
    const SampleRange range{options.range_low, options.range_low_limit, options.range_high,
                            options.range_high_limit};

    // Progress: decoding (if any frame needs it), statistics, noise, the strips, the result.
    std::size_t indirect = 0;
    for (std::size_t frame = 0; frame < count; ++frame) {
        indirect += frames.reader(frame).direct() ? 0U : 1U;
    }
    const double decoding_end = indirect > 0 ? 0.2 : 0.0;
    const double statistics_end = decoding_end + 0.05;
    const double noise_end = statistics_end + 0.05;
    const double strips_end = 0.97;
    frames.decode_indirect_frames(options.temporary_directory, options.memory_budget,
                                  context.part(0.0, decoding_end));
    report.decoded_frames = frames.decoded_count();
    clock.mark(&detail::FrameStackTimes::decoding);

    report.frames.resize(count);
    for (std::size_t frame = 0; frame < count; ++frame) {
        IntegratedFrame& result = report.frames[frame];
        result.path = paths[frame];
        result.location.assign(channels, 0.0);
        result.scale.assign(channels, 0.0);
        result.noise.assign(channels, std::numeric_limits<double>::quiet_NaN());
        result.weight.assign(channels, 1.0);
        result.rejected_low.assign(channels, 0);
        result.rejected_high.assign(channels, 0);
        result.range_low.assign(channels, 0);
        result.range_high.assign(channels, 0);
        result.non_finite.assign(channels, 0);
    }
    // The location and scale serve the normalisations measured on the frames, the weights,
    // sensor noise clipping and the evaluation of the noise; where none of them reads them they
    // need not be measured (integrate_frames_with_spread).
    const bool local_everywhere = local_maps.rejection && local_maps.output &&
                                  std::find(local_maps.invalid.begin(), local_maps.invalid.end(),
                                            1) == local_maps.invalid.end();
    const bool statistics_unused =
        options.weighting == IntegrationWeighting::none &&
        options.rejection != IntegrationRejection::sensor_noise_clipping &&
        !options.evaluate_noise &&
        (local_everywhere || (options.rejection_normalisation == IntegrationNormalisation::none &&
                              options.output_normalisation == IntegrationNormalisation::none));
    if (measure_statistics || !statistics_unused) {
        std::vector<std::uint8_t> other_samples(count, 0);
        measure_frames(frames, range, options.scale_estimator,
                       options.rejection == IntegrationRejection::sensor_noise_clipping,
                       options.memory_budget, report.frames, local_maps, other_samples,
                       context.part(decoding_end, statistics_end));
        if (auto warning = other_samples_warning(other_samples, paths)) {
            report.warnings.push_back(std::move(*warning));
        }
    }
    clock.mark(&detail::FrameStackTimes::statistics);
    if (options.rejection == IntegrationRejection::sensor_noise_clipping) {
        if (options.sensor_gain_from_header) {
            take_gain_from_header(options, frames, report.frames, report.warnings);
            report.options.sensor_gain = options.sensor_gain;
            report.options.sensor_gain_from_header = options.sensor_gain_from_header;
            report.options.sensor_read_noise = options.sensor_read_noise;
        }
        set_sensor_excess(options, report.frames, report.warnings);
    } else {
        report.options.sensor_gain_from_header = false;
    }

    // The noise: from the header where every channel has a keyword; measured where the weights
    // or the propagated noise of the result need it of every frame, or the evaluation of the
    // result of the reference.
    const bool formula_psf = options.weighting == IntegrationWeighting::formula &&
                             WeightFormula(options.weight_formula).needs_psf();
    const bool weights_need_noise =
        formula_psf || detail::integration_weights_need_noise(options.weighting);
    const bool weights_need_psf =
        formula_psf || detail::integration_weights_need_psf_signal(options.weighting);
    const bool propagate_noise =
        options.evaluate_noise && (options.combination == IntegrationCombination::average ||
                                   options.combination == IntegrationCombination::median);
    for (std::size_t frame = 0; frame < count; ++frame) {
        const ImageMetadata& metadata = frames.reader(frame).info().metadata;
        std::vector<double> noise;
        for (std::size_t c = 0; c < channels; ++c) {
            if (const auto value = noise_keyword(metadata, c)) {
                noise.push_back(*value);
            }
        }
        if (noise.size() == channels) {
            report.frames[frame].noise = std::move(noise);
            report.frames[frame].noise_source = NoiseSource::keyword;
        }
    }
    // The measurements follow one another within their share of the progress: the noise of all
    // frames, the PSF signal, the noise of the reference.
    const double noise_of_all_end = statistics_end + 0.45 * (noise_end - statistics_end);
    const double psf_signal_end = statistics_end + 0.9 * (noise_end - statistics_end);
    const auto measure_where_missing = [&](const std::vector<std::size_t>& candidates,
                                           const ExecutionContext& part) {
        std::vector<std::size_t> which;
        for (const std::size_t frame : candidates) {
            if (report.frames[frame].noise_source == NoiseSource::none) {
                which.push_back(frame);
            }
        }
        measure_noise(frames, which, range, options.memory_budget, report.frames, part);
    };
    if (weights_need_noise || propagate_noise) {
        std::vector<std::size_t> all(count);
        for (std::size_t frame = 0; frame < count; ++frame) {
            all[frame] = frame;
        }
        measure_where_missing(all, context.part(statistics_end, noise_of_all_end));
    }
    // The PSF signal: from the headers where they give it, measured where the weights need it.
    const std::vector<std::size_t> other_profile = read_psf_signal_keywords(frames, report.frames);
    if (weights_need_psf) {
        std::vector<std::size_t> which;
        for (std::size_t frame = 0; frame < count; ++frame) {
            if (report.frames[frame].psf_signal_source == NoiseSource::none) {
                which.push_back(frame);
            }
        }
        measure_psf_signals(frames, which, options.memory_budget, report.frames,
                            context.part(noise_of_all_end, psf_signal_end));
    }
    set_psf_weights(report.frames);
    detail::prepare_formula_weights(options, frames, report.frames, context);
    clock.mark(&detail::FrameStackTimes::noise);

    // Normalisation and weights against the reference: the given frame, or the one of the highest
    // weight. With local normalisation its maps replace a normalisation, and the frames whose data
    // are marked invalid take no part (weight 0).
    const detail::FrameWeighing weighing = weigh_frames(options, report.frames, frames, local_maps);
    const std::size_t reference = weighing.reference;
    const std::vector<std::size_t>& used = weighing.used;
    report.reference = reference;
    clock.mark(&detail::FrameStackTimes::preparation);
    if (options.evaluate_noise) {
        measure_where_missing({reference}, context.part(psf_signal_end, noise_end));
    }
    clock.mark(&detail::FrameStackTimes::noise);

    report.included = used.size();
    if (const auto warning =
            detail::replaced_reference_warning(options, report.frames, weighing, paths)) {
        report.warnings.push_back(*warning);
    }
    for (std::string& warning : detail::weight_overshoot_warnings(options, report.frames, paths)) {
        report.warnings.push_back(std::move(warning));
    }
    for (std::string& warning : detail::dominant_weight_warnings(options.weighting, report.frames,
                                                                 used, channels, paths)) {
        report.warnings.push_back(std::move(warning));
    }

    // Frames without noise keywords were measured; registered frames were resampled, which
    // correlates their noise from pixel to pixel, and the measurement reads it low.
    if (weights_need_noise || propagate_noise) {
        const auto measured = static_cast<std::size_t>(
            std::count_if(used.begin(), used.end(), [&](std::size_t frame) {
                return report.frames[frame].noise_source == NoiseSource::measured;
            }));
        if (measured > 0) {
            const std::string weights =
                weights_need_psf ? "the PSF signal weights" : "the noise weights";
            const std::string what = weights_need_noise && propagate_noise
                                         ? weights + " and the noise of the result are"
                                     : weights_need_noise ? weights + " are"
                                                          : "the noise of the result is";
            context.report_caution(
                "Integration: " + std::to_string(measured) + " of the " +
                std::to_string(used.size()) +
                " frames have no noise in their headers (NOISE00, ...), so their noise was "
                "measured on the frames as they are; after resampling by the registration that "
                "reads too low, and " +
                what +
                " less exact. Calibrating the frames writes their noise before they are "
                "resampled.");
        }
    }

    if (weights_need_psf) {
        std::size_t missing = 0;
        std::size_t replaced = 0;
        for (const std::size_t frame : used) {
            if (report.frames[frame].psf_signal_source != NoiseSource::measured) {
                continue;
            }
            const bool other =
                std::find(other_profile.begin(), other_profile.end(), frame) != other_profile.end();
            ++(other ? replaced : missing);
        }
        if (missing + replaced > 0) {
            std::string frames_text = "Integration: ";
            if (missing > 0) {
                frames_text += std::to_string(missing) + " of the " + std::to_string(used.size()) +
                               " frames have no PSF signal in their headers (PSFFLX00, ...)";
            }
            if (replaced > 0) {
                frames_text +=
                    (missing > 0 ? " and " : "") + std::to_string(replaced) +
                    (missing > 0 ? std::string()
                                 : " of the " + std::to_string(used.size()) + " frames") +
                    (replaced == 1 ? " has a PSF signal of another profile in its header"
                                   : " have a PSF signal of another profile in their "
                                     "headers") +
                    " (PSFSGTYP not " + std::string(psf_signal_profile) +
                    "), and the frames do not all name the same profile";
            }
            context.report_caution(
                frames_text +
                ", so it was measured on the frames as they are; after resampling by the "
                "registration their stars are softened and their noise reads low, and the PSF "
                "signal weights are less exact. Calibrating mono frames and debayering colour "
                "frames writes the PSF signal before they are resampled.");
        }
        if (const auto warning = detail::earlier_profile_warning(report.frames, used)) {
            context.report_caution("Integration: " + *warning);
        }
    }

    // Remarks about the list: repeated files and settings that differ from the reference's.
    {
        detail::SettingsToCompare which;
        which.exposure = options.weighting == IntegrationWeighting::none ||
                         options.weighting == IntegrationWeighting::keyword;
        const detail::AcquisitionSettings reference_settings =
            detail::acquisition_settings(frames.reader(reference).info().metadata);
        std::set<std::filesystem::path> seen;
        for (std::size_t frame = 0; frame < count; ++frame) {
            if (!seen.insert(paths[frame].lexically_normal()).second) {
                report.warnings.push_back(detail::path_text(paths[frame]) +
                                          ": the file is in the list more than once");
            }
            if (frame != reference) {
                for (std::string& remark : detail::compare_settings(
                         detail::acquisition_settings(frames.reader(frame).info().metadata),
                         reference_settings, detail::path_text(paths[frame]),
                         "the reference frame (" + detail::path_text(paths[reference]) + ")",
                         which)) {
                    report.warnings.push_back(std::move(remark));
                }
            }
            if (report.frames[frame].invalid_local_normalisation) {
                report.warnings.push_back(detail::path_text(paths[frame]) +
                                          ": left out, its local normalisation data are marked "
                                          "invalid (" +
                                          local_maps.data[frame]->invalid_reason + ")");
            } else if (!report.frames[frame].included &&
                       !left_out_for_overshoot(report.frames[frame], options)) {
                // One left out for its overshooting weight has its warning already.
                report.warnings.push_back(detail::path_text(paths[frame]) +
                                          ": left out, its weight is below the minimum weight");
            }
        }
    }

    // The strips: as many rows of all frames combined as the budget holds, at least one.
    const std::size_t n = used.size();
    const std::size_t row_bytes = n * channels * width * sizeof(float);
    report.rows_per_strip = std::clamp<std::size_t>(
        options.memory_budget / std::max<std::size_t>(row_bytes, 1), 1, region.height);
    report.strip_count = (region.height + report.rows_per_strip - 1) / report.rows_per_strip;
    report.strip_bytes = report.rows_per_strip * row_bytes;

    // Every pixel of the result and the maps is written below, by the threads that combine it.
    Image result = Image::uninitialized(region.width, region.height, channels);
    if (options.rejection_maps) {
        integration.low_rejection_map = Image::uninitialized(region.width, region.height, channels);
        integration.high_rejection_map =
            Image::uninitialized(region.width, region.height, channels);
    }
    Image* spread_map = nullptr;
    std::uint16_t* kept_map = nullptr;
    Image* offset_map = nullptr;
    if (kept_spread != nullptr) {
        kept_spread->spread = Image::uninitialized(region.width, region.height, channels);
        kept_spread->kept.assign(region.width * region.height * channels, 0);
        kept_spread->offset = Image::uninitialized(region.width, region.height, channels);
        spread_map = &kept_spread->spread;
        kept_map = kept_spread->kept.data();
        offset_map = &kept_spread->offset;
    }
    detail::PixelRejectionSettings settings;
    settings.method = options.rejection;
    settings.sigma_low = options.sigma_low;
    settings.sigma_high = options.sigma_high;
    settings.min_max_low = options.min_max_low;
    settings.min_max_high = options.min_max_high;
    settings.percentile_low = options.percentile_low;
    settings.percentile_high = options.percentile_high;
    settings.clip_low = options.clip_low;
    settings.clip_high = options.clip_high;
    settings.sensor_gain = options.sensor_gain;
    settings.sensor_read_noise = options.sensor_read_noise;
    settings.sensor_scale_noise = options.sensor_scale_noise;
    settings.sensor_full_scale = options.sensor_full_scale;
    settings.winsorisation_cutoff = options.winsorisation_cutoff;
    settings.linear_fit_low = options.linear_fit_low;
    settings.linear_fit_high = options.linear_fit_high;
    settings.esd_outliers = options.esd_outliers;
    settings.esd_significance = options.esd_significance;
    settings.esd_low_relaxation = options.esd_low_relaxation;
    // The critical values of generalised ESD, for every number of samples a pixel can have.
    const std::vector<double> esd_critical =
        options.rejection == IntegrationRejection::generalised_esd
            ? detail::esd_critical_values(options.esd_significance, n)
            : std::vector<double>();

    // Per frame used and channel: counts of rejected samples (low, high, range low, range high).
    std::vector<std::uint64_t> counts(n * channels * detail::frame_counters, 0);
    std::vector<std::uint64_t> all_rejected(channels, 0);
    std::uint64_t non_finite = 0;
    std::mutex counts_mutex;
    const auto frame_count = static_cast<double>(n);

    // The decoded copies of the frames are removed and the strip buffers released while the last
    // strips are combined and the result is evaluated; the destructor of background waits for
    // them, and that of frames removes the copies after a failure.
    detail::BackgroundTasks background;

    // The offset surfaces of local normalisation, per frame used and channel, and the spline
    // taps of each column of the region, which all frames share; the position of each column
    // from the middle of the frames, where the brightness scale's slope along the rows applies.
    std::vector<detail::BSplineSurface> surfaces;
    std::vector<detail::BSplineSurface::Taps> column_taps;
    std::vector<double> column_positions;
    if (local_maps.active()) {
        for (const std::size_t frame : used) {
            for (std::size_t c = 0; c < channels; ++c) {
                surfaces.emplace_back(local_maps.data[frame]->offsets[c], local_maps.grid);
            }
        }
        column_taps.resize(region.width);
        column_positions.resize(region.width);
        for (std::size_t x = 0; x < region.width; ++x) {
            column_taps[x] = surfaces.front().column_taps(region.x + x);
            column_positions[x] = detail::from_middle(region.x + x, width);
        }
    }
    const bool local_output = local_maps.output;
    const bool local_rejection = local_maps.rejection;
    const bool sensor_clipping = options.rejection == IntegrationRejection::sensor_noise_clipping;
    const bool averaged = options.rejection == IntegrationRejection::averaged_sigma_clipping;
    // Per frame used and row of local normalisation: the spline coefficients of the offsets,
    // then the brightness scale at the row's middle and its slope along the row, so that the
    // scale at column x is row_scale + slope_x x_from_middle (LocalNormalisationData::
    // brightness_at).
    const std::size_t spline_length = surfaces.empty() ? 0 : surfaces.front().row_length();
    const std::size_t local_row_length = surfaces.empty() ? 0 : spline_length + 2;
    // The rows of every frame used, frame after frame, for channel c and row y of the frames.
    const auto local_coefficient_rows = [&](std::size_t c, std::size_t y, std::span<double> out) {
        const detail::BSplineSurface::Taps row_taps = surfaces.front().row_taps(y);
        const double row_position = detail::from_middle(y, height);
        for (std::size_t k = 0; k < n; ++k) {
            const std::span<double> row = out.subspan(k * local_row_length, local_row_length);
            surfaces[k * channels + c].row_coefficients(row_taps, row.first(spline_length));
            const LocalNormalisationData& data = *local_maps.data[used[k]];
            row[spline_length] = data.brightness[c] + data.slope_y(c) * row_position;
            row[spline_length + 1] = data.slope_x(c);
        }
    };
    // The brightness scale of frame k at column x of the region from its row.
    const auto local_scale = [&](std::span<const double> rows, std::size_t k, std::size_t x) {
        const std::size_t at = k * local_row_length + spline_length;
        return rows[at] + rows[at + 1] * column_positions[x];
    };

    // Large-scale rejection: in a first pass over the strips the samples each frame loses to the
    // pixel rejection, on each side switched on, are marked in a mask per frame and channel (a
    // bit per pixel, rows padded to whole bytes, so that the threads of different rows never
    // share a byte); between the passes each mask becomes its grown large-scale area; in the
    // second pass the samples in that area are rejected on that side too.
    const bool large_scale = options.large_scale_low || options.large_scale_high;
    int large_scale_pass = 0;
    const std::size_t mask_row_bytes = (region.width + 7) / 8;
    std::vector<std::vector<std::uint8_t>> low_masks;
    std::vector<std::vector<std::uint8_t>> high_masks;
    if (large_scale) {
        const std::vector<std::uint8_t> empty(mask_row_bytes * region.height, 0);
        if (options.large_scale_low) {
            low_masks.assign(n * channels, empty);
        }
        if (options.large_scale_high) {
            high_masks.assign(n * channels, empty);
        }
    }
    const auto large_scale_pixel = [&](std::size_t c, std::size_t pixel,
                                       const std::vector<std::size_t>& sources,
                                       std::vector<detail::SampleFate>& fates) {
        const std::size_t byte =
            (pixel / region.width) * mask_row_bytes + (pixel % region.width) / 8;
        const auto bit = static_cast<std::uint8_t>(1U << ((pixel % region.width) % 8));
        for (std::size_t i = 0; i < fates.size(); ++i) {
            const std::size_t mask = sources[i] * channels + c;
            if (large_scale_pass == 1) {
                // Pixels a device leaves to the CPU may share a byte across threads.
                if (fates[i] == detail::SampleFate::rejected_low && !low_masks.empty()) {
                    std::atomic_ref(low_masks[mask][byte]).fetch_or(bit, std::memory_order_relaxed);
                } else if (fates[i] == detail::SampleFate::rejected_high && !high_masks.empty()) {
                    std::atomic_ref(high_masks[mask][byte])
                        .fetch_or(bit, std::memory_order_relaxed);
                }
            } else if (fates[i] == detail::SampleFate::kept) {
                if (!low_masks.empty() && (low_masks[mask][byte] & bit) != 0) {
                    fates[i] = detail::SampleFate::rejected_low;
                } else if (!high_masks.empty() && (high_masks[mask][byte] & bit) != 0) {
                    fates[i] = detail::SampleFate::rejected_high;
                }
            }
        }
    };

    // The offset B and the brightness scale k(x, y) of a frame's local normalisation at a pixel.
    struct LocalAt {
        double offset = 0.0;
        double scale = 0.0;
    };

    // One pixel of channel c: sample(k) is its sample in the k-th frame used and normalised(k)
    // the offset B and the brightness scale k(x, y) of that frame's local normalisation there
    // (asked only with local normalisation). Writes the value, the maps' values (without maps
    // low_map is null), the spread of the kept samples, their number and their mean's offset
    // from the value (without them spread, kept and offset are null), and counts into local (per
    // frame used: low, high, range low, range high, non-finite), skipped and fallbacks.
    const auto combine_pixel = [&](PixelWork& work, std::size_t c, std::size_t pixel,
                                   const auto& sample, const auto& normalised, std::uint64_t* local,
                                   std::uint64_t& skipped, std::uint64_t& fallbacks, float& output,
                                   float* low_map, float* high_map, float* spread,
                                   std::uint16_t* kept, float* offset) {
        work.judged.clear();
        work.combined.clear();
        work.sample_weights.clear();
        work.sources.clear();
        work.range_kept.clear();
        work.sensor.clear();
        std::size_t range_low = 0;
        std::size_t range_high = 0;
        for (std::size_t k = 0; k < n; ++k) {
            const auto value = static_cast<double>(sample(k));
            if (!std::isfinite(value)) {
                ++skipped;
                ++local[k * detail::frame_counters + 4];
                continue;
            }
            const IntegratedFrame& f = report.frames[used[k]];
            // B and k(x, y) where local normalisation applies; a constant k is the frame's k
            // bit for bit.
            const LocalAt local_at = local_output || local_rejection ? normalised(k) : LocalAt{};
            double output_value =
                (value - f.output_offset[c]) * (local_output ? local_at.scale : f.output_scale[c]) +
                f.output_reference[c];
            if (local_output) {
                output_value += local_at.offset;
            }
            if (options.range_low && value <= options.range_low_limit) {
                ++local[k * detail::frame_counters + 2];
                ++range_low;
                work.range_kept.push_back(output_value);
                continue;
            }
            if (options.range_high && value >= options.range_high_limit) {
                ++local[k * detail::frame_counters + 3];
                ++range_high;
                work.range_kept.push_back(output_value);
                continue;
            }
            const double rejection_scale = local_rejection ? local_at.scale : f.rejection_scale[c];
            double judged_value =
                (value - f.rejection_offset[c]) * rejection_scale + f.rejection_reference[c];
            if (local_rejection) {
                judged_value += local_at.offset;
            }
            work.judged.push_back(judged_value);
            if (sensor_clipping) {
                work.sensor.push_back({f.rejection_offset[c], rejection_scale,
                                       local_rejection ? f.rejection_reference[c] + local_at.offset
                                                       : f.rejection_reference[c],
                                       rejection_scale * f.sensor_excess[c]});
            }
            work.combined.push_back(output_value);
            work.sample_weights.push_back(f.weight[c]);
            work.sources.push_back(k);
        }
        work.fates.assign(work.judged.size(), detail::SampleFate::kept);
        work.rejector.reject(work.judged, work.fates, work.sensor);
        if (large_scale) {
            large_scale_pixel(c, pixel, work.sources, work.fates);
            if (large_scale_pass == 1) {
                return;
            }
        }
        std::size_t low = 0;
        std::size_t high = 0;
        for (std::size_t i = 0; i < work.fates.size(); ++i) {
            if (work.fates[i] == detail::SampleFate::rejected_low) {
                ++low;
                ++local[work.sources[i] * detail::frame_counters];
            } else if (work.fates[i] == detail::SampleFate::rejected_high) {
                ++high;
                ++local[work.sources[i] * detail::frame_counters + 1];
            }
        }
        double kept_mean = 0.0;
        if (spread != nullptr) {
            *spread =
                static_cast<float>(detail::kept_deviation(work.combined, work.fates, &kept_mean));
            *kept = static_cast<std::uint16_t>(
                std::min<std::size_t>(work.fates.size() - low - high, detail::most_kept_samples));
        }
        double value = std::numeric_limits<double>::quiet_NaN();
        if (low + high < work.fates.size()) {
            value = detail::combine_kept(options.combination, work.combined, work.sample_weights,
                                         work.fates, work.scratch);
        } else if (!work.combined.empty()) {
            ++fallbacks;
            value = detail::median_in_place(work.combined);
        } else if (!work.range_kept.empty()) {
            ++fallbacks;
            value = detail::median_in_place(work.range_kept);
        }
        output = static_cast<float>(value);
        if (offset != nullptr) {
            *offset = low + high < work.fates.size() && std::isfinite(output)
                          ? static_cast<float>(kept_mean - static_cast<double>(output))
                          : 0.0F;
        }
        if (low_map != nullptr) {
            if (options.map_range_rejection) {
                low += range_low;
                high += range_high;
            }
            *low_map = static_cast<float>(static_cast<double>(low) / frame_count);
            *high_map = static_cast<float>(static_cast<double>(high) / frame_count);
        }
    };

    // The device, if the context names one that can reject and combine the run exactly; the
    // strips it does not combine (all of them without it, or the rest after it failed) the CPU
    // combines.
    detail::DeviceIntegrationRun device_run;
    // The device memory of the run, held while device exists and released with it.
    detail::GpuMemoryReservation reservation;
    std::optional<detail::DeviceIntegration> device;
    if (context.gpu.device != nullptr && averaged && region.width != width) {
        report.device_note = "The rejection and combination ran on the CPU: averaged sigma "
                             "clipping measures its noise on whole rows of the frames, and the GPU "
                             "device holds only the columns of the region.";
    } else if (context.gpu.device != nullptr) {
        device_run.options = &options;
        device_run.frames = n;
        device_run.channels = channels;
        device_run.width = region.width;
        device_run.first_column = region.x;
        for (std::size_t c = 0; c < channels; ++c) {
            for (const std::size_t frame : used) {
                const IntegratedFrame& f = report.frames[frame];
                // The factor of the sensor model: with local normalisation for the rejection
                // the kernel multiplies the excess by the scale at the pixel itself.
                const double sensor_factor = !sensor_clipping ? 1.0
                                             : local_rejection
                                                 ? f.sensor_excess[c]
                                                 : f.rejection_scale[c] * f.sensor_excess[c];
                device_run.parameters.push_back({f.rejection_offset[c], f.rejection_scale[c],
                                                 f.rejection_reference[c], f.output_offset[c],
                                                 f.output_scale[c], f.output_reference[c],
                                                 f.weight[c], sensor_factor});
            }
        }
        device_run.local_output = local_output;
        device_run.local_rejection = local_rejection;
        device_run.column_taps = column_taps;
        device_run.column_positions = column_positions;
        device_run.row_length = local_row_length;
        device_run.spread = spread_map != nullptr;
        device_run.large_scale = large_scale;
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

    // Averaged sigma clipping: the factor of row r of the strip in channel c, from the samples
    // of every pixel of the whole row of the frames (also with a region, whose rectangle stays
    // that of the whole run) judged as combine_pixel judges them, added in runs of
    // averaged_run_columns columns (detail::AveragedRow). It depends on the row alone, so neither
    // the strips, the threads nor the parts of a row they take change it.
    // With local normalisation, the spline taps of every column of the frames.
    std::vector<detail::BSplineSurface::Taps> frame_column_taps;
    if (averaged && local_rejection) {
        frame_column_taps.resize(width);
        for (std::size_t x = 0; x < width; ++x) {
            frame_column_taps[x] = surfaces.front().column_taps(x);
        }
    }
    const std::size_t runs_per_row =
        (width + detail::averaged_run_columns - 1) / detail::averaged_run_columns;
    // The terms of run j of row r of the strip in channel c.
    const auto averaged_run = [&](const detail::FrameStrip& strip, std::size_t c, std::size_t r,
                                  std::size_t j) {
        std::vector<double> coefficient_rows(n * local_row_length);
        if (!surfaces.empty()) {
            local_coefficient_rows(c, strip.first_row() + r, coefficient_rows);
        }
        std::vector<const float*> frame_rows(n);
        for (std::size_t k = 0; k < n; ++k) {
            frame_rows[k] = strip.row(k, c, r);
        }
        std::vector<double> judged;
        judged.reserve(n);
        std::vector<double> scratch;
        detail::AveragedRow run;
        const std::size_t first = j * detail::averaged_run_columns;
        for (std::size_t x = first; x < std::min(width, first + detail::averaged_run_columns);
             ++x) {
            judged.clear();
            for (std::size_t k = 0; k < n; ++k) {
                const auto value = static_cast<double>(frame_rows[k][x]);
                if (!std::isfinite(value) ||
                    (options.range_low && value <= options.range_low_limit) ||
                    (options.range_high && value >= options.range_high_limit)) {
                    continue;
                }
                const IntegratedFrame& f = report.frames[used[k]];
                // The brightness scale of local normalisation at this column of the frames, as
                // combine_pixel takes it (local_scale, whose columns are those of the region).
                const std::size_t scale_at = k * local_row_length + spline_length;
                const double scale =
                    local_rejection ? coefficient_rows[scale_at] + coefficient_rows[scale_at + 1] *
                                                                       detail::from_middle(x, width)
                                    : f.rejection_scale[c];
                double judged_value =
                    (value - f.rejection_offset[c]) * scale + f.rejection_reference[c];
                if (local_rejection) {
                    judged_value += detail::BSplineSurface::evaluate(
                        std::span<const double>(coefficient_rows)
                            .subspan(k * local_row_length, spline_length),
                        frame_column_taps[x]);
                }
                judged.push_back(judged_value);
            }
            run.add(detail::averaged_terms(judged, scratch));
        }
        return run;
    };
    // The terms of the runs of the strip being combined, by row of a channel, and whether each is
    // free (0), being measured (1) or measured (2): the threads that combine parts of a row
    // measure its runs together, each taking those nobody has taken.
    std::vector<detail::AveragedRow> run_terms;
    std::vector<std::atomic<std::uint8_t>> run_states;
    const auto prepare_row_factors = [&](const detail::FrameStrip& strip) {
        if (averaged) {
            run_terms.assign(strip.rows() * channels * runs_per_row, detail::AveragedRow{});
            std::vector<std::atomic<std::uint8_t>> fresh(strip.rows() * channels * runs_per_row);
            run_states.swap(fresh);
        }
    };
    // Sets the factor of row r of the strip in channel c for the pixels work combines next.
    const auto set_row_factor = [&](PixelWork& work, const detail::FrameStrip& strip, std::size_t c,
                                    std::size_t r) {
        if (!averaged) {
            return;
        }
        const std::size_t base = (c * strip.rows() + r) * runs_per_row;
        // Measures run j if nobody has taken it; whether it is measured.
        const auto measure = [&](std::size_t j) {
            std::atomic<std::uint8_t>& state = run_states[base + j];
            std::uint8_t expected = 0;
            if (state.compare_exchange_strong(expected, 1, std::memory_order_acquire)) {
                try {
                    run_terms[base + j] = averaged_run(strip, c, r, j);
                } catch (...) {
                    state.store(0, std::memory_order_release);
                    throw;
                }
                state.store(2, std::memory_order_release);
                return true;
            }
            return expected == 2;
        };
        for (std::size_t j = 0; j < runs_per_row; ++j) {
            measure(j);
        }
        // The runs others are measuring.
        for (std::size_t j = 0; j < runs_per_row; ++j) {
            while (!measure(j)) {
                std::this_thread::yield();
            }
        }
        detail::AveragedRow row;
        for (std::size_t j = 0; j < runs_per_row; ++j) {
            row.add(run_terms[base + j]);
        }
        work.rejector.set_averaged_factor(row.factor());
    };

    clock.mark(&detail::FrameStackTimes::preparation);
    // Blocks block_begin to block_end of rows row_begin to row_end of the strip, columns
    // column_begin to column_end of the region, on the CPU: one block per row of one channel,
    // channel after channel.
    const auto combine_blocks = [&](const detail::FrameStrip& strip, std::size_t row_begin,
                                    std::size_t row_end, std::size_t block_begin,
                                    std::size_t block_end, std::size_t column_begin,
                                    std::size_t column_end) {
        const std::size_t first_row = strip.first_row() + row_begin;
        const std::size_t rows = row_end - row_begin;
        PixelWork work(settings, n, esd_critical);
        std::vector<float> tile(n * tile_width);
        std::vector<const float*> frame_rows(n);
        std::vector<std::uint64_t> local(n * detail::frame_counters, 0);
        std::uint64_t skipped = 0;
        std::uint64_t fallbacks = 0;
        // With local normalisation: each frame's row of spline coefficients and scale, and its
        // offsets B and scales k(x, y) over the tile.
        std::vector<double> coefficient_rows(n * local_row_length);
        std::vector<double> offsets(surfaces.empty() ? 0 : n * tile_width);
        std::vector<double> scales(surfaces.empty() ? 0 : n * tile_width);
        for (std::size_t block = block_begin; block < block_end; ++block) {
            const std::size_t c = block / rows;
            const std::size_t r = block % rows;
            const std::size_t y = first_row + r - region.y;
            set_row_factor(work, strip, c, row_begin + r);
            if (!surfaces.empty()) {
                local_coefficient_rows(c, first_row + r, coefficient_rows);
            }
            const auto output = result.plane(c).subspan(y * region.width, region.width);
            float* low_map = integration.low_rejection_map
                                 ? integration.low_rejection_map->plane(c).data() + y * region.width
                                 : nullptr;
            float* high_map =
                integration.high_rejection_map
                    ? integration.high_rejection_map->plane(c).data() + y * region.width
                    : nullptr;
            float* spread_row =
                spread_map != nullptr ? spread_map->plane(c).data() + y * region.width : nullptr;
            std::uint16_t* kept_row =
                kept_map != nullptr ? kept_map + (c * region.height + y) * region.width : nullptr;
            float* offset_row =
                offset_map != nullptr ? offset_map->plane(c).data() + y * region.width : nullptr;
            for (std::size_t k = 0; k < n; ++k) {
                frame_rows[k] = strip.row(k, c, row_begin + r) + region.x;
            }
            for (std::size_t x0 = column_begin; x0 < column_end; x0 += tile_width) {
                const std::size_t columns = std::min(tile_width, column_end - x0);
                for (std::size_t k = 0; k < n; ++k) {
                    const float* source = frame_rows[k] + x0;
                    std::copy(source, source + columns,
                              tile.begin() + static_cast<std::ptrdiff_t>(k * tile_width));
                }
                if (!surfaces.empty()) {
                    for (std::size_t k = 0; k < n; ++k) {
                        const std::span<const double> coefficients =
                            std::span<const double>(coefficient_rows)
                                .subspan(k * local_row_length, spline_length);
                        for (std::size_t dx = 0; dx < columns; ++dx) {
                            offsets[k * tile_width + dx] = detail::BSplineSurface::evaluate(
                                coefficients, column_taps[x0 + dx]);
                            scales[k * tile_width + dx] = local_scale(coefficient_rows, k, x0 + dx);
                        }
                    }
                }
                for (std::size_t dx = 0; dx < columns; ++dx) {
                    combine_pixel(
                        work, c, y * region.width + x0 + dx,
                        [&](std::size_t k) { return tile[k * tile_width + dx]; },
                        [&](std::size_t k) {
                            return LocalAt{offsets[k * tile_width + dx],
                                           scales[k * tile_width + dx]};
                        },
                        local.data(), skipped, fallbacks, output[x0 + dx],
                        low_map != nullptr ? low_map + x0 + dx : nullptr,
                        high_map != nullptr ? high_map + x0 + dx : nullptr,
                        spread_row != nullptr ? spread_row + x0 + dx : nullptr,
                        kept_row != nullptr ? kept_row + x0 + dx : nullptr,
                        offset_row != nullptr ? offset_row + x0 + dx : nullptr);
                }
            }
            const std::lock_guard lock(counts_mutex);
            for (std::size_t k = 0; k < n; ++k) {
                for (std::size_t q = 0; q < detail::frame_counters; ++q) {
                    const std::size_t at = k * detail::frame_counters + q;
                    counts[(k * channels + c) * detail::frame_counters + q] += local[at];
                    local[at] = 0;
                }
            }
            non_finite += skipped;
            all_rejected[c] += fallbacks;
            skipped = 0;
            fallbacks = 0;
        }
    };
    // Rows row_begin to row_end of the strip, on the CPU.
    const auto combine_on_cpu = [&](const detail::FrameStrip& strip, std::size_t row_begin,
                                    std::size_t row_end, const ExecutionContext& part) {
        detail::parallel_for((row_end - row_begin) * channels, 1, part,
                             [&](std::size_t block_begin, std::size_t block_end) {
                                 combine_blocks(strip, row_begin, row_end, block_begin, block_end,
                                                0, region.width);
                             });
    };

    // Pixels the device leaves to the CPU, (row of the strip, column of the region) each,
    // combined as above into the counts of the strip.
    const auto combine_pixels_on_cpu =
        [&](const detail::FrameStrip& strip, std::size_t c,
            std::span<const std::pair<std::size_t, std::size_t>> pixels,
            detail::StripCounts& strip_counts, const ExecutionContext& part) {
            constexpr std::size_t pixels_per_block = 64;
            std::mutex strip_mutex;
            detail::parallel_for(
                pixels.size(), pixels_per_block, part, [&](std::size_t begin, std::size_t end) {
                    PixelWork work(settings, n, esd_critical);
                    std::vector<std::uint64_t> local(n * detail::frame_counters, 0);
                    std::uint64_t skipped = 0;
                    std::uint64_t fallbacks = 0;
                    std::vector<double> coefficient_rows(n * local_row_length);
                    for (std::size_t i = begin; i < end; ++i) {
                        const auto [r, x] = pixels[i];
                        const std::size_t at =
                            (strip.first_row() + r - region.y) * region.width + x;
                        set_row_factor(work, strip, c, r);
                        if (!surfaces.empty()) {
                            local_coefficient_rows(c, strip.first_row() + r, coefficient_rows);
                        }
                        float* low_map = integration.low_rejection_map
                                             ? integration.low_rejection_map->plane(c).data() + at
                                             : nullptr;
                        float* high_map = integration.high_rejection_map
                                              ? integration.high_rejection_map->plane(c).data() + at
                                              : nullptr;
                        combine_pixel(
                            work, c, at,
                            [&](std::size_t k) { return strip.row(k, c, r)[region.x + x]; },
                            [&](std::size_t k) {
                                return LocalAt{
                                    detail::BSplineSurface::evaluate(
                                        std::span<const double>(coefficient_rows)
                                            .subspan(k * local_row_length, spline_length),
                                        column_taps[x]),
                                    local_scale(coefficient_rows, k, x)};
                            },
                            local.data(), skipped, fallbacks, result.plane(c)[at], low_map,
                            high_map,
                            spread_map != nullptr ? spread_map->plane(c).data() + at : nullptr,
                            kept_map != nullptr ? kept_map + c * region.width * region.height + at
                                                : nullptr,
                            offset_map != nullptr ? offset_map->plane(c).data() + at : nullptr);
                    }
                    const std::lock_guard lock(strip_mutex);
                    for (std::size_t k = 0; k < n; ++k) {
                        for (std::size_t q = 0; q < detail::frame_counters; ++q) {
                            strip_counts.frames[(k * channels + c) * detail::frame_counters + q] +=
                                local[k * detail::frame_counters + q];
                        }
                    }
                    strip_counts.non_finite += skipped;
                    strip_counts.all_rejected[c] += fallbacks;
                });
        };

    // With the device: the device and the CPU's threads share the rows of the strip
    // (DeviceIntegration::share); the device's counts count once all its rows are done. If it
    // fails, the CPU combines its rows of this strip it had not finished and every strip after it.
    // The pixels the device left to the CPU in the first pass of a large-scale rejection, which the
    // report does not count.
    std::uint64_t marking_cpu_pixels = 0;
    const auto combine = [&](const detail::FrameStrip& strip, const ExecutionContext& part) {
        prepare_row_factors(strip);
        if (!device) {
            combine_on_cpu(strip, 0, strip.rows(), part);
            return;
        }
        const auto rows_of = [&strip, &region](Image& image) {
            return [&strip, &region, &image](std::size_t c, std::size_t r) {
                return image.plane(c).data() + (strip.first_row() + r - region.y) * region.width;
            };
        };
        detail::DeviceStripOutput output;
        output.result = rows_of(result);
        if (integration.low_rejection_map) {
            output.low_map = rows_of(*integration.low_rejection_map);
            output.high_map = rows_of(*integration.high_rejection_map);
        }
        if (spread_map != nullptr) {
            output.spread = rows_of(*spread_map);
            output.offset = rows_of(*offset_map);
            output.kept = [&strip, &region, kept_map](std::size_t c, std::size_t r) {
                return kept_map +
                       (c * region.height + strip.first_row() + r - region.y) * region.width;
            };
        }
        output.coefficients = [&](std::size_t c, std::size_t r, std::span<double> into) {
            local_coefficient_rows(c, strip.first_row() + r, into);
        };
        if (large_scale) {
            const auto mask_row = [&](std::size_t k, bool high, std::size_t c, std::size_t r) {
                return (high ? high_masks : low_masks)[k * channels + c].data() +
                       (strip.first_row() + r - region.y) * mask_row_bytes;
            };
            if (large_scale_pass == 1) {
                output.rejected = mask_row;
            } else {
                output.area = mask_row;
            }
        }
        ExecutionContext on_threads;
        on_threads.cancel = part.cancel;
        on_threads.thread_limit = part.thread_limit;
        output.on_cpu = [&](std::size_t c,
                            std::span<const std::pair<std::size_t, std::size_t>> pixels,
                            detail::StripCounts& into) {
            combine_pixels_on_cpu(strip, c, pixels, into, on_threads);
        };
        const detail::SharedStrip shared = device->share(
            strip, output,
            [&](std::size_t r, std::size_t c, std::size_t column_begin, std::size_t column_end) {
                combine_blocks(strip, r, r + 1, c, c + 1, column_begin, column_end);
            },
            part);
        for (std::size_t i = 0; i < counts.size(); ++i) {
            counts[i] += shared.counts.frames[i];
        }
        non_finite += shared.counts.non_finite;
        for (std::size_t c = 0; c < channels; ++c) {
            all_rejected[c] += shared.counts.all_rejected[c];
        }
        report.device_rows += shared.device_rows;
        report.device_cpu_pixels = device->pixels_on_cpu() - marking_cpu_pixels;
        if (device->failed()) {
            std::string reason = shared.failure;
            if (reason.ends_with('.')) {
                reason.pop_back();
            }
            // In the first pass of a large-scale rejection nothing is combined yet.
            const std::size_t first_on_cpu =
                large_scale_pass == 1 ? region.y : strip.first_row() + shared.failed_row;
            report.device_note = "The GPU device " + context.gpu.device->info().name + " failed (" +
                                 reason + "); the CPU combined the rows from " +
                                 std::to_string(first_on_cpu + 1) + " on.";
            device.reset();
            reservation.release();
        }
    };
    double strips_begin = noise_end;
    if (large_scale) {
        // The first pass: the masks of the pixel rejection. The result, the maps and the counts
        // are the second's.
        const double middle = 0.5 * (noise_end + strips_end);
        large_scale_pass = 1;
        detail::read_strips(
            frames, detail::StripReading{used, region.y, region.height, report.rows_per_strip},
            context.part(noise_end, middle), background, [] {}, combine, clock);
        std::fill(counts.begin(), counts.end(), 0);
        std::fill(all_rejected.begin(), all_rejected.end(), 0);
        non_finite = 0;
        report.device_rows = 0;
        report.device_cpu_pixels = 0;
        marking_cpu_pixels = device ? device->pixels_on_cpu() : 0;
        const detail::PlaneSize size{.width = region.width, .height = region.height};
        // The masks share the threads of the run; the passes around them report the progress.
        const auto grow = [&](std::vector<std::vector<std::uint8_t>>& masks, std::size_t layers,
                              std::size_t growth) {
            FrameThreads threads = frame_threads(context, masks.size(), masks.size());
            threads.outer.progress = nullptr;
            detail::parallel_for(
                masks.size(), 1, threads.outer, [&](std::size_t begin, std::size_t end) {
                    for (std::size_t m = begin; m < end; ++m) {
                        std::vector<std::uint8_t> area(masks[m].size());
                        detail::large_scale_area_rows(
                            size, layers, growth,
                            [&](std::size_t y, std::span<std::uint8_t> rejected) {
                                const std::uint8_t* bits = masks[m].data() + y * mask_row_bytes;
                                for (std::size_t x = 0; x < rejected.size(); ++x) {
                                    rejected[x] = (bits[x / 8] >> (x % 8)) & 1U;
                                }
                            },
                            [&](std::size_t y, std::span<const std::uint64_t> grown) {
                                std::uint8_t* bits = area.data() + y * mask_row_bytes;
                                for (std::size_t i = 0; i < mask_row_bytes; ++i) {
                                    bits[i] = static_cast<std::uint8_t>(grown[i / 8] >>
                                                                        (8 * (i % 8)));
                                }
                            },
                            threads.inner);
                        masks[m].swap(area);
                    }
                });
        };
        grow(low_masks, options.large_scale_low_layers, options.large_scale_low_growth);
        grow(high_masks, options.large_scale_high_layers, options.large_scale_high_growth);
        large_scale_pass = 2;
        strips_begin = middle;
    }
    // The run of every row of every frame used with data, for the area all frames cover
    // (starbench/common_area.h), from the strips of the last pass.
    std::vector<FrameFootprint> footprints(n);
    for (FrameFootprint& footprint : footprints) {
        footprint.rows.resize(region.height);
    }
    const std::optional<double> data_above =
        options.range_low ? std::optional<double>(options.range_low_limit) : std::nullopt;
    const auto trace_and_combine = [&](const detail::FrameStrip& strip,
                                       const ExecutionContext& part) {
        std::vector<const float*> rows(channels);
        for (std::size_t k = 0; k < n; ++k) {
            for (std::size_t r = 0; r < strip.rows(); ++r) {
                for (std::size_t c = 0; c < channels; ++c) {
                    rows[c] = strip.row(k, c, r) + region.x;
                }
                footprints[k].rows[strip.first_row() + r - region.y] =
                    footprint_run(rows, region.width, data_above);
            }
        }
        combine(strip, part);
    };
    detail::read_strips(
        frames, detail::StripReading{used, region.y, region.height, report.rows_per_strip},
        context.part(strips_begin, strips_end), background,
        [&frames] { frames.remove_decoded_frames(); }, trace_and_combine, clock);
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

    report.rejected_low.assign(channels, 0);
    report.rejected_high.assign(channels, 0);
    report.range_low.assign(channels, 0);
    report.range_high.assign(channels, 0);
    for (std::size_t k = 0; k < n; ++k) {
        IntegratedFrame& frame = report.frames[used[k]];
        for (std::size_t c = 0; c < channels; ++c) {
            const std::uint64_t* q = &counts[(k * channels + c) * detail::frame_counters];
            frame.non_finite[c] = q[4];
            frame.rejected_low[c] = q[0];
            frame.rejected_high[c] = q[1];
            frame.range_low[c] = q[2];
            frame.range_high[c] = q[3];
            report.rejected_low[c] += q[0];
            report.rejected_high[c] += q[1];
            report.range_low[c] += q[2];
            report.range_high[c] += q[3];
        }
    }
    report.non_finite_samples = non_finite;
    report.all_rejected_pixels = all_rejected;

    // The area all frames cover, of the frames that count in the result: with the average, a
    // frame of weight 0 in every channel does not.
    {
        std::vector<FrameFootprint> counted;
        std::vector<std::size_t> which;
        for (std::size_t k = 0; k < n; ++k) {
            const IntegratedFrame& frame = report.frames[used[k]];
            if (options.combination != IntegrationCombination::average ||
                std::any_of(frame.weight.begin(), frame.weight.end(),
                            [](double w) { return w > 0.0; })) {
                counted.push_back(std::move(footprints[k]));
                which.push_back(used[k]);
            }
        }
        footprints.clear();
        report.common_area =
            find_common_area(counted, region.width, region.height, options.common_area_share);
        for (LimitingFrame& frame : report.common_area.limiting) {
            frame.frame = which[frame.frame];
        }
        if (!report.common_area.found()) {
            report.warnings.push_back(common_area_text(report.common_area, {}));
        }
    }

    // The result measured as the frames are: location and scale on evenly spaced rows, noise on
    // the band in the middle.
    if (options.evaluate_noise) {
        const ExecutionContext part = context.part(strips_end, 1.0);
        const std::vector<std::size_t> rows = statistics_rows(region.width, region.height);
        const auto [first_row, band_rows] = noise_band(region.width, region.height);
        const IntegratedFrame& ref = report.frames[reference];
        std::vector<float> samples(rows.size() * region.width);
        std::vector<double> values;
        std::vector<double> deviations;
        for (std::size_t c = 0; c < channels; ++c) {
            const auto plane = result.plane(c);
            for (std::size_t k = 0; k < rows.size(); ++k) {
                const auto row = plane.subspan(rows[k] * region.width, region.width);
                std::copy(row.begin(), row.end(),
                          samples.begin() + static_cast<std::ptrdiff_t>(k * region.width));
            }
            const auto channel = static_cast<double>(c);
            const ExecutionContext channel_part =
                part.part(channel / static_cast<double>(channels),
                          (channel + 1.0) / static_cast<double>(channels));
            const double location = sample_location(samples, SampleRange{}, options.scale_estimator,
                                                    values, channel_part.part(0.0, 0.2));
            const double scale = frame_spread(samples, rows, region.width, region.height,
                                              SampleRange{}, options.scale_estimator, false, values,
                                              deviations, channel_part.part(0.0, 0.2))
                                     .scale;
            const double noise =
                plane_noise(plane.subspan(first_row * region.width, band_rows * region.width),
                            region.width, band_rows, SampleRange{}, channel_part.part(0.2, 1.0));
            report.location.push_back(location);
            report.scale.push_back(scale);
            report.measured_noise.push_back(noise);
            // The output normalisation's scale of a frame over the region: its mean and its root
            // mean square. Where local normalisation with a sloped k(x, y) applies to the output,
            // the mean is k at the middle of the region and the mean square that squared plus
            // slope_x^2 (w^2 - 1) / 12 + slope_y^2 (h^2 - 1) / 12 for the region of w x h pixels
            // (the variances of the pixels' positions along its sides): exact for a plane.
            // Elsewhere both are the frame's output scale.
            struct RegionScale {
                double mean = 0.0;
                double rms = 0.0;
            };
            const auto region_scale = [&](std::size_t frame) {
                const IntegratedFrame& f = report.frames[frame];
                const double k = f.output_scale[c];
                if (!local_output || local_maps.invalid[frame] != 0) {
                    return RegionScale{k, k};
                }
                const LocalNormalisationData& data = *local_maps.data[frame];
                const double sx = data.slope_x(c);
                const double sy = data.slope_y(c);
                if (sx == 0.0 && sy == 0.0) {
                    return RegionScale{k, k};
                }
                const auto w = static_cast<double>(region.width);
                const auto h = static_cast<double>(region.height);
                const double middle_x =
                    static_cast<double>(region.x) + 0.5 * w - 0.5 * static_cast<double>(width);
                const double middle_y =
                    static_cast<double>(region.y) + 0.5 * h - 0.5 * static_cast<double>(height);
                const double mean = (k + sy * middle_y) + sx * middle_x;
                return RegionScale{mean, std::sqrt(mean * mean + sx * sx * (w * w - 1.0) / 12.0 +
                                                   sy * sy * (h * h - 1.0) / 12.0)};
            };
            // The propagated noise: the frames' noise through the normalisation, the weights and
            // the combination, each frame counting with the share of its samples combined.
            double propagated = noise;
            if (propagate_noise) {
                const bool median = options.combination == IntegrationCombination::median;
                const auto pixels = static_cast<double>(region.width * region.height);
                double variance = 0.0;
                double weights = 0.0;
                for (const std::size_t frame : used) {
                    const IntegratedFrame& f = report.frames[frame];
                    const auto left_out =
                        static_cast<double>(f.rejected_low[c] + f.rejected_high[c] +
                                            f.range_low[c] + f.range_high[c] + f.non_finite[c]);
                    const double share = std::clamp(1.0 - left_out / pixels, 0.0, 1.0);
                    const double weight = median ? 1.0 : f.weight[c];
                    const double term = weight * region_scale(frame).rms * f.noise[c];
                    variance += term * term * share;
                    weights += weight * share;
                }
                propagated = std::sqrt(variance) / weights;
                if (median) {
                    propagated *= detail::average_deviation_to_standard_deviation;
                }
                if (!std::isfinite(propagated) || !(propagated > 0.0)) {
                    propagated = noise;
                }
            }
            report.noise.push_back(propagated);
            // The scale of the result's signal: the mean of the frames' scales after the output
            // normalisation, weighted for the average; the other combinations use no weights and
            // count every frame alike. Measured on the result, the scale would shrink with its
            // noise and hide the reduction where the noise dominates it.
            double scales = 0.0;
            double total = 0.0;
            for (const std::size_t frame : used) {
                const IntegratedFrame& f = report.frames[frame];
                const double weight =
                    options.combination == IntegrationCombination::average ? f.weight[c] : 1.0;
                scales += weight * f.scale[c] * region_scale(frame).mean;
                total += weight;
            }
            const double k = ref.scale[c] / (scales / total);
            const double reduction = ref.noise[c] / (k * propagated);
            report.noise_reduction.push_back(std::isfinite(reduction) && reduction > 0.0
                                                 ? reduction
                                                 : std::numeric_limits<double>::quiet_NaN());
        }
    }

    // The reference frame's metadata, with the number of frames and how they were combined. The
    // astrometric solution follows result_metadata.h. Raw frames name the pattern of the result's
    // pixels; one that is no Bayer pattern stays as the header has it.
    const ImageFileInfo& described = frames.reader(reference).info();
    ImageMetadata metadata = described.metadata;
    if (read_cfa_pattern(metadata, channels, height, &described).pattern) {
        name_cfa_pattern_as_loaded(metadata, channels, height, described, region.x, region.y);
    }
    std::vector<MetadataSource> headers;
    std::size_t reference_position = 0;
    for (std::size_t k = 0; k < n; ++k) {
        const ImageFileInfo& info = frames.reader(used[k]).info();
        if (used[k] == reference) {
            reference_position = k;
        }
        headers.push_back({&info.metadata, detail::path_text(paths[used[k]].filename()), info.width,
                           info.height});
    }
    const CarriedSolution carried = carried_solution(headers, width, height);
    if (carried.source != reference_position) {
        remove_world_coordinates(metadata);
        if (carried.source) {
            for (const HeaderKeyword& keyword : headers[*carried.source].metadata->keywords) {
                if (is_world_coordinate_keyword(keyword.name)) {
                    metadata.keywords.push_back(keyword);
                }
            }
        }
    }
    if (options.region &&
        (region.x != 0 || region.y != 0 || region.width != width || region.height != height)) {
        // The solution of the whole frame does not hold for the rectangle as it is.
        remove_world_coordinates(metadata);
    }
    report.warnings.insert(report.warnings.end(), carried.notes.begin(), carried.notes.end());
    if (auto note = detail::remove_frame_flux_scale(metadata)) {
        report.warnings.push_back(std::move(*note));
    }
    std::erase_if(metadata.keywords, [](const HeaderKeyword& keyword) {
        return is_weight_keyword(keyword.name) || keyword.name == "NCOMBINE" ||
               is_noise_keyword(keyword.name) ||
               (keyword.name.size() == 8 && keyword.name[0] == 'M' &&
                is_noise_keyword(keyword.name.substr(1)));
    });
    metadata.keywords.push_back(
        {"NCOMBINE", static_cast<std::int64_t>(n), "number of frames combined"});
    std::vector<const ImageMetadata*> observations;
    for (const MetadataSource& header : headers) {
        observations.push_back(header.metadata);
    }
    write_observation_keywords(metadata, observations);
    write_common_area(metadata, report.common_area);
    ImageMetadata map_metadata = metadata;
    for (std::size_t c = 0; c < report.noise.size(); ++c) {
        metadata.keywords.push_back(
            {noise_keyword_name(c), report.noise[c],
             "noise sigma of channel " + std::to_string(c) + ", from the frames' noise"});
    }
    for (std::size_t c = 0; c < report.measured_noise.size(); ++c) {
        metadata.keywords.push_back(
            {"M" + noise_keyword_name(c), report.measured_noise[c],
             "noise sigma of channel " + std::to_string(c) + " measured on the resampled result"});
    }
    for (std::string& entry : history(report)) {
        map_metadata.keywords.push_back({"HISTORY", std::monostate{}, entry});
        metadata.keywords.push_back({"HISTORY", std::monostate{}, std::move(entry)});
    }
    if (integration.low_rejection_map) {
        ImageMetadata low = map_metadata;
        low.keywords.push_back({"HISTORY", std::monostate{},
                                "low rejection map: fraction of the frames rejected low"});
        integration.low_rejection_map->metadata() = std::move(low);
        map_metadata.keywords.push_back({"HISTORY", std::monostate{},
                                         "high rejection map: fraction of the frames rejected "
                                         "high"});
        integration.high_rejection_map->metadata() = std::move(map_metadata);
    }
    result.metadata() = std::move(metadata);
    integration.image = std::move(result);
    if (options.crop_to_common_area && report.common_area.found()) {
        std::vector<Image*> images{&integration.image};
        if (integration.low_rejection_map) {
            images.push_back(&*integration.low_rejection_map);
            images.push_back(&*integration.high_rejection_map);
        }
        if (spread_map != nullptr) {
            images.push_back(spread_map);
            images.push_back(offset_map);
        }
        crop_to_area(images, report.common_area.rectangle, context);
        if (kept_spread != nullptr) {
            // The counts as the crop cuts the images.
            const PixelRectangle& area = report.common_area.rectangle;
            std::vector<std::uint16_t> cropped(area.width * area.height * channels);
            for (std::size_t c = 0; c < channels; ++c) {
                for (std::size_t y = 0; y < area.height; ++y) {
                    const auto from = kept_spread->kept.begin() +
                                      static_cast<std::ptrdiff_t>(
                                          (c * region.height + area.y + y) * region.width + area.x);
                    std::copy(from, from + static_cast<std::ptrdiff_t>(area.width),
                              cropped.begin() +
                                  static_cast<std::ptrdiff_t>((c * area.height + y) * area.width));
                }
            }
            kept_spread->kept = std::move(cropped);
        }
        report.cropped_to_common_area = true;
    }
    context.report_progress(1.0);
    clock.mark(&detail::FrameStackTimes::evaluation);
    return integration;
}

} // namespace

Integration integrate_frames(std::span<const std::filesystem::path> paths,
                             const IntegrationOptions& options, const ExecutionContext& context) {
    return integrate(paths, options, context, nullptr, true);
}

Integration detail::integrate_frames_with_spread(std::span<const std::filesystem::path> paths,
                                                 const IntegrationOptions& options,
                                                 KeptSpread& kept_spread, bool measure_frames,
                                                 const ExecutionContext& context) {
    return integrate(paths, options, context, &kept_spread, measure_frames);
}

} // namespace starbench
