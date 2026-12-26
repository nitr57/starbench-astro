// SPDX-License-Identifier: GPL-3.0-or-later

// curves: maps the brightness of every sample, or a quantity of every pixel, through smooth
// curves that pass through control points chosen by the user.
//
// Each of twelve targets (the modes below) has a curve of its own: points for RGB
// (each_channel), points_red to points_saturation for the others. A step applies every curve
// that is not the straight line from (0, 0) to (1, 1), one after the other in a fixed order:
//
//   red, green, blue -> each_channel -> luminance -> lightness -> a* -> b* -> chroma ->
//   relative chroma -> hue -> saturation.
//
// The single channels come first (they act on different samples, so their order among
// themselves does not matter), then the curve of every channel, then the luminance, so that a
// step with a luminance and a lightness curve applies the luminance first; then the family of
// CIE L*a*b*, with the chroma scaling the colour a* and b* made and the relative chroma last of
// them, since it measures each colour against the largest chroma of its lightness and hue, which
// the curves of L*, a* and b* change and the chroma does not; then hue and saturation, each
// of which puts back the lightness its pixel had, so that the lightness after the step is the
// one the curves before them left. Each curve acts on the result of the ones before rounded to a
// float sample, by the same function and with the same arithmetic as a step of that curve alone:
// a step with several curves gives, bit for bit, what the steps of the single curves give one
// after another in this order, and a step with one curve what the step of that curve has always
// given. The conversions are not shared between the curves of one family (one decoding into
// L*a*b* for L*, a*, b*, chroma and relative chroma, one HSV conversion for hue and
// saturation): that would save the rounding and a decoding in between and give results that
// differ from the single steps by that rounding, and the rule that brings a colour back into the
// range acts after each curve all the same. The choice acts_on, from before each target had a list
// of its own, names the target whose curve points gives (RGB unless given); with another target
// named, RGB keeps the straight line and that target's own list must stay the straight line
// (check_combination).
//
// The parameter interpolation chooses one of four curves, for all targets alike; all are
// piecewise cubic, each piece the cubic Hermite polynomial between two neighbouring points with
// the slopes the curve gives those points, and they differ only in the slopes (the straight lines
// in the coefficients, see below). Akima's curve is the default; a stored set without the choice,
// from before it existed, means the monotone curve (ChoiceParameter::stored_default).
//
// The monotone curve is the monotone piecewise cubic of M. Steffen, "A simple method
// for monotonic interpolation in one dimension", Astronomy and Astrophysics 239 (1990), 443-450.
// Each piece is the cubic Hermite polynomial (Steffen's equations 2 to 5) between two neighbouring
// points, with the slope at an inner point i from equation 11:
//
//   y'_i = (sign(s_{i-1}) + sign(s_i)) min(|s_{i-1}|, |s_i|, |p_i| / 2),
//   p_i  = (s_{i-1} h_i + s_i h_{i-1}) / (h_{i-1} + h_i),
//
// where h_i = x_{i+1} - x_i and s_i = (y_{i+1} - y_i) / h_i, and at the first point from
// equations 26 and 27 (the last point mirrored):
//
//   p_0 = s_0 (1 + h_0 / (h_0 + h_1)) - s_1 h_0 / (h_0 + h_1),
//   y'_0 = 0 if p_0 s_0 <= 0, 2 s_0 if |p_0| > 2 |s_0|, else p_0.
//
// Two points give the straight line between them. Every slope has the sign of the neighbouring
// secants (0 where they differ, at a peak or a valley of the points) and at most twice their
// size, so each piece is monotone between its two points (Steffen, section 2; the condition of
// F. N. Fritsch and R. E. Carlson, "Monotone piecewise cubic interpolation", SIAM Journal on
// Numerical Analysis 17 (1980), 238-246, holds with room to spare): the curve never overshoots
// a point, and it rises wherever the points rise. Rounding cannot push a value beyond its two
// points either, because each value is limited to them.
//
// The rounder curve is the interpolation of H. Akima, "A new method of interpolation and smooth
// curve fitting based on local procedures", Journal of the ACM 17 (1970), 589-602. The slope at
// a point comes from the secants of the two pieces on either side of it, that is from the five
// points around it:
//
//   y'_i = (|s_{i+1} - s_i| s_{i-1} + |s_{i-1} - s_{i-2}| s_i)
//          / (|s_{i+1} - s_i| + |s_{i-1} - s_{i-2}|),
//
// a mean of the secants beside the point, weighted towards the side where the secants change
// less; where both weights are 0 (two pairs of equal secants), it is (s_{i-1} + s_i) / 2, by
// Akima's convention. It is computed as s_{i-1} + w (s_i - s_{i-1}), w the share of the second
// weight in the sum (1/2 for the 0/0 case), which is the same mean and needs no product of two
// secants. At the ends, Akima's rule adds two points beyond the end point that lie on one
// parabola with it and its two neighbours, spaced as those are; their secants continue the
// differences of the secants: s_{-1} = 2 s_0 - s_1, s_{-2} = 2 s_{-1} - s_0, and the same
// mirrored at the last point. The slope at the first point is then (3 s_0 - s_1) / 2, and the
// curve through three equally spaced points is the parabola through them. Two points give the
// straight line between them, as for the monotone curve. Collinear points give equal secants,
// slopes equal to them and the straight line, exactly. The curve has a continuous slope, and
// next to a peak or a valley of the points it may swing a little beyond them; its values are
// limited to 0 to 1 (the range of the points' y), so that a swing beyond is cut there. The secants
// that go into the slopes are limited to 2^500 in size, so that no difference or sum of them
// overflows; only points closer together than 10^-150 have steeper ones, and the pieces next to
// them are cut to 0 to 1 anyway.
//
// The cubic spline is the natural cubic spline (C. de Boor, "A Practical Guide to Splines",
// revised edition, Springer 2001, chapter IV; also J. Stoer and R. Bulirsch, "Introduction to
// Numerical Analysis", 3rd edition, Springer 2002, section 2.4): the piecewise cubic through the
// points whose slope and second derivative are continuous at every inner point and whose second
// derivative is 0 at the first and the last point. Its slopes t_i solve the tridiagonal system
// that the continuity of the second derivative gives, with the widths as factors, not divisors:
//
//   2 t_0 + t_1 = 3 s_0,
//   h_i t_{i-1} + 2 (h_{i-1} + h_i) t_i + h_{i-1} t_{i+1} = 3 (h_i s_{i-1} + h_{i-1} s_i),
//   t_{n-2} + 2 t_{n-1} = 3 s_{n-2},
//
// solved by Gaussian elimination without pivoting (the Thomas algorithm), which is stable since
// every row's diagonal is at least the sum of its other entries. The secants are limited to
// 2^500, as for Akima's curve. It is the smoothest curve through the points (of all curves through
// them with a square-integrable second derivative it has the least integral of its square, Stoer
// and Bulirsch, section 2.4.1) and swings further beyond the points than Akima's; its values are
// limited to 0 to 1 as Akima's are. Two points give the straight line, collinear points their
// line.
//
// The straight lines join neighbouring points: the pieces have a = b = 0 and c = s_i, so that
// each piece is y_i + s_i (v - x_i), limited to its two points. Two points give the straight line
// of the other curves, by the same coefficients.
//
// Left of the first point and right of the last one, within 0 to 1, the curve is level at the
// first or last point's y. Beyond 0 and 1 it continues with slope 1, so that samples outside the
// usual range keep their distance from it: f(v) = v + f(0) below 0, f(v) = v + f(1) - 1 above 1.
// The default straight line from (0, 0) to (1, 1) therefore leaves every finite sample as it is.
// These rules are the same for all four curves, the straight lines included.
//
// The colour mode applies the curve to the luminance of a pixel, with the weights of ITU-R
// Recommendation BT.709-6, "Parameter values for the HDTV standards for production and
// international programme exchange" (2015), item 3.2: Y = 0.2126 R + 0.7152 G + 0.0722 B. On a
// linear image Y is the relative luminance, on a stretched one the luma of the same
// recommendation. The three channels are multiplied by f(Y) / Y, which gives the pixel exactly
// the luminance f(Y) and keeps the ratios between its channels, so hue and saturation stay. Where
// that would take a channel above white (1, or the brightest channel of the pixel if that is
// above 1 already), the pixel is moved towards the grey of the same luminance just far enough
// that no channel exceeds it: its luminance still is f(Y), only its saturation drops. A pixel with
// Y <= 0 has no ratios to keep; all three channels are shifted by f(Y) - Y instead.
//
// The modes red, green and blue pass one channel (the first, second or third) through the curve
// and copy the others bit for bit.
//
// The modes lightness and chroma work in CIE L*a*b* (CIE 15:2004, 8.2.1) over sRGB, with the
// conversions of channels/lightness.h, the same as those of the lightness replacement of
// Channels: the samples are decoded with the sRGB transfer function of IEC 61966-2-1, X, Y and Z
// are made with its matrix normalised to the D65 white, and f is the cube root above (6/29)^3
// and the straight line below, so that L* = 116 f(Y) - 16, a* = 500 (f(X) - f(Y)) and
// b* = 200 (f(Y) - f(Z)).
//
//   lightness: x = L* / 100, the new L* = 100 f(x). f(Y) becomes (L*' + 16) / 116 and f(X) and
//              f(Z) move by as much, so that a* and b* stay; the luminance becomes
//              f^-1((L*' + 16) / 116).
//   chroma:    x = C* / 200 with C* = sqrt(a*^2 + b*^2), the chroma of CIE LCh(ab), the new
//              C* = 200 f(x); a* and b* are multiplied by k = C*' / C*, which keeps the hue angle
//              atan2(b*, a*), and Y stays as it is, which keeps L*. 200 is the scale of the chroma
//              of the colour space lch of Channels (channels/colour_spaces.h), so that a chroma
//              split off there reads as on this axis; the colours of sRGB reach C* of about 134
//              (the blue primary), so every colour of the range lies on the axis, with room.
//   a*, b*:    x = 0.5 + a* / 256 (or b*), the new a* = 256 (f(x) - 0.5); the other of the two
//              and Y, so L*, stay. 256 is the scale of a* and b* of the colour space lab of
//              Channels, so that a component split off there reads as on this axis; a grey lies
//              at 0.5, and the colours of sRGB (a* from about -86 to 98, b* from about -108 to
//              95) lie within 0.08 to 0.89. A curve through (0.5, 0.5) keeps greys grey; one that
//              moves the middle tints them, as a colour cast is taken out or put in.
//
//   relative chroma: x = C* / C*max, the chroma as a share of the largest chroma C*max of a colour
//              with the pixel's L* and hue angle whose linear samples lie within 0 to 1 (the
//              range of sRGB), the new C* = C*max f(x); a* and b* are multiplied by
//              k = C*' / C*, and Y stays, as for the chroma, so that L* and the hue angle stay
//              exactly. C*max is where the line of that L* and hue angle from the grey first
//              leaves the range: in steps of 200 / 32 out from the grey to the first colour
//              beyond it, then by bisection to the resolution of a double, a colour counting as
//              inside where its samples lie within 0 to 1 up to rounding_slack. Lines of
//              constant hue angle are curved in linear RGB, and for bright yellows (L* above
//              about 90, red near 1) the line bulges beyond red = 1, by up to 3 per cent, and
//              comes back to the pixel: a pixel within the range beyond the first edge counts as
//              the edge itself (x = 1), and a colour the curve asks for in the bulge is brought
//              back by the rule of the range; a part beyond the range narrower than a step may
//              be stepped over and is handled alike. The conversions are those of the other
//              modes of L*a*b*, so that the axis agrees with the chroma, a* and b*: in CIE
//              L*u*v* the edge of the range at one lightness is made of straight lines and
//              C*max has a closed form (the method of HSLuv, by A. Boronine, MIT licence,
//              https://www.hsluv.org/math/; neither its code nor its method is used here), but
//              its chroma and hue are those of another model. Apart from the bulge, a curve
//              that stays within 0 to 1 gives every pixel within the range a chroma of at most
//              C*max, so that it stays in the range without being brought back. A pixel beyond
//              the range (a sample below 0 or above 1 in linear RGB at a lightness within it)
//              has x above 1, where the curve continues with slope 1 (below), so that a curve
//              that ends at (1, 1) keeps it; the rule of the range below keeps it within the
//              range its own samples span. A pixel whose luminance Y is not between 0 and 1 has
//              no colour of the range at its lightness and stays as it is. x and f(x) are
//              shares, not chroma: near black little chroma fits, so that dark pixels with a
//              little colour noise have a larger share than their C* suggests, though less than
//              their HSV saturation.
//
// The modes hue and saturation work in the hexcone model HSV of A. R. Smith, "Color gamut
// transform pairs", Computer Graphics (SIGGRAPH '78 Proceedings) 12(3), 1978, pp. 12-19, on the
// samples as they are, with the conversions of the colour space hsv of Channels
// (channels/colour_spaces.h): V = max(R, G, B), S = (V - min(R, G, B)) / V, H the position on the
// hexagon as a fraction of a turn (0 red, 1/6 yellow, 1/3 green, 1/2 cyan, 2/3 blue, 5/6
// magenta).
//
//   hue:        x = H, the new H is f(x) taken modulo a turn; S and V stay.
//   saturation: x = S, the new S = f(x); H and V stay.
//
// The pixel of the new H, S and V then gets back the CIE lightness L* it had: its samples are
// multiplied by the one factor m that gives the luminance Y of the pixel before, which keeps H and
// S exactly. Y is increasing in m (the samples are at least 0, the weights positive), so m is
// found by Newton's method on Y(m) kept within an interval that holds the solution (where a step
// leaves it, its middle is taken), to the resolution of a double. Of the two ways the published
// documentation of other programs leaves open, putting back L* in L*a*b* with a* and b* kept, or
// keeping the H and S the curve gave, this keeps H and S: the histogram after the step then shows
// the values the curve asked for.
//
// The hue axis is a circle: 0 and 1 are the same red, on both axes, and a value of 1 gives the
// hue 0. The curve is the same as for every other mode, not one that wraps round; where its
// values at 0 and at 1 differ by other than a whole turn, hues on either side of red move apart
// (a jump in hue). With both ends of the curve on the straight line (the default) or at the same
// height, it is continuous round the circle.
//
// Sources: read as descriptions of hue and saturation curves in HSV with the CIE lightness
// kept: Pleiades Astrophoto, "Curves Transforms in PixInsight", legacy documentation of
// PixInsight LE,
// https://pixinsight.com/doc/legacy/LE/17_curves/curves_transforms/curves_transforms.html;
// Pleiades Astrophoto, class description of RGBColorSystem, PixInsight Class Library
// (descriptive text only),
// https://pixinsight.com/developer/pcl/doc/html/classpcl_1_1RGBColorSystem.html.
// How the lightness is put back and what happens out of range are this file's own choices.
// No code was read or taken.
//
// Sources: the idea of curves on CIE L* and on the chroma comes from the VeraLux scripts for
// Siril by R. Paterniti (VeraLux_Curves.py, GPL-3.0-or-later,
// https://gitlab.com/free-astro/siril-scripts, folder VeraLux), which divide C* by 128; no code
// is taken from them. Siril's curves (GPL-3.0-or-later, https://gitlab.com/free-astro/siril,
// src/filters/curve_transform.c) divide C* by 128 as well, the curves of Seti Astro Suite Pro by
// F. Marek (GPL-3.0, https://github.com/setiastro/setiastrosuitepro, curve_editor_pro.py) by
// 200; both were read for the comparison only. A divisor of 128 leaves the strongest blues of
// sRGB beyond the end of the axis. The curves of Seti Astro Suite Pro on a* and b* take
// (a* + 128) / 255, read for the comparison too; this file takes the scale of Channels instead,
// which puts the grey at 0.5 exactly.
//
// The new X, Y, Z go back through the inverse matrix. Where a channel of the result would leave
// the range from min(0, R, G, B) to max(1, R, G, B) in linear RGB (R, G, B the pixel's own
// decoded samples; for the lightness widened to its new luminance Y'), the colour is brought
// back by the rule of Saturation's "Keep within 0 to 1": the factor of a* and b* (1 for the
// lightness, k for the chroma) is lowered just as far as the range needs, towards a factor
// whose colour lies in it: the pixel itself (1) where the chroma rises, else the grey of the
// lightness (0). L* and the hue angle stay exactly; only the chroma is less than the curve asks.
// The channels are not linear in the factor (f^-1 is a cube), so the factor is found by
// bisection, to the resolution of a double (in the quick pass of a preview, which the exact pass
// replaces, ExecutionContext::approximate, to about that of a float, in half the steps); what
// rounding leaves outside the range is put on the limit. The other rule, moving towards the grey
// of the luminance in linear RGB (move_into_range of channels/lightness.h, the lightness
// replacement of Channels), keeps L* too, but turns the hue angle where it acts, since lines of
// constant hue angle are not straight in linear RGB: in the tests by up to 0.3 radians (17
// degrees) for strengthened blues and purples, and a chroma curve should not turn hues.
//
// The modes a* and b* bring a colour outside the range back by lowering the change of their own
// axis, towards the pixel as it was (which lies in the range): the other axis and L* stay
// exactly, and a* (or b*) moves towards the curve's value as far as the range allows. The rule
// of the chroma, which keeps the hue angle of the new colour and lowers both, would change the
// axis the curve does not act on; a curve on one axis turns hues by intent, so the hue angle has
// no claim to be kept. The modes hue and saturation keep the new colour where its samples lie
// within 0 to max(1, R, G, B) of the pixel's samples; else they take its a* and b* with the
// pixel's own L* and apply the rule of the chroma: L* and the new hue angle stay, the chroma is
// lowered just as far as the range needs (towards the grey, factor 0).
//
// The result is encoded and rounded once to a float. A pixel whose L* (lightness), C* (chroma),
// C* / C*max (relative chroma), a* or b*, H (hue) or S (saturation) the curve leaves exactly as
// it is keeps its samples bit for bit, and so does a grey pixel (C* = 0 or S = 0, no hue to
// keep) in the chroma, relative chroma, hue and saturation modes. A pixel with a sample that is
// not finite has no lightness: in the lightness mode each of its samples passes through the
// curve alone as a grey (below); in the other modes of the pixel as a whole it stays as it is,
// and so does a pixel with a sample below 0 in the modes hue and saturation, which HSV does not
// describe.
//
// Each mode is a function of its own from the curve and one pixel (or one sample) to the new
// pixel, which shares nothing with the others beyond the conversions.
//
// Images of other than three channels. The modes each_channel and luminance treat every channel
// alike, as do red, green and blue with fewer than three channels, one after the other in their
// order; with more, they act on their channel. The lightness mode takes each sample v as the
// grey (v, v, v), whose L* is 116 f(srgb_decode(v)) - 16, and gives the sample of the grey with
// the new L*, as a grey pixel of a colour image gets: the luminance mode, too, treats a mono
// image as its grey pixels. A grey image has no colour: the modes chroma, relative chroma, a*, b*,
// hue and saturation refuse images of other than three channels.
//
// The Range group limits the whole step. A single weight from the input pixel applies to
// all its channels. As in Range Selection, Gaussian blur precedes inversion and brush edits.
// Without blur or strokes the step remains pointwise. With both limits fully open, outward
// softness and no inversion, no automatic mask is needed, even for pixels without a value.
// Layer masks and selections mix the result once more, so their weights multiply.
//
// The sources: the idea of limiting a curve to a range of tones within the tool is that of the
// range masking of Siril's curves (GPL-3.0-or-later, https://gitlab.com/free-astro/siril,
// src/filters/curve_transform.c), whose sigmoid falls off on both sides of each limit and which
// reads the mean of the three channels of the pixel as each channel's curve leaves it; and of the
// parametric masks of darktable (GPL-3.0-or-later, darktable user manual, "parametric masks",
// https://docs.darktable.org/usermanual/stable/en/darkroom/masking-and-blending/masks/parametric/),
// with a linear ramp between two markers on either side. Read for comparison: the mask creation of
// Seti Astro Suite Pro by F. Marek (GPL-3.0, https://github.com/setiastro/setiastrosuitepro,
// mask_creation.py), a mask made from a range apart from the curves, with a linear ramp outside the
// limits. No code was taken from any of them. The value, the transitions at the limits and the
// defaults are Starbench's own: the weight here is Range Selection's smooth step outside the
// limits, read from the input.
//
// On a GPU device the kernel curves.comp evaluates the same curve with the same coefficients,
// operation for operation, in the prelude's 64-bit arithmetic, and gives the CPU's results bit for
// bit (tolerance 0); the kernel explains why it evaluates rather than looks up. A step with
// several curves of the modes the kernel takes (the channels, RGB and the luminance) runs it once
// per curve, in the order above, each pass on the float result of the one before, so that it still
// gives the CPU's bits; the curves of one channel are not composed into one, which would skip the
// rounding in between. The kernel does not loop over the curves itself: with that loop around the
// 64-bit arithmetic, Curves hung on the graphics card of a computer with Windows. A step with a
// curve of the modes lightness, chroma, relative chroma, a*, b*, hue or saturation runs on the CPU
// as a whole. Those modes run on the CPU: they need the sRGB transfer function (a power of 2.4)
// and the cube root, which the kernels' arithmetic would repeat bit for bit only with functions of
// their own, and the CPU results would then no longer be those of the lightness of Channels. The
// fast variant for previews, curves_fast.comp, evaluates curves whose secants are at most
// fast_steepest_secant in 32-bit floating point in the mode "RGB" (each_channel), within
// fast_curves_tolerance; for the cubic spline and the straight lines only where every piece keeps
// the bounds of the kernel's error analysis (ToneCurve::keeps_fast_bounds), in steps of that one
// curve. Other curves, steps of several curves and the luminance and single-channel modes go to
// curves.comp there too, the modes of L*a*b* and HSV to the CPU. Both kernels get the coefficients
// of the pieces from the host and do not know which interpolation gave them: the two new curves
// needed no change of either kernel. A step of one curve with a range mixes in either kernel, with
// the weight of the CPU bit for bit (the prelude's tone_range.glsl), unless limited by lightness,
// blurred or painted. These cases and steps with several curves run the curves on the device and
// mix on the CPU, keeping the tolerance of each path.

