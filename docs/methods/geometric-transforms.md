<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Geometric transforms

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Geometry

<!-- MOVED FROM docs/architecture.md 8280-8332 -->

`crop`, `rotate` and `resample` share one core (`starbench/geometry.h`,
`engine/src/processes/geometry.cpp`): each turns its parameters and the image size into a
`GeometryPlan`, the size of the result, the affine map from its pixels to the image's and back,
and how the result is computed. The program draws the plan's outline (the Crop frame), the tests
check the processes against it, and the header follows it.

**Coordinates.** x to the right, y down; pixel (i, j) is the square from (i, j) to
(i + 1, j + 1) and its value lies at its centre (i + 0.5, j + 0.5), as in "World coordinates";
FITS counts the same point as (x + 0.5, y + 0.5), so a map in these coordinates is the same map in
FITS coordinates moved by half a pixel. Each pixel of the result takes the value at the point of
the image its centre maps to. Angles are positive anticlockwise as the image is shown; a turn
keeps the centre of the image at the centre of the result, which on an expanded canvas is the
bounding box of the turned image, rounded to whole pixels.

**Methods.** A plan copies when the map is a signed permutation (flips, quarter turns, crops) that
puts every centre on a centre: the samples are copied bit for bit, NaN payloads too, and
`rotate` by 90, 180 or 270 degrees takes this path whatever the interpolation (on a kept canvas of
odd W - H a quarter turn moves by half a pixel so that it can). Integer reduction bins: the finite
samples of each block of n x n pixels, combined by their average (in double precision), median
(the mean of the middle two for an even count), minimum or maximum; a block without a finite
sample gives NaN; the columns and rows that do not fill a block are left out. Integer enlargement
repeats each sample n x n times. Everything else interpolates with a separable kernel: nearest
neighbour, bilinear, Keys' cubic convolution with a = -1/2 (Catmull-Rom; Keys, IEEE Trans. ASSP 29,
1153, 1981), the cubic B-spline, the cubic filter of Mitchell and Netravali with B = C = 1/3
(Computer Graphics 22(4), 221, 1988), and Lanczos with three or four lobes (Duchon, J. Appl.
Meteorology 18, 1016, 1979; Turkowski, Graphics Gems 1990). The weights of each output pixel are
normalised to sum 1, so that a constant image stays constant at the edges, where taps beyond the
image take the nearest edge sample.

**Reduction.** When a pixel of the result covers more than one pixel of the image, the kernel is
widened by that footprint along each axis of the image (the length of the row of the inverse map,
at least 1), as Heckbert's resampling filter does (Heckbert, "Fundamentals of Texture Mapping and
Image Warping", 1989): it then integrates over the footprint instead of picking samples, and
detail finer than the new grid is filtered out rather than folded back. Automatic takes Lanczos-3
(the engine's interpolation elsewhere) up to a reduction of 2 and Mitchell-Netravali from 2 on,
whose positive centre and small lobes give less ringing on stars when much is reduced. The
interpolation is that of the values as stored: the processes assume linear data, where averaging
is meaningful for flux; on stretched data they are as accurate but average the stretched values.

**Ringing and missing samples.** Kernels with negative lobes (bicubic, Mitchell-Netravali,
Lanczos) are limited to the range of the samples they weigh, as the layer transforms are (without
the ringing limit of registration, which narrows that range further), so that no value overshoots
its neighbours: the dark rings around stars stay away. The light that limit changes is given back
to the result pixels near by (the compensated clamp of registration, Resampling), its reach from
the widened kernel under the map; pixels outside the image take the fill only after that, so they
take no light. Masks and the selection of a document keep the plain clamp (they are weights, not
light), so they stay within 0 to 1.
A NaN or infinite sample counts as unknown: the weights of the
known samples are normalised again, and the result is NaN only where the nearest sample is
unknown, so a missing pixel does not spread into a hole of the kernel's size. Pixels whose source
point lies outside the image get the fill: zero, a value per channel (grey, or red, green and
blue; a fourth channel takes the third), or no value (NaN), never blended with the image's
border.

## Determinism and header

<!-- MOVED FROM docs/architecture.md 8334-8359 -->

**Determinism.** The result is computed in blocks of rows, each from the image alone, and the
clamp's light is given back by a gather summed in a fixed order, so it is the same bit for bit for
any number of threads; progress runs per block and cancellation is
checked between them. No GPU kernel: the tiled kernels of the compute layer give an output tile
the size of its input core with fixed margins, while a geometric map reads from a region of the
image that moves, turns and scales with the tile. A GPU path would need a gather kernel reading
the whole source image (or a tile of its footprint computed per output tile on the CPU) with the
precomputed taps of each row and column, and a tolerance analysis for the kernel sums.

**Header.** The astrometric solution follows the map. A crop by whole pixels without turn or
scale moves CRPIX1 and CRPIX2 at the keyword level (an integer stays an integer for a whole
shift), so that any projection keeps working. Every other map rewrites the solution with
`with_pixels_moved`, CD and the SIP polynomials (A, B, AP, BP) transformed exactly, and keywords
that cannot be read as a solution are removed with a message rather than left wrong. The pixel
sizes XPIXSZ, YPIXSZ, PIXSIZE1 and PIXSIZE2 are multiplied by the reduction along their axis (and
swapped by a quarter turn); PIXSCALE and SCALE are scaled while the pixels stay square and removed
with a message otherwise; XBINNING and YBINNING are multiplied by integer reduction only, as
binning is the only combination of whole pixels. The pattern of a colour filter array (BAYERPAT
with XBAYROFF and YBAYROFF) moves with copies: the colour of each pixel of the result is that of
its source pixel, and the pattern is written as it now starts at the top left, without offsets,
as calibration writes it; a crop by even offsets leaves the header as it was. Interpolation,
binning and enlargement would mix or misplace the colours of the mosaic and are refused with a
message that says to debayer first; a pattern that is not a 2 x 2 Bayer pattern is refused for
anything but an unchanged image. The record of the area all frames cover (CAREAX and the others,
The area all frames cover) moves with a map that keeps rows and columns upright and is removed by
any other.

## Edge cases

## Accuracy

<!-- MOVED FROM docs/architecture.md 8369-8376 -->

**Accuracy.** The tests (`tests/geometry_test.cpp`) measure on synthetic images: a turn by 17.3
degrees and back keeps a smooth field within 0.3 % of its features' amplitude (Lanczos, bicubic;
2 % bilinear, which smooths); reduction keeps the mean within 0.2 % and enlargement the flux of a
star within 1 %; reducing a zone plate to a quarter leaves at most 1.2 % RMS of its amplitude
beyond the new limit (bilinear; 0.1 to 1 % for the others), against 40 % or more for nearest
neighbour, which picks samples and aliases; star centroids land within 0.03
pixel of the analytic map; the solution maps the sky to the moved pixels within 1e-6 pixel, with
a third-order distortion.

## Sources
