<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Catalogue geometry

Used by: [Star catalogue](../procedures/star_catalogue.md),
[Plate Solve](../procedures/plate_solve.md),
[Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md),
[Flux Calibration](../processes/flux_calibration.md),
[Broadband Star Colour](../processes/broadband_star_colour.md)

A star catalogue answers one question: which stars lie in this circle of the sky, on this date, down
to this brightness? This page describes the arithmetic behind the answer: how the sky is cut into
tiles, how a star is moved to the date of the image, and how Starbench estimates beforehand how many
stars to expect.

Where the stars come from, how they are stored and asked for, and what is downloaded is described in
[Star catalogue](../procedures/star_catalogue.md). Distances on the sky are those of [World
coordinates](world-coordinates.md).

## Symbols

| Symbol | Meaning |
|---|---|
| $\alpha$, $\delta$ | right ascension and declination in the ICRS |
| $k$ | order of the tiling; Starbench stores the catalogue at order 6 |
| $N$ | number of pixels along one edge of a base face, $2^k$ |
| $f$ | base face, 0 to 11 |
| $i_x$, $i_y$ | column and row of a pixel in its face, 0 to $N - 1$, counted from the face's southern corner |
| $x$, $y$ | position in the face, 0 to 1 along its two edges |
| $p$ | index of a pixel in the nested numbering |
| $\varrho$ | distance from the north pole of the sky in rings, 0 to 4 |
| $z$ | $\sin\delta$ |
| $\Omega$ | area of the whole sky, $4 \cdot 180^2 / \pi$, about 41253 square degrees |
| $G$ | Gaia's broad-band magnitude |
| $t$ | years from 2016.0 to the date of the image |
| $\mu_\alpha$, $\mu_\delta$ | proper motion per year: along right ascension, with the factor $\cos\delta$ in it, and along declination |
| $n(G)$ | estimated number of Gaia sources over the whole sky up to the magnitude $G$ |
| $D$ | density of the sources in a direction, relative to the mean of the sky |

## Tiles of equal area

The sphere cannot be cut into equal squares. HEALPix cuts it into twelve four-sided faces of equal
area, and each face again and again into four. All pixels of one order have the same area, so a
count per tile is a density, and there is no crowding of tiles at the poles as with a grid of right
ascension and declination.

At order $k$ there are

$$
12 \cdot 4^k
$$

pixels.

Code: `engine/src/catalogue/healpix.cpp`, function `healpix_pixels`.
Source: [S1].

At order 6 these are 49152 tiles of 0.84 square degrees, about 0.9 degrees across.

### The nested number

$$
p = f N^2 + \sum_{b} \left(2^{2b} \thinspace \mathrm{bit}_b(i_x) + 2^{2b+1} \thinspace \mathrm{bit}_b(i_y)\right)
$$

Code: `engine/src/catalogue/healpix.cpp`, functions `healpix_pixel` and `interleave`.
Source: [S1].

$\mathrm{bit}_b(i)$ is binary digit $b$ of $i$. The digits of column and row are interleaved, so
that each pair of digits says which quarter of the larger pixel is meant. The four pixels inside
pixel $p$ are therefore $4p$ to $4p + 3$ of the next order.

### Where a pixel lies

A point of a face has $x = (i_x + f_x)/N$ and $y = (i_y + f_y)/N$, where $f_x$ and $f_y$ say where
in the pixel it is; $0.5$ and $0.5$ give its centre. With the two numbers of the face

| $f$ | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| $R_f$ | 2 | 2 | 2 | 2 | 3 | 3 | 3 | 3 | 4 | 4 | 4 | 4 |
| $L_f$ | 1 | 3 | 5 | 7 | 0 | 2 | 4 | 6 | 1 | 3 | 5 | 7 |

the ring is $\varrho = R_f - x - y$, and the direction on the sky follows from three cases:

$$
(z, \alpha) = \begin{cases}
\left(1 - \dfrac{\varrho^2}{3}, \quad 45^\circ \left(L_f + \dfrac{x - y}{\varrho}\right)\right) & \varrho < 1 \cr
\left(\dfrac{2 (2 - \varrho)}{3}, \quad 45^\circ (L_f + x - y)\right) & 1 \le \varrho \le 3 \cr
\left(-1 + \dfrac{(4 - \varrho)^2}{3}, \quad 45^\circ \left(L_f + \dfrac{x - y}{4 - \varrho}\right)\right) & \varrho > 3
\end{cases}
$$

Code: `engine/src/catalogue/healpix.cpp`, functions `face_point` and `healpix_point`.
Source: [S1].

The first and the last case are the caps around the poles, $\lvert z \rvert > 2/3$; the middle one
is the belt around the equator. `healpix_pixel` goes the way back, from a direction to its pixel.

## The tiles of a circle

A query needs every tile that reaches into its circle. Around each pixel a circle is drawn that
holds it whole: its radius $r_p$ is the largest distance from the centre to points on the four
edges, enlarged by a twentieth because the edges bend between these points. A pixel is kept if

$$
d(\mathbf c, \mathbf c_p) \le R + r_p
$$

