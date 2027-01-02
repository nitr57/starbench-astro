// SPDX-License-Identifier: GPL-3.0-or-later

// The superbias: the fixed pattern of a master bias, modelled as its large-scale structure plus
// the trimmed means of its columns (and rows), so that the random noise of the master stays out.
//
// The model. A bias frame is a fixed pattern (an offset per column, sometimes per row, and a
// structure that changes slowly over the sensor) plus read noise. A master of n frames has that
// noise divided by sqrt(n), and subtracts it from every frame it calibrates. The mean of a column
// over its h rows has the noise of the master divided by sqrt(h) again, which leaves the pattern
// of the column; what changes along the column is the large-scale structure, which a multiscale
// transform with the small scales removed keeps. Taking the large scale out before the means are
// taken keeps a gradient from moving the trimming. The trimmed mean leaves hot pixels and other
// outliers of a column out of its value.
//
// Sources for the method: J. Conejero (Pleiades Astrophoto), "New Tool: Superbias",
// PixInsight Forum, 5 July 2014,
// https://pixinsight.com/forum/index.php?threads/new-tool-superbias.7022/,
// and "Superbias: Some Clarification", PixInsight Forum, 10 July 2014,
// https://pixinsight.com/forum/index.php?threads/superbias-some-clarification.7042/.
// T. Henne, "Bildkalibrierung und Datenreduktion" (2019), slide 8, shows seven median layers
// with large structures excluded, applied along rows. For the settings see SuperbiasOptions
// in starbench/superbias.h. The multiresolution median transform is that of
// J.-L. Starck, F. Murtagh and A. Bijaoui, "Image
// Processing and Data Analysis: The Multiscale Approach", Cambridge University Press 1998, and
// J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd edition, Springer 2006;
// the starlet transform is the engine's (multiscale/starlet.h). Taking each median of the
// transform over 5 x 5 samples of its square, spaced as the starlet transform spaces its taps,
// rather than over every pixel of it, the combination of both orientations into one model
// (columns first, then the rows of what remains) and the report of the noise left out are
// Starbench's.

#include <starbench/superbias.h>

#include <starbench/image_io.h>

#include "frames/acquisition.h"
#include "multiscale/starlet.h"
#include "process/parallel.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <system_error>
#include <utility>
#include <variant>

