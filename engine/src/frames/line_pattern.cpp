// SPDX-License-Identifier: GPL-3.0-or-later

// Line pattern removal (starbench/line_pattern.h): offsets of whole rows and columns of a sensor
// and lines whose offset changes part way, measured on the sky background alone and subtracted.
//
// Model. A plane (a channel, or one place of the 2 x 2 Bayer cell of a mosaic frame) is
//     I(x, y) = S(x, y) + B(x, y) + r(y, x) + c(x, y) + noise,
// with S the objects, B the large-scale background (the sky gradient), r an offset per row and c
// one per column. r is constant along the row, or with Pieces p > 1 changes linearly between the
// middles of p pieces of it; the same for c. A partly defective line adds a step function along
// it: up to four pieces of constant offset. The pattern is additive: banding of CMOS sensors is
// an offset of the read-out (L. Shao et al., "The Impact of Bias Row Noise to Photometric
// Accuracy: Case Study Based on a Scientific CMOS Detector", Research in Astronomy and
// Astrophysics 24 (2024), 025021, doi:10.1088/1674-4527/ad1793: row offsets that dominate the
// read noise in the detector tested, corrected by subtracting a per-row level). A gain that differs
// from line to line is the business of the flat field.
//
// Method, for each plane on its own:
//
// 1. Background. The plane is divided into cells of about Background scale pixels (at least two
//    along its longer side, so that B follows a gradient); the level of each is the clipped median
//    of its samples (processes/background_cells.h, the mesh background of SExtractor as Gradient
//    Removal measures it). Cells with too few samples left take the mean of their neighbours, and
//    cells that stand above the cells within two of them by more than Protection times the scatter
//    of such differences (below by twice that) are left out the same way. B is the bilinear
//    interpolation of the levels between the cell centres, continued linearly beyond the outer
//    ones. The residual R = I - B is free of the gradient; from the second round on the cells are
//    measured outside the objects (step 3) and less the offsets, and a cell with more than half of
//    its samples on objects has no level, so that B passes under a galaxy rather than through it.
//
// 2. Lines. Each line (each piece of it) is measured as the mean of D = R less the current
//    offsets of the other direction less the reference of the line, over its samples outside
//    the objects, clipped twice at +-3 noise widths about the median and then about the mean (a
//    clipped mean: about as precise as the mean for Gaussian noise, and a star's core or a hot
//    pixel do not pull it). The reference at a place of the line is the mean of E = R less all
//    current offsets over the lines within Background scale / 4 (at least 4) on each side, at the
//    same place and outside the objects. It takes out what B left of the sky: a line that runs
//    beside a galaxy for most of its length is measured only on its other part, where an error
//    of B does not average out, but it shares that error with the lines beside it. A line with
//    fewer than a tenth of its samples (and 8) left is not measured and keeps offset 0. Rows are
//    measured first, then the columns against them; the offsets of each direction are made to
//    average 0, so the level of the image stays. Since the reference holds the current offsets
//    of the lines beside, the rounds carry over the part of the offsets broader than the
//    reference; the pattern broader than about twice the reference is left, as broad sky is.
//
// 3. Objects. The first round measures without a mask. After it, E is filtered with a median of
//    three across the columns and one across the rows (which takes a single defective line out,
//    so that it is never taken for an object), then with a box mean of 7 x 7. Where that stands
//    above its median by more than Protection times its own noise width (1.4826 times its median
//    absolute deviation), or below it by twice that, the samples and those within 3 pixels are
//    left out of the next round, B is measured again, and (in the second round only) the offsets
//    of the first round, measured with the objects, are set to 0 so that the reference does not
//    carry their errors on. Four rounds are made. This keeps a galaxy or a nebula that fills part
//    of a line out of its measurement: measured with them, a line through a bright object comes
//    out too high and its subtraction darkens the whole line beside the object, the artefact of a
//    plain median per line.
//
// 4. Significance. A direction keeps its offsets only if they stand above what noise gives: each
//    piece is also measured as its two halves, whose difference d carries the noise of the
//    measurement but not the offset (for a piece of n samples Var r = sigma^2 / n, Var d =
//    4 sigma^2 / n, also for noise that is correlated along the line). Where one half has no
//    samples left, the samples of the other are halved instead. The direction carries a
//    pattern when sum r^2 > (1 + 10 / sqrt(N)) sum (d - centre)^2 / 4 over its N measured pieces,
//    with centre the upper middle of the sorted differences. Without a pattern the ratio is
//    about 1 with a spread of 2 / sqrt(N). The test allows five times that spread.
//    Otherwise its offsets are not subtracted, so a frame without a pattern stays as it is.
//
// 5. Partly defective lines (Partial). For each line the difference Q of E to the median of its
//    neighbours at the same place (two on each side, same Bayer place) is taken along it; Q is
//    free of the sky, which is common to neighbouring lines, and of whole-line offsets, which step
//    2 took. A change of the offset part way is a change of the mean of Q: the split that
//    maximises T = |mean before - mean after| / (sigma_Q sqrt(1/n1 + 1/n2)) is taken when T
//    exceeds the Step limit, and each part is searched once more (binary segmentation, A. J. Scott
//    and M. Knott, "A cluster analysis method for grouping means in the analysis of variance",
//    Biometrics 30 (1974), 507-512, with the statistic of a single change in the mean of a normal
//    sequence of known variance, D. V. Hinkley, "Inference about the change-point in a sequence of
//    random variables", Biometrika 57 (1970), 1-17). Parts have at least 16 samples; samples of
//    |Q| above 5 sigma_Q are left out. Each part's mean of Q is subtracted from it.
//
// Noise. The offsets are means of n samples, so each adds noise sigma / sqrt(n) common to its
// line: for lines of 1000 samples 3 % of the noise, which counts against the pattern removed (its
// root mean square is in the report). Nothing is clipped or scaled: the result is linear and keeps
// what a unit of the samples stands for.
//
// Read for comparison, nothing taken: the banding reduction of Siril (Team free-astro,
// GPL-3.0-or-later, https://gitlab.com/free-astro/siril, src/filters/banding.c, read 2026-12-12),
// which takes the median of each row below a level of highlight protection over the whole image
// and adds the row's difference from the median of the image (so a gradient across the rows goes
// with the banding) and is not aware of a colour filter array; the Banding Blaster and the Linear
// Blaster of Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
// https://github.com/setiastro/setiastrosuitepro, src/setiastro/saspro/banding_blaster.py and
// blemish_blaster.py, read 2026-12-12), the first measuring rows against the image's median as
// Siril does, the second healing a drawn line from its neighbours; B. J. Rauscher, "NSClean: An
// Algorithm for Removing Correlated Noise from JWST NIRSpec Images", Publications of the
// Astronomical Society of the Pacific 136 (2024), 015001 (fits along each column on masked
// background only); the documentation of the step Clean Flicker Noise of the JWST calibration
// pipeline (https://jwst-pipeline.readthedocs.io/en/latest/jwst/clean_flicker_noise/main.html).
//
// Read as well, nothing taken: V. Peris, "Correcting Defective Lines in PixInsight", Pleiades
// Astrophoto, 2019-12-23, https://pixinsight.com/tutorials/LDD-LPS/.
// See also Siril, "Banding Reduction", for the distinction between row and column patterns:
// https://siril.readthedocs.io/en/latest/processing/banding.html.