#include "channels/colour_spaces.h"
#include "channels/lightness.h"
#include "gpu/tiled_kernel.h"
#include "kernels/curves.comp.h"
#include "kernels/curves_fast.comp.h"
#include "process/credits.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "process/tone_range.h"
#include "text/number_text.h"

#include <starbench/point_curve.h>
#include <starbench/mask_brush.h>
#include <starbench/process.h>
#include <starbench/tone_range.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::processes {

namespace {

/// Curves whose secants are steeper than this are computed by curves.comp in the fast variant;
/// curves_fast.comp derives its tolerance for the others.
constexpr double fast_steepest_secant = 8.0;
constexpr double fast_curves_tolerance = 1e-4;

/// What a curve acts on: a target of Curves, an option of acts_on.
enum class Mode {
    each_channel,
    luminance,
    lightness,
    chroma,
    red,
    green,
    blue,
    lab_a,
    lab_b,
    hue,
    saturation,
    relative_chroma
};

/// A target of Curves: its option of acts_on, its own point list, what x stands for and its
/// place in the order of application (see the top of this file), in the order of the
/// declaration, which is that of the buttons of the window.
struct Target {
    std::string_view option;
    std::string_view list;
    Mode mode;
    PointInput input;
    int stage;
};

constexpr std::array<Target, 12> targets{{
    {"each_channel", "points", Mode::each_channel, PointInput::samples, 1},
    {"red", "points_red", Mode::red, PointInput::red, 0},
    {"green", "points_green", Mode::green, PointInput::green, 0},
    {"blue", "points_blue", Mode::blue, PointInput::blue, 0},
    {"luminance", "points_luminance", Mode::luminance, PointInput::luminance, 2},
    {"lightness", "points_lightness", Mode::lightness, PointInput::lightness, 3},
    {"lab_a", "points_lab_a", Mode::lab_a, PointInput::lab_a, 4},
    {"lab_b", "points_lab_b", Mode::lab_b, PointInput::lab_b, 5},
    {"chroma", "points_chroma", Mode::chroma, PointInput::chroma, 6},
    {"relative_chroma", "points_relative_chroma", Mode::relative_chroma,
     PointInput::relative_chroma, 7},
    {"hue", "points_hue", Mode::hue, PointInput::hue, 8},
    {"saturation", "points_saturation", Mode::saturation, PointInput::saturation, 9},
}};

/// The targets in the order of application: by stage, Red, Green and Blue in their order.
constexpr std::array<std::size_t, 12> application_order{1, 2, 3, 0, 4, 5, 6, 7, 8, 9, 10, 11};

/// The parameters of the range (see the top of this file), which every list names.
const PointRange range_parameters{.lower = "range_lower",
                                  .upper = "range_upper",
                                  .softness = "range_softness",
                                  .invert = "range_invert",
                                  .source = "range_source",
                                  .inward = "range_inward",
                                  .blur = "range_blur"};

/// The point list of one target, joined as interpolation says.
PointListParameter target_points(const Target& target, std::vector<PointList> examples) {
    PointListParameter points{
        .default_value = {{0.0, 0.0}, {1.0, 1.0}},
        .minimum_count = 2,
        .maximum_count = 16,
        .x_minimum = 0.0,
        .x_maximum = 1.0,
        .y_minimum = 0.0,
        .y_maximum = 1.0,
        .decimals = 4,
        .examples = std::move(examples),
        .curve = PointCurve::akima_cubic,
        .curve_choice = PointCurveChoice{.parameter = "interpolation",
                                         .curves = {{"monotone", PointCurve::monotone_cubic},
                                                    {"akima", PointCurve::akima_cubic},
                                                    {"spline", PointCurve::natural_cubic},
                                                    {"linear", PointCurve::straight}}},
        .input = target.input,
        .stage = target.stage,
        .range = range_parameters,
    };
    if (target.mode == Mode::each_channel) {
        // The list of RGB gives the curve of the target acts_on names (see acts_on).
        PointInputChoice choice{.parameter = "acts_on", .inputs = {}};
        for (const Target& other : targets) {
            choice.inputs.emplace_back(std::string(other.option), other.input);
        }
        points.input_choice = std::move(choice);
    }
    return points;
}

/// A limit of the range: a real parameter from 0 to 1 in the group Range.
ParameterDeclaration limit_parameter(const char* identifier, const char* label, const char* help,
                                     double default_value) {
    return ParameterDeclaration{
        .identifier = identifier,
        .label = label,
        .help = help,
        .kind = RealParameter{.default_value = default_value,
                              .minimum = 0.0,
                              .maximum = 1.0,
                              .step = 0.01,
                              .scale = ControlScale::linear,
                              .unit = "",
                              .decimals = 3},
        .advanced = false,
        .group = "Range",
    };
}

ProcessDeclaration curves_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "curves";
    declaration.label = "Curves";
    declaration.summary = "Changes brightness, contrast and colour with smooth curves through "
                          "points you place.";
    declaration.description =
        "Maps every brightness of the image to a new one through a curve. Each point says: this "
        "input brightness (x) becomes that output brightness (y), both from 0 (black) to 1 "
        "(white). The curve runs smoothly from point to point. The default, a straight line "
        "from 0,0 to 1,1, changes nothing.\n"
        "\n"
        "Each of twelve targets has a curve of its own: RGB, Red, Green and Blue (the channels); "
        "Luminance and Lightness L* (the brightness, colour kept); a*, b*, Chroma, Relative "
        "chroma, Hue and Saturation (the colour, lightness kept). One step applies every curve "
        "that is not the straight line, one after the other in this order: Red, Green and Blue, "
        "then RGB, then Luminance, then Lightness, a*, b*, Chroma and Relative chroma (each on "
        "the colour the ones before made), then Hue and Saturation, after which each pixel gets "
        "back the lightness it had before them. A step with several curves gives exactly what the "
        "single curves applied one after another in this order give.\n"
        "\n"
        "Curve shape says how the curves run between their points, one shape for all of them. "
        "Akima, the default, bends smoothly through every point and may go slightly beyond a "
        "point next to a peak or a valley. Monotone never goes beyond the points: between two "
        "points it only rises, only falls or stays level, as the two points do, and it turns "
        "sharply at a point higher or lower than both its neighbours. Cubic spline is the "
        "smoothest curve through the points and swings furthest beyond them, most where points "
        "lie close together. Akima and Cubic spline never go below 0 or above 1. Linear joins "
        "the points with straight lines, with a corner at each point. Settings stored without a "
        "curve shape, from before the choice existed, keep Monotone.\n"
        "\n"
        "Use it on a stretched image to fine-tune it: lift the midtones with a point above the "
        "line, add contrast with an S-shaped curve (a point below the line in the shadows and "
        "one above it in the highlights), or set a new black point by starting the curve at "
        "x > 0. Left of the first point the curve stays at the first point's y and right of the "
        "last point at the last point's y.\n"
        "\n"
        "RGB passes every colour channel through its curve alike (the one channel of a grey "
        "image), which also changes colour saturation (a contrast curve makes colours "
        "stronger). Red, Green and Blue pass that channel alone through the curve and leave the "
        "other two as they are, to balance the colour of the shadows or the highlights. "
        "Luminance, keep colour applies the curve to the brightness of each pixel (its luminance "
        "by the weights of ITU-R BT.709) and scales the pixel's channels together, so its colour "
        "stays; where that would push a channel above white, the pixel becomes a little less "
        "saturated instead. Lightness, keep colour applies the curve to the CIE lightness L* of "
        "each pixel (L* / 100 on both axes), a brightness on a scale even to the eye, while its "
        "colour (a* and b*) stays.\n"
        "\n"
        "a* and b* apply the curve to the two CIE colour axes, green to red and blue to yellow "
        "(0.5 + a* / 256 on both axes, grey at 0.5): a curve through the middle keeps greys "
        "grey, one above the straight line at the middle warms them towards red or yellow; the "
        "other axis and the lightness stay. Chroma, keep lightness applies the curve to how "
        "colourful each pixel looks, its CIE chroma C* (C* / 200 on both axes, 0 for grey), one "
        "scale for dark and bright colours alike: above the straight line colours become "
        "stronger, below it weaker, while lightness and hue stay. Relative chroma, keep lightness "
        "and hue applies the curve to the chroma as a share of the most a colour of the pixel's "
        "lightness and hue can have within 0 to 1 (0 grey, 1 the purest such colour): it fills "
        "colours of every hue evenly up to their limit and never beyond. Hue, keep lightness "
        "moves the hue of HSV (H / 360 on both axes, 0 and 1 both red): a point above the "
        "straight line turns that hue towards the next one round the circle. Saturation, keep "
        "lightness applies the curve to the saturation of HSV, the distance from grey relative to "
        "the "
        "brightest channel (0 grey, 1 a colour with a channel at 0); dark pixels count as "
        "saturated with little colour. Use Chroma to change colours by how strong they look, "
        "Relative chroma to fill them up to the purest their lightness and hue allow, "
        "Saturation for the saturation of HSV. After Hue and Saturation each pixel gets its CIE "
        "lightness back, with its channels scaled together. All of these take the image as sRGB, "
        "as Channels does; greys stay grey under Chroma, Relative chroma, Hue and Saturation. "
        "Where the new colour would take a channel below 0 or above 1, the pixel gets only as much "
        "colour as fits, with its lightness kept: a* and b* keep the other axis, the others the "
        "hue.\n"
        "\n"
        "Range limits all curves by the original pixel values. Limit by chooses which value to "
        "use, initially luminance. Softness fades the effect outside the two limits by default. "
        "Inward softness keeps the transition inside them. Gaussian blur smooths the resulting "
        "mask across neighbouring pixels before inversion and brush edits. The plot shows the "
        "tonal transition. Show Range shows the mask on the image.\n"
        "\n"
        "points is the curve of RGB; points_red to points_saturation are those of the other "
        "targets. Acts on names the target points gives the curve of, RGB unless it is given: "
        "settings written before each target had a curve of its own name one curve this way. "
        "With another target named there, RGB keeps the straight line and that target's own "
        "list must stay the straight line.\n"
        "\n"
        "Values below 0 and above 1 are not clipped: there the curve continues at 45 degrees, so "
        "they keep their distance from the curve's value at 0 or 1. Pixels without a value stay "
        "without a value, and infinite values stay infinite; in the luminance and lightness "
        "modes a pixel with such a channel has no brightness of its own, and each of its "
        "channels passes through the curve alone; in the modes of colour it stays as it is, and "
        "so does a pixel with a channel below 0 for Hue and Saturation, and one whose luminance is "
        "not between 0 and 1 for Relative chroma. A mono image, and an "
        "image with other than three channels, is treated channel by channel; for the lightness "
        "each sample counts as a grey, and Red, Green or Blue act on their channel where there "
        "are three or more and on every channel where there are fewer. A mono image has no "
        "colour, so a curve on a*, b*, Chroma, Relative chroma, Hue or Saturation refuses it.";
    declaration.credits = {
        detail::veralux_credit(CreditKind::idea, "VeraLux Curves", "lightness and chroma modes"),
        detail::siril_credit(CreditKind::idea, "range masking of the curves", "range of tones"),
        Credit{.kind = CreditKind::idea,
               .work = "parametric masks",
               .program = "darktable",
               .author = "the darktable project",
               .licence = "GPL-3.0-or-later",
               .address = "https://docs.darktable.org/usermanual/stable/en/darkroom/"
                          "masking-and-blending/masks/parametric/",
               .part = "range of tones"}};
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): pointwise, exact at stride 1 only.
    declaration.reduced_preview = ReducedPreview::exact;
    declaration.keeps_linearity = false;
    declaration.assumes_unit_range = true;
    // Every sample, or every pixel in the luminance mode, is mapped on its own.
    declaration.pointwise = true;
    // Blur needs neighbouring pixels. Paint paths refer to original image coordinates.
    declaration.measures_image_with = [](const ParameterSet& set) {
        return set.real("range_blur") > 0.0 || !set.text(mask_strokes_key).empty();
    };
    // The range is also set by the handles below the plot of the curves.
    declaration.folded_groups = {"Range"};
    // Bit-identical results; see curves.comp.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    declaration.fast_gpu = FastGpuImplementation{
        .tolerance = fast_curves_tolerance, .outlier_fraction = 0.0, .outweighs_copying = false};

    const std::vector<PointList> tone_examples{{{0.0, 0.0}, {0.25, 0.18}, {0.75, 0.82}, {1.0, 1.0}},
                                               {{0.0, 0.0}, {0.4, 0.5}, {1.0, 1.0}},
                                               {{0.05, 0.0}, {1.0, 1.0}}};
    // Stronger and weaker colour, symmetric about the grey at 0.5.
    const std::vector<PointList> opponent_examples{
        {{0.0, 0.0}, {0.4, 0.35}, {0.5, 0.5}, {0.6, 0.65}, {1.0, 1.0}},
        {{0.0, 0.0}, {0.4, 0.45}, {0.5, 0.5}, {0.6, 0.55}, {1.0, 1.0}}};
    const std::vector<PointList> strength_examples{{{0.0, 0.0}, {0.4, 0.5}, {1.0, 1.0}},
                                                   {{0.0, 0.0}, {0.5, 0.4}, {1.0, 1.0}}};
    // Greens turned towards cyan, and yellows towards red, both ends kept.
    const std::vector<PointList> hue_examples{{{0.0, 0.0}, {0.33, 0.4}, {1.0, 1.0}},
                                              {{0.0, 0.0}, {0.17, 0.12}, {1.0, 1.0}}};
    const auto list = [&](std::size_t index, std::string label, std::string help,
                          std::vector<PointList> examples) {
        return ParameterDeclaration{
            .identifier = std::string(targets[index].list),
            .label = std::move(label),
            .help = std::move(help),
            .kind = target_points(targets[index], std::move(examples)),
            .advanced = false,
        };
    };
    const std::string points_help =
        " From 2 to 16 points, each as input x and output y from 0 to 1, with x increasing from "
        "point to point; the straight line from 0,0 to 1,1 changes nothing.";
    declaration.parameters = {
        list(0, "RGB, every channel alike",
             "The curve of RGB: every colour channel passes through it alike (the one channel of "
             "a grey image); a contrast curve also makes colours stronger. A point above the "
             "straight line brightens, one below it darkens. With Acts on naming another target, "
             "the curve of that target." +
                 points_help,
             tone_examples),
        list(1, "Red channel",
             "The curve of the red channel alone; green and blue stay as they are." + points_help,
             tone_examples),
        list(2, "Green channel",
             "The curve of the green channel alone; red and blue stay as they are." + points_help,
             tone_examples),
        list(3, "Blue channel",
             "The curve of the blue channel alone; red and green stay as they are." + points_help,
             tone_examples),
        list(4, "Luminance, keep colour",
             "The curve of the luminance of each pixel; its channels are scaled together, so hue "
             "and saturation stay where no channel would go above white." +
                 points_help,
             tone_examples),
        list(5, "Lightness (CIE L*), keep colour",
             "The curve of the CIE lightness L* of each pixel (L* / 100 on both axes), "
             "brightness on a scale even to the eye; its colour, a* and b*, stays where no "
             "channel would leave 0 to 1." +
                 points_help,
             tone_examples),
        list(6, "a* (CIE), green to red",
             "The curve of the CIE a* of each pixel, from green (left) to red (right), as "
             "0.5 + a* / 256 on both axes with grey at 0.5: lifting the middle warms greys "
             "towards red, lowering it turns them green. Lightness and b* stay; a colour "
             "image only." +
                 points_help,
             opponent_examples),
        list(7, "b* (CIE), blue to yellow",
             "The curve of the CIE b* of each pixel, from blue (left) to yellow (right), as "
             "0.5 + b* / 256 on both axes with grey at 0.5: lifting the middle turns greys "
             "yellow, lowering it blue. Lightness and a* stay; a colour image only." +
                 points_help,
             opponent_examples),
        list(8, "Chroma (CIE C*), keep lightness",
             "The curve of how colourful each pixel looks, its CIE chroma C* (C* / 200 on both "
             "axes, 0 for grey), applied after a* and b*: above the straight line colours become "
             "stronger. Lightness and hue stay; a colour image only." +
                 points_help,
             strength_examples),
        list(9, "Relative chroma (CIE), keep lightness and hue",
             "The curve of how much of its possible colour each pixel has: its CIE chroma as a "
             "share of the most a colour of its lightness and hue can have within 0 to 1 (0 "
             "grey, 1 the purest such colour), applied after Chroma. Unlike Saturation it keeps "
             "the CIE hue as well as the lightness and cannot take a colour out of range; unlike "
             "Chroma it measures every colour against its own limit, so that a boost brings pale "
             "colours of every hue and lightness evenly towards their purest. Take Chroma for an "
             "even change of colour strength, this to fill colours up to their limit, "
             "Saturation for the saturation of HSV. Near black little colour fits, so dark pixels "
             "count as fairly colourful here too, less than for Saturation. A colour image only." +
                 points_help,
             strength_examples),
        list(10, "Hue (HSV), keep lightness",
             "The curve of the hue of HSV (H / 360 on both axes: 0 and 1 red, 1/3 green, 2/3 "
             "blue): a point above the straight line turns that hue towards the next round the "
             "circle. Saturation stays and the pixel keeps its CIE lightness; greys stay. Keep "
             "both ends of the curve at the same height, or hues next to red jump. A colour "
             "image only." +
                 points_help,
             hue_examples),
        list(11, "Saturation (HSV), keep lightness",
             "The curve of the saturation of HSV, how far a pixel is from grey relative to its "
             "brightest channel (0 grey, 1 a colour with a channel at 0), applied after Hue; hue "
             "stays and the pixel keeps its CIE lightness. Dark pixels count as saturated with "
             "little colour, so that it also strengthens colour noise in dark parts. A colour "
             "image only." +
                 points_help,
             strength_examples),
        // Akima by default; a stored set without this parameter, from before the choice
        // existed, keeps Monotone (stored_default).
        ParameterDeclaration{
            .identifier = "interpolation",
            .label = "Curve shape",
            .help = "How the curves run between their points, one shape for all: Akima (the "
                    "default), bending smoothly through every point and going slightly beyond "
                    "the points next to a peak or a valley; monotone, never beyond them; a cubic "
                    "spline, the smoothest, which swings furthest beyond them; or straight "
                    "lines from point to point. Settings stored without a curve shape keep "
                    "Monotone.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "monotone",
                                         .label = "Monotone",
                                         .help = "Never goes beyond the points: between two "
                                                 "points the curve only rises, only falls or "
                                                 "stays level. At a point higher or lower than "
                                                 "both its neighbours it turns sharply."},
                            // Labelled "Rounded" before; the identifier stays.
                            ChoiceOption{.identifier = "akima",
                                         .label = "Akima",
                                         .help = "The default: bends smoothly through every "
                                                 "point (Akima's interpolation) and may go a "
                                                 "little above a peak or below a valley next to "
                                                 "it; it never goes below 0 or above 1."},
                            ChoiceOption{.identifier = "spline",
                                         .label = "Cubic spline",
                                         .help = "The smoothest curve through the points (the "
                                                 "natural cubic spline): it bends without any "
                                                 "kink and swings furthest beyond the points, "
                                                 "most where they lie close together; it never "
                                                 "goes below 0 or above 1."},
                            ChoiceOption{.identifier = "linear",
                                         .label = "Linear",
                                         .help = "Straight lines from point to point, with a "
                                                 "corner at each point."},
                        },
                    .default_value = "akima",
                    .stored_default = "monotone"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "acts_on",
            .label = "Acts on",
            .help = "The target whose curve points gives: RGB unless given. Every target has a "
                    "list of its own (points for RGB, points_red to points_saturation for the "
                    "others), and one step applies all that are not the straight line. Settings "
                    "written before the targets had lists of their own name one curve this way, "
                    "such as Acts on Chroma with points; with another target than RGB named "
                    "here, RGB keeps the straight line and that target's own list must stay the "
                    "straight line.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            // Labelled "Each channel" before; the identifier stays.
                            ChoiceOption{.identifier = "each_channel",
                                         .label = "RGB",
                                         .help = "points is the curve of RGB: every channel "
                                                 "passes through it alike."},
                            ChoiceOption{.identifier = "red",
                                         .label = "Red",
                                         .help = "points is the curve of the red channel; "
                                                 "points_red stays straight."},
                            ChoiceOption{.identifier = "green",
                                         .label = "Green",
                                         .help = "points is the curve of the green channel; "
                                                 "points_green stays straight."},
                            ChoiceOption{.identifier = "blue",
                                         .label = "Blue",
                                         .help = "points is the curve of the blue channel; "
                                                 "points_blue stays straight."},
                            ChoiceOption{.identifier = "luminance",
                                         .label = "Luminance, keep colour",
                                         .help = "points is the curve of the luminance; "
                                                 "points_luminance stays straight."},
                            ChoiceOption{.identifier = "lightness",
                                         .label = "Lightness, keep colour",
                                         .help = "points is the curve of the CIE lightness L*; "
                                                 "points_lightness stays straight."},
                            ChoiceOption{.identifier = "lab_a",
                                         .label = "a*, green to red",
                                         .help = "points is the curve of the CIE a*; "
                                                 "points_lab_a stays straight."},
                            ChoiceOption{.identifier = "lab_b",
                                         .label = "b*, blue to yellow",
                                         .help = "points is the curve of the CIE b*; "
                                                 "points_lab_b stays straight."},
                            ChoiceOption{.identifier = "chroma",
                                         .label = "Chroma, keep lightness",
                                         .help = "points is the curve of the CIE chroma; "
                                                 "points_chroma stays straight."},
                            ChoiceOption{.identifier = "hue",
                                         .label = "Hue, keep lightness",
                                         .help = "points is the curve of the hue of HSV; "
                                                 "points_hue stays straight."},
                            ChoiceOption{.identifier = "saturation",
                                         .label = "Saturation, keep lightness",
                                         .help = "points is the curve of the saturation of "
                                                 "HSV; points_saturation stays straight."},
                            ChoiceOption{.identifier = "relative_chroma",
                                         .label = "Relative chroma, keep lightness and hue",
                                         .help = "points is the curve of the relative chroma; "
                                                 "points_relative_chroma stays straight."},
                        },
                    .default_value = "each_channel"},
            .advanced = false,
        },
        limit_parameter("range_lower", "Lower limit",
                        "Lower end of the tonal range on the horizontal axis. Raise it to "
                        "protect the shadows.",
                        0.0),
        limit_parameter("range_upper", "Upper limit",
                        "Upper end of the tonal range. Lower it to protect bright areas such as "
                        "star cores.",
                        1.0),
        ParameterDeclaration{
            .identifier = "range_softness",
            .label = "Softness",
            .help = "Width of the tonal transition at each limit. 0 gives a hard edge.",
            .kind = RealParameter{.default_value = 0.1,
                                  .minimum = 0.0,
                                  .maximum = 0.5,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
            .group = "Range",
        },
        ParameterDeclaration{
            .identifier = "range_inward",
            .label = "Inward softness",
            .help = "Fade inside the limits instead of extending the range. Each transition "
                    "covers at most half the range.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = false,
            .group = "Range",
        },
        ParameterDeclaration{
            .identifier = "range_blur",
            .label = "Gaussian blur",
            .help = "Smooth the range mask in the image before brush edits. Gaussian radius in "
                    "pixels, 0 to switch off or at least 0.3.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 50.0,
                                  .step = 0.5,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 1,
                                  .minimum_positive = 0.3},
            .advanced = false,
            .group = "Range",
        },
        ParameterDeclaration{
            .identifier = "range_source",
            .label = "Limit by",
            .help = "The value of each pixel that the limits apply to, measured before the "
                    "curves, one value for the whole pixel: the luminance by default, which for a "
                    "grey pixel is its value on the curve's horizontal axis. It need not be what "
                    "a curve acts on: a curve of Hue or Saturation limited by the lightness "
                    "changes the colours of the bright or the dark parts alone. The same choices "
                    "as Range Selection's Select by, measured on the samples as they are. A grey "
                    "image has one value per pixel, which every choice takes, except Saturation "
                    "(0 for grey).",
            .kind = ChoiceParameter{.options = detail::range_source_options(),
                                    .default_value = "luminance"},
            .advanced = false,
            .group = "Range",
        },
        ParameterDeclaration{
            .identifier = "range_invert",
            .label = "Invert Range",
            .help = "Reverses the range mask after blurring and before brush edits.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = false,
            .group = "Range",
        },
        mask_strokes_parameter("Range"),
    };
    return declaration;
}

