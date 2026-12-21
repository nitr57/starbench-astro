<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Blend modes

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Document model

<!-- MOVED FROM docs/architecture.md 9945-9969; 9970-9979 segments 1, 5; 9980-10006 -->

- **Blend modes** (`BlendMode` in `starbench/layer.h`), 23, listed in groups by what they do to
  the picture below (`all_blend_modes`, `blend_mode_group`; the layers panel puts a separator
  between the groups): normal; darken, multiply, colour burn, linear burn; lighten, screen, colour
  dodge, add; overlay, soft light, hard light, vivid light, linear light, pin light; difference,
  exclusion, subtract, divide; hue, saturation, colour, luminosity. The identifiers (`colour_dodge`
  and so on) are stable; the program keeps no file of layers (saving flattens), process icons and
  replayable steps hold no blend mode, so no stored format names a mode. The formulas, with b the
  sample below and s the layer's:

  | Mode | B(b, s) | Source |
  |---|---|---|
  | multiply, screen | b s; b + s − b s | W3C |
  | overlay, hard light | hard light(s, b); s ≤ ½: b · 2s, else screen(b, 2s − 1) | W3C |
  | soft light | s ≤ ½: b − (1 − 2s) b (1 − b), else b + (2s − 1)(D(b) − b) | W3C |
  | darken, lighten | min, max (b if equal) | W3C |
  | add, subtract, divide, difference | b + s; b − s; b / s; \|b − s\| | plain arithmetic, W3C |
  | exclusion | b + s − 2 b s | W3C |
  | linear burn | b + (s − 1) | composition of add |
  | linear light | b + (2s − 1): linear burn with 2s for s ≤ ½, add with 2s − 1 above | composition |
  | colour dodge | b / (1 − s) kept in [lo, hi]; s ≥ 1: hi where b > 0, else b; b = 0 stays | W3C, widened |
  | colour burn | (b − (1 − s)) / s kept in [lo, hi]; s ≤ 0: lo where b < 1, else b; b = 1 stays | W3C, widened |
  | vivid light | colour burn(b, 2s) for s ≤ ½, colour dodge(b, 2s − 1) above | composition |
  | pin light | b kept in [lo + d, hi + d], d = (2s − 1)(hi − lo) | composition, widened |

  with lo = min(0, b) and hi = max(1, b), the black and white of the sample below: 0 and 1 for
  samples from 0 to 1, where every formula is that of its source, and the sample itself beyond
  them. The blended
  sample is computed in double precision and rounded once (normal, darken and lighten pick one
  of the two samples; pin light picks b or a bound). Beyond 0 to 1: the algebraic modes (screen,
  overlay, soft and hard light, exclusion, linear burn and light) give what their algebra gives,
  so the screen of two samples above 1 is darker than either; the dodge and burn family, whose
  formulas cap at 0 or 1 or divide by a quantity that reaches 0, caps at lo and hi instead, so
  its result is finite and stays in [lo, hi] (pin light in a range of that width moved by the
  layer), is continuous wherever the mode is (jumps only at b = 0 with s ≥ 1 and at b = 1 with
  s ≤ 0, as the specification's modes do), does not depend on the number of threads, and a
  neutral layer (0 for the dodge, 1 for the burn, ½ for vivid and pin light, as ½ for linear light)
  leaves every sample, bright cores of linear data and negative noise too. Nothing is clipped to
  0 to 1. In the separable modes a NaN of either sample gives that NaN (the layer's first), except
  in the normal mode; infinities go through IEEE 754 arithmetic, and undefined forms give NaN
  (divide by 0 gives an infinity of the sign of the quotient and 0 / 0 NaN). Hue, saturation,
  colour and luminosity act on whole pixels of three-channel documents with the BT.709 luminance
  and the saturation max − min, by the specification's procedures: hue sets the layer to the
  saturation below, saturation sets the pixel below to the layer's saturation (brightest channel
  to that saturation, darkest to 0, the middle one in its place; a grey pixel becomes black), and
  the source is then shifted to the target luminance (that of the layer for luminosity, of the
  pixel below otherwise) and, where that leaves the range from the smaller of 0 and the darkest
  sample of the two pixels to the larger of 1 and the brightest, moved towards grey of the same
  luminance (the specification's clipping into 0 to 1 for samples in that range). A hue layer
  under a saturation layer of the same pixels gives what a colour layer gives wherever the pixel
  below is not grey and nothing is moved into the range; over a grey pixel, which has no
  saturation to give, hue gives grey. Pixels with a NaN or infinite sample, and documents with
  other than three channels, are treated channel by channel as grey: hue, saturation and colour
  give the sample below, luminosity the layer's. Nothing of this runs on the GPU: the composite is
  computed on the CPU. Documents that use only the normal mode take exactly the mixing pass they
  always took.

## Edge cases

## Accuracy

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 9970-9979 segments 2, 3, 4 reworded; 10008-10018 -->

"W3C" is the specification "Compositing and Blending Level 1" (formulas of the Candidate
  Recommendation of 2015, kept in the Candidate Recommendation Draft of 2024); its colour dodge
  and burn already give 0 for b = 0 and 1 for b = 1, as the Adobe Supplement to ISO 32000 of 2009
  corrected ISO 32000-1, whose first text gave 1 and 0 there. Linear burn, linear light, vivid
  light and pin light are not in it; they are the compositions that GIMP and Krita compute and
  that the published documentation of other implementations describes, with the burn half
  taking s = ½ (both halves give b there). At the poles
  (division by 0) and in clipping, Starbench follows the specification's cases.   Sources: W3C, "Compositing and Blending Level 1", Candidate Recommendation Draft 21 March 2024,
  section 10 "Blending", https://www.w3.org/TR/compositing-1/ (formulas as in the Candidate
  Recommendation of 13 January 2015). ISO 32000-1:2008, section 11.3.5 "Blend Mode", tables 136
  and 137, in the copy Adobe publishes,
  https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf, and Adobe,
  "Adobe Supplement to ISO 32000, BaseVersion 1.7, ExtensionLevel 5", June 2009, section 3.1,
  https://www.adobe.com/content/dam/cc1/en/devnet/pdf/pdfs/adobe_supplement_iso32000_1.pdf.
  GIMP (GPL-3.0-or-later), app/operations/layer-modes/gimpoperationlayermode-blend.c,
  https://gitlab.gnome.org/GNOME/gimp, and Krita (LGPL-2.1-or-later),
  libs/pigment/compositeops/KoCompositeOpFunctions.h, https://invent.kde.org/graphics/krita, read
  for the formulas of linear burn, linear light, vivid light and pin light; no code was taken.