#include <starbench/line_pattern.h>

#include <starbench/colour_filter_array.h>
#include <starbench/layer.h>

#include "document/blending.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/background_cells.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <utility>

namespace starbench {

namespace {

constexpr double mad_scale = 1.4826;
/// Rounds of measurement (step 3): the first without a mask.
constexpr int rounds = 4;
/// The reference of a line (step 2): the lines within Background scale / reference_share on
/// each side, at least min_reach.
constexpr double reference_share = 4.0;
constexpr std::size_t min_reach = 4;
/// The clipping of the samples of a line about its median and mean, in noise widths.
constexpr double line_clip = 3.0;
/// The reach of the box mean of the mask (7 x 7) and of the growth of the mask.
constexpr std::size_t box_reach = 3;
/// A line or piece needs this share of its samples, and at least min_line_samples.
constexpr std::size_t min_line_share = 10;
constexpr std::size_t min_line_samples = 8;
/// Shortest part of a partly defective line, in samples, and the clipping of Q.
constexpr std::size_t min_part = 16;
constexpr double part_clip = 5.0;
/// Levels of binary segmentation: a line falls into at most four parts.
constexpr int part_depth = 2;
/// The clipping of the cells of the background.
constexpr double cell_tolerance = 3.0;
/// Samples of the lattice that measures noise widths.
constexpr std::size_t lattice_samples = std::size_t{1} << 20U;
/// Lines handed to a thread at a time.
constexpr std::size_t lines_per_block = 16;
/// Columns gathered together.
constexpr std::size_t column_block = 32;
/// Smallest side of a plane that is measured.
constexpr std::size_t min_side = 4;

constexpr float not_a_number = std::numeric_limits<float>::quiet_NaN();

std::string fixed_text(double value, int decimals) {
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value,
                                            std::chars_format::fixed, decimals);
    return error == std::errc() ? std::string(buffer.data(), end) : std::string("?");
}

/// The median of values (reordered); NaN for none.
double median_of(std::vector<float>& values) {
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
    const double lower = *std::max_element(values.begin(), middle);
    return 0.5 * (lower + upper);
}

/// A centre and a noise width of samples: the median and 1.4826 times the median absolute
/// deviation, or 1.2533 times the mean absolute deviation where that is 0 (quantised samples).
struct Spread {
    double centre = 0.0;
    double width = 0.0;
};

Spread spread_of(std::vector<float>& values) {
    Spread spread;
    if (values.empty()) {
        return spread;
    }
    spread.centre = median_of(values);
    double mean_deviation = 0.0;
    for (float& value : values) {
        value = static_cast<float>(std::abs(static_cast<double>(value) - spread.centre));
        mean_deviation += value;
    }
    mean_deviation /= static_cast<double>(values.size());
    spread.width = mad_scale * median_of(values);
    if (!(spread.width > 0.0)) {
        spread.width = 1.2533 * mean_deviation;
    }
    return spread;
}

/// The finite samples of a lattice over a plane of size samples, from value(i), at most
/// lattice_samples of them, always the same ones.
template <typename Value> std::vector<float> lattice(std::size_t size, const Value& value) {
    const std::size_t step = std::max<std::size_t>(1, size / lattice_samples);
    std::vector<float> samples;
    samples.reserve(size / step + 1);
    for (std::size_t i = 0; i < size; i += step) {
        const float sample = value(i);
        if (std::isfinite(sample)) {
            samples.push_back(sample);
        }
    }
    return samples;
}

/// A part of a line with an offset of its own (step 5): positions begin to end (excluded).
struct Part {
    std::size_t begin = 0;
    std::size_t end = 0;
    double offset = 0.0;
};

/// The offsets of the lines of one direction.
struct LineSet {
    std::size_t lines = 0;
    std::size_t length = 0;
    std::size_t pieces = 1;
    std::vector<double> offset;     // lines * pieces
    std::vector<char> measured;     // lines * pieces
    std::vector<double> difference; // half difference d of each piece (step 4)
    std::vector<std::vector<Part>> parts;

    void reset(std::size_t line_count, std::size_t line_length, std::size_t piece_count) {
        lines = line_count;
        length = line_length;
        pieces = std::max<std::size_t>(1, std::min(piece_count, line_length));
        offset.assign(lines * pieces, 0.0);
        measured.assign(lines * pieces, 0);
        difference.assign(lines * pieces, 0.0);
        parts.assign(lines, {});
    }

    [[nodiscard]] std::size_t piece_begin(std::size_t piece) const {
        return piece * length / pieces;
    }

    [[nodiscard]] double piece_centre(std::size_t piece) const {
        return 0.5 * static_cast<double>(piece_begin(piece) + piece_begin(piece + 1) - 1);
    }

    /// The offset of the line at position t, without its parts.
    [[nodiscard]] double value(std::size_t line, std::size_t t) const {
        const double* values = &offset[line * pieces];
        const char* known = &measured[line * pieces];
        if (pieces == 1) {
            return known[0] != 0 ? values[0] : 0.0;
        }
        const auto position = static_cast<double>(t);
        std::size_t before = pieces;
        std::size_t after = pieces;
        for (std::size_t j = 0; j < pieces; ++j) {
            if (known[j] == 0) {
                continue;
            }
            if (piece_centre(j) <= position) {
                before = j;
            } else {
                after = j;
                break;
            }
        }
        if (before == pieces && after == pieces) {
            return 0.0;
        }
        if (before == pieces) {
            return values[after];
        }
        if (after == pieces) {
            return values[before];
        }
        const double c0 = piece_centre(before);
        const double c1 = piece_centre(after);
        const double w = (position - c0) / (c1 - c0);
        return values[before] + w * (values[after] - values[before]);
    }

    /// The offset of the parts of the line at position t.
    [[nodiscard]] double part(std::size_t line, std::size_t t) const {
        for (const Part& p : parts[line]) {
            if (t >= p.begin && t < p.end) {
                return p.offset;
            }
        }
        return 0.0;
    }

    [[nodiscard]] double total(std::size_t line, std::size_t t) const {
        return value(line, t) + (parts[line].empty() ? 0.0 : part(line, t));
    }