/// Samples (or pixels, in the colour mode) per block of the parallel loop.
constexpr std::size_t block_size = std::size_t{1} << 15U;

/// The weights of R, G and B in the luminance, ITU-R BT.709-6, item 3.2.
constexpr std::array<double, 3> luminance_weights{0.2126, 0.7152, 0.0722};

/// The curve through the control points (see the top of this file): monotone, Akima's, the
/// natural cubic spline or straight lines.
class ToneCurve {
  public:
    ToneCurve(const PointList& points, PointCurve curve) {
        const std::size_t n = points.size();
        for (const Point& point : points) {
            x_.push_back(point.x);
            y_.push_back(point.y);
        }
        std::vector<double> h(n - 1);
        std::vector<double> s(n - 1);
        for (std::size_t i = 0; i + 1 < n; ++i) {
            h[i] = x_[i + 1] - x_[i];
            s[i] = (y_[i + 1] - y_[i]) / h[i];
        }
        const bool akima = curve == PointCurve::akima_cubic && n > 2;
        const bool spline = curve == PointCurve::natural_cubic && n > 2;
        const bool straight = curve == PointCurve::straight && n > 2;
        std::vector<double> slope(n);
        if (n == 2) {
            slope[0] = s[0];
            slope[1] = s[0];
        } else if (akima) {
            slope = akima_slopes(s);
        } else if (spline) {
            slope = natural_slopes(h, s);
        } else if (!straight) {
            for (std::size_t i = 1; i + 1 < n; ++i) {
                const double p = (s[i - 1] * h[i] + s[i] * h[i - 1]) / (h[i - 1] + h[i]);
                slope[i] = (sign(s[i - 1]) + sign(s[i])) *
                           std::min({std::abs(s[i - 1]), std::abs(s[i]), 0.5 * std::abs(p)});
            }
            slope[0] = end_slope(s[0], s[1], h[0], h[1]);
            slope[n - 1] = end_slope(s[n - 2], s[n - 3], h[n - 2], h[n - 3]);
        }
        // The Akima curve and the spline are limited to 0 to 1, or to the points where they lie
        // beyond; the monotone curve, the straight lines and the straight line of two points to
        // the two points of each piece.
        const bool limited = akima || spline;
        const auto [lowest, highest] = std::minmax_element(y_.begin(), y_.end());
        const double bottom = std::min(0.0, *lowest);
        const double top = std::max(1.0, *highest);
        // y = ((a dx + b) dx + c) dx + d on each piece, dx = v - x_i (Steffen, equations 2-5).
        for (std::size_t i = 0; i + 1 < n; ++i) {
            const double low = limited ? bottom : std::min(y_[i], y_[i + 1]);
            const double high = limited ? top : std::max(y_[i], y_[i + 1]);
            if (straight) {
                pieces_.push_back(Piece{.a = 0.0, .b = 0.0, .c = s[i], .low = low, .high = high});
                continue;
            }
            pieces_.push_back(Piece{.a = (slope[i] + slope[i + 1] - 2.0 * s[i]) / (h[i] * h[i]),
                                    .b = (3.0 * s[i] - 2.0 * slope[i] - slope[i + 1]) / h[i],
                                    .c = slope[i],
                                    .low = low,
                                    .high = high});
        }
        at_zero_ = within(0.0);
        at_one_ = within(1.0);
    }

