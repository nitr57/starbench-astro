<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Gradient Removal by Reference

This page holds text moved from the former documentation and is not rewritten yet.

`reference_gradient_removal` · Menu: Background · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1288-1305 -->

Gradient Removal by Reference (Method: By reference in Gradient Removal's window) settles what
Gradient Removal cannot: whether a large faint glow is a gradient or a nebula. It compares the image
with a reference image of the same sky, plate-solved like the image: a wide-field frame of a short
lens, a stack from a darker site, or a survey image, in any scale, rotation and resolution. Both are
brought onto one grid through their solutions, the stars are left out, the reference is scaled to
the image by the nebulae and dust both show, and a smooth surface takes up what still differs; only
that surface is subtracted, so neither the reference's noise nor its detail comes into the image.
Choose the reference among the open images, set Gradient scale to the size of the smallest structure
that counts as a gradient, and apply it to the linear image after cropping. The reference's own
gradient comes in too unless the reference is much wider than the image: at least three times, from
which Automatic flattens the reference first. The console gives the share of the image the reference
covers, the ratio of the fields, the scale and level of each channel, the largest correction and how
far the two images differ before and after it. The step keeps the fitted surface, so undo, redo and
process icons need the reference no more; Result shows the corrected image, the background model or
the correction layer, and Background keeps the model as an image or a layer as in Gradient Removal.
On the command line
`starbench-cli apply reference_gradient_removal <input> <output> --reference <file>`, in Python `starbench.remove_gradient_by_reference(image, reference)`, and over MCP
`apply_process` with the reference named among the open images.

## Parameters

<!-- BEGIN GENERATED PARAMETERS reference_gradient_removal -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Reference | `reference_source` | | one of `image`, `halpha_survey` | `image` | | What the image is compared with: another image of the same sky, or the H-alpha all-sky map, fetched for the image's field (online, or from the cache), for an H-alpha image of a field at least 3.2 degrees wide.<br>`image` (Image): An image of the same sky: in the program an open image, on the command line a file.<br>`halpha_survey` (H-alpha all-sky map): Fetched for the image's field from hips2fits at the CDS; for an image through the survey's filter. |
| Reference image | `reference` | | text of at most 1024 bytes: the name of an image | empty | `reference_source` is `image` | The image of the same sky without this night's gradients: in the program the name of an open image, on the command line the path of a file. It needs an astrometric solution and may have any size.<br>Examples: `Wide field` |
| Reference channel | `reference_channel` | | one of `matching`, `luminance`, `red`, `green`, `blue` | `matching` | `reference_source` is `image` | Which channel of the reference each channel of the image is compared with: the same channel (a grey reference for every channel, the luminance of a colour reference for a grey image), the luminance, or one channel, such as red for an H-alpha image.<br>`matching` (Matching): The same channel, or what matches it.<br>`luminance` (Luminance): The luminance of a colour reference.<br>`red` (Red): The red channel of a colour reference.<br>`green` (Green): The green channel of a colour reference.<br>`blue` (Blue): The blue channel of a colour reference. |
| Gradient scale | `gradient_scale` | | real number from 10 to 100 % | `20` % | | The size of the smallest structure taken for a gradient, in per cent of the longer side of the image. Smaller values follow a gradient more closely and leave the scale fewer structures to be fitted on; larger structures of the image stay where the reference shows them. |
| Reference gradient | `reference_gradient` | | one of `automatic`, `none`, `plane`, `curved` | `automatic` | | How to treat the reference's own gradient over its whole field. Automatic removes a plane from an open reference at least three times as wide as the image. It leaves narrower references and survey maps as they are.<br>`automatic` (Automatic): Removes a plane only from a wide enough open image. Leaves survey maps as they are.<br>`none` (As it is): For a reference without a gradient, or not much wider than the image.<br>`plane` (Remove a plane): A slope across the reference.<br>`curved` (Remove a curved surface): A second-degree surface, for a wide reference with a light dome. |
| Vignetting part | `vignetting` | | `true` or `false` | `false` | | Off (the default): the gradient is added light, subtracted. On: the scale may also vary smoothly over the image, for vignetting the flat frames left; the image is divided by that variation too. |
| Result | `result` | | one of `corrected`, `background`, `correction` | `corrected` | | Corrected image (the default); the fitted background model, to see what is removed; or the correction layer, which the blend mode Subtract of a layer above the image turns into the correction.<br>`corrected` (Corrected image): The image with its gradients removed.<br>`background` (Background model): The fitted surface of every channel, with the level kept.<br>`correction` (Correction layer): What is subtracted: the surface less the level kept. Not with the vignetting part. |
| Reference scale | `reference_scale` | Fine tuning | one of `fit`, `given` | `fit` | | Fit finds the scale between reference and image from the structures both show, or from the flux factors in both headers where the structures do not fix it. Given takes it from Given scales.<br>`fit` (Fit): From the structures both images show.<br>`given` (Given): From Given scales. |
| Given scales | `given_scales` | Fine tuning | text of at most 200 bytes | `1` | `reference_scale` is `given` | The scale of each channel, image over reference, separated by semicolons (red; green; blue), or one for all.<br>Examples: `0.8; 1; 1.3` |
| Tolerance | `tolerance` | Fine tuning | real number from 2 to 10 sigma | `3` sigma | | How far, in robust widths, a cell may differ from the model and still be fitted; cells beyond it, such as star halos, are left out. |
| Model | `model` | Recorded Model | one of `fit`, `given` | `fit` | | Fit compares the image with the reference. Given takes the model from Given model and reads no other image; every step stores its model in this form.<br>`fit` (Fit): Fits the model against the reference.<br>`given` (Given): Uses the model in Given model; no reference is needed. |
| Given model | `given_model` | Recorded Model | text of at most 32000 bytes | empty | `model` is `given` | The fitted model as a step stores it: the size and the nodes on the first line, then for each channel its level (and gains) and the correction at the nodes. |

<!-- END GENERATED PARAMETERS reference_gradient_removal -->

## Method

<!-- MOVED FROM docs/architecture.md 837-840 -->

  - `reference_gradient_removal`: the same correction, with the smooth surface fitted against a
    plate-solved reference image of the same sky instead of the image alone (section "Gradient
    removal by reference"); in the program the method By reference of Gradient Removal's window
    (Windows shared by processes).

<!-- MOVED FROM docs/architecture.md 6732-6909 -->

`reference_gradient_removal` (`starbench/reference_gradient.h`,
`engine/src/processes/reference_gradient_removal.cpp`) removes from a plate-solved linear image
what differs at large scales from a reference image of the same sky. Gradient Removal sees the
image alone, and no model of the background alone tells a gradient from a faint nebula of the
same size; a reference that shows the same sky without the gradients of this night settles it.
The reference is any plate-solved image of the region, of any size, scale, rotation, resolution
and level: a wide-field frame of a short lens, a stack from a darker site, a survey image.

**The model.** On a common grid, with the stars left out, the image's sky T and the reference's
R are related by

    T(x) = B(x) R(x) + S(x),

with B the scale between the two (exposure, aperture, filter: a constant b, or with Vignetting
part a smooth function) and S a smooth surface: the image's gradient, the sky levels of both and
the reference's offset. The reference's own gradient G_R enters as -B G_R in S. S is subtracted
from the image down to its median L; T - S = B R holds the nebulae as the reference shows them,
only scaled. A gradient and a nebula of the same size are told apart because the reference has
the nebula and not the gradient.

**Steps.**

1. *Overlap.* A lattice of 33 x 33 points over the image goes to the sky by the image's solution
   and into the reference by the reference's (with their SIP terms and parity, so a mirrored
   image whose solution says so needs nothing more). The share of the points inside the reference
   is the coverage. None stops with "does not overlap the image", below a quarter with "covers
   only ... %" (the least coverage of the survey gradient correction of Seti Astro Suite Pro). The
   field ratio is rho = sqrt(w h p_R^2 / (W H p_T^2)), with the sizes and pixel scales.
2. *The reference's own gradient* (Reference gradient). As it is, or flattened over the
   reference's whole field first by Gradient Removal's polynomial model of degree 1 (a plane) or
   2 (a curved surface), with its cell rejection; Automatic flattens with a plane from rho = 3
   up. Where the image is a small part of the reference, a nebula is a small part of the
   reference's cells and is rejected there.
3. *One working grid.* The image's own pixel grid coarsened by f = max(1, p_R / p_T, longer side
   / 1024), so that the finer image is averaged rather than the coarser reference sharpened. The
   image comes onto it by the triangle kernel widened to f, the reference by its map through the
   sky, interpolated with the triangle kernel widened to the ratio of the working pixel to its
   own. Both are surface brightness, so no factor of pixel areas enters.