    void clear_offsets() {
        std::fill(offset.begin(), offset.end(), 0.0);
        std::fill(measured.begin(), measured.end(), 0);
    }
};

/// What is measured in one plane, and how.
struct PlaneSettings {
    bool rows = true;
    bool columns = true;
    std::size_t pieces = 1;
    bool partial = true;
    double partial_limit = 8.0;
    double protection = 3.0;
    double scale = 64.0; // in pixels of the plane
};

/// The reference of the lines of one direction (step 2): at each place along a line the mean of
/// E over the lines within reach on each side (a window of 2 reach + 1 lines, moved inwards at
/// the edges), without the line itself. The window slides from line to line within a block of
/// lines, so a block costs one pass over its lines and the window's.
class Reference {
  public:
    /// e: E of the plane, NaN outside the background; column: the lines are columns.
    Reference(const std::vector<float>& e, std::size_t width, std::size_t height, bool column,
              std::size_t reach)
        : e_(e), width_(width), column_(column), lines_(column ? width : height),
          length_(column ? height : width), reach_(std::min(reach, (lines_ - 1) / 2)),
          sum_(length_, 0.0), count_(length_, 0) {}

    /// Moves the window to the one of line.
    void move_to(std::size_t line) {
        if (reach_ == 0) {
            return;
        }
        const std::size_t first =
            line < reach_ ? 0 : std::min(line - reach_, lines_ - 1 - 2 * reach_);
        if (first_ == none || first >= first_ + 2 * reach_ + 1 || first < first_) {
            std::fill(sum_.begin(), sum_.end(), 0.0);
            std::fill(count_.begin(), count_.end(), 0);
            for (std::size_t l = first; l <= first + 2 * reach_; ++l) {
                add(l, 1);
            }
        } else {
            for (std::size_t l = first_; l < first; ++l) {
                add(l, -1);
                add(l + 2 * reach_ + 1, 1);
            }
        }
        first_ = first;
    }

    /// The reference at place t of the current line, whose own E there is own; NaN if no other
    /// line of the window has a sample there; 0 without a window.
    [[nodiscard]] double level(std::size_t t, float own) const {
        if (reach_ == 0) {
            return 0.0;
        }
        double sum = sum_[t];
        std::int64_t count = count_[t];
        if (std::isfinite(own)) {
            sum -= own;
            --count;
        }
        return count > 0 ? sum / static_cast<double>(count)
                         : std::numeric_limits<double>::quiet_NaN();
    }

  private:
    void add(std::size_t line, int sign) {
        for (std::size_t t = 0; t < length_; ++t) {
            const float value = column_ ? e_[t * width_ + line] : e_[line * width_ + t];
            if (std::isfinite(value)) {
                sum_[t] += sign > 0 ? static_cast<double>(value) : -static_cast<double>(value);
                count_[t] += sign;
            }
        }
    }

    static constexpr std::size_t none = static_cast<std::size_t>(-1);
    const std::vector<float>& e_;
    std::size_t width_;
    bool column_;
    std::size_t lines_;
    std::size_t length_;
    std::size_t reach_;
    std::vector<double> sum_;
    std::vector<std::int64_t> count_;
    std::size_t first_ = none;
};

/// One plane: its residual R (step 1), mask and offsets.
class PlaneWork {
  public:
    PlaneWork(std::vector<float> samples, std::size_t width, std::size_t height,
              const PlaneSettings& settings)
        : original_(std::move(samples)), width_(width), height_(height), settings_(settings) {
        rows_.reset(height_, width_, settings_.rows ? settings_.pieces : 1);
        columns_.reset(width_, height_, settings_.columns ? settings_.pieces : 1);
    }

    /// Steps 1 to 5; false if the plane cannot be measured (too small, too few samples).
    bool run(const ExecutionContext& context, LinePatternPlane& report) {
        if (width_ < min_side || height_ < min_side) {
            return false;
        }
        mask_.assign(original_.size(), 0);
        r_.assign(original_.size(), 0.0F);
        if (!subtract_background(context.part(0.0, 0.1), true)) {
            return false;
        }
        for (int round = 0; round < rounds; ++round) {
            const double begin = 0.1 + 0.7 * round / rounds;
            const double end = 0.1 + 0.7 * (round + 1) / rounds;
            if (round > 0) {
                build_mask(context.part(begin, begin + 0.2 * (end - begin)));
                if (!subtract_background(
                        context.part(begin + 0.2 * (end - begin), begin + 0.3 * (end - begin)),
                        false)) {
                    return false;
                }
                if (round == 1) {
                    // The offsets of the first round, measured with the objects, served for the
                    // mask; the reference would carry their broad errors on (step 2).
                    rows_.clear_offsets();
                    columns_.clear_offsets();
                }
            }
            sigma_ = residual_spread(true).width;
            if (!(sigma_ > 0.0)) {
                return false;
            }
            const ExecutionContext measuring = context.part(begin + 0.3 * (end - begin), end);
            if (settings_.rows) {
                measure_lines(false, measuring.part(0.0, 0.5));
            }
            if (settings_.columns) {
                measure_lines(true, measuring.part(0.5, 1.0));
            }
        }
        report.noise_before = residual_spread(false).width;
        report.rows_found = settings_.rows && significant(rows_);
        report.columns_found = settings_.columns && significant(columns_);
        if (!report.rows_found) {
            rows_.clear_offsets();
        }
        if (!report.columns_found) {
            columns_.clear_offsets();
        }
        report.row_rms = rms(rows_);
        report.column_rms = rms(columns_);
        report.unmeasured_lines = (settings_.rows ? unmeasured(rows_) : 0) +
                                  (settings_.columns ? unmeasured(columns_) : 0);
        if (settings_.partial) {
            if (settings_.columns) {
                find_parts(true, context.part(0.8, 0.9));
            }
            if (settings_.rows) {
                find_parts(false, context.part(0.9, 1.0));
            }
        }
        std::size_t partial = 0;
        for (const auto& parts : columns_.parts) {
            partial += parts.empty() ? 0U : 1U;
        }
        for (const auto& parts : rows_.parts) {
            partial += parts.empty() ? 0U : 1U;
        }
        report.partial_lines = partial;
        report.noise_after = residual_spread(true).width;
        std::size_t masked = 0;
        std::size_t finite = 0;
        for (std::size_t i = 0; i < r_.size(); ++i) {
            if (std::isfinite(r_[i])) {
                ++finite;
                masked += mask_[i] != 0 ? 1U : 0U;
            }
        }
        report.object_share =
            finite > 0 ? static_cast<double>(masked) / static_cast<double>(finite) : 0.0;
        return true;
    }

    /// Whether any offset is subtracted.
    [[nodiscard]] bool changed(const LinePatternPlane& report) const {
        return report.rows_found || report.columns_found || report.partial_lines > 0;
    }

    /// The pattern at x, y of the plane.
    [[nodiscard]] double pattern(std::size_t x, std::size_t y) const {
        return rows_.total(y, x) + columns_.total(x, y);
    }

  private:
    /// E at index i = (x, y): R less the offsets, without the parts unless asked.
    [[nodiscard]] double residual(std::size_t x, std::size_t y, bool with_pattern) const {
        const double value = r_[y * width_ + x];
        return with_pattern ? value - pattern(x, y) : value;
    }

    /// The spread of R (less the pattern), over the samples outside the mask.
    [[nodiscard]] Spread residual_spread(bool with_pattern) const {
        std::vector<float> samples = lattice(r_.size(), [&](std::size_t i) {
            if (mask_.size() == r_.size() && mask_[i] != 0) {
                return not_a_number;
            }
            return static_cast<float>(residual(i % width_, i / width_, with_pattern));
        });
        return spread_of(samples);
    }