namespace starbench {

static_assert(max_superbias_layers <= detail::max_starlet_layers);

namespace {

constexpr std::size_t lines_per_block = 16;

double nan() { return std::numeric_limits<double>::quiet_NaN(); }

/// The median of the finite values, NaN for none: the middle one, or the mean of the two middle
/// ones. values is reordered.
double median_of(std::vector<float>& values) {
    const auto end = std::remove_if(values.begin(), values.end(),
                                    [](float value) { return !std::isfinite(value); });
    const auto count = static_cast<std::size_t>(end - values.begin());
    if (count == 0) {
        return nan();
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(count / 2);
    std::nth_element(values.begin(), middle, end);
    const double upper = *middle;
    if (count % 2 == 1) {
        return upper;
    }
    const double lower = *std::max_element(values.begin(), middle);
    return 0.5 * (lower + upper);
}

/// The mean of the finite values, trimmed by share at each end: with n values and
/// t = floor(share x n), the mean of those ranked t to n - t - 1, summed in their order. NaN for
/// none. values is sorted.
double trimmed_mean(std::vector<double>& values, double share) {
    const auto end = std::remove_if(values.begin(), values.end(),
                                    [](double value) { return !std::isfinite(value); });
    const auto count = static_cast<std::size_t>(end - values.begin());
    if (count == 0) {
        return nan();
    }
    std::sort(values.begin(), end);
    const auto trimmed = static_cast<std::size_t>(std::floor(share * static_cast<double>(count)));
    const std::size_t first = std::min(trimmed, (count - 1) / 2);
    const std::size_t last = count - first;
    double sum = 0.0;
    for (std::size_t i = first; i < last; ++i) {
        sum += values[i];
    }
    return sum / static_cast<double>(last - first);
}

/// 1.4826 times the median absolute deviation of the finite values; 0 for none.
double robust_spread(std::vector<double> values) {
    std::erase_if(values, [](double value) { return !std::isfinite(value); });
    if (values.empty()) {
        return 0.0;
    }
    const auto median_at = [](std::vector<double>& data) {
        const auto middle = data.begin() + static_cast<std::ptrdiff_t>(data.size() / 2);
        std::nth_element(data.begin(), middle, data.end());
        const double upper = *middle;
        if (data.size() % 2 == 1) {
            return upper;
        }
        return 0.5 * (*std::max_element(data.begin(), middle) + upper);
    };
    const double median = median_at(values);
    for (double& value : values) {
        value = std::abs(value - median);
    }
    return 1.4826 * median_at(values);
}

/// One layer of the median transform: at every sample the median of the finite samples of a
/// square of side 2^(layer + 1) + 1 pixels around it, taken over 3 x 3 samples for the first layer
/// and over 5 x 5 samples spaced 2^(layer - 1) apart for the others, the borders mirrored.
std::vector<float> median_layer(const std::vector<float>& plane, std::size_t width,
                                std::size_t height, std::size_t layer,
                                const ExecutionContext& context) {
    const auto reach = static_cast<std::ptrdiff_t>(layer == 0 ? 1 : 2);
    const auto spacing =
        static_cast<std::ptrdiff_t>(layer == 0 ? 1 : std::size_t{1} << (layer - 1));
    const std::size_t side = 2 * static_cast<std::size_t>(reach) + 1;
    std::vector<std::size_t> columns(width * side);
    for (std::size_t x = 0; x < width; ++x) {
        for (std::size_t k = 0; k < side; ++k) {
            const std::ptrdiff_t offset = (static_cast<std::ptrdiff_t>(k) - reach) * spacing;
            columns[x * side + k] =
                detail::mirror_index(static_cast<std::ptrdiff_t>(x) + offset, width);
        }
    }
    std::vector<float> result(plane.size());
    detail::parallel_for(height, lines_per_block, context, [&](std::size_t begin, std::size_t end) {
        std::vector<float> window;
        window.reserve(side * side);
        std::vector<const float*> rows(side);
        for (std::size_t y = begin; y < end; ++y) {
            for (std::size_t k = 0; k < side; ++k) {
                const std::ptrdiff_t offset = (static_cast<std::ptrdiff_t>(k) - reach) * spacing;
                rows[k] =
                    plane.data() +
                    detail::mirror_index(static_cast<std::ptrdiff_t>(y) + offset, height) * width;
            }
            for (std::size_t x = 0; x < width; ++x) {
                window.clear();
                const std::size_t* at = columns.data() + x * side;
                for (std::size_t r = 0; r < side; ++r) {
                    for (std::size_t k = 0; k < side; ++k) {
                        window.push_back(rows[r][at[k]]);
                    }
                }
                result[y * width + x] = static_cast<float>(median_of(window));
            }
        }
    });
    return result;
}

/// The large-scale structure by the median transform: the plane after layers median layers.
std::vector<double> median_large_scale(std::span<const float> plane, std::size_t width,
                                       std::size_t height, std::size_t layers,
                                       const ExecutionContext& context) {
    std::vector<float> level(plane.begin(), plane.end());
    const auto shares = static_cast<double>(layers);
    for (std::size_t j = 0; j < layers; ++j) {
        level = median_layer(
            level, width, height, j,
            context.part(static_cast<double>(j) / shares, static_cast<double>(j + 1) / shares));
    }
    return {level.begin(), level.end()};
}

/// The large-scale structure by the starlet transform: its residual after the layers.
std::vector<double> starlet_large_scale(std::span<const float> plane, std::size_t width,
                                        std::size_t height, std::size_t layers,
                                        const ExecutionContext& context) {
    std::vector<std::uint8_t> usable;
    if (std::any_of(plane.begin(), plane.end(), [](float v) { return !std::isfinite(v); })) {
        usable.resize(plane.size());
        for (std::size_t i = 0; i < plane.size(); ++i) {
            usable[i] = std::isfinite(plane[i]) ? 1 : 0;
        }
    }
    std::vector<double> result(plane.size());
    detail::for_each_starlet_layer(
        plane, detail::PlaneSize{width, height}, layers, usable, context, 0.0,
        [&](std::size_t layer, std::span<const float>, std::span<const float> coarser,
            const ExecutionContext&) {
            if (layer + 1 == layers) {
                std::copy(coarser.begin(), coarser.end(), result.begin());
            }
        });
    return result;
}

/// The trimmed mean of every line (column or row) of plane - base, base empty for none.
std::vector<double> line_means(std::span<const float> plane, const std::vector<double>& base,
                               std::size_t width, std::size_t height, bool columns, double trim,
                               const ExecutionContext& context) {
    const std::size_t lines = columns ? width : height;
    const std::size_t along = columns ? height : width;
    std::vector<double> means(lines);
    detail::parallel_for(lines, lines_per_block, context, [&](std::size_t begin, std::size_t end) {
        std::vector<double> values(along);
        for (std::size_t line = begin; line < end; ++line) {
            for (std::size_t k = 0; k < along; ++k) {
                const std::size_t i = columns ? k * width + line : line * width + k;
                values[k] = static_cast<double>(plane[i]) - (base.empty() ? 0.0 : base[i]);
            }
            means[line] = trimmed_mean(values, trim);
        }
    });
    return means;
}

/// "2 columns", "1 row"; empty for 0.
std::string count_text(std::size_t count, const std::string& line) {
    return count == 0 ? std::string()
                      : std::to_string(count) + " " + line + (count == 1 ? "" : "s");
}

std::string percent_text(double share) { return detail::number_text(100.0 * share) + " %"; }

} // namespace

std::string_view superbias_transform_identifier(SuperbiasTransform transform) noexcept {
    return transform == SuperbiasTransform::starlet ? "starlet" : "median";
}

std::optional<SuperbiasTransform> superbias_transform_from_identifier(std::string_view text) {
    if (text == "median") {
        return SuperbiasTransform::median;
    }
    if (text == "starlet") {
        return SuperbiasTransform::starlet;
    }
    return std::nullopt;
}

void check_superbias(const SuperbiasOptions& options) {
    if (!options.columns && !options.rows) {
        throw ParameterError("columns", "a superbias models the columns, the rows or both");
    }
    if (options.layers < 1 || options.layers > max_superbias_layers) {
        throw ParameterError("layers", std::to_string(options.layers) +
                                           " is not a number of layers from 1 to " +
                                           std::to_string(max_superbias_layers));
    }
    if (!std::isfinite(options.trim) || options.trim < 0.0 || options.trim > 0.4) {
        throw ParameterError("trim",
                             detail::number_text(options.trim) + " is not a share from 0 to 0.4");
    }
}

Superbias make_superbias(const Image& master_bias, const SuperbiasOptions& options,
                         std::string_view bias_name, const ExecutionContext& context) {
    check_superbias(options);
    if (master_bias.empty()) {
        throw ProcessError("the master bias is empty");
    }
    const std::size_t width = master_bias.width();
    const std::size_t height = master_bias.height();
    const std::size_t channels = master_bias.channels();
    Superbias result;
    result.image = Image(width, height, channels);
    SuperbiasReport& report = result.report;
    for (std::size_t c = 0; c < channels; ++c) {
        const ExecutionContext part =
            context.part(static_cast<double>(c) / static_cast<double>(channels),
                         static_cast<double>(c + 1) / static_cast<double>(channels));
        const auto plane = master_bias.plane(c);
        std::vector<double> model;
        if (options.exclude_large_scale) {
            model =
                options.transform == SuperbiasTransform::median
                    ? median_large_scale(plane, width, height, options.layers, part.part(0.0, 0.7))
                    : starlet_large_scale(plane, width, height, options.layers,
                                          part.part(0.0, 0.7));
        }
        std::vector<double> column_pattern;
        std::vector<double> row_pattern;
        if (options.columns) {
            column_pattern =
                line_means(plane, model, width, height, true, options.trim, part.part(0.7, 0.85));
        }
        if (options.rows) {
            // The rows of what the columns leave.
            std::vector<double> base = model;
            if (options.columns) {
                base.resize(plane.size(), 0.0);
                for (std::size_t y = 0; y < height; ++y) {
                    for (std::size_t x = 0; x < width; ++x) {
                        base[y * width + x] += column_pattern[x];
                    }
                }
            }
            row_pattern =
                line_means(plane, base, width, height, false, options.trim, part.part(0.85, 0.95));
        }
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        auto target = result.image.plane(c);
        std::vector<double> left_out;
        left_out.reserve(plane.size());
        // The columns and rows in which the model has a value.
        std::vector<bool> column_known(width, false);
        std::vector<bool> row_known(height, false);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const std::size_t i = y * width + x;
                double value = model.empty() ? 0.0 : model[i];
                if (options.columns) {
                    value += column_pattern[x];
                }
                if (options.rows) {
                    value += row_pattern[y];
                }
                target[i] = static_cast<float>(value);
                if (std::isfinite(target[i])) {
                    column_known[x] = true;
                    row_known[y] = true;
                }
                left_out.push_back(static_cast<double>(plane[i]) - static_cast<double>(target[i]));
            }
        }
        report.residual_noise.push_back(robust_spread(std::move(left_out)));
        report.column_spread.push_back(options.columns ? robust_spread(column_pattern) : 0.0);
        report.row_spread.push_back(options.rows ? robust_spread(row_pattern) : 0.0);
        const auto unknown = [](const std::vector<bool>& known) {
            return static_cast<std::size_t>(std::count(known.begin(), known.end(), false));
        };
        const std::string columns = count_text(unknown(column_known), "column");
        const std::string rows = count_text(unknown(row_known), "row");
        if (!columns.empty() || !rows.empty()) {
            report.warnings.push_back(
                "the master bias has no value in " + columns +
                (columns.empty() || rows.empty() ? "" : " and ") + rows +
                (channels == 1 ? std::string() : " of channel " + std::to_string(c + 1)) +
                "; the superbias has none there either, and neither has a frame it is subtracted "
                "from");
        }
    }