Code: `engine/src/catalogue/healpix.cpp`, functions `healpix_cone` and `healpix_radius`.
Starbench's derivation: from the triangle inequality on the sphere; two circles can only touch if their
centres are no further apart than the sum of their radii.

$\mathbf c$ and $R$ are the centre and radius of the query, $\mathbf c_p$ is the centre of the pixel
and $d$ the angular distance. The search starts with the twelve faces and goes on only with the
quarters of the pixels it keeps. It never misses a tile, but may name one that just does not touch
the circle. The stars themselves are then tested one by one, so the answer holds only stars inside.

The radius $R$ is taken larger than the circle asked for, because stars move and tiles hold the
positions of 2016.0:

$$
R = R_0 + \frac{2}{60} + \frac{11}{3600} \lvert t \rvert \quad \text{degrees}
$$

Code: `engine/src/catalogue/star_catalogue.cpp`, function `tile_margin`.
Starbench's choice: 11 arcseconds per year is more than the fastest star moves, and 2 arcminutes are left
because the number of a source holds its position rounded to about an arcminute.

$R_0$ is the radius of the circle asked for.

## Tiles from the numbers of the sources

Gaia numbers its sources by their place on the sky: the number $g$ of a source (`source_id`) divided
by $2^{35}$ is the nested number of its pixel at order 12. So a tile of order $k$ is a range of
numbers:

$$
p \cdot 2^{35 + 2 (12 - k)} \le g < (p + 1) \cdot 2^{35 + 2 (12 - k)}
$$

Code: `engine/src/catalogue/healpix.cpp`, functions `first_source_id`, `last_source_id` and
`pixel_of_source_id`.
Source: [S2]; the range for lower orders is Starbench's derivation: each order less joins four
neighbouring numbers.

For the tiles of order 6 the step is $2^{47}$.

## Moving a star to the date of the image

Gaia gives positions for the year 2016.0. A star with a large proper motion lies elsewhere on the
date of the image, the more so the older the image is. It is moved along the plane that touches the
sky at its position:

$$
\mathbf r = \mathbf u + t \thinspace (\mu_\alpha \mathbf e + \mu_\delta \mathbf n)
$$

$$
\mathbf u = \begin{pmatrix} \cos\delta \cos\alpha \cr \cos\delta \sin\alpha \cr \sin\delta \end{pmatrix}, \quad
\mathbf e = \begin{pmatrix} -\sin\alpha \cr \cos\alpha \cr 0 \end{pmatrix}, \quad
\mathbf n = \begin{pmatrix} -\sin\delta \cos\alpha \cr -\sin\delta \sin\alpha \cr \cos\delta \end{pmatrix}
$$

$$
\alpha' = \operatorname{atan2}(r_y, r_x), \qquad
\delta' = \operatorname{atan2}\left(r_z, \sqrt{r_x^2 + r_y^2}\right)
$$

Code: `engine/src/catalogue/star_catalogue.cpp`, function `position_at_epoch`.
Starbench's derivation: $\mathbf e$ and $\mathbf n$ are the unit vectors towards east and north, the
derivatives of $\mathbf u$ along right ascension (divided by $\cos\delta$) and declination.