    /// Cells on objects larger than a cell (a galaxy, a bright nebula) stand above the cells
    /// around them: their levels become NaN, so that the surface passes under the object rather
    /// than through it. A cell is compared with the median of the cells within two cells of it;
    /// those more than Object limit times the scatter of these differences above (twice that
    /// below) are left out, in up to cell_rounds rounds.
    void reject_object_cells(std::vector<double>& levels, std::size_t columns,
                             std::size_t rows) const {
        constexpr std::size_t reach = 2;
        constexpr int cell_rounds = 3;
        for (int round = 0; round < cell_rounds; ++round) {
            std::vector<double> differences(levels.size(),
                                            std::numeric_limits<double>::quiet_NaN());
            std::vector<float> around;
            for (std::size_t cell = 0; cell < levels.size(); ++cell) {
                if (!std::isfinite(levels[cell])) {
                    continue;
                }
                const std::size_t row = cell / columns;
                const std::size_t column = cell % columns;
                around.clear();
                for (std::size_t ny = row > reach ? row - reach : 0;
                     ny <= std::min(row + reach, rows - 1); ++ny) {
                    for (std::size_t nx = column > reach ? column - reach : 0;
                         nx <= std::min(column + reach, columns - 1); ++nx) {
                        const double level = levels[ny * columns + nx];
                        if ((ny != row || nx != column) && std::isfinite(level)) {
                            around.push_back(static_cast<float>(level));
                        }
                    }
                }
                if (around.size() >= 3) {
                    differences[cell] = levels[cell] - median_of(around);
                }
            }
            std::vector<float> finite;
            for (const double d : differences) {
                if (std::isfinite(d)) {
                    finite.push_back(static_cast<float>(d));
                }
            }
            if (finite.size() < 8) {
                return;
            }
            const Spread spread = spread_of(finite);
            if (!(spread.width > 0.0)) {
                return;
            }
            const double high = spread.centre + settings_.protection * spread.width;
            const double low = spread.centre - 2.0 * settings_.protection * spread.width;
            bool rejected = false;
            for (std::size_t cell = 0; cell < levels.size(); ++cell) {
                const double d = differences[cell];
                if (std::isfinite(d) && (d > high || d < low)) {
                    levels[cell] = std::numeric_limits<double>::quiet_NaN();
                    rejected = true;
                }
            }
            if (!rejected) {
                return;
            }
        }
    }

    /// Step 1: R = I - B; false if no cell has a level. The first time (first) from every sample;
    /// in the rounds after it from the samples outside the mask less the current offsets, cells
    /// with more than half of them masked left out. Cells on objects are left out by
    /// reject_object_cells, and those without a level filled from their neighbours. At least two
    /// cells along the longer side, so that a plane smaller than a cell keeps a gradient in B.
    bool subtract_background(const ExecutionContext& context, bool first) {
        const auto across = static_cast<std::size_t>(
            std::clamp(std::round(static_cast<double>(std::max(width_, height_)) / settings_.scale),
                       2.0, static_cast<double>(std::max(width_, height_))));
        const detail::CellGrid grid = detail::cell_grid(width_, height_, across);
        std::vector<double> levels(grid.cells(), std::numeric_limits<double>::quiet_NaN());
        detail::parallel_for(grid.cells(), 1, context, [&](std::size_t begin, std::size_t end) {
            std::vector<double> values;
            std::vector<double> scratch;
            for (std::size_t cell = begin; cell < end; ++cell) {
                const std::size_t row = cell / grid.columns();
                const std::size_t column = cell % grid.columns();
                values.clear();
                for (std::size_t y = grid.y_edges[row]; y < grid.y_edges[row + 1]; ++y) {
                    for (std::size_t x = grid.x_edges[column]; x < grid.x_edges[column + 1]; ++x) {
                        const std::size_t i = y * width_ + x;
                        const float sample = original_[i];
                        if (std::isfinite(sample) && mask_[i] == 0) {
                            values.push_back(first ? static_cast<double>(sample)
                                                   : sample - pattern(x, y));
                        }
                    }
                }
                const std::size_t pixels = (grid.x_edges[column + 1] - grid.x_edges[column]) *
                                           (grid.y_edges[row + 1] - grid.y_edges[row]);
                // A cell mostly on an object has no level: the surface passes under it.
                if (!values.empty() && values.size() * 2 >= pixels) {
                    levels[cell] =
                        detail::clipped_cell_level(values, scratch, pixels, cell_tolerance);
                }
            }
        });
        if (std::none_of(levels.begin(), levels.end(),
                         [](double level) { return std::isfinite(level); })) {
            // Everything masked: the background of the round before stays.
            return !first;
        }
        const std::size_t columns = grid.columns();
        const std::size_t rows = grid.rows();
        reject_object_cells(levels, columns, rows);
        // Cells without a level take the mean of their neighbours that have one, pass by pass.
        while (std::any_of(levels.begin(), levels.end(),
                           [](double level) { return !std::isfinite(level); })) {
            std::vector<double> filled = levels;
            for (std::size_t cell = 0; cell < levels.size(); ++cell) {
                if (std::isfinite(levels[cell])) {
                    continue;
                }
                const std::size_t row = cell / columns;
                const std::size_t column = cell % columns;
                double sum = 0.0;
                std::size_t count = 0;
                for (std::size_t ny = row > 0 ? row - 1 : 0; ny <= std::min(row + 1, rows - 1);
                     ++ny) {
                    for (std::size_t nx = column > 0 ? column - 1 : 0;
                         nx <= std::min(column + 1, columns - 1); ++nx) {
                        const double level = levels[ny * columns + nx];
                        if (std::isfinite(level)) {
                            sum += level;
                            ++count;
                        }
                    }
                }
                if (count > 0) {
                    filled[cell] = sum / static_cast<double>(count);
                }
            }
            levels = std::move(filled);
        }
        // Bilinear between the cell centres, continued linearly beyond the outer ones.
        struct Weight {
            std::size_t first = 0;
            std::size_t second = 0;
            double w = 0.0;
        };
        const auto weights = [](const std::vector<std::size_t>& edges, std::size_t size) {
            const std::size_t cells = edges.size() - 1;
            std::vector<double> centres(cells);
            for (std::size_t j = 0; j < cells; ++j) {
                centres[j] = 0.5 * static_cast<double>(edges[j] + edges[j + 1] - 1);
            }
            std::vector<Weight> result(size);
            std::size_t j = 0;
            for (std::size_t i = 0; i < size; ++i) {
                const auto position = static_cast<double>(i);
                while (j + 1 < cells && centres[j + 1] <= position) {
                    ++j;
                }
                // Beyond the outer centres the line through the two outer ones goes on.
                Weight& weight = result[i];
                if (cells == 1) {
                    weight = {0, 0, 0.0};
                } else {
                    const std::size_t a = std::min(j, cells - 2);
                    weight = {a, a + 1, (position - centres[a]) / (centres[a + 1] - centres[a])};
                }
            }
            return result;
        };
        const std::vector<Weight> wx = weights(grid.x_edges, width_);
        const std::vector<Weight> wy = weights(grid.y_edges, height_);
        ExecutionContext quiet = context;
        quiet.progress = {};
        detail::parallel_for(
            height_, lines_per_block, quiet, [&](std::size_t begin, std::size_t end) {
                for (std::size_t y = begin; y < end; ++y) {
                    const Weight& v = wy[y];
                    for (std::size_t x = 0; x < width_; ++x) {
                        const Weight& u = wx[x];
                        const double top = (1.0 - u.w) * levels[v.first * columns + u.first] +
                                           u.w * levels[v.first * columns + u.second];
                        const double bottom = (1.0 - u.w) * levels[v.second * columns + u.first] +
                                              u.w * levels[v.second * columns + u.second];
                        const double background = (1.0 - v.w) * top + v.w * bottom;
                        const std::size_t i = y * width_ + x;
                        r_[i] = static_cast<float>(static_cast<double>(original_[i]) - background);
                    }
                }
            });
        return true;
    }

