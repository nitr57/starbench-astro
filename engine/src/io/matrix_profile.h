// SPDX-License-Identifier: GPL-3.0-or-later

// ICC profiles of a matrix and three tone curves, read for a conversion to sRGB. The public side,
// what a profile is and what it is called, is starbench/colour_profile.h.
//
// Such a profile turns an encoded colour (r, g, b) into the light it stands for in two steps
// (ICC.1:2022, F.3; ICC.1:2001-04, 6.3.1.2 and 6.3.2.2): each channel through its tone curve
// (rTRC, gTRC, bTRC), then the matrix whose columns are the colorants (rXYZ, gXYZ, bXYZ) to XYZ
// relative to the white D50 of the profile connection space.
//
// Tone curves:
// - curv (ICC.1:2022, 10.6): no entry is the identity, one entry a power whose exponent is a
//   u8Fixed8Number, more a table over 0..1 with straight lines between its entries.
// - para (ICC.1:2022, 10.18 and table 68), with the parameters g a b c d e f in this order:
//       0:  v^g
//       1:  (a v + b)^g          where v >= -b / a, otherwise 0
//       2:  (a v + b)^g + c      where v >= -b / a, otherwise c
//       3:  (a v + b)^g          where v >= d, otherwise c v
//       4:  (a v + b)^g + e      where v >= d, otherwise c v + f
//   Within 0..1 a value outside 0..1 is put on the limit, as the specification says.
//
// The specification defines a curve for 0..1 only, but an image in Starbench may hold values
// outside. There a curve goes on without a jump and never falls:
// - below 0 by symmetry about its value at 0, f(v) = 2 f(0) - f(-v), which for a curve through 0
//   is f(v) = -f(-v), as srgb_decode of channels/lightness.h does,
// - above 1 a formula goes on as it is written, moved down by what it exceeds 1 by at 1 (where
//   its value is put on 1), and a table with a straight line whose slope is that of its last
//   thirty-second (of its last segment where the table has fewer entries): over a single segment
//   the rounding of the entries to 16 bits would show in the slope.

#pragma once

#include "io/colour_matrix.h"

#include <starbench/colour_profile.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace starbench::detail {

/// The most tags and the most entries of a tone curve's table that a profile may have here.
inline constexpr std::size_t most_profile_tags = 1024;
inline constexpr std::size_t most_curve_entries = 65536;

/// The tone curve of one channel, from an encoded value to linear light.
class ToneCurve {
  public:
    /// The parameters of the function type 4 of para, to which every formula is brought.
    struct Formula {
        double g = 1.0;
        double a = 1.0;
        double b = 0.0;
        double c = 0.0;
        double d = 0.0;
        double e = 0.0;
        double f = 0.0;
        /// Whether values below d take the straight line c v + f.
        bool line = false;
    };

    /// The curve of a formula or of a table of at least two entries from 0 to 1; nothing where it
    /// falls somewhere, is constant over 0..1 or has values that are not finite.
    [[nodiscard]] static std::optional<ToneCurve> from_formula(const Formula& formula);
    [[nodiscard]] static std::optional<ToneCurve> from_table(std::vector<double> table);

    /// The linear value of an encoded one; see the top of this file for values outside 0..1. NaN
    /// gives NaN.
    [[nodiscard]] double operator()(double v) const noexcept;

    /// The largest difference between v and the sRGB encoding of the light the curve gives for
    /// v, over 0..1: 0 for the curve of sRGB. Checked at places, not everywhere: at all entries
    /// of a table and several places between them, at no fewer than 4096 in all. Between two
    /// places a curve can lie a little further off, so one that just meets the limit there
    /// (srgb_curve_limit) may exceed it by some 0.00001.
    [[nodiscard]] double difference_from_srgb() const noexcept;

  private:
    [[nodiscard]] double formula_value(double v) const noexcept;
    [[nodiscard]] double inside(double v) const noexcept;
    void set_ends() noexcept;

    Formula formula_;
    std::vector<double> table_; // empty for a formula
    double at_zero_ = 0.0;
    double at_one_ = 1.0;
    double raw_at_one_ = 1.0;      // of the formula, before the limit to 0..1
    double slope_above_one_ = 1.0; // of a table
};

/// A profile that Starbench can convert.
struct MatrixProfile {
    /// Of red, green and blue.
    std::array<ToneCurve, 3> curves;
    /// Column c is the XYZ of colorant c.
    ColourMatrix colorants{};
};

/// What the bytes of a profile hold.
struct ProfileReading {
    ColourProfile profile;
    /// Set for the kinds srgb and convertible.
    std::optional<MatrixProfile> matrix;
};

/// Reads a profile, as read_colour_profile says.
[[nodiscard]] ProfileReading read_matrix_profile(std::span<const std::byte> bytes);

/// How far the sum of the colorants may lie from D50 in X, Y and Z for the difference to be the
/// rounding of its numbers; see linear_to_srgb.
inline constexpr double white_rounding = 0.001;

/// How far from 1 a tone curve may end for the difference to be the rounding of its numbers; see
/// linear_to_srgb. The entries of a table are rounded to 1 / 65535. A formula ends at
/// (a + b)^g + e: with a, b and e rounded to 1 / 65536, so off by half of it each, that is off by
/// (g + 1 / 2) / 65536 at most, below 4 / 65536 for every exponent g up to 3.5.
inline constexpr double curve_end_rounding = 4.0 / 65536.0;

/// The matrix from the linear light of the profile to linear sRGB: the colorants to XYZ, then the
/// inverse of the colorants of sRGB (srgb_colorants_d50). The colorants of a profile add up to
/// the white D50 but for the rounding of its numbers (at most white_rounding here), which would
/// tint every grey a little: each row is then divided by its sum, so that white stays white and
/// a grey stays a grey. That holds only if (1, 1, 1) is linear white too, so only where every tone
/// curve ends at 1 (within curve_end_rounding). A profile with a curve that ends elsewhere, or
/// whose colorants add up to another white, is converted as it is written.
[[nodiscard]] ColourMatrix linear_to_srgb(const MatrixProfile& profile);

} // namespace starbench::detail