4. *Stars and sharpness.* The coarse plane of three scales of the multiscale median transform
   (radii 1, 2, 4) holds what is wider than about eight working pixels; the plane less it is the
   star layer. A pixel more than 3 noise widths above 0 in the star layer of either image, and
   every pixel within 2 pixels of one, is left out of both, as is every pixel where either has no
   value. The sharpness of each image is the median, over single stars at least 20 noise widths
   high, of the second moment sigma^2 = sum v r^2 / (2 sum v) of the star layer in a box of 7 x 7
   pixels. The sharper image is blurred by a Gaussian of sigma_k^2 = |sigma_R^2 - sigma_T^2| for
   the fit (and the star mask widened by 2 sigma_k), so that structures near the size of a cell
   lose as much of their contrast to the cells around them in both: the simplest form of the
   matching kernel of image subtraction (Alard and Lupton 1998). The console gives both widths.
5. *Cells.* 8 working pixels across, 16 to 64 along the longer side; each is the mean of the
   pixels that remain, the same pixels in both; a cell where less than a quarter remains is left
   out. A mean is linear in the sky, as a median is not: the faint stars that stay add their flux
   to both alike whatever their widths, and a gradient across a cell does not bias it.
6. *The fit,* per channel (below).
7. *Same sky.* A working pixel more than 5 noise widths above 0 in a star layer is a star pixel.
   Where both have at least 20, the share c of the image's star pixels that lie on or next to one
   of the reference's must be at least 1/6, and either at least three times the share p that
   chance gives (the part of the image on or next to a reference star) or, where the reference's
   stars are dense, (c - p) / (1 - p) >= 1/3. Otherwise the step stops: the solutions do not put
   the same sky in the same place (a wrong solution, an image mirrored or turned after it was
   solved, another field).