    /// The value of the curve at v, in double precision.
    [[nodiscard]] double operator()(double v) const {
        if (std::isnan(v)) {
            return v;
        }
        if (v < 0.0) {
            return v + at_zero_;
        }
        if (v > 1.0) {
            return v + (at_one_ - 1.0);
        }
        return within(v);
    }

    /// Whether the curve is the straight line from (0, 0) to (1, 1), which changes nothing.
    [[nodiscard]] bool is_identity() const {
        return x_.size() == 2 && x_[0] == 0.0 && y_[0] == 0.0 && x_[1] == 1.0 && y_[1] == 1.0;
    }

    [[nodiscard]] std::size_t point_count() const noexcept { return x_.size(); }

    /// The curve as the constant buffer of curves.comp holds it: the doubles x, y, a, b, c, low,
    /// high, f(0), f(1) - 1 and the luminance weights, as words at the kernel's offsets.
    [[nodiscard]] std::vector<std::uint32_t> kernel_constants() const {
        constexpr std::size_t places = 16;
        std::vector<std::uint32_t> words(224, 0);
        const auto put = [&words](std::size_t word, double value) {
            const detail::Float64Words bits = detail::float64_words(value);
            words[word] = bits.low;
            words[word + 1] = bits.high;
        };
        for (std::size_t i = 0; i < x_.size(); ++i) {
            put(2 * i, x_[i]);
            put(2 * (places + i), y_[i]);
        }
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            put(64 + 2 * i, pieces_[i].a);
            put(94 + 2 * i, pieces_[i].b);
            put(124 + 2 * i, pieces_[i].c);
            put(154 + 2 * i, pieces_[i].low);
            put(184 + 2 * i, pieces_[i].high);
        }
        put(214, at_zero_);
        // As operator() computes it.
        put(216, at_one_ - 1.0);
        for (std::size_t c = 0; c < 3; ++c) {
            put(218 + 2 * c, luminance_weights[c]);
        }
        return words;
    }

    /// The largest absolute secant (y_(i+1) - y_i) / (x_(i+1) - x_i) of the pieces.
    [[nodiscard]] double steepest_secant() const {
        double steepest = 0.0;
        for (std::size_t i = 0; i + 1 < x_.size(); ++i) {
            steepest = std::max(steepest, std::abs((y_[i + 1] - y_[i]) / (x_[i + 1] - x_[i])));
        }
        return steepest;
    }

    /// Whether every piece keeps the bounds the error analysis of curves_fast.comp derives for
    /// Akima's curve with secants of at most fast_steepest_secant: |a| h^3 <= 26,
    /// |b| h^2 <= 43, |c| h <= 16 and a slope of at most |c| + 2 |b| h + 3 |a| h^2 <= 264 on the
    /// piece (h its width), so that the kernel's bound holds for it as well.
    [[nodiscard]] bool keeps_fast_bounds() const {
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            const double h = x_[i + 1] - x_[i];
            const double a = std::abs(pieces_[i].a);
            const double b = std::abs(pieces_[i].b);
            const double c = std::abs(pieces_[i].c);
            if (!(a * h * h * h <= 26.0 && b * h * h <= 43.0 && c * h <= 16.0 &&
                  c + 2.0 * b * h + 3.0 * a * h * h <= 264.0)) {
                return false;
            }
        }
        return true;
    }

    /// The curve as the constant buffer of curves_fast.comp holds it: x, y, a, b, c, low, high,
    /// f(0) and f(1) - 1 rounded to float, as words at the kernel's offsets.
    [[nodiscard]] std::vector<std::uint32_t> fast_kernel_constants() const {
        std::vector<std::uint32_t> words(109, 0);
        const auto put = [&words](std::size_t index, double value) {
            words[index] = std::bit_cast<std::uint32_t>(static_cast<float>(value));
        };
        for (std::size_t i = 0; i < x_.size(); ++i) {
            put(i, x_[i]);
            put(16 + i, y_[i]);
        }
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            put(32 + i, pieces_[i].a);
            put(47 + i, pieces_[i].b);
            put(62 + i, pieces_[i].c);
            put(77 + i, pieces_[i].low);
            put(92 + i, pieces_[i].high);
        }
        put(107, at_zero_);
        put(108, at_one_ - 1.0);
        return words;
    }

  private:
    struct Piece {
        double a;
        double b;
        double c;
        double low;
        double high;
    };

    static double sign(double value) { return value > 0.0 ? 1.0 : (value < 0.0 ? -1.0 : 0.0); }

    /// The slope at an end point from the secant s of its piece and s_next of the next one
    /// (Steffen, equations 26 and 27).
    static double end_slope(double s, double s_next, double h, double h_next) {
        const double p = s * (1.0 + h / (h + h_next)) - s_next * h / (h + h_next);
        if (p * s <= 0.0) {
            return 0.0;
        }
        if (std::abs(p) > 2.0 * std::abs(s)) {
            return 2.0 * s;
        }
        return p;
    }

    /// The slopes at the points by Akima's rule, from the secants s of three or more points
    /// (see the top of this file).
    static std::vector<double> akima_slopes(const std::vector<double>& s) {
        // Steeper secants come only from points closer together than 10^-150.
        constexpr double steepest = 0x1p500;
        const std::size_t pieces = s.size();
        // The secants with Akima's two more on either side: m[k + 2] is the secant s_k.
        std::vector<double> m(pieces + 4);
        for (std::size_t k = 0; k < pieces; ++k) {
            m[k + 2] = std::clamp(s[k], -steepest, steepest);
        }
        m[1] = 2.0 * m[2] - m[3];
        m[0] = 2.0 * m[1] - m[2];
        m[pieces + 2] = 2.0 * m[pieces + 1] - m[pieces];
        m[pieces + 3] = 2.0 * m[pieces + 2] - m[pieces + 1];
        std::vector<double> slope(pieces + 1);
        for (std::size_t i = 0; i <= pieces; ++i) {
            // Point i lies between the secants m[i + 1] (left) and m[i + 2] (right); each is
            // weighted by how much the secants on the other side change.
            const double left_weight = std::abs(m[i + 3] - m[i + 2]);
            const double right_weight = std::abs(m[i + 1] - m[i]);
            const double total = left_weight + right_weight;
            const double share = total > 0.0 ? right_weight / total : 0.5;
            slope[i] = m[i + 1] + share * (m[i + 2] - m[i + 1]);
        }
        return slope;
    }

    /// The slopes at the points of the natural cubic spline, from the widths h and secants s of
    /// three or more points (see the top of this file): the tridiagonal system with the widths
    /// as factors, by the Thomas algorithm.
    static std::vector<double> natural_slopes(const std::vector<double>& h,
                                              const std::vector<double>& s) {
        // As for Akima's slopes: steeper secants come only from points closer than 10^-150.
        constexpr double steepest = 0x1p500;
        const std::size_t n = h.size() + 1;
        std::vector<double> secant(s.size());
        for (std::size_t k = 0; k < s.size(); ++k) {
            secant[k] = std::clamp(s[k], -steepest, steepest);
        }
        // Row i: below[i] t_(i-1) + diagonal[i] t_i + above[i] t_(i+1) = right[i].
        std::vector<double> below(n, 0.0);
        std::vector<double> diagonal(n);
        std::vector<double> above(n, 0.0);
        std::vector<double> right(n);
        diagonal[0] = 2.0;
        above[0] = 1.0;
        right[0] = 3.0 * secant[0];
        for (std::size_t i = 1; i + 1 < n; ++i) {
            below[i] = h[i];
            diagonal[i] = 2.0 * (h[i - 1] + h[i]);
            above[i] = h[i - 1];
            right[i] = 3.0 * (h[i] * secant[i - 1] + h[i - 1] * secant[i]);
        }
        below[n - 1] = 1.0;
        diagonal[n - 1] = 2.0;
        right[n - 1] = 3.0 * secant[n - 2];
        for (std::size_t i = 1; i < n; ++i) {
            const double factor = below[i] / diagonal[i - 1];
            diagonal[i] -= factor * above[i - 1];
            right[i] -= factor * right[i - 1];
        }
        std::vector<double> slope(n);
        slope[n - 1] = right[n - 1] / diagonal[n - 1];
        for (std::size_t i = n - 1; i-- > 0;) {
            slope[i] = (right[i] - above[i] * slope[i + 1]) / diagonal[i];
        }
        return slope;
    }

    /// The curve at v within 0 to 1.
    [[nodiscard]] double within(double v) const {
        if (v <= x_.front()) {
            return y_.front();
        }
        if (v >= x_.back()) {
            return y_.back();
        }
        // The piece whose left point is the last one at or left of v.
        const auto next = std::upper_bound(x_.begin(), x_.end(), v);
        const auto i = static_cast<std::size_t>(next - x_.begin()) - 1;
        const Piece& piece = pieces_[i];
        const double dx = v - x_[i];
        const double value = ((piece.a * dx + piece.b) * dx + piece.c) * dx + y_[i];
        return std::clamp(value, piece.low, piece.high);
    }

    std::vector<double> x_;
    std::vector<double> y_;
    std::vector<Piece> pieces_;
    double at_zero_ = 0.0;
    double at_one_ = 1.0;
};