    /// Step 3: the mask from E.
    void build_mask(const ExecutionContext& context) {
        ExecutionContext quiet = context;
        quiet.progress = {};
        const std::size_t size = r_.size();
        std::vector<float> across(size);
        std::vector<float> smooth(size);
        const auto median3 = [](float a, float b, float c) {
            std::array<float, 3> values{};
            std::size_t n = 0;
            for (const float value : {a, b, c}) {
                if (std::isfinite(value)) {
                    values[n++] = value;
                }
            }
            if (n == 0) {
                return not_a_number;
            }
            if (n == 1) {
                return values[0];
            }
            if (n == 2) {
                return static_cast<float>(0.5 * (static_cast<double>(values[0]) + values[1]));
            }
            return std::max(std::min(values[0], values[1]),
                            std::min(std::max(values[0], values[1]), values[2]));
        };
        // E, then its median of three across the columns.
        detail::parallel_for(
            height_, lines_per_block, quiet, [&](std::size_t begin, std::size_t end) {
                std::vector<float> e(width_);
                for (std::size_t y = begin; y < end; ++y) {
                    for (std::size_t x = 0; x < width_; ++x) {
                        const float sample = r_[y * width_ + x];
                        e[x] = std::isfinite(sample) ? static_cast<float>(residual(x, y, true))
                                                     : not_a_number;
                    }
                    for (std::size_t x = 0; x < width_; ++x) {
                        across[y * width_ + x] = median3(x > 0 ? e[x - 1] : not_a_number, e[x],
                                                         x + 1 < width_ ? e[x + 1] : not_a_number);
                    }
                }
            });
        // The median of three across the rows.
        detail::parallel_for(
            height_, lines_per_block, quiet, [&](std::size_t begin, std::size_t end) {
                for (std::size_t y = begin; y < end; ++y) {
                    for (std::size_t x = 0; x < width_; ++x) {
                        smooth[y * width_ + x] =
                            median3(y > 0 ? across[(y - 1) * width_ + x] : not_a_number,
                                    across[y * width_ + x],
                                    y + 1 < height_ ? across[(y + 1) * width_ + x] : not_a_number);
                    }
                }
            });
        // The box mean: along the rows into across, then along the columns into smooth.
        box_mean(smooth, across, quiet);
        const Spread spread = [&] {
            std::vector<float> samples = lattice(size, [&](std::size_t i) { return smooth[i]; });
            return spread_of(samples);
        }();
        const double high = spread.centre + settings_.protection * spread.width;
        const double low = spread.centre - 2.0 * settings_.protection * spread.width;
        std::vector<std::uint8_t> marks(size, 0);
        for (std::size_t i = 0; i < size; ++i) {
            const float value = smooth[i];
            marks[i] = std::isfinite(value) && (value > high || value < low) ? 1 : 0;
        }
        grow(marks, quiet);
        mask_ = std::move(marks);
    }