8. *The correction.* C = S - L at the cells, brought by natural cubic splines to a grid of nodes
   (three per Gradient scale, 6 to 25 along the longer side), rounded to float there, and from
   the nodes to every pixel by the same splines (`detail::PixelSurface`, shared with Gradient
   Removal). Additive: out = in - C, which is the blend mode Subtract of a layer holding C, so the
   correction layer gives the corrected image bit for bit. With Vignetting part: out = (in - (C +
   L)) / V + L, V = B / mean(B). Only the smooth model touches the samples.

**The fit.** S is the Whittaker smoother of Gradient Removal's flexible surface (thin-plate
penalty Q(S) in divided differences, P. H. C. Eilers 2003), with stiffness lambda = (s N / (2
pi))^4 for the Gradient scale s and N cells along the longer side: structures larger than s are
gradient. B = sum_k beta_k phi_k with phi = {1} or, with Vignetting part, {1, u, v, u^2 + v^2 -
1/3} (u, v from the centre in half diagonals: vignetting falls with the distance from the axis,
the slopes move its centre). The regressors are X_0 = R and X_k = phi_k (R - m) for k >= 1, m the
median of R: vignetting dims the sky's light, not the reference's level, and phi_k m, a surface
of second degree, would otherwise tie the gains to the curvature of the gradient (S takes
-m sum_{k>=1} beta_k phi_k, which is given back to it). The problem

    min over beta, S of  sum_i w_i (T_i - sum_k beta_k X_k,i - S_i)^2 + lambda Q(S)

is solved exactly by profiling: for fixed beta, S = H (T - sum beta_k X_k) with the hat matrix H
= (W + lambda P)^-1 W, and the remaining quadratic in beta has its minimum at

    sum_l [sum_i w_i (X_k,i (X_l - H X_l)_i - phi_k,i phi_l,i sigma_i^2 (1 - H_ii))] beta_l
        = sum_i w_i X_k,i (T - H T)_i.

