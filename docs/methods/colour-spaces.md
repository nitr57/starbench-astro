<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Colour spaces

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Channels

<!-- MOVED FROM docs/architecture.md 7432-7530 -->

**Components of a colour space.** `combine_channels` and `split_channels` take a `ColourSpace`:
RGB (the default, the functions above bit for bit), HSV, HSI, CIE XYZ, CIE L\*a\*b\* or CIE
L\*c\*h\*. In a space other than RGB the three sources are its components, and the result is the
sRGB-encoded colour they describe, with the conventions of the lightness below (the sRGB transfer
function extended to negative values by symmetry, the matrix of IEC 61966-2-1 with its row sums as
the white, D65 as the standard rounds it). The conversions live in `channels/colour_spaces.h`.
Every component is a sample from 0 to 1 (r, g, b the samples as they are, R, G, B decoded):

- HSV (A. R. Smith, "Color gamut transform pairs", SIGGRAPH 1978): value V = max(r, g, b);
  saturation S = (V - min) / V, 0 where V <= 0; the hue of the hexcone as a fraction of the turn
  (0 red, 1/6 yellow, 1/3 green, 2/3 blue).
- HSI (R. C. Gonzalez and R. E. Woods, Digital Image Processing, 3rd ed., 2008, section 6.2.3):
  intensity I = (r + g + b) / 3; saturation S = 1 - min / I, 0 where I <= 0; the angle theta of
  the textbook as a fraction of the turn.
- CIE XYZ (CIE 15:2004): X / Xn, Y / Yn, Z / Zn of R, G, B, so that white is (1, 1, 1) and Y is
  the relative luminance.
- CIE L\*a\*b\* (CIE 15:2004, 8.2.1): L\* / 100; 0.5 + a\* / 256; 0.5 + b\* / 256 (a\* and b\*
  from -128 to 128; a grey is 0.5).
- CIE L\*c\*h\* (the same): L\* / 100; the chroma C\* / 200; the hue angle h = atan2(b\*, a\*)
  as a fraction of the turn, 0 towards +a\*.

A hue is 0 where it is undefined (a grey, C\* = 0); a hue given to `combine_channels` is taken
modulo 1, and one that `split_channels` would round to 1 is 0. The HSI hue is computed as
atan2(sqrt(3) (g - b), (r - g) + (r - b)), which is the textbook's arccos angle (the squares of the
two arguments add up to four times the square of its denominator) without the loss of precision of
arccos near 0 and 180 degrees; the inverse is the textbook's, by sectors of 120 degrees. HSV and HSI
act on the samples as they are, as those models are defined on device values; XYZ, L\*a\*b\* and
L\*c\*h\* on the decoded ones. The components are scaled so that every colour of the sRGB gamut
lies within 0 to 1 (the largest |b\*| is 108 for blue, the largest C\* 134).

What does not carry over: presets map filters to red, green and blue, and a weighted sum of hues or
of a\* and b\* is no colour of the sources, so outside RGB each component takes exactly one source
with the weight 1 (the same source may serve two components); a mix with several sources or
another weight in a component is refused with a message that names the component and says that
weights and presets mix in RGB only (`ParameterError`), Python refuses a preset with another space
outright. Replacing the lightness after combining stays possible in HSV and HSI, whose value and
intensity are not the CIE lightness; in XYZ, L\*a\*b\* and L\*c\*h\* the Y or L\* is itself the
component the luminance image belongs in, so `ColourSpaceInfo::lightness_component` names it and
the program disables Lightness from there.

A colour the components describe that falls outside 0 to 1 (an HSI saturation too large for its
intensity, a\* and b\* beyond sRGB) is treated by the rule of the lightness below, shared as
`detail::move_into_range`: it moves in linear RGB towards the grey of its luminance just far
enough, keeping luminance and dominant wavelength, and is then clamped. The range is 0 to 1,
widened to that grey where the luminance itself lies outside it, so the luminance is never cut (a
Y or L\* above white gives that grey). A sample outside the range by no more than 2^-18 is rounding
of the components to float and is put on the limit instead: moving the colour would spread the
error of a bright colour on the edge of the gamut, such as the yellow (1, 1, 0), to its dark
channel, multiplied by Y / (1 - Y) and by the slope 12.92 of the sRGB encoding near 0 (up to 2e-5
measured before this was added). HSV and HSI results inside the range are the formulas' samples as
they stand. A component or sample that is not finite makes all three results of its pixel NaN.

