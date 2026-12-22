<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# World coordinates

Used by: [Plate Solve](../procedures/plate_solve.md),
[Star catalogue](../procedures/star_catalogue.md),
[Annotation](../processes/annotate.md),
[Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md),
[Flux Calibration](../processes/flux_calibration.md),
[Broadband Star Colour](../processes/broadband_star_colour.md),
[Gradient Removal by Reference](../processes/reference_gradient_removal.md),
[Reproject to Sky Grid](../processes/sky_grid_reprojection.md),
[Match Fields](../processes/field_match.md),
[Join Fields](../processes/field_join.md),
[Crop](../processes/crop.md),
[Rotate](../processes/rotate.md),
[Resample](../processes/resample.md),
[Image Header](../processes/image_header.md),
[LRGB Combination](../processes/lrgb_combination.md),
[Dual-Band Separation](../processes/dual_band_separation.md),
[Combine Channels, Split Channels, Extract Luminance](../procedures/channels.md),
[Channel alignment](../procedures/channel_alignment.md),
[Star Alignment](../procedures/star_alignment.md),
[Preprocessing](../procedures/preprocess.md),
[Debayer](../procedures/debayer.md),
[Integration](../procedures/integration.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[Masters](../procedures/masters.md),
[Star Measurement and Aberration Inspector](../procedures/star_measurement.md),
[Astronomy tools](../procedures/astronomy_tools.md),
[Flux scale](flux-scale.md)

An astrometric solution says where on the sky each pixel looks. Everything in Starbench that has to
do with the sky, from the names in an annotation to the stars of a colour calibration, reads the
solution from the header in the one way described here, and every step that moves pixels moves the
solution with them or removes it.

[Plate Solve](../procedures/plate_solve.md) finds the solution. This page says what a solution means
and what happens to it afterwards.

## Symbols

| Symbol | Meaning |
|---|---|
| $x$, $y$ | position in the image in pixels: $x$ to the right, $y$ down, the centre of the top left pixel at $(0.5, 0.5)$ |
| $w$, $h$ | width and height of the image in pixels |
| $\alpha$, $\delta$ | right ascension and declination in the ICRS, in degrees in the header and in radians inside the functions |
| $\alpha_0$, $\delta_0$ | sky position of the reference pixel (`CRVAL1`, `CRVAL2`) |
| $x_0$, $y_0$ | the reference pixel (`CRPIX1` − 0.5, `CRPIX2` − 0.5) |
| $u$, $v$ | offset of a pixel from the reference pixel |
| $A$, $B$ | distortion polynomials: how far the optics have shifted a pixel, in pixels |
| $A_P$, $B_P$ | polynomials for the way back (`AP`, `BP`), an approximation |
| $n$ | order of a polynomial, 0 to 9 |
| $U$, $V$ | offset without the distortion |
| $C$ | the matrix with the elements $C_{11}, C_{12}, C_{21}, C_{22}$ (`CD1_1` to `CD2_2`), degrees per pixel |
| $\xi$, $\eta$ | position in the plane that touches the sky at the reference point: $\xi$ to the east, $\eta$ to the north |
| $\theta$ | angle on the sky from the reference point |
| $D$ | determinant of the matrix, $C_{11} C_{22} - C_{12} C_{21}$ |
| $s$ | pixel scale in arcseconds per pixel |
| $\rho$ | rotation: position angle of the image's up direction, from north through east, 0 to 360 degrees |
| $L$, $o$ | matrix and offset of a map that moves pixels |

## Pixels

FITS counts the centre of the first pixel as 1, Starbench as 0.5. So

$$
\mathrm{CRPIX1} = x_0 + 0.5, \qquad \mathrm{CRPIX2} = y_0 + 0.5
$$

Code: `engine/src/astrometry/world_coordinate_keywords.cpp`, functions `read_solution` and
`write_world_coordinates`.
Source: [S1] for the first pixel at 1; the centre at 0.5 is Starbench's choice: a pixel then covers
the range from one whole number to the next.

The second axis counts from the top row of the image as Starbench holds it.

## From a pixel to the sky

An image is a flat picture of a curved sky. The model behind it is that of a lens without errors:
the sky is seen from the centre of the sphere and drawn on a plane that touches the sphere at one
point. This is the gnomonic projection, `TAN`. Great circles become straight lines, and the scale
grows towards the edge. What the real optics do besides is described by two polynomials.

First the offset from the reference pixel and its distortion:

$$
u = x - x_0, \quad v = y - y_0, \qquad U = u + A(u, v), \quad V = v + B(u, v)
$$

$$
A(u, v) = \sum_{i + j \le n} a_{ij} \thinspace u^i v^j, \qquad
B(u, v) = \sum_{i + j \le n} b_{ij} \thinspace u^i v^j
$$

Code: `engine/src/astrometry/world_coordinates.cpp`, type `WorldCoordinates`, function
`pixel_to_sky`; type `SipPolynomial`, function `operator()`.
Source: [S3].

Then the matrix, which holds scale, rotation and mirroring:

$$
\xi = C_{11} U + C_{12} V, \qquad \eta = C_{21} U + C_{22} V
$$

Code: `engine/src/astrometry/world_coordinates.cpp`, type `WorldCoordinates`, function
`pixel_to_sky`.
Source: [S1].

And from the plane to the sphere, with $\xi$ and $\eta$ in radians:

$$
\alpha = \alpha_0 + \operatorname{atan2}(\xi, \thinspace \cos\delta_0 - \eta \sin\delta_0)
$$

$$
\delta = \operatorname{atan2}\left(\sin\delta_0 + \eta \cos\delta_0, \thinspace
\sqrt{\xi^2 + (\cos\delta_0 - \eta \sin\delta_0)^2}\right)
$$

Code: `engine/src/astrometry/world_coordinates.cpp`, type `WorldCoordinates`, function
`pixel_to_sky`.
Source: [S2], sections 5.1.3 and 2.3.

$\operatorname{atan2}(a, b)$ is the angle whose tangent is $a/b$, in the right quadrant. The source
goes through an intermediate system of spherical coordinates and a rotation that depends on
`LONPOLE`. Starbench works with 180, and the rotation then reduces to these two lines. (For a
reference point at the north pole it also reads 0: that is 180 with $\alpha_0 + 180°$.) $\alpha$ is
brought into the range from 0 to below 360 degrees.

## From the sky to a pixel

$$
\cos\theta = \sin\delta \sin\delta_0 + \cos\delta \cos\delta_0 \cos(\alpha - \alpha_0)
$$

$$
\xi = \frac{\cos\delta \sin(\alpha - \alpha_0)}{\cos\theta}, \qquad
\eta = \frac{\sin\delta \cos\delta_0 - \cos\delta \sin\delta_0 \cos(\alpha - \alpha_0)}{\cos\theta}
$$

Code: `engine/src/astrometry/world_coordinates.cpp`, type `WorldCoordinates`, function
`sky_to_pixel`; `engine/src/astrometry/plate_fit.cpp`, function `tangent_coordinates`;
`engine/src/catalogue/sky_survey.cpp`, function `standard_coordinates`.
Source: [S2], sections 5.1.3 and 2.3.

A direction 90 degrees or more from the reference point has $\cos\theta \le 0$ and no pixel. These
formulas give $\xi$ and $\eta$ in radians. They are converted to degrees, the unit of $C$, and the
matrix is then inverted:

$$
U = \frac{C_{22} \xi - C_{12} \eta}{D}, \qquad V = \frac{C_{11} \eta - C_{21} \xi}{D}
$$

Code: `engine/src/astrometry/world_coordinates.cpp`, type `WorldCoordinates`, function
`sky_to_pixel`.
Starbench's derivation: from $\xi$ and $\eta$ of the section before, solved for $U$ and $V$.

What remains is to find the $u$ and $v$ that the distortion takes to $U$ and $V$:

$$
u + A(u, v) = U, \qquad v + B(u, v) = V, \qquad
\text{start: } u = U + A_P(U, V), \quad v = V + B_P(U, V)
$$

Code: `engine/src/astrometry/world_coordinates.cpp`, type `WorldCoordinates`, function
`sky_to_pixel`.
Source: [S3] for the four polynomials; solving for $u$ and $v$ by Newton's method instead of taking
the start as the answer is Starbench's choice: the way back is then exact to rounding, and not only
to the accuracy of a fitted inverse.

So both directions agree within rounding, however good or bad the `AP` and `BP` of a header are.
Without them the search starts at $U$, $V$.

## Scale, rotation and field

$$
s = 3600 \sqrt{\lvert D \rvert}, \qquad \rho = \operatorname{atan2}(-C_{12}, \thinspace -C_{22})
$$

Code: `engine/src/astrometry/world_coordinates.cpp`, type `WorldCoordinates`, functions
`pixel_scale` and `rotation`.
Starbench's derivation: $\lvert D \rvert$ is the area of a pixel in square degrees; the step up in the
image is $(0, -1)$, and the matrix takes it to $(-C_{12}, -C_{22})$, east and north.

The scale holds at the reference pixel. A rotation of 0 has north up, one of 90 east up. The image
is *mirrored* if $D < 0$: with north up, east is then to the right instead of to the left.

The centre of the field is the sky position of $(w/2, h/2)$. The radius of the field is the largest
[angular distance](#distances-and-angles-on-the-sky) from there to one of the four corners.
The radius of a catalogue query starts from this one; some steps enlarge it.

The other way round, a solution can be made from a centre, a scale, a rotation and the choice of a
mirrored image. The grids of a mosaic are made this way.

$$
C = \frac{1}{3600} \begin{pmatrix} -s \cos\rho & -s \sin\rho \cr s \sin\rho & -s \cos\rho \end{pmatrix},
\qquad (x_0, y_0) = \left(\frac{w}{2}, \frac{h}{2}\right)
$$

Code: `engine/src/astrometry/world_coordinates.cpp`, type `WorldCoordinates`, function
`from_pointing`.
Starbench's derivation: from the formulas for $s$ and $\rho$; with $\rho = 0$ north is up and east to
the left.

For a mirrored image the first column changes its sign.

## Distances and angles on the sky

With $\mathbf a$ and $\mathbf b$ the unit vectors towards two directions, the angle between them is

$$
d = \operatorname{atan2}\left(\lvert \mathbf a \times \mathbf b \rvert, \thinspace \mathbf a \cdot \mathbf b\right), \qquad
\mathbf a = (\cos\delta \cos\alpha, \thinspace \cos\delta \sin\alpha, \thinspace \sin\delta)
$$

Code: `engine/src/astrometry/world_coordinates.cpp`, functions `angular_distance` and
`unit_vector`.
Starbench's derivation: the cross product has the length $\sin d$, the scalar product is $\cos d$. Taking
both keeps the precision for tiny angles, where the cosine alone loses it.

The position angle of the direction $(\alpha_2, \delta_2)$ seen from $(\alpha_1, \delta_1)$, from
north through east, is

$$
P = \operatorname{atan2}\left(\sin(\alpha_2 - \alpha_1) \cos\delta_2, \thinspace
\cos\delta_1 \sin\delta_2 - \sin\delta_1 \cos\delta_2 \cos(\alpha_2 - \alpha_1)\right)
$$

Code: `engine/src/astrometry/world_coordinates.cpp`, function `position_angle`.
Starbench's derivation: the two arguments are the parts of the second unit vector towards east and north
at the first direction. They are $\xi$ and $\eta$ above, without the common factor $1/\cos\theta$.

`offset_position` goes the other way, from a direction, an angle and a distance to the second
direction.

## Which keywords are read

A header gives a solution if it holds the following. Names count in upper and lower case alike.

| Keyword | What is accepted |
|---|---|
| `CTYPE1`, `CTYPE2` | `RA---TAN` and `DEC--TAN`, with or without `-SIP` |
| `CRVAL1`, `CRVAL2`, `CRPIX1`, `CRPIX2` | needed |
| `CUNIT1`, `CUNIT2` | `deg` or absent |
| `RADESYS` (or `RADECSYS`) | `ICRS`; `FK5` with `EQUINOX` 2000 or without `EQUINOX`; absent, if `EQUINOX` is absent or 2000 |
| `LONPOLE` | 180 or absent; 0 if `CRVAL2` is 90, where an absent `LONPOLE` counts as 0, else as 180 ([S2], section 2.2); another value is refused |
| `CDi_j` | if there is one, the matrix is taken from these; missing ones are 0 |
| `CDELTi`, `PCi_j` | without `CDi_j`; missing `CDELTi` are 1, missing `PCi_j` those of the unit matrix |
| `CROTA2` | with `CDELTi`, if there is neither `CDi_j` nor `PCi_j` |
| `A_ORDER`, `B_ORDER`, `A_p_q`, `B_p_q` | with `-SIP`: both orders are needed, 0 to 9; missing terms are 0 |
| `AP_ORDER`, `BP_ORDER`, `AP_p_q`, `BP_p_q` | with `-SIP`, may be absent |

FK5 at equinox 2000 is taken as ICRS without a conversion; the two differ by less than 0.03
arcseconds. The matrix from the older forms is

$$
C_{ij} = \mathrm{CDELT}_i \cdot \mathrm{PC}_{ij}
\qquad \text{or} \qquad
C = \begin{pmatrix}
\mathrm{CDELT1} \cos r & -\mathrm{CDELT2} \sin r \cr
\mathrm{CDELT1} \sin r & \mathrm{CDELT2} \cos r
\end{pmatrix}, \quad r = \mathrm{CROTA2}
$$

Code: `engine/src/astrometry/world_coordinate_keywords.cpp`, function `read_matrix`.
Source: [S1], sections 2.1.2 and 2.1.3, for `PC` and `CDELT`; [S2] for `CROTA2`.

Anything else gives no solution and a sentence that says why: another projection, another distortion
named in `CTYPE`, other axes, another reference system, a value that is not a number, a declination
beyond 90 degrees, a matrix that cannot be inverted. A header without any world coordinate keyword is
simply not solved. Only the FITS keywords count, also in an XISF file.

## Which keywords are written

Writing a solution first removes every world coordinate keyword that is there, the ones Starbench
does not read (such as `PVi_j`) included. Then it writes `WCSAXES`, `CTYPE1`, `CTYPE2`, `CUNIT1`,
`CUNIT2`, `CRVAL1`, `CRVAL2`, `CRPIX1`, `CRPIX2`, `CD1_1` to `CD2_2`, `RADESYS` `ICRS` and `LONPOLE`
180; with a distortion also `A_ORDER`, `B_ORDER` and the terms that are not 0, and the same for `AP`
and `BP` if there are any. `EQUINOX` is not one of these keywords and stays as it was.

## When the pixels move

A solution belongs to the pixels as they lie. Crops, turns and resampling move every pixel by the
same rule: $L$ says how the picture is turned, mirrored or stretched, $o$ how far it is shifted. A
crop that takes 100 columns off the left and 50 rows off the top leaves $L$ the unit matrix and has
$o = (-100, -50)$. A quarter turn clockwise takes $(x, y)$ to $(h - y, x)$.

If the map takes the position $\mathbf p = (x, y)$ to $\mathbf p' = L \mathbf p + o$, the same sky
lies at $\mathbf p'$ with

$$
\mathbf p_0' = L \mathbf p_0 + o, \qquad C' = C L^{-1}, \qquad
\begin{pmatrix} A' \cr B' \end{pmatrix}(\mathbf u') = L \begin{pmatrix} A \cr B \end{pmatrix}(L^{-1} \mathbf u')
$$

Code: `engine/src/astrometry/world_coordinates.cpp`, functions `with_pixels_moved`, `moved_pair`
and `substituted`.
Starbench's derivation: what lies at the offset $\mathbf u'$ from the new reference pixel lay at
$\mathbf u = L^{-1} \mathbf u'$ from the old one, and the polynomials count from the reference pixel
[S3]. The sky there is
$C(\mathbf u + (A, B)(\mathbf u)) = C L^{-1} (\mathbf u' + L (A, B)(L^{-1} \mathbf u'))$.

$\mathbf p_0$ is the reference pixel, $\mathbf u = (u, v)$. A linear substitution turns a polynomial
into one of the same order, so the distortion stays exact and is not fitted anew. `AP` and `BP`
follow the same rule. Reversing the order of the rows is the case
$L = \operatorname{diag}(1, -1)$, $o = (0, h)$.

What becomes of a solution depends on the step:

| Step | Solution |
|---|---|
| Loading a FITS file whose rows are stored from the bottom | reversed with the rows; world coordinates that cannot be read are removed |
| Crop and every other pure move by Crop, Rotate or Resample | `CRPIX1` and `CRPIX2` are shifted, whatever the projection; the other keywords stay |
| Other maps of Crop, Rotate and Resample; Drizzle Integration at a scale other than 1 | moved as above; world coordinates that cannot be read are removed with a message |
| Star Alignment onto a reference | that of the reference, because the result lies on its pixels |
| Transform of the only pixel layer of a document | moved as above; world coordinates that cannot be read are removed |
| Transform of one of several pixel layers | removed, with a line in the console |
| Debayer with the method Superpixel | removed, with a warning |
| Integration of a part of the frames | removed |
| Drizzle Integration, if the reference frame is not among the frames combined | removed, with a warning; kept if the reference was an open image whose header the record holds |
| Reproject to Sky Grid, Join Fields | that of the grid |

One of several layers moves alone, so no solution would hold for the whole picture any more, and a
wrong solution is worse than none. Undo brings it back with the pixels.

## Images made from images

A combination of channels, a stack or a master takes its solution from its sources. The sources lie
on each other pixel for pixel, so the first solution holds for the result, provided all of them show
the same field. To test this, five points of the result, the corners and the centre, go through the
first solution $S_1$ to the sky and through another solution $S_k$ back:

$$
\Delta_k = \max_{\mathbf p} \left\lvert S_k^{-1}(S_1(\mathbf p)) - \mathbf p \right\rvert, \qquad
\Delta_k \le \max\left(5, \thinspace 0.002 \sqrt{w^2 + h^2}\right)
$$

Code: `engine/src/astrometry/result_metadata.cpp`, functions `solution_difference` and
`carried_solution`; `engine/include/starbench/result_metadata.h`, constants `same_field_share` and
`least_same_field_pixels`.
Starbench's choice: registered images that were solved one by one differ by less than this, most at the
corners, where few stars hold the distortion; images that were not registered differ by their
dithering.

- If every solved source passes, the result gets the first solution, in the order of the sources. A
  note says so if a difference is above 0.5 pixels.
- If one fails, the result gets none, and a note names the sources that differ and by how much.
- Every solved source must have the size of the result. If only some of the sources are solved, all
  sources must have it, because nothing else shows that they lie on each other.
- If no source has a solution Starbench reads but all have the same world coordinate keywords and
  the size of the result, the keywords are kept as they are.

What happens to the other keywords of the sources is described in [Header
keywords](../formats/header-keywords.md).

## The approximate pointing

A plate solver needs to know roughly where the telescope pointed. The first of these that gives a
valid position is taken:

1. `RA` and `DEC`: a number, or text with a plain number, is degrees; sexagesimal text, such as
   `5 35 17.3`, is hours for `RA` and degrees for `DEC`.
2. `OBJCTRA` and `OBJCTDEC`: text, always hours and degrees.
3. `CRVAL1` and `CRVAL2`, if the header names the axes as right ascension and declination in any
   projection.

The pixel scale follows from the focal length $f$ (`FOCALLEN`, in millimetres) and the pixel size
$q$ in micrometres, the first of `XPIXSZ`, `PIXSIZE1`, `YPIXSZ` and `PIXSIZE2` that is above 0:

$$
s = 206.264806247 \cdot \frac{q}{f}
$$

Code: `engine/src/astrometry/pointing.cpp`, function `approximate_pointing`.
Starbench's derivation: a pixel seen from the distance of the focal length has the angle $q/f$ in radians;
one radian is 206264.806247 arcseconds, and a micrometre is a thousandth of a millimetre.

Binning (`XBINNING`) is reported but not multiplied in, because most programs write into `XPIXSZ` the
size after binning, as [S5] defines it. Without focal length or pixel size, `PIXSCALE` or `SCALE` is
taken as the scale. A scale counts only if it lies between 0.01 and 3600; if the one from focal length
and pixel size does not, `PIXSCALE` or `SCALE` is taken too.

## The epoch of the observation

Stars move. To bring their catalogue positions to the date of an image, the date is needed as a
Julian year:

$$
t = 2000 + \frac{\mathrm{JD} - 2451545.0}{365.25}
$$

Code: `engine/src/astrometry/pointing.cpp`, functions `julian_year` and `observation_epoch`.
Source: [S7].

The Julian date $\mathrm{JD}$ is that of `DATE-OBS` [S4]; if that cannot be read as a date, it is
`MJD-OBS` plus 2400000.5. The number of the day comes from the calendar date by the formula of [S6].
A time is taken as written, without a correction for a time zone. What is done with the epoch stands
in [Catalogue geometry](catalogue-geometry.md).

## Edge cases

- A solution is used only if all its numbers are finite, the declination lies within ±90 degrees and
  the matrix can be inverted. An invalid one is not written.
- Distortion terms that `CTYPE` does not announce are not read: `PVi_j` with a plain `TAN`, or `A_p_q`
  and `B_p_q` without `-SIP`. The solution is used without them, and a note names the first of them:
  `Astrometry:Note` among the properties in Image Header, `note` of `starbench-cli info` and of the MCP
  tool `image_info`, a warning in the console when the image is opened, and a warning of the steps that
  place stars, objects or other images by the solution or write it anew. For a FITS file stored bottom
  up only the warning on opening and `starbench-cli info` name them: its solution is written anew when
  the rows are turned.
  Terms that change nothing give no note, nor do `PV1_1` to `PV1_4` alone, which can restate the
  reference point and the poles.
- `sky_to_pixel` gives nothing for a direction 90 degrees or more from the reference point, and
  nothing where the distortion cannot be inverted, as can happen far outside the image. The position
  it gives may lie outside the image; the caller checks that.
- At a pole of the sky and across right ascension 0 the formulas hold unchanged.
- A map that cannot be inverted is refused.
- If the sky of a corner has no place in the other solution, the difference $\Delta_k$ is infinite
  and no solution is carried over.
- `RA` outside 0 to 360 or `DEC` outside ±90 is no position; the next pair of keywords is tried.
- A date that does not exist gives no epoch, unless `MJD-OBS` is there. Without an epoch, catalogue
  positions stay at 2016.0.

## Accuracy

Everything here is computed on the CPU in 64-bit numbers.

- Pixel to sky agrees with the general route of [S2] within $10^{-6}$ arcseconds, also close to the
  poles; there and back again a pixel comes out within $10^{-7}$ pixels
  (`tests/world_coordinates_test.cpp`).
- After a move, sky positions land within $10^{-6}$ pixels of where the map puts them. Flips and
  quarter turns only exchange numbers and change signs: four quarter turns give the matrix and the
  distortion back bit for bit (`tests/world_coordinates_test.cpp`).
- Numbers are written so that they read back the same. A solution survives saving as FITS and as
  XISF without a change (`tests/world_coordinates_test.cpp`).

How well a solution fits the stars is another matter; Plate Solve reports it.

## Sources

- [S1] E. W. Greisen and M. R. Calabretta, "Representations of world coordinates in FITS", A&A 395,
  1061 (2002), Paper I. Used for: pixel coordinates, the reference pixel, the matrix, also as `PC`
  with `CDELT`.
- [S2] M. R. Calabretta and E. W. Greisen, "Representations of celestial coordinates in FITS", A&A
  395, 1077 (2002), Paper II. Used for: the projection `TAN` (section 5.1.3), the default of
  `LONPOLE` (section 2.2), the rotation to the sky (section 2.3), the matrix from `CROTA2`, `RADESYS`
  and `EQUINOX` (section 3.1).
- [S3] D. L. Shupe et al., "The SIP Convention for Representing Distortion in FITS Image Headers",
  ASP Conference Series 347, 491 (2005). Used for: the distortion polynomials.
- [S4] FITS Standard, version 4.0 (IAU FITS Working Group, 2018). Used for: the form of `DATE-OBS`
  (section 9.1.1) and the celestial keywords (section 8).
- [S5] M. Longmire, "SBIG FITS Extensions (SBIGFITSEXT 1.0)",
  https://diffractionlimited.com/sbig-fits-extensions-sbigfitsext-1-0/. Used for: the meaning of
  `XPIXSZ`.
- [S6] H. F. Fliegel and T. C. Van Flandern, "A machine algorithm for processing calendar dates",
  Communications of the ACM 11 (1968), 657. Used for: the day number of a calendar date.
- [S7] IAU 1976 system of astronomical constants. Used for: the Julian year.