    /// The mean of the finite samples of values within box_reach (a square), into values;
    /// scratch is work space of the same size.
    void box_mean(std::vector<float>& values, std::vector<float>& scratch,
                  const ExecutionContext& context) const {
        const std::size_t reach = box_reach;
        // Along the rows: sums and counts into scratch (sum) and a count plane.
        std::vector<std::uint16_t> counts(values.size());
        detail::parallel_for(height_, lines_per_block, context,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t y = begin; y < end; ++y) {
                                     const float* row = &values[y * width_];
                                     for (std::size_t x = 0; x < width_; ++x) {
                                         double sum = 0.0;
                                         std::uint16_t count = 0;
                                         const std::size_t x0 = x > reach ? x - reach : 0;
                                         const std::size_t x1 = std::min(width_ - 1, x + reach);
                                         for (std::size_t k = x0; k <= x1; ++k) {
                                             if (std::isfinite(row[k])) {
                                                 sum += row[k];
                                                 ++count;
                                             }
                                         }
                                         scratch[y * width_ + x] = static_cast<float>(sum);
                                         counts[y * width_ + x] = count;
                                     }
                                 }
                             });
        detail::parallel_for(
            height_, lines_per_block, context, [&](std::size_t begin, std::size_t end) {
                for (std::size_t y = begin; y < end; ++y) {
                    const std::size_t y0 = y > reach ? y - reach : 0;
                    const std::size_t y1 = std::min(height_ - 1, y + reach);
                    for (std::size_t x = 0; x < width_; ++x) {
                        double sum = 0.0;
                        std::size_t count = 0;
                        for (std::size_t k = y0; k <= y1; ++k) {
                            sum += scratch[k * width_ + x];
                            count += counts[k * width_ + x];
                        }
                        values[y * width_ + x] =
                            count > 0 ? static_cast<float>(sum / static_cast<double>(count))
                                      : not_a_number;
                    }
                }
            });
    }

    /// Grows the marks by box_reach in each direction (a square).
    void grow(std::vector<std::uint8_t>& marks, const ExecutionContext& context) const {
        std::vector<std::uint8_t> along(marks.size(), 0);
        const std::size_t reach = box_reach;
        detail::parallel_for(height_, lines_per_block, context,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t y = begin; y < end; ++y) {
                                     for (std::size_t x = 0; x < width_; ++x) {
                                         const std::size_t x0 = x > reach ? x - reach : 0;
                                         const std::size_t x1 = std::min(width_ - 1, x + reach);
                                         std::uint8_t any = 0;
                                         for (std::size_t k = x0; k <= x1 && any == 0; ++k) {
                                             any = marks[y * width_ + k];
                                         }
                                         along[y * width_ + x] = any;
                                     }
                                 }
                             });
        detail::parallel_for(height_, lines_per_block, context,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t y = begin; y < end; ++y) {
                                     const std::size_t y0 = y > reach ? y - reach : 0;
                                     const std::size_t y1 = std::min(height_ - 1, y + reach);
                                     for (std::size_t x = 0; x < width_; ++x) {
                                         std::uint8_t any = 0;
                                         for (std::size_t k = y0; k <= y1 && any == 0; ++k) {
                                             any = along[k * width_ + x];
                                         }
                                         marks[y * width_ + x] = any;
                                     }
                                 }
                             });
    }

    /// The samples of a line for its measurement: R less the offsets of the other direction,
    /// NaN where not finite or masked.
    /// The samples of a line less the offsets of the other direction and less the reference:
    /// NaN where masked, not finite or without a reference.
    void line_samples(bool column, std::size_t line, const Reference& reference,
                      std::vector<float>& out) const {
        const std::size_t length = column ? height_ : width_;
        out.resize(length);
        for (std::size_t t = 0; t < length; ++t) {
            const std::size_t x = column ? line : t;
            const std::size_t y = column ? t : line;
            const std::size_t i = y * width_ + x;
            const float sample = r_[i];
            const double level = reference.level(t, e_[i]);
            if (!std::isfinite(sample) || mask_[i] != 0 || !std::isfinite(level)) {
                out[t] = not_a_number;
                continue;
            }
            const double other = column ? rows_.total(y, x) : columns_.total(x, y);
            out[t] = static_cast<float>(static_cast<double>(sample) - other - level);
        }
    }

    /// E = R less the offsets at every sample outside the mask, NaN elsewhere.
    void update_residual(const ExecutionContext& context) {
        e_.resize(r_.size());
        ExecutionContext quiet = context;
        quiet.progress = {};
        detail::parallel_for(height_, lines_per_block, quiet,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t y = begin; y < end; ++y) {
                                     for (std::size_t x = 0; x < width_; ++x) {
                                         const std::size_t i = y * width_ + x;
                                         e_[i] = std::isfinite(r_[i]) && mask_[i] == 0
                                                     ? static_cast<float>(residual(x, y, true))
                                                     : not_a_number;
                                     }
                                 }
                             });
    }

    /// Step 2 for one direction.
    void measure_lines(bool column, const ExecutionContext& context) {
        LineSet& set = column ? columns_ : rows_;
        std::vector<double> offsets(set.offset.size(), 0.0);
        std::vector<char> measured(set.measured.size(), 0);
        std::vector<double> differences(set.difference.size(), 0.0);
        update_residual(context);
        const auto reach = std::max(
            min_reach, static_cast<std::size_t>(std::lround(settings_.scale / reference_share)));
        detail::parallel_for(set.lines, column ? column_block : lines_per_block, context,
                             [&](std::size_t begin, std::size_t end) {
                                 std::vector<float> samples;
                                 std::vector<float> kept;
                                 Reference reference(e_, width_, height_, column, reach);
                                 for (std::size_t line = begin; line < end; ++line) {
                                     reference.move_to(line);
                                     line_samples(column, line, reference, samples);
                                     for (std::size_t piece = 0; piece < set.pieces; ++piece) {
                                         const std::size_t first = set.piece_begin(piece);
                                         const std::size_t last = set.piece_begin(piece + 1);
                                         const std::size_t index = line * set.pieces + piece;
                                         measure_piece(samples, first, last, kept, offsets[index],
                                                       measured[index], differences[index]);
                                     }
                                 }
                             });
        // Offsets that average 0 over the measured pieces.
        double sum = 0.0;
        std::size_t count = 0;
        for (std::size_t i = 0; i < offsets.size(); ++i) {
            if (measured[i] != 0) {
                sum += offsets[i];
                ++count;
            }
        }
        const double mean = count > 0 ? sum / static_cast<double>(count) : 0.0;
        for (std::size_t i = 0; i < offsets.size(); ++i) {
            offsets[i] = measured[i] != 0 ? offsets[i] - mean : 0.0;
        }
        set.offset = std::move(offsets);
        set.measured = std::move(measured);
        set.difference = std::move(differences);
    }

    /// The clipped mean of the finite samples first to last of a line, and the difference of the
    /// clipped means of its halves, or of those of its samples where one half has none (step 4).
    void measure_piece(const std::vector<float>& samples, std::size_t first, std::size_t last,
                       std::vector<float>& kept, double& offset, char& measured,
                       double& difference) const {
        kept.clear();
        for (std::size_t t = first; t < last; ++t) {
            if (std::isfinite(samples[t])) {
                kept.push_back(samples[t]);
            }
        }
        const std::size_t length = last - first;
        if (kept.size() < std::max(min_line_samples, length / min_line_share)) {
            return;
        }
        double centre = median_of(kept);
        const double clip = line_clip * sigma_;
        const std::size_t middle = first + length / 2;
        for (int pass = 0; pass < 2; ++pass) {
            double sum = 0.0;
            std::size_t n = 0;
            double sums[2] = {0.0, 0.0};
            std::size_t counts[2] = {0, 0};
            for (std::size_t t = first; t < last; ++t) {
                const double value = samples[t];
                if (!std::isfinite(value) || std::abs(value - centre) > clip) {
                    continue;
                }
                sum += value;
                ++n;
                const std::size_t half = t < middle ? 0 : 1;
                sums[half] += value;
                ++counts[half];
            }
            if (n < std::max(min_line_samples, length / min_line_share)) {
                return;
            }
            if (pass == 1 && (counts[0] == 0 || counts[1] == 0)) {
                // Samples in one half only: the halves of those, or the line would count as free
                // of noise.
                sums[0] = sums[1] = 0.0;
                counts[0] = counts[1] = 0;
                for (std::size_t t = first; t < last; ++t) {
                    const double value = samples[t];
                    if (std::isfinite(value) && std::abs(value - centre) <= clip) {
                        const std::size_t half = counts[0] < n / 2 ? 0 : 1;
                        sums[half] += value;
                        ++counts[half];
                    }
                }
            }
            centre = sum / static_cast<double>(n);
            if (pass == 1) {
                offset = centre;
                measured = 1;
                difference = sums[0] / static_cast<double>(counts[0]) -
                             sums[1] / static_cast<double>(counts[1]);
            }
        }
    }

    /// Step 4.
    [[nodiscard]] static bool significant(const LineSet& set) {
        std::vector<double> differences;
        double offsets = 0.0;
        for (std::size_t i = 0; i < set.offset.size(); ++i) {
            if (set.measured[i] != 0) {
                offsets += set.offset[i] * set.offset[i];
                differences.push_back(set.difference[i]);
            }
        }
        const std::size_t n = differences.size();
        if (n < 2) {
            return false;
        }
        std::vector<double> sorted = differences;
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(n / 2),
                         sorted.end());
        const double centre = sorted[n / 2];
        double noise = 0.0;
        for (const double d : differences) {
            noise += 0.25 * (d - centre) * (d - centre);
        }
        const double limit = 1.0 + 10.0 / std::sqrt(static_cast<double>(n));
        return offsets > 0.0 && offsets > limit * noise;
    }

    [[nodiscard]] static double rms(const LineSet& set) {
        double sum = 0.0;
        std::size_t n = 0;
        for (std::size_t i = 0; i < set.offset.size(); ++i) {
            if (set.measured[i] != 0) {
                sum += set.offset[i] * set.offset[i];
                ++n;
            }
        }
        return n > 0 ? std::sqrt(sum / static_cast<double>(n)) : 0.0;
    }

    [[nodiscard]] static std::size_t unmeasured(const LineSet& set) {
        return static_cast<std::size_t>(
            std::count(set.measured.begin(), set.measured.end(), char{0}));
    }

    /// Q of a line (step 5): E less the median of its neighbours at each place; NaN where it
    /// cannot be had.
    void differences_of(bool column, std::size_t line, std::vector<float>& out) const {
        const std::size_t lines = column ? width_ : height_;
        const std::size_t length = column ? height_ : width_;
        out.resize(length);
        std::array<float, 4> neighbours{};
        for (std::size_t t = 0; t < length; ++t) {
            const auto at = [&](std::size_t l) {
                const std::size_t x = column ? l : t;
                const std::size_t y = column ? t : l;
                const std::size_t i = y * width_ + x;
                if (!std::isfinite(r_[i]) || mask_[i] != 0) {
                    return not_a_number;
                }
                return static_cast<float>(residual(x, y, true));
            };
            const float own = at(line);
            if (!std::isfinite(own)) {
                out[t] = not_a_number;
                continue;
            }
            std::size_t n = 0;
            for (const std::ptrdiff_t step : {-2, -1, 1, 2}) {
                const std::ptrdiff_t l = static_cast<std::ptrdiff_t>(line) + step;
                if (l < 0 || l >= static_cast<std::ptrdiff_t>(lines)) {
                    continue;
                }
                const float value = at(static_cast<std::size_t>(l));
                if (std::isfinite(value)) {
                    neighbours[n++] = value;
                }
            }
            if (n < 2) {
                out[t] = not_a_number;
                continue;
            }
            // Insertion sort of at most four.
            for (std::size_t a = 1; a < n; ++a) {
                for (std::size_t b = a; b > 0 && neighbours[b - 1] > neighbours[b]; --b) {
                    std::swap(neighbours[b - 1], neighbours[b]);
                }
            }
            const double median =
                n % 2 == 1 ? neighbours[n / 2]
                           : 0.5 * (static_cast<double>(neighbours[n / 2 - 1]) + neighbours[n / 2]);
            out[t] = static_cast<float>(static_cast<double>(own) - median);
        }
    }

    /// Step 5 for one direction.
    void find_parts(bool column, const ExecutionContext& context) {
        LineSet& set = column ? columns_ : rows_;
        const std::size_t lines = set.lines;
        const std::size_t length = set.length;
        if (lines < 3 || length < 2 * min_part) {
            return;
        }
        // The noise width of Q, on a lattice of lines.
        const std::size_t step = std::max<std::size_t>(1, lines * length / lattice_samples);
        std::vector<float> samples;
        {
            std::vector<float> q;
            const std::size_t line_step = step;
            for (std::size_t line = 0; line < lines; line += line_step) {
                differences_of(column, line, q);
                for (const float value : q) {
                    if (std::isfinite(value)) {
                        samples.push_back(value);
                    }
                }
            }
        }
        const double sigma_q = spread_of(samples).width;
        if (!(sigma_q > 0.0)) {
            return;
        }
        std::vector<std::vector<Part>> found(lines);
        detail::parallel_for(
            lines, lines_per_block, context, [&](std::size_t begin, std::size_t end) {
                std::vector<float> q;
                std::vector<std::size_t> positions;
                std::vector<double> values;
                for (std::size_t line = begin; line < end; ++line) {
                    differences_of(column, line, q);
                    positions.clear();
                    values.clear();
                    for (std::size_t t = 0; t < q.size(); ++t) {
                        if (std::isfinite(q[t]) && std::abs(q[t]) <= part_clip * sigma_q) {
                            positions.push_back(t);
                            values.push_back(q[t]);
                        }
                    }
                    std::vector<std::size_t> splits;
                    split(values, 0, values.size(), 1, sigma_q, splits);
                    if (splits.empty()) {
                        continue;
                    }
                    std::sort(splits.begin(), splits.end());
                    std::vector<Part> parts;
                    std::size_t from = 0;
                    splits.push_back(values.size());
                    for (const std::size_t to : splits) {
                        double sum = 0.0;
                        for (std::size_t j = from; j < to; ++j) {
                            sum += values[j];
                        }
                        Part part;
                        part.begin = from == 0 ? 0 : positions[from];
                        part.end = to == values.size() ? length : positions[to];
                        part.offset = sum / static_cast<double>(to - from);
                        parts.push_back(part);
                        from = to;
                    }
                    found[line] = std::move(parts);
                }
            });
        for (std::size_t line = 0; line < lines; ++line) {
            if (!found[line].empty()) {
                set.parts[line] = std::move(found[line]);
            }
        }
    }

    /// Binary segmentation of values[begin, end) (step 5): the split positions, as indices.
    void split(const std::vector<double>& values, std::size_t begin, std::size_t end, int depth,
               double sigma_q, std::vector<std::size_t>& splits) const {
        const std::size_t n = end - begin;
        if (n < 2 * min_part) {
            return;
        }
        double total = 0.0;
        for (std::size_t j = begin; j < end; ++j) {
            total += values[j];
        }
        double sum = 0.0;
        double best = 0.0;
        std::size_t best_at = 0;
        for (std::size_t k = 1; k < n; ++k) {
            sum += values[begin + k - 1];
            if (k < min_part || n - k < min_part) {
                continue;
            }
            const auto n1 = static_cast<double>(k);
            const auto n2 = static_cast<double>(n - k);
            const double difference = std::abs(sum / n1 - (total - sum) / n2);
            const double t = difference / (sigma_q * std::sqrt(1.0 / n1 + 1.0 / n2));
            if (t > best) {
                best = t;
                best_at = k;
            }
        }
        if (best <= settings_.partial_limit) {
            return;
        }
        splits.push_back(begin + best_at);
        if (depth < part_depth) {
            split(values, begin, begin + best_at, depth + 1, sigma_q, splits);
            split(values, begin + best_at, end, depth + 1, sigma_q, splits);
        }
    }

    std::vector<float> original_;
    std::vector<float> r_;
    std::vector<float> e_;
    std::size_t width_;
    std::size_t height_;
    PlaneSettings settings_;
    std::vector<std::uint8_t> mask_;
    double sigma_ = 0.0;
    LineSet rows_;
    LineSet columns_;
};