/// The three channels of a pixel after the curve in the colour mode (see the top of this file).
std::array<double, 3> colour_pixel(const ToneCurve& curve, const std::array<double, 3>& in,
                                   bool /*approximate*/) {
    const double y =
        luminance_weights[0] * in[0] + luminance_weights[1] * in[1] + luminance_weights[2] * in[2];
    if (!std::isfinite(y)) {
        // NaN or an infinite channel: no luminance, each channel alone.
        return {curve(in[0]), curve(in[1]), curve(in[2])};
    }
    const double target = curve(y);
    if (!(y > 0.0)) {
        const double shift = target - y;
        return {in[0] + shift, in[1] + shift, in[2] + shift};
    }
    const double factor = target / y;
    std::array<double, 3> out{in[0] * factor, in[1] * factor, in[2] * factor};
    const double white = std::max({1.0, in[0], in[1], in[2]});
    const double brightest = std::max({out[0], out[1], out[2]});
    if (brightest > white && target <= white) {
        // Towards the grey of luminance target, just far enough that no channel exceeds white.
        const double keep = (white - target) / (brightest - target);
        for (double& channel : out) {
            channel = target + keep * (channel - target);
        }
    }
    return out;
}

/// Whether the mode needs the colour of a pixel of three channels: a grey image has none.
bool needs_colour(Mode mode) {
    return mode == Mode::chroma || mode == Mode::lab_a || mode == Mode::lab_b ||
           mode == Mode::hue || mode == Mode::saturation || mode == Mode::relative_chroma;
}

/// Whether the mode runs on the CPU in compute_on_gpu (see the top of this file).
bool on_the_cpu(Mode mode) { return mode == Mode::lightness || needs_colour(mode); }

/// The channel of a single-channel mode, or nothing.
std::optional<std::size_t> single_channel(Mode mode) {
    switch (mode) {
    case Mode::red:
        return 0;
    case Mode::green:
        return 1;
    case Mode::blue:
        return 2;
    default:
        return std::nullopt;
    }
}

/// The scale of the chroma on the curve's axes: x = C* / chroma_scale, as the colour space lch of
/// Channels gives the chroma as a component.
constexpr double chroma_scale = detail::lch_chroma_scale;

/// The scale of a* and b* on the curve's axes: x = 0.5 + a* / opponent_scale, as the colour space
/// lab of Channels gives them as components.
constexpr double opponent_scale = detail::lab_opponent_scale;

/// Most halvings of the interval of the factor of a* and b* in the range rule: enough to
/// reach the resolution of a double from any factor.
constexpr int bisection_steps = 1100;

/// How far, relative to the width of the range, a colour may lie outside it by the rounding of
/// the conversions there and back (units in the last place of a double, multiplied by the
/// slopes of f^-1 and of the matrices) and still count as inside; it is then put on the limit.
constexpr double rounding_slack = 1e-12;

/// Where an approximation is enough (ExecutionContext::approximate), the width of the interval of
/// the factor at which the range rule's bisection stops, relative to the factor: below what a
/// float sample resolves.
constexpr double approximate_resolution = 0x1p-26;

/// The CIE lightness L* of f(Y / Yn).
double lightness_of(double fy) { return 116.0 * fy - 16.0; }

/// The CIE chroma C* of f(X / Xn), f(Y / Yn) and f(Z / Zn).
double chroma_of(double fx, double fy, double fz) {
    return std::hypot(500.0 * (fx - fy), 200.0 * (fy - fz));
}

/// A sample taken as a grey in the lightness mode (see the top of this file): the sample of the
/// grey whose L* is the curve's value at the grey's.
double grey_lightness_sample(const ToneCurve& curve, double v) {
    if (!std::isfinite(v)) {
        return curve(v);
    }
    const double lightness = lightness_of(detail::lab_f(detail::srgb_decode(v)));
    const double new_lightness = 100.0 * curve(lightness / 100.0);
    if (new_lightness == lightness) {
        return v;
    }
    return detail::srgb_encode(detail::lab_f_inverse((new_lightness + 16.0) / 116.0));
}

/// A colour of L*a*b* as f(Y / Yn) = fy with the luminance y and the opponent parts of f(X / Xn)
/// and f(Z / Zn) scaled by a factor: fx = fy + factor dx, fz = fy + factor dz.
struct ScaledColour {
    double fy;
    double y;
    double dx;
    double dz;

    /// Its linear RGB with the factor.
    [[nodiscard]] std::array<double, 3> linear(double factor) const {
        return detail::linear_of_xyz(detail::lab_f_inverse(fy + factor * dx), y,
                                     detail::lab_f_inverse(fy + factor * dz));
    }
};

/// A colour of L*a*b* as f(Y / Yn) = fy with the luminance y whose opponent parts of f(X / Xn)
/// and f(Z / Zn) move from those of one colour (factor 0) to those of another (factor 1); a part
/// that is the same in both stays exactly.
struct MovedColour {
    double fy;
    double y;
    double from_dx;
    double from_dz;
    double to_dx;
    double to_dz;

    [[nodiscard]] static double between(double from, double to, double factor) {
        return from == to ? from : (1.0 - factor) * from + factor * to;
    }

    /// Its linear RGB with the factor.
    [[nodiscard]] std::array<double, 3> linear(double factor) const {
        return detail::linear_of_xyz(detail::lab_f_inverse(fy + between(from_dx, to_dx, factor)), y,
                                     detail::lab_f_inverse(fy + between(from_dz, to_dz, factor)));
    }
};

/// The colour with the factor, or where that leaves the range low to high in linear RGB, with
/// the factor lowered just as far as the range needs (see the top of this file), encoded. good
/// is a factor whose colour lies in the range: for a ScaledColour 1 for the pixel as it is, 0
/// for its grey; for a MovedColour 0.
template <typename Colour>
std::array<double, 3> encoded_within(const Colour& colour, double factor, double good, double low,
                                     double high, bool approximate = false) {
    // A colour outside by no more than the rounding of the conversions counts as inside, so that
    // a pixel on the edge of the range, as it is, stays there.
    const double slack = rounding_slack * (high - low);
    const auto inside = [low, high, slack](const std::array<double, 3>& linear) {
        return std::all_of(linear.begin(), linear.end(), [low, high, slack](double v) {
            return v >= low - slack && v <= high + slack;
        });
    };
    std::array<double, 3> linear = colour.linear(factor);
    if (!inside(linear)) {
        double bad = factor;
        // An approximation (ExecutionContext::approximate) stops at the resolution of a float
        // sample, about half the steps.
        const double enough =
            approximate ? approximate_resolution * std::max({1.0, std::abs(good), std::abs(bad)})
                        : 0.0;
        for (int step = 0; step < bisection_steps; ++step) {
            const double middle = 0.5 * (good + bad);
            if (middle == good || middle == bad || std::abs(bad - good) <= enough) {
                break;
            }
            (inside(colour.linear(middle)) ? good : bad) = middle;
        }
        linear = colour.linear(good);
    }
    // What rounding leaves outside goes on the limit.
    for (double& value : linear) {
        value = std::clamp(value, low, high);
    }
    return {detail::srgb_encode(linear[0]), detail::srgb_encode(linear[1]),
            detail::srgb_encode(linear[2])};
}

/// The three channels of a pixel after the curve in the lightness mode.
std::array<double, 3> lightness_pixel(const ToneCurve& curve, const std::array<double, 3>& in,
                                      bool approximate) {
    if (!std::isfinite(in[0]) || !std::isfinite(in[1]) || !std::isfinite(in[2])) {
        // No lightness: each sample alone, as a grey.
        return {grey_lightness_sample(curve, in[0]), grey_lightness_sample(curve, in[1]),
                grey_lightness_sample(curve, in[2])};
    }
    const double r = detail::srgb_decode(in[0]);
    const double g = detail::srgb_decode(in[1]);
    const double b = detail::srgb_decode(in[2]);
    const auto [fx, fy, fz] = detail::lab_f_of_linear(r, g, b);
    const double lightness = lightness_of(fy);
    const double new_lightness = 100.0 * curve(lightness / 100.0);
    if (new_lightness == lightness) {
        return in;
    }
    // a* and b* stay (factor 1): f(X) and f(Z) move with f(Y). The grey of the new lightness
    // (factor 0) lies in the range, which reaches to its luminance.
    const double new_fy = (new_lightness + 16.0) / 116.0;
    const double y = detail::lab_f_inverse(new_fy);
    return encoded_within(ScaledColour{.fy = new_fy, .y = y, .dx = fx - fy, .dz = fz - fy}, 1.0,
                          0.0, std::min({0.0, r, g, b, y}), std::max({1.0, r, g, b, y}),
                          approximate);
}

