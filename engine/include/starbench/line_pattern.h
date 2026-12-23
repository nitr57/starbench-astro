// SPDX-License-Identifier: GPL-3.0-or-later

// Line pattern removal: the offsets that differ from row to row or from column to column of a
// sensor (banding of CMOS sensors, which changes from frame to frame) and lines whose offset
// changes part way along them, measured on the sky background alone and subtracted. The process
// line_pattern_removal does it to an open image; CosmeticCorrectionOptions::line_pattern to frame
// files before registration (starbench/cosmetic_correction.h).
// docs/processes/line_pattern_removal.md gives the model, the method and its limits.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// Which lines carry the pattern.
enum class PatternLines { rows, columns, both };

/// "rows", "columns" or "both".
[[nodiscard]] std::string_view pattern_lines_identifier(PatternLines lines) noexcept;
[[nodiscard]] std::optional<PatternLines> pattern_lines_from_identifier(std::string_view text);

/// How remove_line_pattern measures the pattern.
struct LinePatternOptions {
    PatternLines lines = PatternLines::both;
    /// Pieces each line is measured in, 1 to 16: 1 gives each line one offset; more follow an
    /// offset that changes slowly along the line, joined by straight lines between the middles
    /// of the pieces, at the cost of a noisier measurement of each piece.
    std::size_t pieces = 1;
    /// Whether lines whose offset changes part way along them (a column that sits higher from
    /// one row on) are found and corrected piece by piece.
    bool partial = true;
    /// How certain such a change must be: its size over the uncertainty of the difference of
    /// the two parts' means, 4 to 50.
    double partial_limit = 8.0;
    /// Objects (stars, nebulae, galaxies, also dark ones) are left out of the measurement where
    /// the smoothed background-free image lies above the background by more than this many of
    /// its noise widths or below it by more than twice as many, 1.5 to 10. Lower protects more and
    /// measures each line on fewer samples.
    double protection = 3.0;
    /// The size, in pixels of the image, of the cells of the background surface, 16 to 1024;
    /// each line is also measured against the lines within a quarter of it on each side (at
    /// least 4). Pattern narrower than about half of it is removed, broader structure is
    /// background and stays.
    double background_scale = 64.0;
    /// For a single-channel frame whose header names a Bayer pattern of 2 x 2 cells: each place
    /// of the cell is measured and corrected as an image of its own, with its own background
    /// level and its own pattern (a flat-field division scales the offsets of each colour
    /// differently).
    bool per_cfa_place = true;

    friend bool operator==(const LinePatternOptions&, const LinePatternOptions&) = default;
};

/// Throws ParameterError for an option outside its range.
void check_line_pattern(const LinePatternOptions& options);

/// What was found in one plane: a channel, or one place of the Bayer cell of a mosaic frame.
struct LinePatternPlane {
    std::size_t channel = 0;
    /// The place of the cell (0 to 3, CfaPattern::place) for a plane of a mosaic frame.
    std::optional<std::size_t> place;
    /// The noise of one sample about the background (1.4826 times the median absolute deviation
    /// of the samples that are not objects), before and after the correction, in units of the
    /// samples.
    double noise_before = 0.0;
    double noise_after = 0.0;
    /// The root mean square of the offsets subtracted from the rows and from the columns, in
    /// units of the samples; 0 where no pattern was found.
    double row_rms = 0.0;
    double column_rms = 0.0;
    /// Whether the rows (columns) carry a pattern above the uncertainty of the measurement; the
    /// offsets of lines without one are not subtracted.
    bool rows_found = false;
    bool columns_found = false;
    /// Lines whose offset changes part way along them, corrected piece by piece.
    std::size_t partial_lines = 0;
    /// Lines (or pieces) with too few samples outside the objects to be measured; left as they
    /// are.
    std::size_t unmeasured_lines = 0;
    /// The share of the plane's samples left out as objects.
    double object_share = 0.0;
};

struct LinePatternReport {
    std::vector<LinePatternPlane> planes;
    /// Remarks, such as a header that names a colour filter array other than a Bayer pattern.
    std::vector<std::string> warnings;

    /// Whether anything was subtracted.
    [[nodiscard]] bool changed() const noexcept;
    /// The largest root mean square of the row (column) offsets of a plane over its noise.
    [[nodiscard]] double row_ratio() const noexcept;
    [[nodiscard]] double column_ratio() const noexcept;
    /// Partial lines of all planes.
    [[nodiscard]] std::size_t partial_lines() const noexcept;
};

/// Measures the line pattern of each channel of the image (each place of the Bayer cell of a
/// mosaic frame, see per_cfa_place) and subtracts it; samples that are not finite stay as they
/// are and are not measured. pattern, if not null, becomes an image of the image's size and
/// channels that holds what was subtracted: the image's samples are the blend Subtract of the
/// samples before with it (document/blending.h), bit for bit. The metadata is left alone.
/// Throws ParameterError as check_line_pattern and ProcessCancelled; the image is unchanged
/// then. The result does not depend on the number of threads.
LinePatternReport remove_line_pattern(Image& image, const LinePatternOptions& options,
                                      Image* pattern = nullptr,
                                      const ExecutionContext& context = {});

/// The report in one line, such as "rows 0.82 noise widths, columns not found, 1 partial line"
/// (for each plane the largest of them), for HISTORY entries and reports.
[[nodiscard]] std::string line_pattern_summary(const LinePatternReport& report);

} // namespace starbench