So the scale is the regression of the parts of T and R that the smoother does not take: the
structures between the stars and Gradient scale, which the gradient does not have. The term in
sigma_i^2 is the errors-in-variables correction (W. A. Fuller, "Measurement Error Models",
Wiley 1987, section 1.1): the reference's noise e in X adds E[e_i (e - H e)_i] = sigma_i^2 (1 -
H_ii) to every diagonal product and would pull the scale towards 0 (by 10 to 20 % in the noisy
synthetic references of the tests). sigma_i is the noise of a reference pixel (1.4826 times the
MAD of x - (left + right) / 2 along its rows, divided by sqrt(3/2), over the pixels the cells
keep) over the square root of the reference pixels cell i averages; H_ii comes from 16 probe
vectors z of fixed random signs, H_ii ~ mean of z_i (H z)_i (M. F. Hutchinson 1990; Bekas,
Kokiopoulou and Saad 2007), smoothed with the other right-hand sides of the same factorisation.
The cells are reweighted: a cell whose residual lies more than Tolerance robust widths (1.4826
MAD, at least 0.002 of the 10-90 % spread of T) from the median keeps the weight 0.001 (halos,
saturated cores, a comet, a satellite trail, a sky that differs), until the weights stay (at most
20 fits). The scale's standard error is sigma sqrt(g^T A^-1 g), g the means of the phi_k. Where
the reference shows no structure in the band, a scale with a relative error above 20 % or at or
below 0 is replaced by the ratio of the header flux factors (`header_flux_factor`: what Flux
Calibration recorded in both headers, each channel's factor over the area of a pixel, the
reference's over the image's), or the step stops and asks for a given scale (Reference scale:
Given). A scale more than three errors below 0 means that the two disagree.

**Which field ratio.** The reference's gradient over the image's footprint is what comes in. For
a gradient that varies smoothly over the reference's field, of amplitude A_R from edge to edge,
the part over a footprint 1/rho as wide is, to first order, a plane of amplitude A_R / rho, and
its curvature is A_R / rho^2. Left as it is, the plane comes in whole (scaled by B); a plane
fitted to the reference over its field removes the plane part, and leaves the curvature, about
A_R / rho^2 plus the slope that a curvature gives at the footprint's offset from the reference's
centre; a curved surface leaves the third-order part. The method thus holds where rho is large
(3 or more: a ninth of the reference's curvature) or where the reference was taken under a sky
whose gradient is small against the image's. Below rho = 3 the console warns that the
reference's own gradient comes in. In the synthetic test (rho = 4, a reference gradient of a
plane plus a dome), as shares of the nebula's peak: As it is 0.41 against the bound A_R / rho of
0.40, a plane 0.31 against the dome's A_R / rho^2 term of 0.32, a curved surface 0.07.

**Settling.** A document settles the step (`Process::settle`): the model at the nodes, L and the
gains are written into Model: Given as text ("model W H nx ny C additive|vignetting", then per
channel "channel L [gains g0 g1 g2 g3]" and a line of nx ny floats in their shortest form), so
that the history, a process icon and a replay correct without the reference. The text has at
most 25 x 25 values per channel, fewer for many channels, so that it fits in a process icon
(32000 characters); the history keeps that text, no pixels. A step applied as a layer
(`Document::apply_as_layer`) settles in the same way. A process icon keeps Model: Fit with the
reference's name and fits again where it is applied.

**Results and interfaces.** Result: Corrected image, Background model (C + L) or Correction
layer (C); the window's Background keeps the model as an image or as a layer that corrects
(`FittedModel`, as Gradient Removal; not with Vignetting part, whose correction divides). The
messages: coverage, field ratio and what was done to the reference, the star coincidence, the
widths of the stars, and per channel "scale b +- e from ...; level L; largest correction;
the two differ by A before and B after it (robust widths over N cells, M left out)", with the
range of B / mean(B) for Vignetting part. Reference channel: Matching (channel to channel; a grey
reference serves every channel, with a caution that it assumes one colour), Luminance, Red, Green
or Blue. The program reads the reference among the open images by name, as Linear Fit does; the
window has no live preview. `starbench-cli apply reference_gradient_removal <in> <out>
--reference <file>`; Python `starbench.remove_gradient_by_reference(image, reference, ...)`,
which fits, applies unless `apply=False` and returns the settled parameters, messages and
cautions; MCP `apply_process` with the reference named among the open images. There is no GPU
or tiled path, as for Gradient Removal.