/// The three channels of a pixel after the curve in the chroma mode.
std::array<double, 3> chroma_pixel(const ToneCurve& curve, const std::array<double, 3>& in,
                                   bool approximate) {
    if (!std::isfinite(in[0]) || !std::isfinite(in[1]) || !std::isfinite(in[2])) {
        return in;
    }
    const double r = detail::srgb_decode(in[0]);
    const double g = detail::srgb_decode(in[1]);
    const double b = detail::srgb_decode(in[2]);
    const auto [fx, fy, fz] = detail::lab_f_of_linear(r, g, b);
    const double chroma = chroma_of(fx, fy, fz);
    if (!(chroma > 0.0)) {
        // A grey: no hue to keep.
        return in;
    }
    const double new_chroma = chroma_scale * curve(chroma / chroma_scale);
    if (new_chroma == chroma) {
        return in;
    }
    // a* and b* scaled by k keep their angle; Y, so L*, stays as it is. A higher chroma is
    // lowered towards the pixel's own (factor 1), a lower one towards grey (factor 0); both lie
    // in the range.
    const double k = new_chroma / chroma;
    const double y = detail::through_green(detail::srgb_to_xyz[1], r, g, b);
    return encoded_within(ScaledColour{.fy = fy, .y = y, .dx = fx - fy, .dz = fz - fy}, k,
                          k > 1.0 ? 1.0 : 0.0, std::min({0.0, r, g, b}), std::max({1.0, r, g, b}),
                          approximate);
}

/// The three channels of a pixel after the curve in the mode a* (b_axis false) or b*.
std::array<double, 3> opponent_pixel(const ToneCurve& curve, const std::array<double, 3>& in,
                                     bool b_axis, bool approximate) {
    if (!std::isfinite(in[0]) || !std::isfinite(in[1]) || !std::isfinite(in[2])) {
        return in;
    }
    const double r = detail::srgb_decode(in[0]);
    const double g = detail::srgb_decode(in[1]);
    const double b = detail::srgb_decode(in[2]);
    const auto [fx, fy, fz] = detail::lab_f_of_linear(r, g, b);
    const double value = b_axis ? 200.0 * (fy - fz) : 500.0 * (fx - fy);
    const double new_value = opponent_scale * (curve(0.5 + value / opponent_scale) - 0.5);
    if (new_value == value) {
        return in;
    }
    // From the pixel itself (factor 0, in the range) towards the new value of the one axis; the
    // other axis and Y, so L*, stay.
    const double y = detail::through_green(detail::srgb_to_xyz[1], r, g, b);
    const double dx = fx - fy;
    const double dz = fz - fy;
    const MovedColour colour{.fy = fy,
                             .y = y,
                             .from_dx = dx,
                             .from_dz = dz,
                             .to_dx = b_axis ? dx : new_value / 500.0,
                             .to_dz = b_axis ? -new_value / 200.0 : dz};
    return encoded_within(colour, 1.0, 0.0, std::min({0.0, r, g, b}), std::max({1.0, r, g, b}),
                          approximate);
}

std::array<double, 3> lab_a_pixel(const ToneCurve& curve, const std::array<double, 3>& in,
                                  bool approximate) {
    return opponent_pixel(curve, in, false, approximate);
}

std::array<double, 3> lab_b_pixel(const ToneCurve& curve, const std::array<double, 3>& in,
                                  bool approximate) {
    return opponent_pixel(curve, in, true, approximate);
}

/// Steps of Newton's method that bring_back_lightness takes at most; it ends long before, as the
/// interval around the solution shrinks to the resolution of a double.
constexpr int lightness_steps = 200;

/// The luminance Y of the samples (sRGB-encoded) multiplied by m, and its derivative in m.
std::pair<double, double> scaled_luminance(const std::array<double, 3>& samples, double m) {
    const auto& row = detail::srgb_to_xyz[1];
    std::array<double, 3> linear{};
    std::array<double, 3> slope{};
    for (std::size_t c = 0; c < 3; ++c) {
        const double v = m * samples[c];
        if (v <= 0.04045) {
            linear[c] = v / 12.92;
            slope[c] = samples[c] / 12.92;
        } else {
            const double base = (v + 0.055) / 1.055;
            const double power = std::pow(base, 1.4);
            linear[c] = power * base;
            slope[c] = samples[c] * 2.4 / 1.055 * power;
        }
    }
    return {detail::through_green(row, linear[0], linear[1], linear[2]),
            row.red * slope[0] + row.green * slope[1] + row.blue * slope[2]};
}

/// The samples (sRGB-encoded, at least 0, not all 0) multiplied by the factor m that gives them
/// the luminance y > 0 (see the top of this file): Newton's method within an interval that holds
/// the solution.
std::array<double, 3> with_luminance(const std::array<double, 3>& samples, double y) {
    double low = 0.0;
    double high = 1.0;
    while (scaled_luminance(samples, high).first < y && high < 0x1p1000) {
        low = high;
        high *= 2.0;
    }
    double m = high;
    for (int step = 0; step < lightness_steps; ++step) {
        const auto [value, slope] = scaled_luminance(samples, m);
        if (value == y) {
            break;
        }
        (value < y ? low : high) = m;
        double next = m - (value - y) / slope;
        if (!(next > low && next < high)) {
            next = 0.5 * (low + high);
        }
        if (next == m || next == low || next == high) {
            break;
        }
        m = next;
    }
    return {m * samples[0], m * samples[1], m * samples[2]};
}

/// The pixel of the samples shifted (H and S changed in HSV) with the CIE lightness of the pixel
/// in, by the rules of the top of this file.
std::array<double, 3> with_lightness_of(const std::array<double, 3>& in,
                                        const std::array<double, 3>& shifted, bool approximate) {
    const double r = detail::srgb_decode(in[0]);
    const double g = detail::srgb_decode(in[1]);
    const double b = detail::srgb_decode(in[2]);
    const double y = detail::through_green(detail::srgb_to_xyz[1], r, g, b);
    const double top = std::max({1.0, in[0], in[1], in[2]});
    if (!(std::max({shifted[0], shifted[1], shifted[2]}) > 0.0) || !(y > 0.0)) {
        // Black, which has no colour to scale; a pixel with S > 0 has V > 0 and Y > 0.
        return in;
    }
    std::array<double, 3> out = with_luminance(shifted, y);
    const double brightest = std::max({out[0], out[1], out[2]});
    if (brightest <= top * (1.0 + rounding_slack)) {
        for (double& value : out) {
            value = std::clamp(value, 0.0, top);
        }
        return out;
    }
    // Beyond the range: the a* and b* of the new colour with the pixel's own L*, and the chroma
    // lowered towards the grey just as far as the range needs.
    const auto [fx, fy, fz] = detail::lab_f_of_linear(
        detail::srgb_decode(out[0]), detail::srgb_decode(out[1]), detail::srgb_decode(out[2]));
    const double own_fy = detail::lab_f(y);
    return encoded_within(ScaledColour{.fy = own_fy, .y = y, .dx = fx - fy, .dz = fz - fy}, 1.0,
                          0.0, std::min({0.0, r, g, b}), std::max({1.0, r, g, b}), approximate);
}

/// The three channels of a pixel after the curve in the mode hue (hue true) or saturation.
std::array<double, 3> hsv_pixel(const ToneCurve& curve, const std::array<double, 3>& in, bool hue,
                                bool approximate) {
    for (const double sample : in) {
        if (!std::isfinite(sample) || sample < 0.0) {
            // Not described by HSV.
            return in;
        }
    }
    const auto [h, s, v] = detail::hsv_from_rgb(in[0], in[1], in[2]);
    if (!(s > 0.0)) {
        // A grey: no hue.
        return in;
    }
    double new_h = h;
    double new_s = s;
    if (hue) {
        new_h = detail::turn_fraction(curve(h));
        if (new_h == h) {
            return in;
        }
    } else {
        new_s = curve(s);
        if (new_s == s) {
            return in;
        }
    }
    return with_lightness_of(in, detail::rgb_from_hsv(new_h, new_s, v), approximate);
}

std::array<double, 3> hue_pixel(const ToneCurve& curve, const std::array<double, 3>& in,
                                bool approximate) {
    return hsv_pixel(curve, in, true, approximate);
}

std::array<double, 3> saturation_pixel(const ToneCurve& curve, const std::array<double, 3>& in,
                                       bool approximate) {
    return hsv_pixel(curve, in, false, approximate);
}

/// Steps out from the grey in which largest_chroma looks for the first colour beyond the range:
/// a part of the line beyond it narrower than chroma_scale / chroma_steps may be stepped over.
constexpr int chroma_steps = 32;

/// Whether linear samples lie within 0 to 1, up to the rounding of the conversions.
bool within_unit(const std::array<double, 3>& linear) {
    return std::all_of(linear.begin(), linear.end(),
                       [](double v) { return v >= -rounding_slack && v <= 1.0 + rounding_slack; });
}

/// The largest chroma C* up to which the colours with f(Y / Yn) = fy, the luminance y
/// (0 < y < 1) and the hue of the opponent parts (dx, dz) of f(X / Xn) and f(Z / Zn) per unit of
/// chroma have linear samples within 0 to 1 (see the top of this file): where the line of that
/// lightness and hue from the grey first leaves the range, found in steps of
/// chroma_scale / chroma_steps and then by bisection to the resolution of a double.
double largest_chroma(double fy, double y, double dx, double dz) {
    const ScaledColour colour{.fy = fy, .y = y, .dx = dx, .dz = dz};
    const auto inside = [&colour](double chroma) { return within_unit(colour.linear(chroma)); };
    // The grey lies within; every colour of chroma_scale lies beyond (sRGB reaches about 134).
    constexpr double step = chroma_scale / chroma_steps;
    double good = 0.0;
    while (inside(good + step) && good < 0x1p20) {
        good += step;
    }
    double bad = good + step;
    for (int halving = 0; halving < bisection_steps; ++halving) {
        const double middle = 0.5 * (good + bad);
        if (middle == good || middle == bad) {
            break;
        }
        (inside(middle) ? good : bad) = middle;
    }
    return good;
}

/// The relative chroma of a pixel of linear samples r, g, b, its colour of L*a*b*
/// (f(X / Xn), f(Y / Yn), f(Z / Zn)), luminance y and chroma C* > 0 (see the top of this file),
/// with the largest chroma at its lightness and hue; nothing where the luminance is not between
/// 0 and 1, which leaves no colour within the range. A pixel within the range beyond the place
/// where the line from the grey leaves it is that largest chroma itself.
std::optional<std::pair<double, double>> relative_chroma_of(const std::array<double, 3>& linear,
                                                            double fx, double fy, double fz,
                                                            double y, double chroma) {
    if (!(y > 0.0 && y < 1.0)) {
        return std::nullopt;
    }
    double most = largest_chroma(fy, y, (fx - fy) / chroma, (fz - fy) / chroma);
    if (chroma > most && within_unit(linear)) {
        most = chroma;
    }
    if (!(most > 0.0)) {
        return std::nullopt;
    }
    return std::pair{chroma / most, most};
}

/// The three channels of a pixel after the curve in the mode relative_chroma.
std::array<double, 3> relative_chroma_pixel(const ToneCurve& curve, const std::array<double, 3>& in,
                                            bool approximate) {
    if (!std::isfinite(in[0]) || !std::isfinite(in[1]) || !std::isfinite(in[2])) {
        return in;
    }
    const double r = detail::srgb_decode(in[0]);
    const double g = detail::srgb_decode(in[1]);
    const double b = detail::srgb_decode(in[2]);
    const auto [fx, fy, fz] = detail::lab_f_of_linear(r, g, b);
    const double chroma = chroma_of(fx, fy, fz);
    if (!(chroma > 0.0)) {
        // A grey: no hue to keep.
        return in;
    }
    const double y = detail::through_green(detail::srgb_to_xyz[1], r, g, b);
    const auto relative = relative_chroma_of({r, g, b}, fx, fy, fz, y, chroma);
    if (!relative) {
        return in;
    }
    const auto [share, most] = *relative;
    const double new_share = curve(share);
    if (new_share == share) {
        return in;
    }
    // As for the chroma: a* and b* scaled by k, Y kept; a new chroma up to the largest lies in
    // the range, and the rule of the range catches the rounding and the pixels beyond it.
    const double k = new_share * most / chroma;
    return encoded_within(ScaledColour{.fy = fy, .y = y, .dx = fx - fy, .dz = fz - fy}, k,
                          k > 1.0 ? 1.0 : 0.0, std::min({0.0, r, g, b}), std::max({1.0, r, g, b}),
                          approximate);
}

/// The function of a mode that maps a pixel of three channels as a whole; null for the modes
/// that map each sample alone.
/// approximate: the range rule may stop at the resolution of a float (encoded_within).
using PixelFunction = std::array<double, 3> (*)(const ToneCurve&, const std::array<double, 3>&,
                                                bool approximate);
PixelFunction pixel_function(Mode mode) {
    switch (mode) {
    case Mode::luminance:
        return colour_pixel;
    case Mode::lightness:
        return lightness_pixel;
    case Mode::chroma:
        return chroma_pixel;
    case Mode::lab_a:
        return lab_a_pixel;
    case Mode::lab_b:
        return lab_b_pixel;
    case Mode::hue:
        return hue_pixel;
    case Mode::saturation:
        return saturation_pixel;
    case Mode::relative_chroma:
        return relative_chroma_pixel;
    case Mode::each_channel:
    case Mode::red:
    case Mode::green:
    case Mode::blue:
        break;
    }
    return nullptr;
}