    ImageMetadata metadata = master_bias.metadata();
    std::erase_if(metadata.keywords, [](const HeaderKeyword& keyword) {
        return (keyword.name.size() == 7 && keyword.name.starts_with("NOISE")) ||
               (keyword.name.size() == 8 && keyword.name.starts_with("MNOISE")) ||
               keyword.name == "BIASMODL" || keyword.name == "BIASSRC";
    });
    metadata.keywords.push_back(
        {"BIASMODL", std::string("superbias"), "bias modelled from a master bias, without noise"});
    if (!bias_name.empty()) {
        metadata.keywords.push_back(
            {"BIASSRC", std::string(bias_name), "master bias the superbias was modelled from"});
    }
    std::vector<std::string> history{"Starbench superbias:"};
    history.push_back(bias_name.empty() ? std::string("modelled from a master bias")
                                        : "modelled from master bias " + std::string(bias_name));
    std::string lines = options.columns && options.rows ? "means of the columns, then of the rows,"
                        : options.columns               ? "means of the columns,"
                                                        : "means of the rows,";
    history.push_back(lines + " trimmed by " + percent_text(options.trim) + " at each end");
    if (options.exclude_large_scale) {
        history.push_back("large scale: " +
                          std::string(options.transform == SuperbiasTransform::median
                                          ? "multiscale median transform"
                                          : "starlet transform") +
                          ", " + std::to_string(options.layers) +
                          " layers removed, taken out before the means and kept in the model");
    } else {
        history.emplace_back("large scale not separated: the line pattern alone");
    }
    std::string noise = "noise left out:";
    for (std::size_t c = 0; c < channels; ++c) {
        noise += (c == 0 ? " " : ", ") + detail::number_text(report.residual_noise[c]);
    }
    history.push_back(std::move(noise));
    for (std::string& entry : history) {
        metadata.keywords.push_back({"HISTORY", std::monostate{}, std::move(entry)});
    }
    result.image.metadata() = std::move(metadata);
    context.report_progress(1.0);
    return result;
}