Splitting and combining in the same space gives an image with samples from 0 to 1 back within the
rounding to float. Measured on 40 960 uniformly random colours with the primaries, secondaries,
greys, black and white added, the largest difference of a sample is 1.8e-7 (HSV), 2.4e-7 (HSI),
1.4e-6 (XYZ), 1.1e-6 (L\*a\*b\*) and 2.6e-6 (L\*c\*h\*), each on a dark channel of a bright colour,
where the rounding of the components to float, carried through the inverse matrix, is multiplied
by the slope of the encoding; the tests allow 5e-7 and 5e-6. Split components are named by the
suffixes of their space ("M42_H", "M42_S", "M42_V"; "M42_L", "M42_a", "M42_b"), and their HISTORY
entries say "Hue of M42 in HSV"; a combination says "as the components of HSV" and "Hue = 1 x
M42_H". Python takes the space by its identifier (`space="hsv"`, also in `split_channels`, which
takes `threads` and `progress` as well), and `colour_spaces()` lists the spaces with their
components, suffixes and mappings. The command line takes it the same way, `--space <identifier>`
of `split-channels` and `combine-channels` (rgb by default, unknown identifiers refused with the
list); in a space other than RGB `combine-channels` takes three images as the components in their
order with the plain mix, as Python does without weights, or `--weights` that the engine checks.
It refuses there, before reading any file, `--red`, `--green`, `--blue` and `--preset` (they
name red, green and blue), `--colour` (which combines nothing) and `--luminance` where the space
has a lightness component; it prints its mix by the identifiers of the components ("hue: 1 x
M42_H.fits").

**Lightness.** `replace_lightness` gives a colour image the lightness of a one-channel image, as a
deep luminance stack is combined with colour: in CIE 1976 L\*a\*b\* (CIE 15:2004; G. Wyszecki and
W. S. Stiles, Color Science, 2nd ed., 1982, section 3.3.9), L\* is replaced and a\*, b\* kept.
Samples are taken as sRGB-encoded (IEC 61966-2-1:1999): decoded with the sRGB transfer function,
extended to negative values by symmetry, then

    X, Y, Z = M (R, G, B),  M rows (0.4124 0.3576 0.1805), (0.2126 0.7152 0.0722),
                                   (0.0193 0.1192 0.9505), white Xn, Yn, Zn = row sums
    f(t) = t^(1/3) if t > (6/29)^3, else t / (3 (6/29)^2) + 4/29,   L* = 116 f(Y/Yn) - 16
    f_Y' = (1 - s) f(Y/Yn) + s f(Y_L),  f_X' = f_Y' + (f(X/Xn) - f(Y/Yn)),  likewise f_Z'

with the strength s from 0 to 1 and Y_L the decoded sample of the one-channel image (a grey); a\*
and b\* are 500 (f_X - f_Y) and 200 (f_Y - f_Z), so the differences carry them. Back to XYZ, to
linear RGB with the inverse matrix (computed from M by cofactors at compile time), and encoded.
The matrix rows are divided by their sums and applied as g + w_r (r - g) + w_b (b - g), so a grey
gives exactly its own Y and comes back grey, bit for bit. A colour that falls outside the range
of its pixel (0 to 1, widened to its own samples and the target lightness, so values outside 0..1
in the input are not cut) is moved in linear RGB towards the grey of its luminance, just far
enough, and then clamped: luminance and dominant wavelength stay, saturation drops. NaN or
infinity in any of the four samples gives NaN in all three channels. Strength 1 gives each pixel
the lightness of the luminance image within the rounding to float; strength 0 gives the colour
image back within one unit in the last place of a float (1e-14 near 0). The lightness model is
meant for stretched images; on linear data it is still well defined (it treats them as encoded
values, so the lightness of a dark sky is very small and the colour is kept), but the usual order
is to stretch the colour image and the luminance first. The conversions live in
`channels/lightness.h`, whose transfer function and f `dynamic_range_compression` uses as well;
there the rule for a\* and b\* can also scale them by L\*new / L\*old, which keeps saturation
instead of chroma.

## Edge cases

## Accuracy

## Sources