/// Where a plane lies in the image.
struct PlaneView {
    std::size_t channel = 0;
    std::size_t px = 0;
    std::size_t py = 0;
    std::size_t step = 1;
    std::size_t width = 0;
    std::size_t height = 0;
    bool cfa = false;
};

} // namespace

std::string_view pattern_lines_identifier(PatternLines lines) noexcept {
    switch (lines) {
    case PatternLines::rows:
        return "rows";
    case PatternLines::columns:
        return "columns";
    case PatternLines::both:
        break;
    }
    return "both";
}

std::optional<PatternLines> pattern_lines_from_identifier(std::string_view text) {
    for (const PatternLines lines :
         {PatternLines::rows, PatternLines::columns, PatternLines::both}) {
        if (text == pattern_lines_identifier(lines)) {
            return lines;
        }
    }
    return std::nullopt;
}

void check_line_pattern(const LinePatternOptions& options) {
    if (options.pieces < 1 || options.pieces > 16) {
        throw ParameterError("pieces", std::to_string(options.pieces) + " is not from 1 to 16");
    }
    const auto check = [](const char* name, double value, double low, double high) {
        if (!std::isfinite(value) || value < low || value > high) {
            throw ParameterError(
                name, (std::isfinite(value) ? fixed_text(value, 3) : std::string("not a number")) +
                          " is not from " + fixed_text(low, 1) + " to " + fixed_text(high, 1));
        }
    };
    check("partial_limit", options.partial_limit, 4.0, 50.0);
    check("protection", options.protection, 1.5, 10.0);
    check("background_scale", options.background_scale, 16.0, 1024.0);
}

