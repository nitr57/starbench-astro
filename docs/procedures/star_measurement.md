<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star Measurement and Aberration Inspector

Star Measurement measures the stars of an image: how wide they are, how round, and how this changes
over the field. Aberration Inspector shows the stars of the corners, the edges and the centre side
by side and says what they tell about the optics.

## When to use it

- To judge focus, seeing and tracking of an image by numbers.
- To compare frames of one target and find those with clouds or poor seeing (page Frames).
- To find out why the stars in one corner are worse than in the others: a tilted sensor, a curved
  field, the wrong spacing of a flattener or corrector, or tracking.

One frame in focus cannot tell on which side of the focus a part of the field lies. A worse corner
may be focused before or behind the sensor. The evaluation therefore names the side that is worse,
not the direction to correct. To tell, compare frames taken a little inside and outside focus.

For other tasks:

- [Frame Review](frame_review.md) looks through a whole night, measures more than the stars and
  marks frames as rejected.
- [Statistics](statistics.md) gives the numbers of all pixels, not of the stars.

Neither window changes the image or makes a step in its history.

## In the program

Both are under Process › Information. Each follows the active image, or stays with the open image
chosen under Image. Profile chooses what is fitted to each star: "Moffat, β fitted" (the default),
"Moffat, β = 4" or "Gaussian". The FWHM of a Moffat profile is a little smaller than that of a
Gaussian fitted to the same star, so compare figures only between measurements with the same
profile. [Which profile to take](../methods/star-profiles.md#which-profile-to-take) says more.

### Star Measurement

Widths chooses Pixels (the default) or Arcseconds. Arcseconds need a scale: the line Scale says
where it comes from. It is the plate solution of the image, or else its keywords for focal length
and pixel size or for the scale itself. An image without a scale keeps its widths in pixels.

The counts say what became of the spots:

| Count | Meaning |
|---|---|
| Stars fitted | every spot found less those rejected |
| Used | the stars the figures are taken over |
| Saturated, Faint, Crowded, At the edge, Poor fits | stars left out, see [Which stars are used](#which-stars-are-used) |
| Rejected | spots as sharp as a pixel (hot pixels, cosmic ray hits) and failed fits |

Some other places count the rejected spots among the stars, see [Counts of stars](#counts-of-stars).

Below the counts is a row each for FWHM, FWHM along the longest axis, half flux diameter,
eccentricity, axis ratio and Moffat β, with median, mean, deviation, lowest and highest. For the
widths, a last column holds the median in the unit not chosen.

The pages:

- **Map** shows FWHM or eccentricity over the field, as chosen under Show, in coloured bands between
  contour lines at round values. The legend gives the step ("lines every …") or says that the map is
  "flat within the scatter", see [Contour lines](#contour-lines). The title gives the median and the
  deviation of the stars used.
- **Stars** lists the stars fitted, also those left out, with the reason under Use. A click on a
  column sorts by it. Picking a row draws the pixels of the star against the fitted profile, marks
  it on the map and centres the image on it. Copy and Save as CSV... take all rows.
- **Frames** measures image files one after the other: Choose Files..., then Measure. Each file gets
  its stars, median FWHM and eccentricity, background, noise and a weight relative to the best of
  the list. For a file that cannot be read, the reason is in the tooltip of its name and in the
  column Problem of the saved table. Stop ends the run, Save as CSV... saves the table.

The copied and saved lists give widths in pixels and in arcseconds in columns of their own, whatever
Widths says.

### Counts of stars

A count of stars holds either the stars fitted, or these and the rejected spots together:

| Place | Stars fitted | Stars fitted and spots rejected |
|---|---|---|
| Star Measurement | Stars fitted | the status line |
| its page Frames | | the column Stars, also in the saved table |
| Aberration Inspector | | the status line |
| `starbench-cli stars` | the column `stars` | |
| `starbench-cli aberration` | | "found" in the line `stars:` |
| `inspect_stars` in Python and MCP | `fitted` | `found` |

### Aberration Inspector

The mosaic shows 3 × 3 or 5 × 5 crops of the image. For 3 × 3 these are the corners, the middles of
the edges and the centre. Crop sets their size (32 to 1024 pixels, 192 at first, but never more than
the shorter side of the image), Zoom how large they are shown (1:4 to 4:1). The crops have the
display stretch the image window shows, and each is labelled with the median FWHM and eccentricity
of the stars used inside it. A mosaic wider than 4096 pixels is not made; the window asks for a
smaller crop or zoom. New Image opens the mosaic as an image, with the stretch shown.

Beside the mosaic stand the figures of the evaluation:

| Figure | Meaning |
|---|---|
| FWHM at the centre, At the corners | the fitted surface at these places |
| Tilt | how much the fitted plane rises from its lowest to its highest corner, the standard error of that, its share of the median FWHM, and the direction in which the stars grow |
| Curvature | how much wider the stars are at the corners than at the centre, without the tilt and the difference of two sides |
| Two sides | how much wider the stars are on two opposite sides than on the other two, and the axis of the worse sides |
| Shared elongation | the eccentricity all stars have in common, and its direction |
| Radial elongation | the eccentricity of the stars at the corners along or across the radius |

Directions are in degrees from the x axis (to the right) towards the y axis (down), so clockwise on
the screen. The verdict below puts the findings into sentences:

| Finding | What it hints at |
|---|---|
| a tilt | a sensor tilted against the focal plane, or a focuser or adapter that sags |
| field curvature | the field is not flat at the sensor: a flattener is missing, or its spacing is not the one it needs |
| a centre wider than the corners | the focus lies nearer the corners, or the field curves the other way |
| two opposite sides worse | a tilt with the best focus in the middle of the field, astigmatism, or optics held under strain |
| all stars elongated the same way | tracking, guiding, wind or flexure rather than the optics |
| stars elongated along or across the radius | the spacing of a flattener or corrector, or off-axis aberrations |

## Method

1. The stars are [found](../methods/star-detection.md) and a
   [profile is fitted](../methods/star-profiles.md) to each. Hot pixels and cosmic ray hits are
   rejected there.
2. The stars are sorted into used and left out.
3. The figures are taken over the stars used, for the image and for each zone of a grid.
4. For the map, each place gets the median of the stars nearest to it.
5. For the evaluation, a surface is fitted to the FWHM and a pattern to the elongations over the
   field. What is large enough, and certain enough, becomes a finding.
6. The crops of the mosaic are spaced evenly; the first and the last touch the edges. Magnifying
   repeats pixels. Reducing takes the mean of the pixels as displayed.

### Which stars are used

A star is left out for the first of these reasons that applies:

1. **Saturated:** its top is flat, so its size and shape come from the wings only.
2. **Faint:** its signal to noise ratio is below 10, so its shape is mostly noise.
3. **Crowded:** another star is too close.
4. **At the edge:** its centre is too close to the border.
5. **Poor fit:** the profile leaves much more than the noise explains, see
   [Poor fits](#poor-fits). These are blends taken for one star, stars on the structure of a nebula
   and parts of galaxies.

The distances for 3 and 4 are on the page
[Star profiles](../methods/star-profiles.md#the-list-and-its-medians).

### Figures and maps

The deviation is 1.4826 times the
[median absolute deviation](../methods/robust-statistics.md#median-absolute-deviation), which a few
outliers hardly change. FWHM, half flux diameter and eccentricity are those of
[Star profiles](../methods/star-profiles.md#symbols); the axis ratio is the shortest over the
longest FWHM of a star, 1 for a round one. The eye hardly sees an eccentricity below about 0.4.

The weight of a frame is the [star weight](../methods/frame-weights.md#star-weight). Only the ratio
between frames of one target and one instrument means something.

### What the evaluation needs

At least 20 stars used, and at least 3 of them in at least 7 of the 9 zones of a 3 × 3 grid.
Otherwise the field is not judged, and the window says why.

The surface takes all stars at once. It gives the direction of a tilt, and keeps tilt, curvature and
two worse sides apart.

## Mathematics

| Symbol | Meaning |
|---|---|
| $\rho$, $S$ | [residual and signal to noise ratio](../methods/star-profiles.md#signal-to-noise-ratio-and-residual) of a star |
| $\rho_e$, $\tilde\rho_e$ | residual less the share of the noise, and its median over the stars left after the first four reasons |
| $x$, $y$ | position from the centre of the image, in units of half its diagonal; $y$ points down |
| $x_c$, $y_c$ | position of the bottom right corner in these units, so $x_c^2 + y_c^2 = 1$ |
| $r$ | distance from the centre, 1 at the corners |
| $W$ | FWHM of a star in pixels |
| $c_0$ | fitted FWHM at the centre |
| $g_x$, $g_y$ | slope of the fitted plane |
| $k$ | curvature: the growth with $r^2$ from the centre to the corners |
| $s_1$, $s_2$ | difference of two opposite sides |
| $T$, $D$ | size of the tilt and of the difference of two sides |
| $W_1$, $W_2$ | FWHM along the longest and the shortest axis |
| $\theta$ | direction of the longest axis |
| $e$, $e_1$, $e_2$ | ellipticity of a star, and its two components |
| $u_1$, $u_2$ | the part of the ellipticity all stars share |
| $t$, $q$ | ellipticity at the corners along the radius, and at 45 degrees to it; $q$ is fitted but not reported |
| $\epsilon$ | eccentricity |
| $z_i$, $R_i$ | scaled and plain residual of star $i$ in a fit |
| $n$, $m$ | number of stars used, and of neighbours for a value of the map |
| $\sigma_m$ | scatter of a value of the map |
| $d_i$ | value of star $i$ less that of the map at its place |

### Poor fits

The noise alone leaves a residual of about $1/S$. It is taken off as independent errors add:

$$
\rho_e = \sqrt{\max\left(0, \rho^2 - \frac{1}{S^2}\right)}, \qquad
\rho_e > \max\left(0.05, 3 \thinspace \tilde\rho_e\right)
$$

A star for which the second relation holds is a poor fit.

Code: `engine/src/stars/star_fit.h`, function `excess_residual`;
`engine/src/stars/star_measurement.cpp`, function `poor_fit_limit`.
Starbench's choice: the code gives no reason for the two limits.

### Map

Each value belongs to the centre of a cell and is the median of the $m$ stars used nearest to it.
There are 16 cells along the longer side.

$$
m = \min\left(n, \thinspace \min\left(60, \max\left(9, \lfloor n/40 \rfloor\right)\right)\right), \qquad
\sigma_m = \sqrt{\frac{\pi}{2}} \thinspace \frac{1.4826 \thinspace \mathrm{MAD}(d_i)}{\sqrt{m}}
$$

Code: `engine/src/stars/star_field.cpp`, function `field_map`.
Starbench's choice: the code gives no reason for the 9 and 60 neighbours; the scatter is the
[error of a median](../methods/robust-statistics.md#error-of-a-median), taken from the differences
to the map so that changes of the field itself do not widen it.

Between the centres the map is interpolated linearly along both axes, and beyond the outermost ones
it keeps their value. With fewer than 5 stars used there is no map.

### Contour lines

The lines lie at multiples of a step. The step is the smallest of 1, 2 or 5 times a power of ten
that is at least 1/15 of the range of the map and at least $\sigma_m$. A map whose range is below
$6.5 \thinspace \sigma_m$ is flat and has no line.

Code: `app/src/field_contours.cpp`, function `contour_levels`.
Starbench's choice: lines closer than the scatter would trace the scatter of the stars. In maps of
pure noise the range is about 5 times the scatter and seldom above 6.5 times.

### Surface of the FWHM

Positions are measured from the centre of the image in half diagonals, so the corners lie at the
distance 1. A surface over the field describes the FWHM of the stars:

$$
W(x, y) = c_0 + g_x x + g_y y + k \thinspace r^2 + s_1 (x^2 - y^2) + s_2 \thinspace 2 x y
$$

Code: `engine/src/stars/star_field.cpp`, function `evaluate_star_field`.
Source: [S4] for comparing the FWHM of the corners to judge a tilt.
Starbench's derivation: the extension to a fitted surface. A plane and the three terms of second
order are arranged so that the direction of the tilt, the curvature and a difference of two opposite
sides come apart.

The curvature is $k$ itself. The size of the tilt and the difference of two sides are:

$$
T = 2 \left(\lvert g_x \rvert x_c + \lvert g_y \rvert y_c\right), \qquad
D = 2 \sqrt{s_1^2 + s_2^2}
$$

Code: `engine/src/stars/star_field.cpp`, function `evaluate_star_field`.
Source: [S4] for comparing the corners.
Starbench's derivation: the plane is highest at one corner and lowest at the opposite one; the last
two terms together are $r^2 \sqrt{s_1^2 + s_2^2}$ times the cosine of twice the angle to the worse
axis, so they lie between plus and minus that amount at $r = 1$.

The stars grow towards the angle $\mathrm{atan2}(g_y, g_x)$. The axis of the worse sides is
$\frac{1}{2} \thinspace \mathrm{atan2}(s_2, s_1)$.

### Pattern of the elongations

Each star gives a vector with twice the angle of its longest axis, because an axis turned by 180
degrees is the same axis. A star along $x$ gives $(e, 0)$, one along $y$ gives $(-e, 0)$; together
they cancel.

$$
e = \frac{W_1^2 - W_2^2}{W_1^2 + W_2^2}, \qquad e_1 = e \cos 2\theta, \qquad e_2 = e \sin 2\theta
$$

Code: `engine/src/stars/star_field.cpp`, function `evaluate_star_field`.
Source: [S1], [S2].

Elongations by noise point in all directions, and their vectors average out. A direction shared by
the stars stays, and so does one that follows the radius:

$$
\begin{aligned}
e_1 &= u_1 + t \thinspace (x^2 - y^2) - q \thinspace 2 x y \cr
e_2 &= u_2 + t \thinspace 2 x y + q \thinspace (x^2 - y^2)
\end{aligned}
$$

Code: `engine/src/stars/star_field.cpp`, function `evaluate_star_field`.
Source: [S5] for the two parts; the form is Starbench's derivation: $(x^2 - y^2, \thinspace 2xy)$ is
$r^2$ times the vector with twice the angle of the radius. For $t > 0$ the stars point along the
radius, for $t < 0$ across it.

The shared elongation is $\sqrt{u_1^2 + u_2^2}$ with the direction
$\frac{1}{2} \thinspace \mathrm{atan2}(u_2, u_1)$. The windows show elongations as eccentricities:

$$
\epsilon = \sqrt{\frac{2 \lvert e \rvert}{1 + \lvert e \rvert}}
$$

Code: `engine/src/stars/star_field.cpp`, function `eccentricity_of_ellipticity`.
Starbench's derivation: $\epsilon^2 = 1 - W_2^2/W_1^2$, with $W_2^2/W_1^2 = (1 - e)/(1 + e)$.

### Fit

Both fits are least squares repeated with weights: a star far from the fitted surface counts less,
and one beyond 4.7 scatters not at all. $R_i$ is the residual of a star, for the elongations the
root mean square of its two components.

$$
z_i = \frac{R_i}{1.4826 \thinspace \mathrm{median}_j \lvert R_j \rvert}, \qquad
v(z) = \begin{cases}
\left(1 - (z/4.685)^2\right)^2 & \lvert z \rvert < 4.685 \cr
0 & \lvert z \rvert \ge 4.685
\end{cases}
$$

Code: `engine/src/stars/star_field.cpp`, function `robust_fit`.
Source: [S3].

The weights are the second rule under [Reweighting](../methods/least-squares.md#reweighting), here
without the first. The fit starts with equal weights and ends when the solution no longer changes or
the median of $\lvert R_j \rvert$ is 0, after at most 30 rounds. The standard errors are the
[errors of the result](../methods/least-squares.md#errors-of-the-result) of the last round.

### Findings

A size becomes a finding if it is at least 3 of its standard errors and reaches a limit:

| | Slight from | Strong from |
|---|---|---|
| tilt, curvature, two sides: share of the median FWHM | 10 % | 20 % |
| shared, radial elongation: eccentricity | 0.40 | 0.55 |

Strong findings come first. Code: `engine/src/stars/star_field.cpp`, function `evaluate_star_field`.
Source: [S4] for the 10 % of a tilt; the other limits are Starbench's choice: 20 % is twice the first
limit, and an eccentricity of 0.40 is where the eye starts to see an elongation. The code gives no
reason for 0.55.

### Accuracy

`tests/star_field_test.cpp` checks on synthetic fields of 1024 × 768 pixels. The truth is the FWHM
widened by the area of a pixel.

- Median FWHM of Gaussian stars within 1.5 %; of Moffat stars with β fitted within 2 %, and β
  within 15 %.
- Round stars measure a median eccentricity below 0.3, from noise alone. Read values up to 0.3 as
  round.
- A tilt within 12 % of its size and 8 degrees of its direction; together with curvature within 15 %.
- Curvature within 0.12 pixels.
- A shared elongation within 3 degrees of its direction and 0.04 in eccentricity.
- A uniform field gives no finding.

## Edge cases, NaN and colour

- Images of three or more channels are measured in their luminance, images of one or two channels in
  their first channel. NaN and infinite samples take no part, see
  [Star profiles](../methods/star-profiles.md#edge-cases).
- Without a star used, the figures are empty (NaN in Python).
- β has no value with a Gaussian profile.
- The weight has no value without stars used or without noise.
- In a mosaic, NaN samples stay NaN. A reduced pixel is the mean of the samples that have a value.
- The results do not depend on the number of threads.

## From the command line and Python

```sh
starbench-cli stars input.xisf --profile moffat --brightest 10
starbench-cli aberration input.xisf --grid 5 --mosaic output.tif --magnify 2
```

- `stars` prints a table of frames with their weights and writes it to a file with `--csv`. Its
  elongation is the longest over the shortest axis, so 1 for a round star.
- `aberration` prints the counts, the figures, the zones of a grid (`--grid`, 2 to 9), the
  evaluation and the verdict. `--mosaic` writes the mosaic, with a display stretch that makes a
  linear image visible unless `--linear` is given. Crops are 256 pixels wide unless `--crop-size`
  says otherwise, but never wider than the shorter side of the image. The same holds for `crop_size`
  in Python.

Both take a Gaussian profile unless `--profile moffat` is given, while the windows start with
Moffat. `starbench-cli <command> --help` lists the options.

```python
import starbench

report = starbench.inspect_stars("input.xisf", profile="moffat")
print(report["summary"]["fwhm"]["median"], report["evaluation"]["verdict"])

mosaic, crops = starbench.star_mosaic("input.xisf", grid=3, magnify=2)
```

`inspect_stars` returns the summary, the zones, the evaluation and the list of stars. The MCP server
has the tool `inspect_stars` with the same figures. In Python and MCP too the profile is Gaussian
unless you choose another.

Which counts include the rejected spots is under [Counts of stars](#counts-of-stars).

## Sources

- [S1] R. D. Blandford et al., "The distortion of distant galaxy images by large-scale structure",
  Monthly Notices of the Royal Astronomical Society 251 (1991), 600-627. Used for: the ellipticity
  of an image as a vector with twice its angle.
- [S2] G. M. Bernstein and M. Jarvis, "Shapes and Shears, Stars and Smears: Optimal Measurements
  for Weak Lensing", Astronomical Journal 123 (2002), 583-618. Used for: the same.
- [S3] P. W. Holland and R. E. Welsch, "Robust regression using iteratively reweighted
  least-squares", Communications in Statistics - Theory and Methods 6 (1977), 813-827. Used for: the
  repeated fit with weights; the constant 4.685 gives 95 % efficiency for normal errors.
- [S4] Free-Astro Team, Siril 1.4.4 documentation, "Image Inspectors", section "Tilt" (2025),
  https://siril.readthedocs.io/en/stable/Image-inspection.html. Used for:
  comparing the FWHM of the corners to judge a tilt, and a tilt above 10 % of the FWHM as a problem.
- [S5] Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
  https://github.com/setiastro/setiastrosuitepro), its analysis of the focal plane
  (`image_peeker_pro.py`). Used for: the ellipticities separated into a part all stars share and a
  part along the radius, which is as in that program; the fit is Starbench's own, and no code of it
  is used.

## See also

- [Star profiles](../methods/star-profiles.md) and [Star detection](../methods/star-detection.md)
- [Frame weights](../methods/frame-weights.md)
- [Frame Review](frame_review.md)
- [Plate Solve](plate_solve.md), which gives the image its scale