/// What a mode that needs colour changes, for the sentence that refuses a grey image.
std::string colour_mode_text(Mode mode) {
    switch (mode) {
    case Mode::lab_a:
        return "a*, green to red needs a colour image of three channels: it changes the balance "
               "of green and red";
    case Mode::lab_b:
        return "b*, blue to yellow needs a colour image of three channels: it changes the "
               "balance of blue and yellow";
    case Mode::hue:
        return "Hue, keep lightness needs a colour image of three channels: it changes the hue "
               "of the pixels";
    case Mode::saturation:
        return "Saturation, keep lightness needs a colour image of three channels: it changes "
               "how saturated the pixels are";
    case Mode::relative_chroma:
        return "Relative chroma, keep lightness and hue needs a colour image of three channels: "
               "it changes how colourful the pixels are against the most their colour allows";
    default:
        break;
    }
    return "Chroma, keep lightness needs a colour image of three channels: it changes how "
           "colourful the pixels are";
}

/// The index in targets of the target the option of acts_on names.
std::size_t target_of_option(const std::string& option) {
    for (std::size_t i = 0; i < targets.size(); ++i) {
        if (targets[i].option == option) {
            return i;
        }
    }
    return 0;
}

/// The points of every target, in the order of targets: their own lists, but where acts_on names
/// a target other than RGB, points gives that target's curve and RGB keeps the straight line.
std::array<PointList, 12> target_points_of(const ParameterSet& parameters) {
    std::array<PointList, 12> points;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        points[i] = parameters.points(targets[i].list);
    }
    const std::size_t named = target_of_option(parameters.choice("acts_on"));
    if (named != 0) {
        points[named] = points[0];
        points[0] = PointList{{0.0, 0.0}, {1.0, 1.0}};
    }
    return points;
}

/// One curve of a step: its mode and the curve.
struct Stage {
    Mode mode;
    ToneCurve curve;
};

/// The curves of the parameters that change something, in the order of application; empty
/// where every curve is the straight line.
std::vector<Stage> stages_of(const ParameterSet& parameters, PointCurve shape) {
    const std::array<PointList, 12> points = target_points_of(parameters);
    std::vector<Stage> stages;
    for (const std::size_t index : application_order) {
        ToneCurve curve(points[index], shape);
        if (!curve.is_identity()) {
            stages.push_back(Stage{.mode = targets[index].mode, .curve = std::move(curve)});
        }
    }
    return stages;
}

/// Map a sample independently. A round trip through double can quiet a signalling NaN,
/// depending on which conversions the compiler elides. Keep its bits in both paths.
float curve_sample(const ToneCurve& curve, float sample, Mode mode) {
    if (std::isnan(sample)) {
        return sample;
    }
    const auto v = static_cast<double>(sample);
    return detail::float_result(mode == Mode::lightness ? grey_lightness_sample(curve, v)
                                                         : curve(v));
}

/// A pixel of three channels after one curve, rounded to floats, as a step of that curve alone
/// gives it.
std::array<float, 3> stage_pixel(const Stage& stage, const std::array<float, 3>& in,
                                 bool approximate) {
    std::array<float, 3> out = in;
    if (const std::optional<std::size_t> channel = single_channel(stage.mode)) {
        out[*channel] = curve_sample(stage.curve, in[*channel], stage.mode);
        return out;
    }
    const PixelFunction pixel = pixel_function(stage.mode);
    if (pixel == nullptr) {
        for (float& value : out) {
            value = curve_sample(stage.curve, value, stage.mode);
        }
        return out;
    }
    const std::array<double, 3> result =
        pixel(stage.curve,
              {static_cast<double>(in[0]), static_cast<double>(in[1]), static_cast<double>(in[2])},
              approximate);
    for (std::size_t c = 0; c < 3; ++c) {
        out[c] = detail::float_result(result[c]);
    }
    return out;
}

/// A sample of channel c of an image of channels other than three after one curve, as a step of
/// that curve alone gives it; the modes of colour do not take such images.
float stage_sample(const Stage& stage, std::size_t c, std::size_t channels, float in) {
    if (const std::optional<std::size_t> channel = single_channel(stage.mode);
        channel && channels >= 3 && c != *channel) {
        return in;
    }
    return curve_sample(stage.curve, in, stage.mode);
}

/// The range of a step and the value it reads (see the top of this file).
struct Limit {
    detail::RangeSource source = detail::RangeSource::luminance;
    ToneRange range;
};

Limit limit_of(const ParameterSet& parameters) {
    return Limit{.source = detail::range_source_named(parameters.choice("range_source")),
                 .range = tone_range_of(range_parameters, parameters).effective()};
}

/// The share of the progress of a step with a range that its curves take; the mix takes the
/// rest.
constexpr double curves_share = 0.8;

class Curves final : public Process {
  public:
    Curves() : Process(curves_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        const std::size_t named = target_of_option(parameters.choice("acts_on"));
        const PointList straight{{0.0, 0.0}, {1.0, 1.0}};
        if (named != 0 && parameters.points(targets[named].list) != straight) {
            const std::string list(targets[named].list);
            return list + " must stay the straight line while acts_on is " +
                   std::string(targets[named].option) + ": points gives that curve then. Give " +
                   "the curve in " + list + " alone, or in points with acts_on.";
        }
        const double lower = parameters.real("range_lower");
        const double upper = parameters.real("range_upper");
        if (lower > upper) {
            return "Lower limit of the range (" + detail::shortest_real_text(lower) +
                   ") must not be above its Upper limit (" + detail::shortest_real_text(upper) +
                   ").";
        }
        return mask_strokes_problem(parameters.text(mask_strokes_key));
    }

    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override {
        if (size.channels == 3) {
            return std::nullopt;
        }
        for (const Stage& stage : stages_of(parameters, shape_of(parameters))) {
            if (needs_colour(stage.mode)) {
                return colour_mode_text(stage.mode) + ", and this image has " +
                       std::to_string(size.channels) +
                       (size.channels == 1 ? " channel, a grey image without colour."
                                           : " channels.");
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const std::vector<Stage> stages = stages_of(parameters, shape_of(parameters));
        const Limit limit = limit_of(parameters);
        const auto& strokes = parameters.text(mask_strokes_key);
        if (stages.empty() || (!limit.range.limits() && strokes.empty())) {
            return compute_curves(input, stages, context);
        }
        Image output = compute_curves(input, stages, context.part(0.0, curves_share));
        detail::apply_tone_range(input, output, limit.source, limit.range,
                                 context.part(curves_share, 1.0), strokes);
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        const std::vector<Stage> stages = stages_of(parameters, shape_of(parameters));
        if (std::any_of(stages.begin(), stages.end(),
                        [](const Stage& stage) { return on_the_cpu(stage.mode); })) {
            // On the CPU (see the top of this file).
            context.report_processor();
            return compute(input, parameters, context);
        }
        const Limit limit = limit_of(parameters);
        const auto& strokes = parameters.text(mask_strokes_key);
        if (stages.empty() || (!limit.range.limits() && strokes.empty())) {
            return curves_on_gpu(input, stages, context);
        }
        if (limit.range.blur == 0.0 && strokes.empty() && stages.size() == 1 &&
            limit.source != detail::RangeSource::lightness) {
            // The kernel mixes as it goes.
            return run_exact(input, stages.front().mode, stages.front().curve, context, &limit);
        }
        Image output = curves_on_gpu(input, stages, context.part(0.0, curves_share));
        detail::apply_tone_range(input, output, limit.source, limit.range,
                                 context.part(curves_share, 1.0), strokes);
        return output;
    }

    [[nodiscard]] Image compute_fast_on_gpu(const Image& input, const ParameterSet& parameters,
                                            const ExecutionContext& context) const override {
        const PointCurve shape = shape_of(parameters);
        const std::vector<Stage> stages = stages_of(parameters, shape);
        if (stages.size() != 1) {
            return compute_on_gpu(input, parameters, context);
        }
        const ToneCurve& curve = stages.front().curve;
        // Only the mode "RGB" (each_channel), and the modes that come to the same for the image.
        const Mode mode = stages.front().mode;
        const bool every_channel = mode == Mode::each_channel ||
                                   (input.channels() != 3 && mode == Mode::luminance) ||
                                   (input.channels() < 3 && single_channel(mode).has_value());
        // The cubic spline and the straight lines where their pieces keep the bounds of the
        // kernel's error analysis (see curves_fast.comp).
        const bool bounded = shape == PointCurve::monotone_cubic ||
                             shape == PointCurve::akima_cubic || curve.keeps_fast_bounds();
        if (!every_channel || curve.steepest_secant() > fast_steepest_secant || !bounded) {
            return compute_on_gpu(input, parameters, context);
        }
        const Limit limit = limit_of(parameters);
        const auto& strokes = parameters.text(mask_strokes_key);
        if (strokes.empty() &&
            (!limit.range.limits() ||
             (limit.range.blur == 0.0 && limit.source != detail::RangeSource::lightness))) {
            return run_fast(input, curve, context, limit.range.limits() ? &limit : nullptr);
        }
        Image output = run_fast(input, curve, context.part(0.0, curves_share), nullptr);
        detail::apply_tone_range(input, output, limit.source, limit.range,
                                 context.part(curves_share, 1.0), strokes);
        return output;
    }

  private:
    /// The curves of a step on the CPU, without the range.
    [[nodiscard]] static Image compute_curves(const Image& input, const std::vector<Stage>& stages,
                                              const ExecutionContext& context) {
        if (stages.size() <= 1) {
            // One curve, or none: as a step of that curve alone has always been computed.
            return stages.empty()
                       ? compute_one(input, Mode::each_channel,
                                     ToneCurve(PointList{{0.0, 0.0}, {1.0, 1.0}},
                                               PointCurve::monotone_cubic),
                                     context)
                       : compute_one(input, stages.front().mode, stages.front().curve, context);
        }
        // Several: each pixel through the curves in their order, rounded to floats after each,
        // as the single steps one after another give it.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto source = input.samples();
        const auto target = output.samples();
        const std::size_t plane = input.plane_size();
        const std::size_t channels = input.channels();
        if (channels == 3) {
            detail::parallel_for(plane, block_size, context,
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         std::array<float, 3> pixel{source[i], source[plane + i],
                                                                    source[2 * plane + i]};
                                         for (const Stage& stage : stages) {
                                             pixel = stage_pixel(stage, pixel, context.approximate);
                                         }
                                         for (std::size_t c = 0; c < 3; ++c) {
                                             target[c * plane + i] = pixel[c];
                                         }
                                     }
                                 });
            return output;
        }
        detail::parallel_for(source.size(), block_size, context,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     const std::size_t c = i / plane;
                                     float value = source[i];
                                     for (const Stage& stage : stages) {
                                         value = stage_sample(stage, c, channels, value);
                                     }
                                     target[i] = value;
                                 }
                             });
        return output;
    }

    /// The curves of a step by curves.comp, one pass per curve, without the range.
    [[nodiscard]] static Image curves_on_gpu(const Image& input, const std::vector<Stage>& stages,
                                             const ExecutionContext& context) {
        if (stages.empty()) {
            return run_exact(
                input, Mode::each_channel,
                ToneCurve(PointList{{0.0, 0.0}, {1.0, 1.0}}, PointCurve::monotone_cubic), context);
        }
        // One pass of the kernel per curve, in their order: each gives the bits of the CPU. Each
        // reports its share of the progress.
        const auto part = [&context, count = stages.size()](std::size_t index) {
            ExecutionContext own = context;
            if (context.progress) {
                own.progress = [&context, index, count](double fraction) {
                    context.progress((static_cast<double>(index) + fraction) /
                                     static_cast<double>(count));
                };
            }
            return own;
        };
        Image image = run_exact(input, stages.front().mode, stages.front().curve, part(0));
        for (std::size_t i = 1; i < stages.size(); ++i) {
            image = run_exact(image, stages[i].mode, stages[i].curve, part(i));
        }
        return image;
    }

    /// The curve of the mode "RGB" by curves_fast.comp, with the range if limit is not null.
    [[nodiscard]] static Image run_fast(const Image& input, const ToneCurve& curve,
                                        const ExecutionContext& context, const Limit* limit) {
        // The kernel's own parameters, member for member as in curves_fast.comp.
        struct KernelParameters {
            std::uint32_t count;
            std::uint32_t range;
            std::uint32_t range_invert;
        };
        std::vector<std::uint32_t> constants = curve.fast_kernel_constants();
        put_range(constants, limit);
        const std::vector<std::vector<std::byte>> blocks{detail::tile_parameters(
            KernelParameters{.count = static_cast<std::uint32_t>(curve.point_count()),
                             .range = range_code(limit),
                             .range_invert = limit != nullptr && limit->range.invert ? 1U : 0U})};
        const detail::TileKernel kernel{.name = "curves_fast",
                                        .source = kernels::curves_fast,
                                        .margin = 0,
                                        .passes = 1,
                                        .scratch_planes = 0,
                                        .constants = constants};
        return detail::run_tile_kernel(input, kernel, blocks, context);
    }

    /// The range's code for the kernels: 0 without a range, else 1 + the number of the source.
    [[nodiscard]] static std::uint32_t range_code(const Limit* limit) {
        return limit == nullptr ? 0U : 1U + static_cast<std::uint32_t>(limit->source);
    }

    /// Appends the limits and the softness of the range as doubles (two words each, low word
    /// first) to the constants of a kernel; zeros without a range.
    static void put_range(std::vector<std::uint32_t>& words, const Limit* limit) {
        const ToneRange range = limit != nullptr ? limit->range : ToneRange{};
        for (const double value : {range.lower, range.upper, range.softness}) {
            const detail::Float64Words bits = detail::float64_words(value);
            words.push_back(bits.low);
            words.push_back(bits.high);
        }
    }

    /// How the points are joined, as interpolation says.
    [[nodiscard]] PointCurve shape_of(const ParameterSet& parameters) const {
        return point_curve_of(*declaration().find_parameter("points"), parameters);
    }

    /// The step of one curve in its mode, on the CPU.
    [[nodiscard]] static Image compute_one(const Image& input, Mode mode, const ToneCurve& curve,
                                           const ExecutionContext& context) {
        // Every sample is written by the loops below.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto source = input.samples();
        const auto target = output.samples();
        const std::size_t plane = input.plane_size();
        const std::optional<std::size_t> channel = single_channel(mode);
        const bool one_channel = channel && input.channels() >= 3;

        if (curve.is_identity() || one_channel) {
            // Copied, so that every bit stays, in every mode; in a single-channel mode the samples
            // of that channel go through the curve.
            const std::size_t first = one_channel && !curve.is_identity() ? *channel * plane : 0;
            const std::size_t last = one_channel && !curve.is_identity() ? first + plane : 0;
            detail::parallel_for(
                source.size(), block_size, context, [&](std::size_t begin, std::size_t end) {
                    const std::size_t from = std::clamp(first, begin, end);
                    const std::size_t to = std::clamp(last, from, end);
                    const auto copy = [&](std::size_t a, std::size_t b) {
                        std::copy(source.begin() + static_cast<std::ptrdiff_t>(a),
                                  source.begin() + static_cast<std::ptrdiff_t>(b),
                                  target.begin() + static_cast<std::ptrdiff_t>(a));
                    };
                    copy(begin, from);
                    for (std::size_t i = from; i < to; ++i) {
                        target[i] = curve_sample(curve, source[i], mode);
                    }
                    copy(to, end);
                });
            return output;
        }
        const PixelFunction pixel = pixel_function(mode);
        if (input.channels() == 3 && pixel != nullptr) {
            detail::parallel_for(
                plane, block_size, context, [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        const std::array<double, 3> in{static_cast<double>(source[i]),
                                                       static_cast<double>(source[plane + i]),
                                                       static_cast<double>(source[2 * plane + i])};
                        const std::array<double, 3> out = pixel(curve, in, context.approximate);
                        for (std::size_t c = 0; c < 3; ++c) {
                            target[c * plane + i] = detail::float_result(out[c]);
                        }
                    }
                });
            return output;
        }
        detail::parallel_for(
            source.size(), block_size, context, [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    target[i] = curve_sample(curve, source[i], mode);
                }
            });
        return output;
    }

    /// The step of one curve in its mode by curves.comp, which gives the bits of compute_one.
    [[nodiscard]] static Image run_exact(const Image& input, Mode mode, const ToneCurve& curve,
                                         const ExecutionContext& context,
                                         const Limit* limit = nullptr) {
        // The kernel's own parameters, member for member as in curves.comp.
        struct KernelParameters {
            std::uint32_t form;
            std::uint32_t count;
            std::uint32_t channel;
            std::uint32_t range;
            std::uint32_t range_invert;
        };
        std::uint32_t form = 1;
        const std::optional<std::size_t> channel = single_channel(mode);
        if (curve.is_identity()) {
            form = 0;
        } else if (input.channels() == 3 && mode == Mode::luminance) {
            form = 2;
        } else if (channel && input.channels() >= 3) {
            form = 3;
        }
        std::vector<std::uint32_t> constants = curve.kernel_constants();
        put_range(constants, limit);
        const std::vector<std::vector<std::byte>> blocks{detail::tile_parameters(
            KernelParameters{.form = form,
                             .count = static_cast<std::uint32_t>(curve.point_count()),
                             .channel = static_cast<std::uint32_t>(channel.value_or(0)),
                             .range = range_code(limit),
                             .range_invert = limit != nullptr && limit->range.invert ? 1U : 0U})};
        const detail::TileKernel kernel{.name = "curves",
                                        .source = kernels::curves,
                                        .margin = 0,
                                        .passes = 1,
                                        .scratch_planes = 0,
                                        .constants = constants};
        return detail::run_tile_kernel(input, kernel, blocks, context);
    }
};

} // namespace