$\mu_\alpha$ and $\mu_\delta$ (`pm_ra`, `pm_dec`) are converted from milliarcseconds to radians. $t$
is the [epoch of the observation](world-coordinates.md#the-epoch-of-the-observation) minus 2016.0.
Computed with vectors, the step is as safe at the poles and across right ascension 0 as anywhere.
The yearly parallax and the motion along the line of sight are left out.

## How many stars to expect

Before the stars of a field are looked up, a magnitude limit has to be chosen. If it is too bright,
there are too few stars to work with; if it is too faint, many are read for nothing. A rough count
of the sky serves for this.

### The whole sky

$\log_{10} n(G)$ is read from a table, linearly between its points:

| $G$ | 6 | 8 | 10 | 12 | 14 | 16 | 18 | 20 | 21 |
|---|---|---|---|---|---|---|---|---|---|
| $\log_{10} n$ | 3.7 | 4.65 | 5.55 | 6.4 | 7.15 | 7.8 | 8.4 | 8.95 | 9.25 |

Code: `engine/src/catalogue/sky_density.h`, function `estimated_sky_sources`.
Source: [S3], cumulative counts of Gaia DR3, read to about a tenth in the logarithm.

Outside the table its first or last value holds.

### In one direction

In the plane of the Milky Way there are about ten times as many stars as at its poles. The model has
two parts. The broad one thins out slowly from the plane to the poles. The thin one lies close to
the plane and is denser towards the galactic centre; it counts only for faint limits. With the
galactic latitude $b$ and longitude $l$ of the direction:

$$
D = (1 - q) \thinspace E(h) + q \thinspace E(0.12) \thinspace (1 + 0.6 \cos l), \qquad
E(h) = \frac{e^{-\lvert \sin b \rvert / h}}{h \left(1 - e^{-1/h}\right)}
$$

Code: `engine/src/catalogue/sky_density.h`, function `relative_sky_density`.
Starbench's choice: a rough model, made for planning how many tiles to take at once.

| $G$ | up to 8 | 10 | 12 | 14 | from 16 |
|---|---|---|---|---|---|
| $q$, share of the thin part | 0 | 0 | 0.08 | 0.32 | 0.43 |
| $h$, height of the broad part | 1 | 0.72 | 0.58 | 0.58 | 0.58 |

Between the columns both are linear in $G$. $E(h)$ is divided by its mean over the sphere, on which
$\lvert \sin b \rvert$ is spread evenly from 0 to 1, so $D$ has the mean 1. The galactic direction
is found with two rows of the rotation matrix from [S4]:

$$
\sin b = \mathbf g_z \cdot \mathbf u, \qquad \cos l = \frac{\mathbf g_x \cdot \mathbf u}{\cos b}
$$

Code: `engine/src/catalogue/sky_density.h`, function `relative_sky_density`.
Source: [S4].

$\mathbf g_x$ points to the galactic centre, $\mathbf g_z$ to the north galactic pole.
At a galactic pole, where $\cos b$ is 0, $\cos l$ counts as 0.

### The magnitude limit for a number of stars

The limit is the first one, in steps of 0.1 magnitudes, at which a field of the area $F$ in square
degrees is expected to hold $m$ stars:

$$
\frac{n(G)}{\Omega} \cdot c \cdot F \ge m
$$

Code: `engine/src/catalogue/sky_density.h`, function `limit_for_count`;
`engine/src/astrometry/plate_solver.cpp`, function `limit_for`.
Starbench's derivation: the number expected is the density times the area, and $c$ is the density of
the field relative to the mean.

What $c$ is depends on which mistake costs more:

| Used for | $c$ | $m$ | Why |
|---|---|---|---|
| Plate Solve | 1/3 | twice the number of reference stars | taken for a sparse field: enough stars everywhere |
| Spectrophotometric Colour Calibration, Flux Calibration | 3 | twice the number of stars wanted | taken for a dense field: the first query does not get too large |
| Broadband Star Colour | 3 | twice the number of stars measured | the same |
| Planning a download of spectra for a region | mean of $D$ over the region | the largest number of spectra asked for | the region is known |

If the first query of the two calibrations brings too few stars, the limit is moved on until $n(G)$
has grown by the ratio of stars wanted to stars found, times 1.5, and by at least half a magnitude.
If it brought none, the faintest limit is taken at once. Broadband Star Colour takes its second
limit from the faintest star it measured.

$D$ at the centre of each tile also serves to plan queries and downloads, which are described in [Star
catalogue](../procedures/star_catalogue.md).

## Edge cases

- A star without a proper motion stays at its position of 2016.0. So do all stars if the date of the
  image is not known.
- The epoch must lie within 1000 years of 2016, the radius of a query above 0 and up to 90 degrees,
  and its limit between $G$ −2 and 22. Anything else is refused.
- At a pole of the sky all directions in right ascension are the same point; the formulas give the
  pixel's own $45^\circ L_f$ there.
- The model of the density knows neither star clusters nor the Magellanic Clouds and expects too few
  stars there. How a query deals with that is described in [Star
  catalogue](../procedures/star_catalogue.md). A single tile with very many stars can end up complete
  only down to a brighter limit than the one asked for.
- In a very small field the limit found is the faintest one allowed.

## Accuracy

- The number of the pixel that holds a pixel's centre is that pixel, and the tiles of a circle hold
  every point of it, at the poles and across right ascension 0 too
  (`tests/star_catalogue_test.cpp`).
- The mean of $D$ over all tiles is 1 within 0.001, and towards the galactic centre it is 6.9 within
  0.1 at $G = 16$, where it is largest. In eight single directions it agrees with a computation of the
  formula made apart from the program (`tests/star_catalogue_test.cpp`).
- At galactic latitudes from 20 to 65 degrees $D$ agrees with counts of Gaia sources in tiles to
  about a tenth. In the plane it is an estimate. No test checks this against counts; it is stated in
  the code (`engine/src/catalogue/sky_density.h`).

The computation runs on the CPU only.

## Sources

- [S1] K. M. Gorski et al., "HEALPix: A Framework for High-Resolution Discretization and Fast
  Analysis of Data Distributed on the Sphere", ApJ 622, 759 (2005). Used for: the tiles and their
  nested numbering.
- [S2] Gaia DR3 documentation, release 1.3, section 20.1.1, [`gaia_source.source_id`][gaia-source].
  Used for: the tile in the number of a source.
- [S3] Gaia Collaboration, Vallenari et al., A&A 674, A1 (2023). Used for: the number of sources by
  magnitude.
- [S4] ESA, "The Hipparcos and Tycho Catalogues", SP-1200 (1997), volume 1, section 1.5.3. Used for:
  the rotation from ICRS to galactic coordinates.

[gaia-source]: https://gea.esac.esa.int/archive/documentation/GDR3/Gaia_archive/chap_datamodel/sec_dm_main_source_catalogue/ssec_dm_gaia_source.html