**Limits.**

- The reference must show the structures in the band between the stars and Gradient scale with
  some contrast; a field of stars on an empty sky fixes no scale, and the step then needs the
  header flux factors or a given scale.
- Noise in the reference is corrected for in the mean, but not all of its effect is in the
  stated error: in the synthetic colour test with the default reference's noise, the channels
  with 0.8 and 0.6 of the structure's contrast came out 9 and 11 % high, several stated errors
  (2 % for the full contrast; within 1 % without noise). A scale error delta b leaves delta b
  times the reference's large structure in the correction.
- Sharpness is matched with one Gaussian from the median star; a reference whose stars vary over
  the field, or are saturated in most of it, is matched only roughly.
- Where bright nebulae fill much of the reference, a plane or curved surface fitted to it takes
  part of their slope for a gradient; As it is suits a reference known to be flat.
- The scale is fitted per channel, which matches a reference through another filter only where
  the nebulae have one colour; a grey reference for a colour image assumes it.
- Vignetting part: the fall of B is fixed by the structures, which in a field with one central
  nebula weigh unevenly; in the test the fitted range 0.76 to 1.10 stands against 0.78 to 1.11,
  and a field without vignetting gives 0.96 to 1.02 rather than 1.
- Whatever the reference does not show (a comet, a satellite trail, a transient) is a difference
  and is rejected only where it is small against the cells.

