<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Detail-Preserving Stretch

This page holds text moved from the former documentation and is not rewritten yet.

`detail_preserving_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 648-694 segment 2 -->

Detail-Preserving Stretch, in the Stretch group, takes a linear image to finished tones in one
step: it puts the black point a few noise widths below the sky and brings the sky to Background
target, and where the surroundings of a pixel are brighter than the sky its curve moves up with
them, so that the core of a galaxy, a bright nebula and the stars stay below white with their
structure while the faint parts keep the contrast of the plain stretch. Highlight protection
says how far (0 is the plain midtone stretch), Contrast recovery how much of the plain
stretch's contrast areas of medium brightness keep, Scale separation how large the surroundings
may be; colours are carried over from the linear image, and Colour saturation weakens or
strengthens them. It reports what it measured, and
`starbench.detail_preserving_stretch_settings(image)` says it before the image is stretched.

## Parameters

<!-- BEGIN GENERATED PARAMETERS detail_preserving_stretch -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Background target | `background_target` | | real number from 0.02 to 0.45 | `0.15` | Brightness the sky should have after the stretch, from 0 (black) to 1 (white). Around 0.15 gives a dark sky with the faint parts visible; higher values bring out the faintest parts together with their noise. |
| Shadow clipping | `shadow_clipping` | | real number from 0.5 to 10 sigma | `3` sigma | How far below the sky the black point lies, in noise widths of the sky. Smaller values make the stretch stronger: the faint parts just above the sky rise further and the background turns darker and harder, with more of its noise clipped to black. Larger values give a softer stretch. |
| Highlight protection | `highlight_protection` | | real number from 0 to 1 | `0.6` | How far the curve follows bright surroundings, so that bright cores and stars stay below white and keep their structure. 0 stretches every pixel with the same curve, as Histogram Stretch would; higher values compress bright areas more and bring out more inside them, at the cost of their brightness against the sky. |
| Contrast recovery | `contrast_recovery` | | real number from 0 to 1 | `0.5` | How much of the contrast of the plain stretch areas of medium brightness keep. 0 adapts them as much as the brightest; 1 leaves them closer to the plain stretch and adapts mainly the brightest parts, which gives more contrast between a galaxy's disc and the sky. Has no effect without Highlight protection. |
| Scale separation | `scale_separation` | | whole number from 3 to 7 layers | `5` layers | The largest scale at which the surroundings of a pixel are measured, in layers: layer n reaches structures of about 2^n pixels (5: 32 pixels). Larger values let wider areas share one curve, which keeps their contrast within them; smaller values adapt smaller areas on their own. |
| Colour saturation | `colour_saturation` | Colour | real number from 0 to 2 | `1` | For colour images: 1 keeps the colours of the linear image, which the stretch carries over unchanged; lower values move every pixel towards grey, higher values away from it. Mono images are not affected. |
| Neutral background | `neutral_background` | Colour | `true` or `false` | `true` | For colour images: lowers each channel by what its sky has more than the darkest channel's, so that the sky turns grey. Off keeps the colour of the sky. Mono images are not affected. |

<!-- END GENERATED PARAMETERS detail_preserving_stretch -->

## Method

<!-- MOVED FROM docs/architecture.md 654-703; 704-711 segment 1 -->

  - `detail_preserving_stretch`, shown as Detail-Preserving Stretch: takes a linear image to
    finished tones in one step with a midtone curve that adapts to the surroundings of every
    pixel (`engine/src/processes/detail_preserving_stretch.cpp`, where the steps and the
    derivations are written out). The midtone transfer function with midtone m is
    F(x; s) = x (1 + s) / (x + s) with s = m / (1 - 2m), the response of Naka and Rushton with
    semi-saturation s. The sky of the brightness (the sample, the BT.709 luminance of three
    channels, the mean of others; with Neutral background each channel first lowered by its
    sky's excess over the darkest channel's) is measured as Statistical Stretch measures it
    (`processes/sky_measure.h`, shared with it): median m, noise width w from the darker half,
    black point b = max(darkest, m - k w) with Shadow clipping k (default 3). After it,
    x = (Y - b) / (1 - b), the sky at x_s and the noise at s_n = w / (1 - b). The sky's curve
    s_sky = x_s (1 - t) / (t - x_s) brings it to Background target t (default 0.15). The
    surroundings A of each pixel come from a scale selection over the starlet layers of x
    (Reinhard et al. 2002 made continuous): at each layer j up to Scale separation L (default
    5, structures to 2^L pixels) the difference of c_j and c_{j+1}, less 3 s_n times the noise
    of the layer, relative to the darker of the two plus x_s, closes a Gaussian gate of width
    0.05 towards brighter surroundings and 0.5 towards darker ones; A is the mix of the c_j at
    which the pixel stops. The curve of the pixel has s(A) = s_0 + h A^2 / (A + a) (Reinhard and
    Devlin 2005): Highlight protection h (0 to 1, default 0.6; 0 is the plain midtone stretch
    of Histogram Stretch to the same target), the knee a = r s_min / h with Contrast recovery r
    (0 to 1, default 0.5) and s_min = s_sky - h x_s, and s_0 chosen so that A = x_s gives s_sky.
    Every pixel's curve rises; on a smooth area (A = x) the curve rises too, because h a is at
    most s_0 (the derivation in the file). Colour: each channel after its offset and the black
    point is multiplied by F(x) / x of the brightness, which keeps the ratios of the linear
    image (Lupton et al. 2004), then moved from the result's luminance by Colour saturation
    (default 1, which keeps them) and, where a channel would leave 0 to 1, towards that
    luminance just as far as needed, so highlights turn white. An uncalibrated image keeps its
    colour casts of stars and objects: the offsets remove only an additive cast of the sky.
    Special values: a pixel whose brightness is not finite takes no part in the measurements nor
    the smoothings (normalised convolution) and each of its finite samples is stretched alone;
    NaN stays NaN, +infinity is 1, -infinity 0. An image whose sky after the black point lies at
    or above the target is left as it is with a caution; no sample above 0 or a sky at or above
    1 is refused (a composite below an adjustment layer with a sky at white is left as it is).
    It is not pointwise; as an adjustment layer it measures the composite below it at every
    render, as Auto Stretch does, so it follows changes of the layers below. The measured values
    are messages and the findings `DetailPreservingSettings` (`starbench/stretch_curve.h`),
    which `detail_preserving_stretch_settings` gives without applying it: `apply_process` of the
    MCP server returns them as `measured_stretch`, Python as
    `starbench.detail_preserving_stretch_settings`, and the command line prints the messages.
    The CPU computes in tiles with a margin of the smoothings' reach, 2 (2^L - 1), in double
    precision rounded to float once per plane, with five working planes per tile, so the
    result does not depend on the tiles or the threads; the GPU kernel
    (`detail_preserving_stretch.comp`) runs the same tiles in 32-bit floats with the CPU's
    measurements, within the tolerance 2e-5 (derived in the file; 3.3e-6 measured on the
    synthetic fields of `tests/detail_preserving_stretch_test.cpp`); images with samples that
    are not finite run on the CPU. Limits, measured there on synthetic fields: unsaturated
    stars come out about a tenth wider than with the plain stretch, as their peaks are
    compressed; a star on a bright area keeps only the contrast of the smooth-area curve; with
    a high target or no Contrast recovery a faint ring up to 0.01 darker than the sky can form
    4 to 7 pixels from a star, as the first layers let the star's wing through as noise; the
    faint end keeps 0.75 to 0.9 of the plain stretch's contrast.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU detail_preserving_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 2E-05 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU detail_preserving_stretch -->

## From the command line and Python

## Sources

<!-- MOVED FROM docs/architecture.md 704-711 segment 2 -->

Sources: besides the papers in the
    file, read as well, nothing taken: J. Conejero, "MultiscaleAdaptiveStretch Released", PixInsight
    Development (Pleiades Astrophoto), 30 December 2025,
    https://pixinsight.net/dev/index.php?articles/multiscaleadaptivestretch-released.7/; V. Peris,
    "The MultiscaleAdaptiveStretch Tool", same site, 30 December 2025,
    https://pixinsight.net/dev/index.php?articles/the-multiscaleadaptivestretch-tool.6/; V. Peris,
    "MultiscaleAdaptiveStretch Version 1.1 Released", same site, 27 January 2026,
    [release notes][mas-release].

<!-- LINK DEFINITIONS FROM docs/architecture.md 15157 -->

[mas-release]: https://pixinsight.net/dev/index.php?articles/multiscaleadaptivestretch-version-1-1-released.11/

## See also
