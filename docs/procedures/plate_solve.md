<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Plate Solve

`plate_solve` · Menu: Astrometry · Command: `starbench-cli solve` · GPU: CPU only

An image does not know where on the sky it was taken. Plate Solve recognises the pattern of its stars in
a star catalogue and writes the answer, the astrometric solution, into the image: from then on every
pixel has a right ascension and a declination.

## When to use it

- Before every step that needs positions on the sky: the calibrations of colour and flux with stars of
  the catalogue, [Annotate](../processes/annotate.md), the steps of a [mosaic](../user/mosaics.md),
  and reading RA and Dec under the pointer.
- On a linear or a stretched image, mono or colour. The stars are found on the brightness of the image.
- You need the approximate centre of the image, from its header or from you. Without one, a blind
  solver can find it; see [Blind solving](#blind-solving).
- Not for an image without stars, such as the starless result of a star removal. Solve the image before
  the stars are removed; the results keep the solution.

Which distortion order to choose:

- **2**, the default, suits most telescopes.
- **3** is worth a try for the panels of a mosaic. Compare the RMS, and how the stars of neighbouring
  panels fit in the overlaps.
- **4 or 5** suit wide fields behind a strongly distorting lens. More stars do not make up for an order
  that is too low.
- **None** fits a plane without distortion.

## In the program

Process › Astrometry › Plate Solve finds where on the sky the active image looks, from its stars
and those of the Gaia catalogue. The window is filled in from the image when it becomes the active one:

| Setting | What it is |
|---|---|
| Right ascension, Declination | The approximate centre. Sexagesimal right ascension is in hours, a plain number in degrees |
| Scale | Pixel scale, Focal length and pixel size, or Unknown; the fields below it follow the choice |
| Search radius | How far from the centre given the image's centre may lie |
| Distortion order | None, or 2 to 5 |
| Blind solve | When needed, Always or Off |

An earlier solution of the image fills in centre and scale first. Without one they come from the
header, as [The approximate pointing](../methods/world-coordinates.md#the-approximate-pointing)
describes. A line under the settings names the keywords the values came from, or says that the header
gave none. Change values that are wrong, and widen the search radius if the centre may be far off.

Run searches around the centre with Cancel. Below the buttons the window says what it
does in words: finding the stars of the image, asking the catalogue (the magnitude limit, sky
tiles k of n, the request under way, the stars received and the bytes of the answer, and which
tiles came from the cache or the local catalogue), matching (trial field k of n) and fitting,
with a bar and the time since Run; the bar only moves where no total is known, such as an answer
of the archive that does not announce its length. The console gets one line per stage. Once a
match is found, the solution is fitted once more to all the stars it brings together, up to
20000 of the image's: for that last fit the catalogue is asked for the field about as deep as the
image has stars, from the downloaded catalogue and the cache alone, never online, so that a
catalogue downloaded down to G = 16 holds the distortion out to the corners with thousands of
stars; without stored stars deeper than the search needed, the search's stars are used. The
result says down to which G the stars of that fit went and where they came from.

The result shows the centre, the scale and size of the field, the rotation, the order of the
distortion, the number of matched stars with their residual, and how far the centre given was off. The
solution is written into the header keywords as a step you can undo. If the image has the same
solution already, there is no step. If the image changed while it was solved, the solution is not
written. One solve runs at a time.

A solved image shows "plate solved" in the bar of its window, with the solution as its tooltip, and RA
and Dec next to the pixel coordinates under the pointer. What later steps do with a solution is on
[World coordinates](../methods/world-coordinates.md#when-the-pixels-move).

Keep as Icon stores the settings on the workspace. The icon keeps the centre and the scale only if you
changed them; otherwise it takes them from each image it is applied to.

## Frames and files

**The image** may have any number of channels. It needs at least 9 stars that also stand in the
catalogue.

**The solution** goes into the header: the projection `TAN`, with SIP polynomials for the distortion.
It replaces every world coordinate keyword that was there. FITS and XISF files keep it. The keywords
are listed under [Which keywords are
written](../methods/world-coordinates.md#which-keywords-are-written).

**In Preprocessing** the step solves the finished images of a run: each stack, the drizzle result and
the colour image. It writes the solution into the file. Centre and, with `scale` set to `image`, the
scale come from an earlier solution of the image or from its header; there is no setting for the
centre. An image that is not solved stays as it is, and the run says why.

## Parameters

<!-- BEGIN GENERATED PARAMETERS plate_solve -->

`starbench-cli preprocess --set plate_solve.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|
| Scale | `scale` | one of `image`, `pixel_scale`, `optics`, `unknown` | `image` | | How the size of a pixel on the sky is given: as the image gives it, as a pixel scale, as the optics, or unknown.<br>`image` (From the image): from the header keywords or the image's own solution, else unknown.<br>`pixel_scale` (Pixel scale): the pixel scale below.<br>`optics` (Focal length and pixel size): the focal length and the pixel size below.<br>`unknown` (Unknown): scales from 0.3 to 30 arcseconds per pixel are tried. |
| Pixel scale | `pixel_scale` | real number from 0.01 to 3600 ″/pixel | `1` ″/pixel | `scale` is `pixel_scale` | Arcseconds per pixel, about. |
| Focal length | `focal_length` | real number from 1 to 100000 mm | `500` mm | `scale` is `optics` | The focal length of the optics, with a reducer or a Barlow lens. |
| Pixel size | `pixel_size` | real number from 0.1 to 100 µm | `3.76` µm | `scale` is `optics` | The size of a pixel of the image, binning included. |
| Search radius | `search_radius` | real number from 0 to 90 ° | `2` ° | | How far from the centre given the image's centre may lie. |
| Distortion order | `distortion_order` | one of `none`, `order_2`, `order_3`, `order_4`, `order_5` | `order_2` | | The order of the polynomials (SIP) that follow the distortion of the optics. For mosaic panels try 3 and compare the RMS and alignment of stars in the overlaps.<br>`none` (None)<br>`order_2` (2)<br>`order_3` (3)<br>`order_4` (4)<br>`order_5` (5) |
| Blind solve | `blind` | one of `when_needed`, `always`, `off` | `when_needed` | | When Skyshot, a blind plate solver that runs as a separate program, looks for the position from the stars alone. Without Skyshot and its index, a run that needs it fails as without this setting.<br>`when_needed` (When needed): when no centre is given, or when the search around it finds nothing.<br>`always` (Always): first, whatever centre is given; the search around it follows if Skyshot finds nothing.<br>`off` (Off): never; a centre must be given. |

<!-- END GENERATED PARAMETERS plate_solve -->

The window has the centre in addition, and no choice "From the image": it fills in the values it
found. The command and Python have options of their own, listed
[below](#from-the-command-line-and-python).

## Method

The setting Blind solve decides when a blind solver is asked for the place to start from:

- **When needed**: if no centre is known, if the search found no match, or if the catalogue had no
  stars for the field.
- **Always**: before the search. If it finds nothing, the search follows, provided a centre is given.
- **Off**: never.

Its answer is only a start. Its centre and scale go into an ordinary search with a radius of 0 and a
tolerance of 5 % on the scale, and every check below applies. If the stars of the catalogue do not
confirm the position, the run fails and names the position. If the scale is known, the blind solver
looks only for fields between the width it gives divided by 1.5 and times 1.5. If the scale times
XBINNING is [tried too](#the-scales-tried), the upper end is 1.5 times the width that this one
gives.

The search itself has six steps:

1. **Stars.** The stars of the image are found and measured as
   [Star detection](../methods/star-detection.md) and [Star profiles](../methods/star-profiles.md)
   describe. Spots much longer than wide are left out, unless fewer than 8 stars would remain. The
   25 brightest form triangles; up to 600 check and fit a solution.
2. **Trial fields.** The search starts at the centre given (the hint). If the image does not match
   there, trial centres on rings around it follow, out to the search radius. Every scale in question
   is tried on one ring before the next ring.

   The catalogue is asked once per scale and ring, for the
   cone holding all trial fields so far; its magnitude limit gives each field about twice the 300
   reference stars where the sky is sparse, and is deepened when the field at the hint has too few.

   The positions of the catalogue are brought to the date of the image, as [Moving a star to the date of
   the image](../methods/catalogue-geometry.md#moving-a-star-to-the-date-of-the-image) describes.
3. **Matching.** The catalogue stars of a trial field are projected onto a plane, and triangles of
   stars that look alike in both lists suggest how the image lies on the sky; see [The form used by
   the plate solver](../methods/star-matching.md#the-form-used-by-the-plate-solver). If the brightest
   stars give no match, a second search uses triangles of near neighbours among up to 1500 stars. It
   is meant for images whose brightest stars are not the brightest of the catalogue: strongly
   stretched ones, or ones with knots of a nebula among the stars.
4. **Check.** A suggestion counts only if it pairs clearly more stars than chance would.
5. **Fit.** The projection is fitted to the pairs, first without distortion, then with it. Pairing and
   fitting repeat until the pairs no longer change. The result must pass the check again, and its scale
   must lie in the range that was tried, or at most 5 % beyond it.
6. **Last fit.** The brightest few hundred pairs leave the corners of the image loose. If the image
   has more stars than step 1 used, the solution is fitted once more to all of them, up to the 20000
   brightest round ones. The solver asks for catalogue stars about as faint as the image has.

   That question goes to the stored sky tiles alone (`ConeQuery::stored_only`): the local
   catalogue and the cache answer as deep as all their tiles of the field go, and nothing is sent
   to the archive.

   The deeper answer is used if it goes deeper than that of the search. The last fit is taken if it
   holds more pairs than the fit of the search, passes the check among all stars and keeps the scale
   within the same limits. Otherwise the solution of the search stands. Pairing and fitting repeat up
   to four times here; if a round fails, the fit of the round before it counts.

Code: `engine/src/astrometry/plate_solver.cpp`, functions `make_trials`, `query`, `try_field`, `verify`,
`refine`, `conclude`, `run` and `solve_plate`; `engine/src/astrometry/triangle_match.cpp`, function
`propose_similarities`; `engine/src/astrometry/plate_fit.cpp`, function `fit_plate`.

## Blind solving

**Blind solving.** Starbench's solver needs a centre to search around. For an image whose header
has none, or whose centre is wrong by more than the search radius, Plate Solve can ask
[Skyshot](https://github.com/ashtree74/skyshot-solver), a free blind plate solver (Apache-2.0)
that runs as a separate program, for the rough position from the stars alone; Starbench then
solves and fits the field there itself, against its own catalogue, as for any other hint.
Skyshot is not part of Starbench: build its program `skyshot` (`cargo build --release` in its
source), download its index from [skyshot.app](https://skyshot.app) and set both in
Edit › Settings › External Tools (or the environment variables `STARBENCH_SKYSHOT` and
`STARBENCH_SKYSHOT_INDEX`). Blind solve in the window says when it is asked: When needed (the
default: no centre, or nothing found around it; leave both centre fields empty), Always (first)
or Off. Starbench hands Skyshot the stars it measured, never the image, and nothing leaves the
computer. The result says when Skyshot gave the position. Preprocessing's plate solve step has
the same setting.

**Blind solving** (`starbench/blind_solver.h`, `engine/src/external/skyshot.cpp`;
`PlateSolveLimits::blind`). Skyshot (A. Jesionkiewicz, https://github.com/ashtree74/skyshot-solver,
Apache-2.0) is a blind plate solver: it finds position, scale, rotation and parity from the stars
alone. Starbench runs its program as the external tool `skyshot`, as the bridges run theirs
(`subprocess.h`: no shell, its group ended with it, cancellation followed), and contains nothing of
it; the user builds the program and downloads its index (the folder from `set_skyshot_index`, else
`STARBENCH_SKYSHOT_INDEX`). Only its documented command line is used (its `docs/CLI.md` for
skyshot-solver 0.1.0, the JSON envelope of `schema_version` 1): `skyshot solve <stars.json> --index
<folder> --deadline-ms <ms> [--min-fov <deg> --max-fov <deg>]`, with the stars that `measure_stars`
found as a StarField document in an exchange folder (at most `most_blind_stars`, 1000, the
brightest first; each with its flux and a position error of its FWHM / 2.355 over its signal to
noise, from 0.05 to 2 pixels), so that the image itself is not written. Of its answer only
`solution.status` and, when "solved", `ra` and `dec` (the sky position of the image's centre, which
its code computes at pixel ((w-1)/2, (h-1)/2)), `scale_arcsec`, `fov_width_deg` and `n_matches`
are read; a centre with a declination beyond 90 degrees or a scale that is not positive is
refused.

## Results and limits

A `PlateSolution` has the coordinates, the pairs with their residuals, the RMS in pixels and
arcseconds, the order fitted, scale, rotation, mirroring, centre, field size, how far the hint was
off and the epoch, and with `fit_stars` how deep the catalogue stars of the last fit went, how deep
the search's went, and the sky tiles they came from (`plate_fit_source_text` puts that into words:
"the local catalogue", "the cache and the online services"). A failure has a status and a sentence:
`no_hint` (no centre), `too_few_stars` (fewer than 9), `no_catalogue` (the catalogue's own message,
such as online queries being off), `no_match` (naming the radius and the scales tried),
`out_of_time`, `cancelled`.

Distortion beyond SIP order 5, fewer than 9 stars, or a sky the
catalogue does not cover (no local tiles and no online queries) fail with a message. No real image
is part of the tests: they use synthetic fields (`tests/plate_test_support.*`) made from a synthetic
sky with a realistic density of stars by magnitude, with noise, hot pixels, gradients, missing and
extra stars, mirroring, poles, RA 0, distortion up to order 4 and proper motion.

**Time.** A run has a budget of 120 seconds unless the command line or Python sets another. It starts
when the stars of the image have been found. It covers the blind solver too, which gets at most 30
seconds of it, plus a minute for its own start. If it runs out during the search, the run fails. If it
runs out during the last fit, no further round follows: what the finished rounds gave is taken if it
passes the checks, otherwise the fit of the last finished round counts, and without one the solution
of the search stands. A request that is under way is not interrupted by it.

Process › Astrometry › Plate Solve opens a window in the workspace with the hint (centre in
sexagesimal form; pixel scale, or focal length and pixel size, prefilled from the header or an
earlier solution, with a line naming the keywords they came from), search radius, order and the
choice of a blind solve; Run solves on a thread of the pool with Cancel, using the catalogue access
of the program (which may ask before going online), and writes the solution as one step of the
history, unless the image has the same solution already. The window reads the latest figures ten
times a second and shows them as a sentence that wraps rather than being cut, a bar (determinate for
the sky tiles, the spectra and the trial fields, moving only where nothing can be counted) and the
time since Run; the console gets one line per stage.

`starbench-cli solve`, `starbench.solve` and the MCP tool `plate_solve` do the same; the summary
of each says down to which G the catalogue stars of the last fit went and where they came from.

## Mathematics

| Symbol | Meaning |
|---|---|
| $w$, $h$ | Width and height of the image in pixels |
| $H$ | Half the diagonal of the image, $\tfrac{1}{2} \sqrt{w^2 + h^2}$, in pixels |
| $s$ | A pixel scale in question, in arcseconds per pixel |
| $\tau$ | The tolerance of the scale: 0.15 for a known scale, 0.2 for an unknown one, 0.05 after a blind solve |
| $\rho$ | The search radius in degrees (`search_radius`) |
| $R$ | The radius of a trial field in degrees |
| $d_k$, $m_k$, $K$ | Distance of the ring $k$ from the centre given in degrees, its number of trial centres, and the last ring |
| $N_c$ | The number of catalogue stars that a solution puts into the image |
| $N_i$ | The number of image stars that take part: at most the 600 brightest round ones in the search, up to 20000 in the last fit |
| $r$ | The radius within which two stars make a pair, in pixels |
| $E$, $N$ | The number of pairs expected by chance, and the number found |
| $L$ | The length that the offsets are divided by, in pixels |
| $u$, $v$ | The offsets of a star from the reference pixel, divided by $L$ |
| $\xi$, $\eta$ | The place of a catalogue star on the plane that touches the sky, in degrees to the east and north |
| $P$ | The order of the distortion (`distortion_order`); 1 without distortion |
| $a_{pq}$, $b_{pq}$ | The coefficients of the two fitted polynomials |
| $A_{pq}$, $B_{pq}$ | The coefficients of the distortion in the header |
| $\sigma$ | The scatter of the residuals of the fit |
| $G$, $n(G)$ | A magnitude in the band $G$ of the catalogue, and the number of stars on the whole sky down to it |

### The scales tried

A known scale $s$ stands for the range from $s / (1 + \tau)$ to $s (1 + \tau)$. It is the value given
(`pixel_scale`) or follows from the focal length (`focal_length`) and the pixel size (`pixel_size`) by
the formula under [The approximate
pointing](../methods/world-coordinates.md#the-approximate-pointing). If the scale came from the
header's focal length and pixel size and XBINNING is above 1, $s$ times XBINNING is tried too, because
programs differ in whether the pixel size includes the binning. An unknown scale is looked for on a
ladder:

$$
s_j = 0.3 \cdot 1.4^{j}, \qquad j = 0, 1, 2, \ldots, \qquad s_j \le 30
$$

The last step, 23.8, reaches up to 28.6. A last scale of $30 / (1 + \tau) = 25$ follows it, so that
the ladder covers 0.3 to 30 arcseconds per pixel.

Code: `engine/src/astrometry/plate_solver.cpp`, function `make_trials`.
Starbench's choice: steps of 1.4 with a tolerance of 0.2 make neighbouring ranges overlap.

### The trial fields

A trial field is a circle that holds the whole image at the largest scale of the range. The rings
$k = 1, \ldots, K$ lie around the centre given, with their centres at even steps of angle:

$$
R = \min \left( 90, \frac{H s (1 + \tau)}{3600} \right), \qquad d_k = 0.8 k R, \qquad
m_k = \lceil 2 \pi k \rceil, \qquad K = \left\lfloor \frac{\rho}{0.8 R} + \frac{1}{2} \right\rfloor
$$

Code: `engine/src/astrometry/plate_solver.cpp`, functions `make_trials` and `run`.
Starbench's choice: every point within the search radius then lies within about half a cone radius of a
trial centre, where most of the image still overlaps the field.

Odd rings are turned by half a step, so that the centres of neighbouring rings do not line up.

How faint the catalogue stars must be follows from [The magnitude limit for a number of
stars](../methods/catalogue-geometry.md#the-magnitude-limit-for-a-number-of-stars), for 600 stars in
the field. If the field at the centre given holds fewer than 150, the limit is moved by 1.5
magnitudes, up to twice and not beyond $G = 20$. If it holds more than 1200, the rings ask only for
stars as bright as the 1200th. Which stars the catalogue then gives is on [Star
catalogue](star_catalogue.md#method).

### More pairs than chance

Chance alone gives $E$ pairs on average. A solution needs more:

$$
E = \frac{N_c N_i \pi r^2}{w h}, \qquad
N \ge \max \left( 9, 2 + \max \left( E + \max \left( 6 \sqrt{E}, 4 \right), C(E) \right) \right)
$$

Code: `engine/src/astrometry/plate_solver.cpp`, functions `needed_pairs` and `conclude`.
Source: [S1] for the idea to accept a suggestion only if chance cannot explain it; the count of pairs
against its mean by chance is Starbench's choice: $E$ is the mean of a Poisson count, whose standard
deviation is $\sqrt{E}$. The code gives no reason for the numbers 2, 4 and 6. 9 is the least number of
pairs that [the fit](#the-fit) needs.

$C(E)$ is the number of pairs that chance reaches with a probability of at most $10^{-6}$, see [Star
matching](../methods/star-matching.md#the-form-used-by-the-plate-solver), where the other differences
from the matching of frames are listed too.

$r$ is $0.004 H$, but at least 3 and at most 8 pixels. After the first rounds
of the fit it becomes five times the RMS of the residuals, but at least 2 pixels and at most the first
$r$.

### The fit

The reference pixel $(x_0, y_0)$ is the centre of the image. A star at $(x, y)$ has the offsets

$$
u = \frac{x - x_0}{L}, \qquad v = \frac{y - y_0}{L}, \qquad L = \max(1, H)
$$

Its catalogue star has the coordinates $\xi$ and $\eta$ on the plane that touches the sky at the
reference point; [From the sky to a pixel](../methods/world-coordinates.md#from-the-sky-to-a-pixel)
has their formulas. Both are fitted as polynomials of the offsets, by [least
squares](../methods/least-squares.md#normal-equations) with equal weights:

$$
\xi \approx \sum_{p + q \le P} a_{pq} u^p v^q, \qquad \eta \approx \sum_{p + q \le P} b_{pq} u^p v^q
$$

Code: `engine/src/astrometry/plate_fit.cpp`, functions `fit_once` and `fit_polynomials`.
Source: [S2] for the projection, [S3] for the polynomials; dividing by $L$ is Starbench's choice: it
keeps the equations well conditioned up to the highest order.

The constant terms $a_{00}$ and $b_{00}$ say how far the reference point is off. It is moved there and
the fit repeated until they vanish. The other terms give the matrix `CD` and the polynomials $A$ and
$B$ of the distortion, whose meaning is on [From a pixel to the
sky](../methods/world-coordinates.md#from-a-pixel-to-the-sky):

$$
\mathrm{CD} = \frac{1}{L} \begin{pmatrix} a_{10} & a_{01} \cr b_{10} & b_{01} \end{pmatrix}, \qquad
\begin{pmatrix} A_{pq} \cr B_{pq} \end{pmatrix}
= \mathrm{CD}^{-1} \thinspace \frac{1}{L^{p+q}} \begin{pmatrix} a_{pq} \cr b_{pq} \end{pmatrix}
\quad \text{for } p + q \ge 2
$$

Code: `engine/src/astrometry/plate_fit.cpp`, function `fit_plate`.
Starbench's derivation: the model of [S3] multiplied out and compared term by term with the two fitted
polynomials.

**Pairs that do not fit.** The scatter $\sigma$ follows from the median of the residuals, see
[Distances in the plane](../methods/robust-statistics.md#distances-in-the-plane). Pairs further off
than $3.5 \sigma$ are left out and the fit is repeated, up to eight times.

**The order that the pairs carry.** Each term needs at least three pairs:

$$
N \ge 3 \cdot \frac{(P + 1)(P + 2)}{2}
$$

Code: `engine/src/astrometry/plate_fit.cpp`, function `carried_order`.
Starbench's choice: the code gives no reason for the number three.

The fit needs at least 9 pairs, which carry a plane without distortion. The orders 2 to 5 need 18, 30,
45 and 63. With fewer pairs the next lower order that they carry is fitted.

### How deep the last fit goes

The last fit wants as many catalogue stars in the image as image stars take part, $N_i$. The search
brought $N_c$ of them down to the magnitude $G_0$. With $n(G)$ from [How many stars to
expect](../methods/catalogue-geometry.md#how-many-stars-to-expect), the new limit is the first one, in
steps of 0.1 magnitudes beyond $G_0$, with

$$
N_c \cdot \frac{n(G)}{n(G_0)} \ge N_i
$$

Code: `engine/src/astrometry/plate_solver.cpp`, functions `deeper_limit` and `conclude`.
Starbench's choice: the faint stars of the image then find their counterparts, and few catalogue stars
are left over to make a pair by chance. The counts in the field are taken to grow as those of the
whole sky do.

The limit is at most $G = 20$.

### How close the solutions come

`tests/plate_solver_test.cpp` solves synthetic fields from 11 arcminutes to 3.6 degrees across, at 0.5
to 8 arcseconds per pixel, also mirrored, near the poles, across RA 0 and with distortion of the
orders 2 to 4. It holds every point of the image to 0.25 pixels, the centre to 0.1 pixels, the scale
to one part in 10000 and the rotation to 0.02 degrees. On one field of 1600 × 1200 pixels the last fit
with deeper stars brought the largest error from 0.54 to 0.12 pixels; on eight such fields it became
0.2 to 0.6 times as large.

## Edge cases, NaN and colour

- **Colour.** The solution holds for all channels. The stars are found on the brightness of the image.
- **Stretched images** are solved too. The tests hold them to the same limits as linear ones.
- **NaN** and saturated samples matter only for the stars they touch; see [Star
  detection](../methods/star-detection.md).
- **Few stars.** With fewer than 9 stars in the image the run ends before it asks the catalogue.
- **Mirrored images** need no setting. The result says that the image is mirrored.
- **Wrong centre.** The search finds nothing if the centre is off by clearly more than the search
  radius. A blind solver, if there is one, is then asked unless Blind solve is off. Or widen the
  radius, up to 90 degrees; the number of trial fields grows with its square.
- **Wrong scale.** A scale that is off by clearly more than 15 % finds nothing. Choose Unknown.
- **Very wide fields.** One plane that touches the sky fits them badly with a low order of distortion.
- **The date** of the image moves the catalogue stars along their proper motion. Without a date, their
  positions of 2016.0 are used.
- **Selection and mask** have no effect.

## GPU

Plate Solve has no GPU path. Everything runs on the CPU. The result does not depend on the number of
threads (`tests/plate_solver_test.cpp`).

## From the command line and Python

- `starbench-cli solve input.xisf solved.xisf --centre 83.82,-5.39 --scale 1.5` writes the image with
  its solution to `solved.xisf`. Without a second name the solution is only printed.
- `starbench.solve(image, centre=(83.82, -5.39), scale=1.5)` writes the solution into the image in
  memory. It raises `PlateSolveError` if none is found. With `apply=False` the image stays as it is.

The time budget is `--timeout` and `timeout`, in seconds; 0 means no limit. The order 0 fits no
distortion. Without centre and scale both take them from an earlier solution of the image, else from
the header keywords, as the window does. If an earlier solution is wrong, give the centre and the
scale. The options for the catalogue are those of [Star catalogue](star_catalogue.md); see also
[Command line](../cli.md#plate-solving) and [Python](../python.md#astrometry-and-the-catalogue).

## Sources

- [S1] D. Lang et al., "Astrometry.net: blind astrometric calibration of arbitrary astronomical images",
  AJ 139, 1782 (2010). Used for: the check against chance.
- [S2] M. R. Calabretta and E. W. Greisen, "Representations of celestial coordinates in FITS", A&A
  395, 1077 (2002), section 5.1.3. Used for: the projection.
- [S3] D. L. Shupe et al., "The SIP Convention for Representing Distortion in FITS Image Headers",
  ASP Conference Series 347, 491 (2005). Used for: the distortion polynomials.

The sources of the matching of triangles are on [Star matching](../methods/star-matching.md#sources).

## See also

- [Star catalogue](star_catalogue.md), where the catalogue stars come from
- [World coordinates](../methods/world-coordinates.md), what a solution means and what happens to it
- [Star matching](../methods/star-matching.md) and [Catalogue
  geometry](../methods/catalogue-geometry.md)
- [Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md) and
  [Flux Calibration](../processes/flux_calibration.md), which need a solution
- [Preprocessing](preprocess.md), which can solve its results