std::unique_ptr<Process> make_curves() { return std::make_unique<Curves>(); }

} // namespace starbench::processes

namespace starbench {

std::vector<double> point_curve_values(PointCurve curve, const PointList& points,
                                       std::span<const double> xs) {
    if (points.empty()) {
        throw std::invalid_argument("a curve needs at least one point");
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (!std::isfinite(points[i].x) || !std::isfinite(points[i].y) ||
            (i > 0 && !(points[i - 1].x < points[i].x))) {
            throw std::invalid_argument("the points of a curve need finite coordinates and x "
                                        "increasing from point to point");
        }
    }
    std::vector<double> values;
    values.reserve(xs.size());
    if (points.size() >= 2) {
        const processes::ToneCurve tone(points, curve);
        for (const double x : xs) {
            values.push_back(tone(x));
        }
        return values;
    }
    // A single point: level at its y within 0 to 1, slope 1 beyond, as the curve continues.
    const double y = points[0].y;
    for (const double x : xs) {
        values.push_back(std::isnan(x) ? x : (x < 0.0 ? x + y : (x > 1.0 ? x + y - 1.0 : y)));
    }
    return values;
}

namespace {

/// The input of a pixel of three channels (the first three) for the inputs that have one value
/// per pixel, as the process computes it; NaN for the inputs of the pixel as a whole of a pixel
/// with a sample that is not finite, for the hue of a grey, for the hue and saturation of a
/// pixel with a sample below 0 and for the relative chroma of a pixel whose luminance is not
/// between 0 and 1.
double colour_input(PointInput input, double r, double g, double b) {
    constexpr double nan = std::numeric_limits<double>::quiet_NaN();
    if (input == PointInput::red || input == PointInput::green || input == PointInput::blue) {
        return input == PointInput::red ? r : (input == PointInput::green ? g : b);
    }
    if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b)) {
        return nan;
    }
    switch (input) {
    case PointInput::hue:
    case PointInput::saturation: {
        if (r < 0.0 || g < 0.0 || b < 0.0) {
            return nan;
        }
        const auto [h, s, v] = detail::hsv_from_rgb(r, g, b);
        if (input == PointInput::saturation) {
            return s;
        }
        return s > 0.0 ? h : nan;
    }
    case PointInput::lab_a:
    case PointInput::lab_b: {
        const auto [fx, fy, fz] = detail::lab_f_of_linear(
            detail::srgb_decode(r), detail::srgb_decode(g), detail::srgb_decode(b));
        const double value = input == PointInput::lab_b ? 200.0 * (fy - fz) : 500.0 * (fx - fy);
        return 0.5 + value / processes::opponent_scale;
    }
    case PointInput::luminance: {
        const auto& w = processes::luminance_weights;
        return w[0] * r + w[1] * g + w[2] * b;
    }
    case PointInput::lightness:
    case PointInput::chroma: {
        const auto [fx, fy, fz] = detail::lab_f_of_linear(
            detail::srgb_decode(r), detail::srgb_decode(g), detail::srgb_decode(b));
        return input == PointInput::lightness
                   ? processes::lightness_of(fy) / 100.0
                   : processes::chroma_of(fx, fy, fz) / processes::chroma_scale;
    }
    case PointInput::relative_chroma: {
        const double lr = detail::srgb_decode(r);
        const double lg = detail::srgb_decode(g);
        const double lb = detail::srgb_decode(b);
        const auto [fx, fy, fz] = detail::lab_f_of_linear(lr, lg, lb);
        const double chroma = processes::chroma_of(fx, fy, fz);
        const double y = detail::through_green(detail::srgb_to_xyz[1], lr, lg, lb);
        if (!(y > 0.0 && y < 1.0)) {
            return nan;
        }
        if (!(chroma > 0.0)) {
            return 0.0;
        }
        const auto relative = processes::relative_chroma_of({lr, lg, lb}, fx, fy, fz, y, chroma);
        return relative ? relative->first : nan;
    }
    case PointInput::red:
    case PointInput::green:
    case PointInput::blue:
    case PointInput::samples:
        break;
    }
    return r;
}

/// The input of a sample of an image of other than three channels (or of PointInput::samples):
/// the sample, or for the lightness L* / 100 of the grey of the sample.
double sample_input(PointInput input, double v) {
    if (input != PointInput::lightness) {
        return v;
    }
    return std::isfinite(v) ? processes::lightness_of(detail::lab_f(detail::srgb_decode(v))) / 100.0
                            : std::numeric_limits<double>::quiet_NaN();
}

/// How many values point_inputs gives for a pixel of these channels, and whether they come from
/// the pixel as a whole (colour_input) or from each sample (sample_input).
struct InputShape {
    std::size_t values;
    bool per_pixel;
};

InputShape input_shape(PointInput input, std::size_t channels) {
    switch (input) {
    case PointInput::luminance:
    case PointInput::lightness:
        return channels == 3 ? InputShape{1, true} : InputShape{channels, false};
    case PointInput::chroma:
    case PointInput::lab_a:
    case PointInput::lab_b:
    case PointInput::hue:
    case PointInput::saturation:
    case PointInput::relative_chroma:
        return channels == 3 ? InputShape{1, true} : InputShape{0, false};
    case PointInput::red:
    case PointInput::green:
    case PointInput::blue:
        return channels >= 3 ? InputShape{1, true} : InputShape{channels, false};
    case PointInput::samples:
        break;
    }
    return {channels, false};
}

} // namespace

PointInput point_input_of(const ParameterDeclaration& parameter, const ParameterSet& parameters) {
    const auto* kind = std::get_if<PointListParameter>(&parameter.kind);
    if (kind == nullptr) {
        throw std::invalid_argument(parameter.identifier + " is no point list parameter");
    }
    if (!kind->input_choice) {
        return kind->input;
    }
    const std::string& chosen = parameters.choice(kind->input_choice->parameter);
    for (const auto& [option, input] : kind->input_choice->inputs) {
        if (option == chosen) {
            return input;
        }
    }
    throw std::invalid_argument("the option " + chosen + " of " + kind->input_choice->parameter +
                                " names no input");
}

std::vector<double> point_inputs(PointInput input, std::span<const float> pixel) {
    const InputShape shape = input_shape(input, pixel.size());
    std::vector<double> values;
    if (shape.per_pixel) {
        values.push_back(colour_input(input, pixel[0], pixel[1], pixel[2]));
    } else {
        for (std::size_t c = 0; c < shape.values; ++c) {
            values.push_back(sample_input(input, pixel[c]));
        }
    }
    return values;
}

Image point_input_image(PointInput input, const Image& image, const ExecutionContext& context) {
    const InputShape shape = input_shape(input, image.channels());
    if (input == PointInput::samples) {
        return image;
    }
    if (shape.values == 0 || image.empty()) {
        return {};
    }
    Image values = Image::uninitialized(image.width(), image.height(), shape.values);
    const auto source = image.samples();
    const auto target = values.samples();
    const std::size_t plane = image.plane_size();
    if (shape.per_pixel) {
        detail::parallel_for(
            plane, processes::block_size, context, [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    target[i] = detail::float_result(
                        colour_input(input, source[i], source[plane + i], source[2 * plane + i]));
                }
            });
    } else {
        detail::parallel_for(
            source.size(), processes::block_size, context, [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    target[i] = detail::float_result(sample_input(input, source[i]));
                }
            });
    }
    return values;
}

std::vector<std::array<float, 3>> point_input_colours(PointInput input,
                                                      std::span<const double> xs) {
    std::vector<std::array<float, 3>> colours;
    if (input != PointInput::hue && input != PointInput::lab_a && input != PointInput::lab_b) {
        return colours;
    }
    // Hues at a saturation and value that read well beside the grey of the plot; a* and b* at
    // L* = 60 with as much chroma as the range holds, the hue kept.
    constexpr double strip_saturation = 0.7;
    constexpr double strip_value = 0.9;
    constexpr double strip_lightness = 60.0;
    const double fy = (strip_lightness + 16.0) / 116.0;
    const double y = detail::lab_f_inverse(fy);
    colours.reserve(xs.size());
    for (const double x : xs) {
        std::array<double, 3> rgb{};
        if (input == PointInput::hue) {
            rgb = detail::rgb_from_hsv(detail::turn_fraction(x), strip_saturation, strip_value);
        } else {
            const double value = processes::opponent_scale * (x - 0.5);
            const double dx = input == PointInput::lab_a ? value / 500.0 : 0.0;
            const double dz = input == PointInput::lab_b ? -value / 200.0 : 0.0;
            rgb = processes::encoded_within(
                processes::ScaledColour{.fy = fy, .y = y, .dx = dx, .dz = dz}, 1.0, 0.0, 0.0, 1.0);
        }
        colours.push_back({static_cast<float>(std::clamp(rgb[0], 0.0, 1.0)),
                           static_cast<float>(std::clamp(rgb[1], 0.0, 1.0)),
                           static_cast<float>(std::clamp(rgb[2], 0.0, 1.0))});
    }
    return colours;
}

PointCurve point_curve_of(const ParameterDeclaration& parameter, const ParameterSet& parameters) {
    const auto* kind = std::get_if<PointListParameter>(&parameter.kind);
    if (kind == nullptr) {
        throw std::invalid_argument(parameter.identifier + " is no point list parameter");
    }
    if (!kind->curve_choice) {
        return kind->curve;
    }
    const std::string& chosen = parameters.choice(kind->curve_choice->parameter);
    for (const auto& [option, curve] : kind->curve_choice->curves) {
        if (option == chosen) {
            return curve;
        }
    }
    throw std::invalid_argument("the option " + chosen + " of " + kind->curve_choice->parameter +
                                " names no curve");
}

} // namespace starbench