bool LinePatternReport::changed() const noexcept {
    return std::any_of(planes.begin(), planes.end(), [](const LinePatternPlane& plane) {
        return plane.rows_found || plane.columns_found || plane.partial_lines > 0;
    });
}

double LinePatternReport::row_ratio() const noexcept {
    double ratio = 0.0;
    for (const LinePatternPlane& plane : planes) {
        if (plane.noise_before > 0.0) {
            ratio = std::max(ratio, plane.row_rms / plane.noise_before);
        }
    }
    return ratio;
}

double LinePatternReport::column_ratio() const noexcept {
    double ratio = 0.0;
    for (const LinePatternPlane& plane : planes) {
        if (plane.noise_before > 0.0) {
            ratio = std::max(ratio, plane.column_rms / plane.noise_before);
        }
    }
    return ratio;
}

std::size_t LinePatternReport::partial_lines() const noexcept {
    std::size_t count = 0;
    for (const LinePatternPlane& plane : planes) {
        count += plane.partial_lines;
    }
    return count;
}

std::string line_pattern_summary(const LinePatternReport& report) {
    const bool rows = std::any_of(report.planes.begin(), report.planes.end(),
                                  [](const LinePatternPlane& plane) { return plane.rows_found; });
    const bool columns =
        std::any_of(report.planes.begin(), report.planes.end(),
                    [](const LinePatternPlane& plane) { return plane.columns_found; });
    std::string text = "rows " + (rows ? fixed_text(report.row_ratio(), 2) + " noise widths"
                                       : std::string("not found"));
    text += ", columns " + (columns ? fixed_text(report.column_ratio(), 2) + " noise widths"
                                    : std::string("not found"));
    const std::size_t partial = report.partial_lines();
    text += ", " + std::to_string(partial) + (partial == 1 ? " partial line" : " partial lines");
    return text;
}

LinePatternReport remove_line_pattern(Image& image, const LinePatternOptions& options,
                                      Image* pattern, const ExecutionContext& context) {
    check_line_pattern(options);
    LinePatternReport report;
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    const std::size_t channels = image.channels();
    std::vector<PlaneView> views;
    const CfaReading cfa = read_cfa_pattern(image.metadata(), channels, height);
    const bool by_place = options.per_cfa_place && channels == 1 && cfa.pattern.has_value() &&
                          width >= 2 && height >= 2;
    if (options.per_cfa_place && channels == 1 && cfa.unrecognised) {
        report.warnings.push_back("the header names a colour filter array that is not a Bayer "
                                  "pattern of 2 x 2 cells; the image was measured as one plane");
    }
    for (std::size_t c = 0; c < channels; ++c) {
        if (by_place) {
            for (std::size_t place = 0; place < 4; ++place) {
                const std::size_t px = place % 2;
                const std::size_t py = place / 2;
                views.push_back({c, px, py, 2, (width - px + 1) / 2, (height - py + 1) / 2, true});
            }
        } else {
            views.push_back({c, 0, 0, 1, width, height, false});
        }
    }
    PlaneSettings settings;
    settings.rows = options.lines != PatternLines::columns;
    settings.columns = options.lines != PatternLines::rows;
    settings.pieces = options.pieces;
    settings.partial = options.partial;
    settings.partial_limit = options.partial_limit;
    settings.protection = options.protection;
    settings.scale = options.background_scale / (by_place ? 2.0 : 1.0);

    // Every plane is measured before the image changes, so that a cancellation leaves it as it
    // was.
    std::vector<std::unique_ptr<PlaneWork>> works;
    const auto planes = static_cast<double>(views.size());
    for (std::size_t p = 0; p < views.size(); ++p) {
        const PlaneView& view = views[p];
        const auto source = image.plane(view.channel);
        std::vector<float> samples(view.width * view.height);
        for (std::size_t y = 0; y < view.height; ++y) {
            for (std::size_t x = 0; x < view.width; ++x) {
                samples[y * view.width + x] =
                    source[(view.py + view.step * y) * width + view.px + view.step * x];
            }
        }
        auto work =
            std::make_unique<PlaneWork>(std::move(samples), view.width, view.height, settings);
        LinePatternPlane plane;
        plane.channel = view.channel;
        if (view.cfa) {
            plane.place = view.py * 2 + view.px;
        }
        const bool measured = work->run(context.part(0.95 * static_cast<double>(p) / planes,
                                                     0.95 * static_cast<double>(p + 1) / planes),
                                        plane);
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        if (!measured || !work->changed(plane)) {
            work.reset();
        }
        report.planes.push_back(plane);
        works.push_back(std::move(work));
    }

    if (pattern != nullptr) {
        *pattern = Image(width, height, channels);
    }
    for (std::size_t p = 0; p < views.size(); ++p) {
        if (!works[p]) {
            continue;
        }
        const PlaneView& view = views[p];
        const PlaneWork& work = *works[p];
        auto target = image.plane(view.channel);
        std::span<float> layer =
            pattern != nullptr ? pattern->plane(view.channel) : std::span<float>();
        // Not cancelled half way: the image changes completely or not at all.
        ExecutionContext writing;
        writing.thread_limit = context.thread_limit;
        detail::parallel_for(
            view.height, lines_per_block, writing, [&](std::size_t begin, std::size_t end) {
                for (std::size_t y = begin; y < end; ++y) {
                    for (std::size_t x = 0; x < view.width; ++x) {
                        const std::size_t i =
                            (view.py + view.step * y) * width + view.px + view.step * x;
                        const float offset = detail::float_result(work.pattern(x, y));
                        target[i] = detail::blend_sample(BlendMode::subtract, target[i], offset);
                        if (!layer.empty()) {
                            layer[i] = offset;
                        }
                    }
                }
            });
    }
    context.report_progress(1.0);
    return report;
}

} // namespace starbench
