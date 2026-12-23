// SPDX-License-Identifier: GPL-3.0-or-later

// A superbias: a model of the fixed pattern of a master bias (its columns, its rows and its
// large-scale structure) without the random noise that a master of few frames carries into every
// frame it calibrates. docs/architecture.md (section "Superbias") gives the method, the defaults
// and the sources.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The multiscale transform that separates the large-scale structure of the master bias.
enum class SuperbiasTransform {
    /// The multiscale median transform: for layer j (from 0) the median of the square of
    /// 2^(j + 1) + 1 pixels around each pixel, taken over 3 x 3 samples for the first layer and
    /// over 5 x 5 samples spaced 2^(j - 1) apart for the others, the borders mirrored; robust to
    /// hot pixels and defective columns.
    median,
    /// The starlet transform (the à trous transform with the B3 spline), its residual after the
    /// layers.
    starlet,
};

[[nodiscard]] std::string_view
superbias_transform_identifier(SuperbiasTransform transform) noexcept;
[[nodiscard]] std::optional<SuperbiasTransform>
superbias_transform_from_identifier(std::string_view text);

/// The most layers a superbias's transform removes.
inline constexpr std::size_t max_superbias_layers = 10;

/// How make_superbias models the master bias. Per channel, with P the plane of the master:
///
/// 1. L, the large-scale structure: the residual of the transform after layers layers (scales
///    1, 2, 4, ... 2^(layers - 1) pixels removed), at the size of the plane;
/// 2. the column pattern c(x): the mean of each column of P - L, trimmed by trim at each end;
/// 3. the row pattern r(y): the same of each row of P - L - c;
/// 4. the superbias L + c(x) + r(y).
///
/// Without exclude_large_scale, L is left out of all three: the patterns are the trimmed means of
/// P itself and the model is the line pattern alone.
struct SuperbiasOptions {
    /// Model the pattern of the columns (on) and of the rows (off). At least one must be on.
    bool columns = true;
    bool rows = false;
    SuperbiasTransform transform = SuperbiasTransform::median;
    /// Separate the large-scale structure before the means are taken, and keep it in the model.
    bool exclude_large_scale = true;
    /// The layers the transform removes: 1 to 10. More layers keep only larger structures in L
    /// and leave less of the master's noise in it.
    std::size_t layers = 7;
    /// The share of the samples of each column or row left out at each end before its mean is
    /// taken: 0 to 0.4.
    double trim = 0.2;
};

/// Throws ParameterError for options outside their ranges or with neither orientation.
void check_superbias(const SuperbiasOptions& options);

/// What make_superbias found, per channel.
struct SuperbiasReport {
    /// The robust standard deviation (1.4826 times the MAD) of the master less the superbias, in
    /// units of the samples: the noise the model leaves out.
    std::vector<double> residual_noise;
    /// The robust standard deviations of the column and the row pattern (0 for an orientation
    /// that is not modelled).
    std::vector<double> column_spread;
    std::vector<double> row_spread;
    /// Remarks that do not stop the model: columns and rows in which neither the master nor the
    /// superbias has a value.
    std::vector<std::string> warnings;
};

struct Superbias {
    /// The model, of the master's size and channels, with its keywords (the noise keywords
    /// removed), BIASMODL = 'superbias', BIASSRC (the master's name, when given) and HISTORY
    /// entries that say how it was made.
    Image image;
    SuperbiasReport report;
};

/// Models a master bias (see SuperbiasOptions). bias_name names it in the keywords. Throws
/// ParameterError as check_superbias, ProcessError for an empty image, and ProcessCancelled. The
/// result is the same with any number of threads.
[[nodiscard]] Superbias make_superbias(const Image& master_bias,
                                       const SuperbiasOptions& options = {},
                                       std::string_view bias_name = {},
                                       const ExecutionContext& context = {});

/// Reads the master bias file, models it and writes the superbias to output as 32-bit floating
/// point, in the format of its extension (FITS or XISF). Throws ProcessError for an output that is
/// the input, of another extension, or that exists without overwrite (also one that appeared while
/// the model was made), and for a master that cannot be read; otherwise as make_superbias. The
/// file is written under a temporary name and renamed when complete.
SuperbiasReport write_superbias(const std::filesystem::path& master_bias,
                                const std::filesystem::path& output,
                                const SuperbiasOptions& options = {}, bool overwrite = false,
                                const ExecutionContext& context = {});

/// The suggested file of the superbias of a master bias: its name with "_superbias" before the
/// extension, in its folder, as FITS unless it is XISF.
[[nodiscard]] std::filesystem::path superbias_path(const std::filesystem::path& master_bias);

} // namespace starbench