std::filesystem::path superbias_path(const std::filesystem::path& master_bias) {
    const bool xisf = format_from_extension(master_bias) == FileFormat::xisf;
    std::filesystem::path name = master_bias.stem();
    name += "_superbias";
    name += xisf ? ".xisf" : ".fits";
    return master_bias.parent_path() / name;
}

SuperbiasReport write_superbias(const std::filesystem::path& master_bias,
                                const std::filesystem::path& output,
                                const SuperbiasOptions& options, bool overwrite,
                                const ExecutionContext& context) {
    check_superbias(options);
    const auto format = format_from_extension(output);
    if (!format || !format_keeps_header(*format)) {
        throw ProcessError("the superbias " + detail::path_text(output) +
                           " must end in .fits, .fit, .fts or .xisf");
    }
    std::error_code error;
    const bool same =
        std::filesystem::exists(output, error) && std::filesystem::exists(master_bias, error)
            ? std::filesystem::equivalent(output, master_bias, error)
            : std::filesystem::absolute(output, error).lexically_normal() ==
                  std::filesystem::absolute(master_bias, error).lexically_normal();
    if (same) {
        throw ProcessError("the superbias would be written over its master bias " +
                           detail::path_text(master_bias));
    }
    if (!overwrite && std::filesystem::exists(output, error)) {
        throw ProcessError("the superbias " + detail::path_text(output) +
                           " exists already; allow overwriting to replace it");
    }
    Image bias;
    try {
        bias = load_image_with_pattern(master_bias);
    } catch (const ImageIoError& failure) {
        throw ProcessError("cannot read the master bias " + detail::path_text(master_bias) + ": " +
                           failure.what());
    }
    Superbias made = make_superbias(bias, options, detail::path_text(master_bias.filename()),
                                    context.part(0.0, 0.95));
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    SaveOptions save;
    save.format = *format;
    // Nor one that appeared while the model was made.
    save.replace_existing = overwrite;
    try {
        save_image(made.image, output, save);
    } catch (const ImageIoError&) {
        if (!overwrite && std::filesystem::exists(output, error)) {
            throw ProcessError("the superbias " + detail::path_text(output) +
                               " exists already; allow overwriting to replace it");
        }
        throw;
    }
    context.report_progress(1.0);
    return made.report;
}

} // namespace starbench