**Tests** (`tests/reference_gradient_removal_test.cpp`, `python/tests/test_reference_gradient.py`,
`cli.apply_reference_gradient_removal*`, the MCP test "apply_process removes a gradient against an
open reference image"), all on synthetic skies: one invented sky of a large faint nebula, clumps
and stars seen as a 900 x 600 image at 4 arcseconds with a gradient and as a reference four times
as wide at 12 arcseconds, turned, with wider stars, 0.6 times the gain, saturated stars and noise.
As shares of the nebula's peak, the departure of the fitted background from the gradient added
(largest, rms): 0.07, 0.010 here against 0.64, 0.28 for Gradient Removal's flexible surface and
1.05, 0.27 for its polynomial; saturation in either image 0.07; about 60 % coverage 0.05 over the
covered part; a mirrored reference whose solution says so 0.04. Refused: 15 % coverage, no
overlap, another part of the sky, a reference mirrored after it was solved, no solution in
either, too coarse a reference, a missing reference. Further: the reference's own gradient
against the bounds above; vignetting (largest departure 0.06 with the part, 0.11 without);
colour, grey and luminance references; given scales and header flux factors; settling and replay
without the reference; the model as image and as layer; threads and cancellation.

## A survey as the reference

<!-- MOVED FROM README.md 1335-1354 -->

For an H-alpha image without a reference image of its own, Reference: H-alpha all-sky map takes
the composite H-alpha map of D. P. Finkbeiner (2003), made from the surveys VTSS, SHASSA and
WHAM, as the reference. It is fetched for the image's field from hips2fits, the cutout service of
the CDS in Strasbourg (alasky.cds.unistra.fr, or its mirror alaskybis.cds.unistra.fr), through the
star catalogue's settings: its cache keeps the cutout, so the same field is asked for once, and
with online queries off only the cache is used. Sent are the centre, size and orientation of the
image's field and the program's name and version, nothing else; the console says so before it
asks. The map resolves 6' where VTSS or SHASSA cover the sky and only about 1 degree where WHAM
alone does, so it serves wide fields: at least 3.2 degrees along the longer side, and 32 degrees
where the map is at 1 degree, which the step tells from the cutout and says. It shows H-alpha
only: a colour, luminance or other narrowband image is refused, and in SHASSA's southern fields
up to a third of its brightness can be [N II]. The image's flux calibration does not apply; the
scale comes from the structures both show. `starbench-cli apply reference_gradient_removal
<input> <output> --reference-source halpha_survey` (with `--cache` and `--offline`), in Python
`starbench.remove_gradient_by_reference(image, "halpha_survey")`, over MCP `apply_process` with
`reference_source` set to `halpha_survey`. Work that uses the result should repeat the
acknowledgements that Help › About Starbench lists under Acknowledgements: the paper of the map,
the three surveys and the CDS's hips2fits and HiPS (doi:10.26093/cds/aladin/3a4t-avb).
See [Sharing a result](../licensing.md#sharing-a-result) for a sample notice and the
survey's guidance on displaying its images.

<!-- MOVED FROM docs/architecture.md 6913-7025 -->

Reference: H-alpha all-sky map takes, in place of an open image, the composite H-alpha map of
D. P. Finkbeiner (2003), fetched for the image's field at run time (`starbench/sky_survey.h`,
`engine/src/catalogue/sky_survey.cpp`). Nothing of the map is part of Starbench.

**Source.** The map combines three surveys: the Virginia Tech Spectral-Line Survey (VTSS, 11.7 %
of the sky in the paper's composite) and the Southern H-Alpha Sky Survey Atlas (SHASSA, 64.0 %),
both smoothed to 6' FWHM, and the Wisconsin H-Alpha Mapper (WHAM, the remaining 24.3 %) at
about 1 degree. The unit is the rayleigh (10^6 / 4 pi photons cm^-2 s^-1 sr^-1); the zero level
is tied to WHAM, which measures H-alpha without the geocoronal emission, and the calibration is
good to about 10 %. The paper names its artefacts: residuals of stars, masked bright objects,
ghosts and bleed trails, the LMC, SMC and M31 left as they are, and seams where the surveys
meet. The SHASSA filter (3.2 nm) passes [N II] 654.8 and 658.3 nm at about 39 % and 26 % of its
transmission, against 78 % at H-alpha (Gaustad et al. 2001, section 2.2), so where the 658.3 nm
line is as bright as H-alpha a third of the measured brightness can be [N II]; the VTSS filter
is 1.75 nm wide. The map is served by the CDS as the HiPS CDS/P/Finkbeiner (order 3, tiles of
128 pixels, so about 3.4' per pixel) under ODbL-1.0 (DOI 10.26093/cds/aladin/3a4t-avb); NASA's
SkyView states the map itself as public domain. The credits the paper and the CDS ask for are
in the About window, `cmake/StarbenchNotices.cmake` (entry `halpha-map`), and the process's
credit lines (`CreditKind::data`).

**The request.** hips2fits, the CDS's cutout service, cuts a HiPS to any grid. One GET of
`https://alasky.cds.unistra.fr/hips-image-services/hips2fits` with the parameters
`hips=CDS/P/Finkbeiner`, `width`, `height`, `format=fits` and `wcs`, a JSON object holding
NAXIS1/2, CTYPE1/2 (RA---TAN, DEC--TAN), CRVAL1/2, CRPIX1/2 and CD1_1 to CD2_2.
The service honours that grid exactly, rotation and parity included (its answer gives the same
grid as PC and CDELT); the shorter form with ra, dec and fov puts the reference pixel half a
pixel off, and the service refuses POST (HTTP 405). Sent are the field's centre, size and
orientation, and the name and version of Starbench as the user agent; nothing else. The answer
is a FITS image of 32-bit floats, its first row at the grid's y = 0, NaN where the HiPS has no
value; an error is a JSON object with a title and a description (an unknown HiPS gives HTTP
400). The mirror alaskybis.cds.unistra.fr is asked where the first host fails with HTTP 5xx,
no answer or an unreadable file; a 4xx stops with the service's own words. The limits: 10
seconds for the connection, 60 of silence, 120 for the request; the step's cancellation stops
it. The service states no rate limit and at most 50 million pixels per cutout; one step asks
once.

**The grid rule.** The gnomonic projection at the image's centre, with the image's orientation
and parity there (its solution's linear map at the centre, by differences of half a pixel), in
pixels of max(finest / 2, longer side / 1024) = max(3', longer side / 1024): two samples across
the map's finest beam, and no finer than the 1024 working pixels of step 3. The cutout holds
the 33 points along each edge of the image with 2 pixels to spare on each side, its reference
pixel at its centre, at most 2048 pixels a side. A pole or RA 0 inside the field needs nothing
more: the grid is the tangent plane at the image's centre.

**What the step does with it.** The access is that of the star catalogue
(`ExecutionContext::catalogue`, `StarCatalogue::survey_cutout`): its cache folder (subfolder
`surveys`, one file per request named after the HiPS and a hash of the query, the files used
longest ago removed beyond 256 MB), its switch for online queries and its question. A second
run for the same field asks nothing. Before the fetch the step refuses an image of more than one
channel (colour, luminance: their light is mostly continuum), an image whose FILTER names
another filter (and cautions where FILTER names none), and a field whose longer side spans fewer
than 64 samples of half the finest resolution, the rule of step 3: 3.2 degrees. After it, it
refuses a cutout with values for less than a quarter of the field (cautions below 99 %), and
tells how finely the map resolves the field from the cutout itself: the variance of each sample
less the mean of its eight neighbours over the variance about a fitted plane. A map smoothed to
6' keeps 10^-3 to 10^-1 of its variance there at pixels of 3', one smoothed to 1 degree less
than 10^-4 (the real cutouts: -2.3, -2.7 and -1.1 in log10 for VTSS and SHASSA fields, -4.2 to
-4.6 for WHAM-only fields), and 10^-3.5 divides them. Below it over the whole cutout, the field
must span 32 degrees (64 samples of half a degree), else the step stops; below it in a quarter,
a caution says the field is partly at 1 degree. The cutout's header gets the resolution as BMAJ
and BMIN (6', or 1 degree where the whole field is at WHAM's), and a reference whose header
states a resolution is taken as a map without stars: the working grid keeps the image's pixels
(up to 1024 along the longer side) rather than the map's, where the image's stars would fill
every working pixel; the image's coarse plane of step 4 (its stars removed) is blurred by the
stated resolution, and the map goes through the same median transform, so that structures near
the size of a star are taken from both and do not lower the scale; no star is left out of the
cells, and step 7 is replaced by a message, there being no stars to compare. Automatic takes the
map as it is. An open image with the same samples and header gives the same model, bit for bit.
The step settles like any other: the history, undo, redo, replay and process icons keep the
model and need neither the network nor the cache. The window offers no live preview.

**Usage.** In the window, Reference: H-alpha all-sky map. `starbench-cli apply
reference_gradient_removal <in> <out> --reference-source halpha_survey` (with `--cache`,
`--offline`, `--local` as for the star catalogue; `--reference` keeps naming a file). Python
`starbench.remove_gradient_by_reference(image, "halpha_survey", cache=..., online=...,
transport=...)`. MCP `apply_process` with `reference_source` set to `halpha_survey`. The console
names the service and the centre and size it was sent, before it is asked. Another HiPS survey
is another entry of `sky_surveys()`: its HiPS, unit, resolutions, band and credits.

**Limits.**

- The map resolves 6' at best and about 1 degree where only WHAM covers the sky (about a quarter
  of it, in the north outside the VTSS fields): only structure larger than that is compared, and
  the image's gradient is told from nebulae only at those scales.
- The scale is fitted from the structures both show; the image's flux calibration does not
  apply, the map being in rayleighs of a line.
- In SHASSA fields the map holds [N II] as well (up to a third of the brightness); an H-alpha
  filter of 3 to 7 nm passes it too, a narrower one less.
- Star residuals, masks, seams and the unprocessed Magellanic Clouds and M31 are in the map and
  are differences the fit rejects only where they are small against the cells.
- Offline, with nothing in the cache, the step stops and names the switch; the service down on
  both hosts stops it with the hosts' answers.

**Tests** (`tests/sky_survey_test.cpp`, the cases tagged `[survey]` in
`tests/reference_gradient_removal_test.cpp`, `python/tests/test_reference_gradient.py`,
`cli.apply_survey_reference*`, the MCP test "apply_process removes a gradient against the
H-alpha all-sky map"), with a fake hips2fits (`tests/survey_test_support.h`, and `fake_curl`)
that reads the grid from the URL and fills it with an invented map; nothing goes to the network.
The request: centre, size, rotation, parity, RA 0, near both poles, too wide a field, the URL's
parameters and that it carries the grid exactly; reading the answer and refusing another grid,
size or a short file; the cache (a second run asks nothing, also offline; a damaged file is asked
again); offline, a refused question, the mirror, both hosts down, HTTP 400, cancellation; the
resolution of a field at 6', at 1 degree and mixed; the beam keywords; the credits. The process,
on a field of 4.5 x 3 degrees at 18 arcseconds with a nebula of 0.67 degrees (sigma), stars,
noise and a gradient, against the map of the same sky without stars at 6': the departure of the
fitted background from the gradient (largest, rms, as shares of the nebula's peak) is 0.05,
0.015, against 0.95, 0.28 for Gradient Removal's flexible surface and 0.52, 0.15 for its
polynomial; the scale comes out 0.00105 for 0.001 (0.00101 on the Python test's field of 5 x 3.4
degrees at 90 arcseconds, where the clumps of 4' to 8' are near the size of a star). The same
model from the same data as an open image; settling and replay without catalogue or cache;
refusals of a colour image, another filter, a field of 1 degree, a field at 1 degree's
resolution, a field outside the map, no catalogue; cautions without FILTER and for a field
partly without values; offline and cancellation.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU reference_gradient_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU reference_gradient_removal -->

## From the command line and Python

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 7027-7048; 7049-7051 segments 1, 2 reworded, 3; 7052-7055 -->

**Sources.** The idea of comparing an image with a wide-field reference at large scales after a
multiscale median transform, and of scaling the two by their flux calibrations: V. Peris,
"Multiscale Gradient Correction", tutorial, Pleiades Astrophoto, 8 April 2020,
https://pixinsight.com/tutorials/multiscale-gradient-correction/, and V. Peris and J. Conejero,
"The New MultiscaleGradientCorrection Tool", PixInsight Forum, from 30 November 2024,
https://pixinsight.com/forum/index.php?threads/the-new-multiscalegradientcorrection-tool.24528/
(descriptive text only). The survey gradient correction of Seti Astro Suite Pro (Franklin Marek,
GPL-3.0, https://github.com/setiastro/setiastrosuitepro, `survey_gradient.py`) was read for the
study; the least coverage of a quarter is taken from it and credited in the process. No code was
taken from either. The method in its present form: the joint fit of a scale and a smooth
background of C. Alard and R. H. Lupton, ApJ 503 (1998), 325-331, profiled; the band-passed
scale fit of M.-A. Miville-Deschenes and G. Lagache, ApJS 157 (2005), 302-323, and A. M. Meisner
and D. P. Finkbeiner, ApJ 781 (2014), 5; the median transform of J.-L. Starck, F. Murtagh and A.
Bijaoui (1998); the smoother of P. H. C. Eilers, Analytical Chemistry 75 (2003), 3631-3636; the
errors-in-variables correction of W. A. Fuller (1987); the trace estimator of M. F. Hutchinson,
Communications in Statistics - Simulation and Computation 19 (1990), 433-450, and its diagonal
form of C. Bekas, E. Kokiopoulou and Y. Saad, Applied Numerical Mathematics 57 (2007),
1214-1229. For the survey: D. P. Finkbeiner, "A Full-Sky H-alpha Template for Microwave
Foreground Prediction", ApJS 146 (2003), 407; J. E. Gaustad et al., "A Robotic Wide-Angle
H-alpha Survey of the Southern Sky", PASP 113 (2001), 1326, section 2.2; L. M. Haffner et al.,
ApJS 149 (2003), 405; the properties of the HiPS CDS/P/Finkbeiner and the hips2fits description
of the CDS, https://alasky.cds.unistra.fr/hips-image-services/hips2fits; the FITS Standard 4.0
for the world coordinates of the request. The survey gradient correction of Seti Astro Suite Pro was
read for how it reads the map; no code was taken. Read as well, nothing taken: V. Peris, J. Conejero et al., "The Multiscale All-Sky Reference
Survey Project", 12 November 2023, https://pixinsight.com/doc/docs/MARS/MARS.html.
Read as well, nothing taken: Pleiades Astrophoto, "MARS DR2", 21 June 2026,
https://pixinsight.net/dev/index.php?articles/mars-dr2.18/.

## See also
