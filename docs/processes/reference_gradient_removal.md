<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Gradient Removal by Reference

`reference_gradient_removal` · Menu: Background · Linear data: yes · GPU: CPU only

Gradient Removal by Reference compares your image with a second image of the same sky that does not
have the gradients of your night. What is bright over large areas in your image and not in the
reference is the gradient, and only that is subtracted. Large faint nebulae that the reference shows
stay.

## When to use it

- A nebula or dust fills most of the frame, and [Gradient Removal](gradient_removal.md) takes a part
  of it away. A surface fitted to the image alone cannot tell a gradient from a nebula of the same
  size.
- You have a plate-solved image of the same region: a wide-field frame of a short lens, a stack from
  a darker site or a survey image. It may differ from yours in size, scale, rotation, sharpness and
  brightness.
- You have an H-alpha image of a wide field and no such reference. The H-alpha all-sky map can take
  its place; see [below](#a-survey-as-the-reference).
- Apply it to the linear image, after cropping and before stretching. Both images need an
  astrometric solution; [Plate Solve](../procedures/plate_solve.md) makes one.

### Which reference to take

The reference has a gradient of its own, and what of it lies over your image comes in with it. If
your image covers only a small part of the reference, that part is small: of a slope across the
reference, an image a third as wide sees a third, and of a bend about a ninth.

- Take a reference at least three times as wide as the image, or one from a sky that is much darker.
- **Reference gradient** takes a plane or a curved surface off the reference first. **Automatic**
  removes a plane from an open image that is at least three times as wide.
- Choose **As it is** for a reference known to be even. Where bright nebulae fill much of the
  reference, a surface fitted to it takes part of their light for a gradient.
- The filter should be the same. The scale is fitted for each channel, which matches another filter
  only where the nebulae have one colour.

## In the program

The process has no window of its own. Open Gradient Removal and set **Method** to **By reference**.
Choose the reference among the open images in **Reference image**, and set **Gradient scale** to the
size of the smallest structure that you count as a gradient.

There is no preview: **Apply** reads the reference and fits the surface. The console then says

- how much of the image the reference covers, and how much wider its field is;
- what was done to the reference's own gradient;
- how many of the star pixels of both images lie on each other;
- for each channel the scale and where it comes from, the level kept, the largest correction, and
  how far the images differ before and after it.

The step keeps the fitted surface: **Model** becomes **Given**, and **Given model** holds the
surface. Undo, redo and an icon made of the step need the reference no more. An icon made from the
settings of the window keeps **Fit** and fits again where you apply it, so it needs the reference
there.

**Result** shows the corrected image, the background model or the correction layer. **Background**
keeps the model as an image or as a layer that corrects, as in
[Gradient Removal](gradient_removal.md#keeping-the-background). With **Vignetting part** on, neither
the correction layer nor **Background** is available, because that correction subtracts and divides.

The process cannot be an adjustment layer, since it reads another image.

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

`given_model` fits only an image of the same size and number of channels.

These combinations are refused: **Given** scales together with **Vignetting part**; a number of
given scales that is neither 1 nor that of the channels, or a scale not above 0; **Vignetting part**
with **Result** set to **Correction layer**.

## Method

1. **Overlap.** A lattice of 33 × 33 points over the image goes to the sky by the solution of the
   image, and into the reference by that of the reference. The share of the points inside the
   reference is the coverage. None stops with "does not overlap the image", below a quarter with
   "covers only ... %" (the least coverage of the survey gradient correction of Seti Astro Suite
   Pro).

   Below 99 % a caution says that the surface is continued beyond the reference and may be off
   there. Another caution comes if the reference is less than three times as wide as the image.

   Code: `engine/src/processes/reference_gradient_removal.cpp`, function `fitted_model_of`.

2. **The reference's own gradient.** If **Reference gradient** asks for it, Gradient Removal takes a
   polynomial of degree 1 or 2 off the whole reference. The nebulae of your field are a small part
   of a wide reference, so its cells there are rejected.

   Code: `engine/src/processes/reference_gradient_removal.cpp`, function `fitted_model_of`.

3. **One grid.** Both images are brought onto a coarse working grid, about as fine as the coarser of
   the two, with at most 1024 pixels along the longer side. The finer image is averaged; nothing is
   sharpened. See [Widening where the image is
   reduced](../methods/interpolation.md#widening-where-the-image-is-reduced).

   Code: `engine/src/processes/reference_gradient_removal.cpp`, functions `working_plane`,
   `reference_map` and `mapped_plane`.

4. **Stars.** Three steps of a [median transform](../methods/multiscale-median.md) with the radii 1,
   2 and 4 leave a picture without stars. What they take away is the star layer [S4]. Pixels more
   than 3 noise widths above 0 in the star layer of either image are left out of both, with
   everything within 2 pixels of them, and more if step 5 blurs one of the images.

   Code: `engine/src/processes/reference_gradient_removal.cpp`, functions `without_stars`,
   `star_layers` and `planes_for_cells`.

5. **Sharpness.** The sharper of the two is blurred to the sharpness of the other, on the working
   grid only. See [PSF matching](../methods/psf-matching.md#image-and-reference-on-a-coarse-grid).
   With fewer than five single bright stars in one of them, they are compared as they are.

   Code: `engine/src/processes/reference_gradient_removal.cpp`, functions `star_sharpness` and
   `blurred`.

6. **Same sky.** The stars of both images have to lie on each other. If they do not, the process
   stops: the images show different fields, or one was mirrored, turned or cropped after it was
   solved. A mirrored reference is no problem if its solution says so.

   Code: `engine/src/processes/reference_gradient_removal.cpp`, function `star_coincidence`.

7. **Fit.** The working grid is divided into cells, and each cell gets the mean of its remaining
   pixels in both images. In each channel the cells of the image are described as those of the
   reference times a scale, plus a smooth surface.

   Code: `engine/src/processes/reference_gradient_removal.cpp`, functions `cell_means` and
   `fit_channel`.

8. **Correction.** The surface less its level is stored at a small grid of nodes, brought to the
   pixels by splines and subtracted. The grid has three nodes per **Gradient scale**, 6 to 25 along
   the longer side, and fewer for an image of many channels, so that the text of the model fits into
   a process icon. No sample of the reference enters the result, neither its noise nor its detail.

   Code: `engine/src/processes/reference_gradient_removal.cpp`, functions `nodes_along`,
   `correction_at_nodes` and `apply_model`.

## A survey as the reference

For an H-alpha image without a reference image of its own, Reference: H-alpha all-sky map takes the
composite H-alpha map of D. P. Finkbeiner (2003), made from the surveys VTSS, SHASSA and WHAM, as
the reference. It is fetched for the image's field from hips2fits, the cutout service of the CDS in
Strasbourg (alasky.cds.unistra.fr, or its mirror alaskybis.cds.unistra.fr), through the star
catalogue's settings: its cache keeps the cutout, so the same field is asked for once, and with
online queries off only the cache is used. Sent are the centre, size and orientation of the image's
field and the program's name and version, nothing else; the console says so before it asks. The map
resolves 6' where VTSS or SHASSA cover the sky and only about 1 degree where WHAM alone does, so it
serves wide fields: at least 3.2 degrees along the longer side, and 32 degrees where the map is at 1
degree, which the step tells from the cutout and says. It shows H-alpha only: a colour, luminance or
other narrowband image is refused, and in SHASSA's southern fields up to a third of its brightness
can be [N II]. The image's flux calibration does not apply; the scale comes from the structures both
show.
`starbench-cli apply reference_gradient_removal <input> <output> --reference-source halpha_survey`
(with `--cache` and `--offline`), in Python
`starbench.remove_gradient_by_reference(image, "halpha_survey")`, over MCP `apply_process` with
`reference_source` set to `halpha_survey`. Work that uses the result should repeat the
acknowledgements that Help › About Starbench lists under Acknowledgements: the paper of the map, the
three surveys and the CDS's hips2fits and HiPS (doi:10.26093/cds/aladin/3a4t-avb). See [Sharing a
result](../licensing.md#sharing-a-result) for a sample notice and the survey's guidance on
displaying its images.

### The map and the request

Reference: H-alpha all-sky map takes, in place of an open image, the composite H-alpha map of D. P.
Finkbeiner (2003), fetched for the image's field at run time (`starbench/sky_survey.h`,
`engine/src/catalogue/sky_survey.cpp`). Nothing of the map is part of Starbench.

**Source.** The map combines three surveys: the Virginia Tech Spectral-Line Survey (VTSS, 11.7 % of
the sky in the paper's composite) and the Southern H-Alpha Sky Survey Atlas (SHASSA, 64.0 %), both
smoothed to 6' FWHM, and the Wisconsin H-Alpha Mapper (WHAM, the remaining 24.3 %) at about 1
degree. The unit is the rayleigh (10^6 / 4 pi photons cm^-2 s^-1 sr^-1); the zero level is tied to
WHAM, which measures H-alpha without the geocoronal emission, and the calibration is good to about
10 %. The paper names its artefacts: residuals of stars, masked bright objects, ghosts and bleed
trails, the LMC, SMC and M31 left as they are, and seams where the surveys meet. The SHASSA filter
(3.2 nm) passes [N II] 654.8 and 658.3 nm at about 39 % and 26 % of its transmission, against 78 %
at H-alpha (Gaustad et al. 2001, section 2.2), so where the 658.3 nm line is as bright as H-alpha a
third of the measured brightness can be [N II]; the VTSS filter is 1.75 nm wide. The map is served
by the CDS as the HiPS CDS/P/Finkbeiner (order 3, tiles of 128 pixels, so about 3.4' per pixel)
under ODbL-1.0 (DOI 10.26093/cds/aladin/3a4t-avb); NASA's SkyView states the map itself as public
domain. The credits the paper and the CDS ask for are in the About window,
`cmake/StarbenchNotices.cmake` (entry `halpha-map`), and the process's credit lines
(`CreditKind::data`).

**The request.** hips2fits, the CDS's cutout service, cuts a HiPS to any grid. One GET of
`https://alasky.cds.unistra.fr/hips-image-services/hips2fits` with the parameters
`hips=CDS/P/Finkbeiner`, `width`, `height`, `format=fits` and `wcs`, a JSON object holding NAXIS1/2,
CTYPE1/2 (RA---TAN, DEC--TAN), CRVAL1/2, CRPIX1/2 and CD1_1 to CD2_2. The service honours that grid
exactly, rotation and parity included (its answer gives the same grid as PC and CDELT); the shorter
form with ra, dec and fov puts the reference pixel half a pixel off, and the service refuses POST
(HTTP 405). Sent are the field's centre, size and orientation, and the name and version of Starbench
as the user agent; nothing else. The answer is a FITS image of 32-bit floats, its first row at the
grid's y = 0, NaN where the HiPS has no value; an error is a JSON object with a title and a
description (an unknown HiPS gives HTTP 400). The mirror alaskybis.cds.unistra.fr is asked where the
first host fails with HTTP 5xx, no answer or an unreadable file; a 4xx stops with the service's own
words. The limits: 10 seconds for the connection, 60 of silence, 120 for the request; the step's
cancellation stops it. The service states no rate limit and at most 50 million pixels per cutout;
one step asks once.

**What the step does with it.** The access is that of the star catalogue
(`ExecutionContext::catalogue`, `StarCatalogue::survey_cutout`): its cache folder (subfolder
`surveys`, one file per request named after the HiPS and a hash of the query, the files used longest
ago removed beyond 256 MB), its switch for online queries and its question. A second run for the
same field asks nothing.

The step settles like any other: the history, undo, redo, replay and process icons keep the model
and need neither the network nor the cache. The window offers no live preview.

**Usage.** In the window, Reference: H-alpha all-sky map.
`starbench-cli apply reference_gradient_removal <in> <out> --reference-source halpha_survey` (with
`--cache`, `--offline`, `--local` as for the star catalogue; `--reference` keeps naming a file).
Python
`starbench.remove_gradient_by_reference(image, "halpha_survey", cache=..., online=..., transport=...)`.
MCP `apply_process` with `reference_source` set to `halpha_survey`. The console names the service
and the centre and size it was sent, before it is asked. Another HiPS survey is another entry of
`sky_surveys()`: its HiPS, unit, resolutions, band and credits.

### Whether the map fits the image

Before the request, the process refuses an image of more than one channel, an image whose keyword
FILTER names another filter, and a field that is too small. Without FILTER it goes on with a
caution. After the request, it refuses a cutout with values for less than a quarter of the field,
and cautions below 99 %.

The cutout has the orientation of the image and lies around its centre. Its pixels are

$$
q = \max\left(3', \frac{\ell}{1024}\right)
$$

Code: `engine/src/catalogue/sky_survey.cpp`, function `survey_pixel_scale`.
Starbench's choice: two samples across the finest resolution of the map, 6', and no more than the
1024 pixels of the working grid.

Here $\ell$ is the angle that the longer side of the image spans. That side has to span at least 64
such pixels, which gives the 3.2 degrees. The cutout reaches 2 pixels beyond the edges of the image.
A field that would need more than 2048 pixels on a side is refused as too wide.

How finely the map resolves the field is told from the cutout itself, by the share of its variance
between neighbouring pixels: the mean square of each sample less the mean of its eight neighbours,
over the mean square about a plane fitted to the cutout. At 6' this share is about $10^{-3}$ to
$10^{-1}$, at 1 degree less than $10^{-4}$. The process divides them at $10^{-3.5}$.

Code: `engine/src/catalogue/sky_survey.cpp`, functions `fine_variance_share` and
`survey_resolution`.
Starbench's choice: a map smoothed to 1 degree keeps almost none of its variance between neighbours.

- Below it over the whole cutout, the map is at 1 degree, and the field must span 32 degrees: 64
  samples of half a degree.
- Above it over the whole, but below it in at least one quarter of the cutout: a caution says that
  part of the field is at 1 degree.
- Pixels coarser than 3', or too few values, leave the question open, and a message says so.

### How the map is compared

The map has no stars and is far coarser than the image, so steps 3 to 6 differ:

- The working grid keeps the pixels of the image, up to 1024 along the longer side. On the pixels of
  the map, the stars of the image would fill every pixel.
- The stars of the image are removed with the median transform, and what is left is blurred to the
  resolution of the map. The map goes through the same transform, so that structures as small as a
  star are missing in both.
- No star is left out of the cells, and no stars are compared. The solution of the image alone
  places the map.
- **Automatic** leaves the map as it is.

The step writes the resolution into the header of the cutout as BMAJ and BMIN. An open image whose
header has BMAJ is compared in the same way; only **Automatic** treats it as any open image.

### Limits of the map

- Only structures larger than 6', or 1 degree where only WHAM covers the sky, are compared. The
  gradient is told from nebulae at those sizes only.
- Residuals of stars, masked objects, seams and the galaxies left in the map are differences like
  any other. The fit leaves them out only where they are small against the cells.
- Offline, with nothing in the cache, the step stops and names the switch; the service down on both
  hosts stops it with the hosts' answers.

### Tests with the map

**Tests** (`tests/sky_survey_test.cpp`, the cases tagged `[survey]` in
`tests/reference_gradient_removal_test.cpp`, `python/tests/test_reference_gradient.py`,
`cli.apply_survey_reference*`, the MCP test "apply_process removes a gradient against the H-alpha
all-sky map"), with a fake hips2fits (`tests/survey_test_support.h`, and `fake_curl`) that reads the
grid from the URL and fills it with an invented map; nothing goes to the network. The request:
centre, size, rotation, parity, RA 0, near both poles, too wide a field, the URL's parameters and
that it carries the grid exactly; reading the answer and refusing another grid, size or a short
file; the cache (a second run asks nothing, also offline; a damaged file is asked again); offline, a
refused question, the mirror, both hosts down, HTTP 400, cancellation; the resolution of a field at
6', at 1 degree and mixed; the beam keywords; the credits.

In `tests/reference_gradient_removal_test.cpp`, an H-alpha image with a large nebula, stars, noise
and a gradient is corrected against a made map of the same sky at 6'. The surface found differs from
the gradient by less than 0.08 of the peak of the nebula everywhere. The polynomial and the flexible
surface of Gradient Removal, which know only the image, are wrong by more than 0.4 and 0.5 of it.

## Mathematics

The fit with one scale for the whole image is described in [A surface with a
reference](../methods/background-surfaces.md#a-surface-with-a-reference): the equation, the scale
$B$, the correction for the noise of the reference, and the weights [S1] [S5] [S6] [S7]. There,
`gradient_scale` divided by 100 is the stiffness $s$, `tolerance` is $k$, and `given_scales` is $B$
if `reference_scale` is `given`. The idea of finding the scale between the stars and the gradient,
where neither an offset nor a smooth term can enter, is that of [S2] and [S3].

| Symbol | Meaning |
|---|---|
| $W$, $H$, $W_R$, $H_R$ | width and height of the image and of the reference in pixels |
| $p_T$, $p_R$ | pixel scale of the image and of the reference |
| $\rho$ | field ratio: how many times wider the reference is |
| $f$ | pixels of the image along the side of one pixel of the working grid |
| $N$ | cells along the longer side |
| $c$, $c_0$ | share of the star pixels that lie on each other, and the share that chance gives |
| $T_i$, $R_i$ | mean of cell $i$ in the image and in the reference |
| $m$ | median of the $R_i$ |
| $w_i$, $\sigma_i$ | weight of cell $i$, and noise of $R_i$ |
| $K$, $K_{ii}$ | the smoother, and the share of the value of cell $i$ in its own smoothed value |
| $B$, $\bar{B}$ | scale of the reference, and its mean over the cells of weight 1 |
| $S$, $L$, $C$ | the smooth surface, the level kept (median of $S$ over these cells), and $C = S - L$ |
| $x$, $y$ | position in the image in pixels, from its left and top edge |
| $u$, $v$ | position from the centre of the image, in half diagonals |
| $\phi_j$, $\beta_j$ | the four terms of the varying scale, $j = 0$ to 3, and their coefficients |
| $X_j$ | what $\beta_j$ multiplies in the fit |
| $A$ | matrix of the equations for the $\beta_j$ |
| $a_j$ | mean of $\phi_j$ over the cells of weight 1 |
| $V$ | vignetting: $B / \bar{B}$ |
| $\tau$ | robust width of the residuals after the fit |
| $\delta$ | standard error of $\bar{B}$ |
| $E_T$, $E_R$ | janskys that one unit of the samples stands for in the image and in the reference |
| $I$, $J$ | sample of the image before and after the correction |

### Field ratio and working grid

$$
\rho = \sqrt{\frac{W_R H_R}{W H}} \cdot \frac{p_R}{p_T}
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, function `fitted_model_of`.
Starbench's choice: the code gives no reason. It is the square root of the ratio of the two areas on
the sky, for frames of the same shape the ratio of their widths.

$$
f = \max\left(1, \frac{p_R}{p_T}, \frac{\max(W, H)}{1024}\right)
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, function `fitted_model_of`.
Starbench's choice: the finer image is averaged rather than the coarser one sharpened.

For a reference with BMAJ in its header the middle term is left out. The image has to span at least
64 pixels of the working grid along its longer side, otherwise the process stops: the reference is
too coarse. With BMAJ, these are 64 pixels of the reference.

A cell is 8 pixels of the working grid across, but $N$ stays between 16 and 64. A cell in which
fewer than a quarter of the pixels remain is left out (functions `cell_layout` and `cell_means` in
the same file).

### Do the stars lie on each other?

A pixel more than 5 noise widths above 0 in a star layer is a star pixel. $c$ is the share of the
star pixels of the image that lie on or next to one of the reference. $c_0$ is the share of all
pixels that lie on or next to a star pixel of the reference: what a wrong solution would give. The
process goes on if

$$
c \ge \frac{1}{6} \qquad \text{and} \qquad \left(c \ge 3 c_0 \quad \text{or} \quad
\frac{c - c_0}{1 - c_0} \ge \frac{1}{3}\right)
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, functions `star_coincidence` and
`fitted_model_of`.
Starbench's choice: the last condition is for a reference so full of stars that three times the
chance cannot be reached.

The first channel decides. With fewer than 20 star pixels in one of the images there is no test, and
a caution asks you to check the result.

### The vignetting part

Vignetting dims the light of the sky towards the corners, so the scale is no longer one number. With
`vignetting` on, it varies smoothly over the image:

$$
B(x, y) = \sum_{j=0}^{3} \beta_j \phi_j, \qquad
\phi_0 = 1, \quad \phi_1 = u, \quad \phi_2 = v, \quad \phi_3 = u^2 + v^2 - \frac{1}{3}
$$

$$
u = \frac{x - W/2}{\frac{1}{2} \sqrt{W^2 + H^2}}, \qquad
v = \frac{y - H/2}{\frac{1}{2} \sqrt{W^2 + H^2}}
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, function `gain_basis`.
Starbench's choice: vignetting falls off with the distance from the optical axis, and the two slopes
move its centre; $1/3$ is the mean of $u^2 + v^2$ over the image.

In the fit, the varying terms multiply the reference less its median:

$$
X_0 = R, \qquad X_j = \phi_j (R - m) \quad \text{for } j \ge 1
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, function `fit_channel`.
Starbench's choice: vignetting dims the light of the sky, not the level of the reference; with $R$
alone, $\phi_j m$ would be a smooth surface itself, and the fit would confuse it with the gradient.

The coefficients solve four equations, one for each $j$:

$$
\sum_{l=0}^{3} A_{jl} \beta_l = \sum_i w_i X_{j,i} (T_i - (K T)_i)
$$

$$
A_{jl} = \sum_i w_i \left(X_{j,i} (X_{l,i} - (K X_l)_i)
- \phi_{j,i} \phi_{l,i} \sigma_i^2 (1 - K_{ii})\right)
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, function `fit_channel`.
Source: [S1] for fitting a scale together with a smooth background, [S5] for the smoother and [S6]
for the term with $\sigma_i^2$; the four terms are Starbench's choice: see above.

This is the fit of the method page with four numbers in place of one: with only $j = 0$, the two
equations give its formula for $B$. The surface is what the smoother makes of the rest:

$$
S = K T - \sum_{j=0}^{3} \beta_j \thinspace K X_j - m \sum_{j=1}^{3} \beta_j \phi_j
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, function `fit_channel`.
Starbench's derivation: from $T = B R + S$, by smoothing $T - \sum \beta_j X_j$ and giving back the
part with $m$ that was taken out of $X_j$.

The image is then corrected by

$$
J = \frac{I - (C + L)}{V} + L, \qquad V = \frac{B}{\bar{B}}, \qquad
\bar{B} = \sum_{j=0}^{3} \beta_j a_j
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, functions `apply_model` and
`fit_channel`.
Starbench's derivation: from $T = B R + S$; the surface is taken off first, what is left is divided
by the fall of the light, and the level comes back.

Without the vignetting part, $V = 1$ and $J = I - C$. The console gives the smallest and the largest
$V$ over the image.

### When the scale is uncertain

The error of the scale follows from the residuals:

$$
\delta = \tau \sqrt{\sum_{j,l} a_j (A^{-1})_{jl} \thinspace a_l}
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, function `fit_channel`.
Starbench's choice: the code gives no reason. The formula has the form of the standard error of a
least-squares fit and is an estimate; with one scale only, it is $\tau / \sqrt{A_{00}}$.

An uncertain scale does no harm where the reference is even, since any scale of an even picture is
even. The error counts only if $\delta$ times the spread of the $R_i$ from their 10th to their 90th
percentile is larger than $\tau$. Then

- the process stops if $\bar{B} + 3 \delta < 0$: the two images run against each other and do not
  show the same sky;
- if $\bar{B} \le 0$ or $\delta > 0.2 \lvert \bar{B} \rvert$, the scale comes from the headers, if
  both hold a flux calibration:

$$
B = \frac{E_R / p_R^2}{E_T / p_T^2}
$$

Code: `engine/src/processes/reference_gradient_removal.cpp`, functions `header_flux_factor` and
`fitted_model_of`.
Starbench's derivation: a sample divided by the area of its pixel is a surface brightness, see
[Flux scale](../methods/flux-scale.md); the same sky has the same one in both images.

Without this calibration, for the luminance of a colour reference and for the survey map, the
process stops. Give the scale in **Reference scale: Given**, or raise **Gradient scale**. With the
vignetting part it stops whatever the headers hold. Its message names **Reference scale: Given**
there too, but that part refuses a given scale: raise **Gradient scale**, or switch the part off.

Where the fitted scale is good, the console gives the one from the headers beside it.

### What the tests show

`tests/reference_gradient_removal_test.cpp` makes a sky with a large faint nebula, clumps and stars.
It is seen as an image with a gradient and as a reference four times as wide, turned, with coarser
pixels and noise. All numbers are shares of the peak of the nebula:

| Case | Largest error of the surface |
|---|---|
| this process | below 0.08 |
| the polynomial and the flexible surface of Gradient Removal | above 0.5 each |
| star cores cut off in either image | below 0.1 |
| the reference covers 60 % of the image | below 0.08 in that part |
| a reference with a dome of its own, after **Remove a curved surface** | below 0.08 |

- The same test shows the rule for the field ratio. Left as it is, the gradient of the reference
  comes in with a quarter of its slope and a sixteenth of its dome. A plane taken off first leaves
  the part of the dome.
- An image dimmed to 70 % in the corners: with the vignetting part, the range of $V$ is found to
  within 0.05. In an image without vignetting, that range is narrower than 0.1.
- The noise of the reference is taken off the scale only on average. With a noisy reference, the
  scale of channels that show the nebulae faintly comes out up to a tenth too high. The error that
  the console gives for the scale does not cover all of this.

## Edge cases, NaN and colour

- NaN stays NaN and infinite samples stay infinite. Neither is measured. Nothing is clipped, so
  samples can fall below 0.
- Colour and further channels: each channel has its own scale and surface. With **Matching**, a
  colour image is compared channel by channel with a reference of as many channels, and a grey image
  with the luminance of a colour reference. One grey reference serves all channels. For a colour
  image a caution then says that differences in the colour of neighbouring nebulae are taken for
  gradient.
- **Luminance** needs a grey reference or one of three channels; **Red**, **Green** and **Blue**
  need three.
- Too few cells: a channel needs 8 cells with a value in both images, 12 with the vignetting part.
  With fewer the process stops, also for a channel without any finite sample.
- No solution in one of the images, no overlap, or a vignetting that reaches 0 somewhere: the
  process stops with a message, and the image stays as it was.
- Selection: it limits where the result is applied. The whole image is measured.
- The correction as a layer gives the same bits as the corrected image on the CPU
  (`tests/reference_gradient_removal_test.cpp`).
- Flux calibration: the keywords of [Flux Calibration](flux_calibration.md) are kept.

### Limits

- The reference has to show structures between the size of the stars and **Gradient scale**. Stars
  on an empty sky fix no scale.
- An error of the scale leaves that share of the large structures of the reference in the
  correction.
- The sharpness is matched with one width for the whole field. A reference whose stars change
  towards the corners, or are saturated in most of the field, is matched roughly.
- With the vignetting part, the fall is found from the structures alone. A single nebula in the
  middle of the field weighs on it.
- What only one of the images shows, such as a comet or a satellite trail, is a difference as well.
  It is left out only where it is small against the cells.

## GPU

<!-- BEGIN GENERATED GPU reference_gradient_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU reference_gradient_removal -->

Apply, the command line, Python and the MCP server all compute the process on the CPU, whatever
device is chosen. The page [GPU exactness](../methods/gpu-exactness.md) gives the general rule.

## From the command line and Python

- `starbench-cli apply reference_gradient_removal input.xisf output.xisf --reference wide.xisf`;
  see [Command line](../cli.md). What the console says in the program goes to the error stream.
- `starbench.remove_gradient_by_reference(image, reference)`; see [Python](../python.md). The image
  is changed in place, unless `apply=False` asks for the fit alone. The call returns the settled
  parameters, the messages and the cautions.
- `starbench.reference_gradient_removal(image, **parameters)` with those parameters repeats the
  correction without the reference.
- On the MCP server, `apply_process` takes the name of an open image as `reference`.

## Sources

**Sources.** The idea of comparing an image with a wide-field reference at large scales after a
multiscale median transform, and of scaling the two by their flux calibrations: V. Peris,
"Multiscale Gradient Correction", tutorial, Pleiades Astrophoto, 8 April 2020,
https://pixinsight.com/tutorials/multiscale-gradient-correction/, and V. Peris and J. Conejero, "The
New MultiscaleGradientCorrection Tool", PixInsight Forum, from 30 November 2024,
https://pixinsight.com/forum/index.php?threads/the-new-multiscalegradientcorrection-tool.24528/
(descriptive text only). The survey gradient correction of Seti Astro Suite Pro (Franklin Marek,
GPL-3.0, https://github.com/setiastro/setiastrosuitepro, `survey_gradient.py`) was read for the
study; the least coverage of a quarter is taken from it and credited in the process. No code was
taken from either.

The survey gradient correction of Seti Astro Suite Pro was read for how it reads the map; no code
was taken. Read as well, nothing taken: V. Peris, J. Conejero et al., "The Multiscale All-Sky
Reference Survey Project", 12 November 2023, https://pixinsight.com/doc/docs/MARS/MARS.html. Read as
well, nothing taken: Pleiades Astrophoto, "MARS DR2", 21 June 2026,
https://pixinsight.net/dev/index.php?articles/mars-dr2.18/.

For the survey: D. P. Finkbeiner, "A Full-Sky H-alpha Template for Microwave Foreground Prediction",
ApJS 146 (2003), 407; J. E. Gaustad et al., "A Robotic Wide-Angle H-alpha Survey of the Southern
Sky", PASP 113 (2001), 1326, section 2.2; L. M. Haffner et al., ApJS 149 (2003), 405; the properties
of the HiPS CDS/P/Finkbeiner and the hips2fits description of the CDS,
https://alasky.cds.unistra.fr/hips-image-services/hips2fits; the FITS Standard 4.0 for the world
coordinates of the request.

The method in its present form:

- [S1] C. Alard and R. H. Lupton, "A method for optimal image subtraction", ApJ 503 (1998), 325-331.
  Used for: the joint fit of a scale and a smooth background, and the blur that matches the
  sharpness.
- [S2] M.-A. Miville-Deschenes and G. Lagache, "IRIS: a new generation of IRAS maps", ApJS 157
  (2005), 302-323. Used for: the scale from a band of sizes.
- [S3] A. M. Meisner and D. P. Finkbeiner, ApJ 781 (2014), 5. Used for: the scale from a band of
  sizes.
- [S4] J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The Multiscale
  Approach", 1998, chapter 1. Used for: the median transform that takes the stars away.
- [S5] P. H. C. Eilers, "A perfect smoother", Analytical Chemistry 75 (2003), 3631-3636. Used for:
  the smooth surface.
- [S6] W. A. Fuller, "Measurement Error Models", 1987, section 1.1. Used for: the term that takes
  the noise of the reference off the scale.
- [S7] M. F. Hutchinson, Communications in Statistics - Simulation and Computation 19 (1990),
  433-450, and C. Bekas, E. Kokiopoulou and Y. Saad, Applied Numerical Mathematics 57 (2007),
  1214-1229. Used for: estimating $K_{ii}$.

## See also

- [Gradient Removal](gradient_removal.md), when the image alone shows enough sky
- [Background surfaces](../methods/background-surfaces.md), the mathematics of the surface
- [Plate Solve](../procedures/plate_solve.md), for the solutions of both images
- [Star Catalogue](../user/star-catalogue.md), for the cache and the switch for online queries
