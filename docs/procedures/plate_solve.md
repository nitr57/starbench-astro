<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Plate Solve

This page holds text moved from the former documentation and is not rewritten yet.

`plate_solve` · Menu: Astrometry · Command: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1504-1535 -->

Process › Astrometry › Plate Solve finds where on the sky the active image looks, from its stars
and those of the Gaia catalogue. Its window takes the approximate centre and pixel scale from the
image's header, from an earlier solution, or else from the keywords capture programs write: the
centre from RA/DEC (degrees), OBJCTRA/OBJCTDEC (sexagesimal) or CRVAL1/CRVAL2 of celestial
axes; the scale from FOCALLEN with XPIXSZ, PIXSIZE1, YPIXSZ or PIXSIZE2 (with XBINNING tried as
well), or from PIXSCALE or SCALE in arcseconds per pixel. XISF files give the same keywords. A
line under the settings names the keywords the values came from, or says that the header gave
none; change them if they are wrong or missing, and widen the search radius if the centre may be
far off. Run searches around the centre with Cancel. Below the buttons the window says what it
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
result says down to which G the stars of that fit went and where they came from. For wide fields
with a strongly distorting lens, set the order of the distortion to 4 or 5: more stars do not
make up for an order too low. The
solution is written into the header keywords as a step you can undo, and saved with FITS and
XISF files. A solved image shows "plate
solved" in the bar of its window, with the solution as its tooltip, and RA and Dec next to the
pixel coordinates under the pointer. Crop, Rotate and Resample, and moving, flipping, turning or
scaling the image's only layer, take the solution along exactly. Transforming one of several
layers removes it, since
the stars of that layer no longer lie where it says; the console says so, and a new plate solve
finds the new one. Images made from solved images keep the solution wherever their pixels lie
where it says: Combine Channels, Split Channels, Extract Luminance, Duplicate, the stars a star
removal gives as an image of their own, and stacks of registered frames.

## Frames and files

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

## Method

## Blind solving

<!-- MOVED FROM README.md 1537-1549 -->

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

## Plate solver

<!-- MOVED FROM docs/architecture.md 8711-8871 -->

`starbench/plate_solver.h` (`engine/src/astrometry/plate_solver.cpp`, `triangle_match.*`,
`plate_fit.*`) finds the astrometric solution of an image from its stars and those of the star
catalogue, around an approximate centre. It is not a blind solver itself: it needs a centre, and
searches up to a given distance from it. Without one, a blind solver run as a separate program
(Skyshot, see Blind solving below) can give it.

**Inputs.** An image (any number of channels; linear or stretched, its stars are found on the
brightness as `measure_stars` finds them), a hint (`PlateSolveHint`: the centre, the pixel scale
with a tolerance of 15 % by default, further readings of the scale such as the binning), a
catalogue (`StarCatalogue`), limits (search radius, default 2 degrees; time budget, default 120 s;
a cancel flag; a progress callback, and one for figures, `PlateSolveProgress`: the stage
(finding stars, catalogue with its `CatalogueProgress`, matching with trial field k of n, fitting)
and its numbers; threads) and options (SIP order, default 2; the number of
stars used). `hint_from_metadata` makes the hint from the acquisition keywords
(`approximate_pointing`): the centre from RA/DEC (degrees, or sexagesimal hours and degrees),
OBJCTRA/OBJCTDEC, else CRVAL1/CRVAL2 where CTYPE1 and CTYPE2 name right ascension and declination
(FITS Standard 4.0, section 8); the scale from FOCALLEN with XPIXSZ, PIXSIZE1, YPIXSZ or PIXSIZE2,
else PIXSCALE or SCALE in arcseconds per pixel. `ApproximatePointing` names the keywords each
value came from, which the program shows. With XBINNING above 1 and a scale from the pixel size,
it adds the scale times the binning as a further reading, since programs differ in whether XPIXSZ
includes it. XISF files carry the same keywords as FITSKeyword elements; XISF properties are not
read (the reader does not keep them). Without a scale, scales from 0.3 to
30 arcsec/pixel are tried in steps of 1.4.

**Method.**
1. *Stars.* The 25 brightest image stars form the triangles; up to 600 verify and fit.
2. *Trial fields.* The first trial centre is the hint's. When it gives no match, centres follow on
   rings around the hint, 0.8 cone radii apart (and as far apart along a ring), so that every
   point within the search radius lies within about half a field of a trial centre; every scale
   is tried on a ring before the next ring. The catalogue is asked once per scale and ring, for the
   cone holding all trial fields so far; its magnitude limit gives each field about twice the 300
   reference stars where the sky is sparse, and is deepened when the field at the hint has too few.
   The catalogue positions are brought to the epoch of the observation (DATE-OBS or MJD-OBS) along
   their proper motions.
3. *Matching.* The catalogue stars of a field are projected onto the tangent plane at the trial
   centre. Triangles of the brightest stars of both lists are compared by the ratios of their
   sides, which a shift, a rotation, a scale and a mirror image leave unchanged; each pair of
   similar triangles votes for its three pairs of vertices, separately for the two orientations
   (E. J. Groth, "A pattern-matching algorithm for two-dimensional coordinate lists", AJ 91, 1244,
   1986; invariants and the exclusion of elongated triangles as in F. G. Valdes et al., "FOCAS
   automatic catalog matching algorithms", PASP 107, 1119, 1995). The pairs with the most votes
   propose similarities.
4. *Verification.* A similarity is accepted when it pairs clearly more stars than chance would:
   with E the expected number of chance pairs (catalogue stars in the image times image stars
   times the area of the match circle over the image's area), at least 2 + E + max(6 √E, 4) and
   at least 8 pairs. This is the idea of D. Lang et al., "Astrometry.net: blind astrometric
   calibration of arbitrary astronomical images", AJ 139, 1782 (2010), to accept a hypothesis
   only when chance cannot explain it, reduced to a count of pairs against a Poisson expectation.
5. *Fit.* The gnomonic projection with the reference pixel at the image's centre is fitted to the
   pairs by least squares, then the SIP polynomials of the order asked for (Shupe et al. 2005),
   pairing again and fitting until the pairs no longer change. Pairs beyond 3.5 robust standard
   deviations (from the median residual of a Rayleigh distribution) are left out. The inverse
   polynomials AP and BP are fitted on a grid. The final pairs must pass the test against chance
   again; a lower order is used when there are too few pairs for the terms.
6. *Last fit.* The few hundred brightest pairs leave the corners loose, so the accepted solution
   is fitted once more to every image star (up to the 20000 brightest round ones) and every
   catalogue star of the field that it brings together, in up to four rounds of pairing and
   fitting at five times the RMS (at least 2 pixels), stopping when the pairs no longer change.
   The catalogue's answer of the search is only as deep as the search needed, so the solver first
   asks for the field as deep as it has image stars: from the count of catalogue stars that the
   search's answer puts into the image, the counts of the whole sky by magnitude
   (`catalogue/sky_density.h`) give the magnitude down to which the field holds as many catalogue
   stars as there are image stars (G 20 at most, the solver's magnitude limit if one is given).
   That question goes to the stored sky tiles alone (`ConeQuery::stored_only`): the local
   catalogue and the cache answer as deep as all their tiles of the field go, and nothing is sent
   to the archive. The deeper answer is used when it goes deeper than the search's; otherwise the
   search's answer is. The last fit is taken when it holds more pairs than the search's fit, passes
   the test against chance among all stars at the radius of its last pairing, and keeps the scale
   in the range tried. A cancellation ends the solve during the last fit as during the search;
   when the time budget runs out there, the last fit stops before its next round, and the
   search's solution stands unless a finished round gave a fit to take.

   On synthetic fields with a distortion of order 3 or 4 and stars moved by 0.2 to 0.3 pixels at
   random, the last fit with the deeper stars paired 5 to 40 times as many stars as with the
   search's (2250 instead of 440 on a field of 1600 by 1200 pixels; 18000 instead of 2500, and
   17000 instead of 450 in a sparser sky, on fields of 6000 by 4000 pixels) and cut the largest
   error of the solution across the image, at the corners, to between a tenth and two thirds of
   that of the fit to the search's stars, mostly to a quarter or a third. Beyond 20000 image
   stars the corners gained little: the model
   rather than the number of pairs limits them, and a SIP order below the distortion's leaves
   errors of pixels however many stars there are. Weighting the pairs by the signal to noise of
   their image stars (the Cramér–Rao bound of a profile's position in white noise) did not
   improve the corners there: the rejection of pairs beyond 3.5 standard deviations already leaves
   out the few faint stars with poor positions, and the common scatter of all stars dominates.

The result does not depend on the number of threads: everything after the star detection runs in
a fixed order. `apply_plate_solution` writes the solution with `write_world_coordinates`,
replacing every world coordinate keyword there was.

**Results and failures.** A `PlateSolution` has the coordinates, the pairs with their residuals,
the RMS in pixels and arcseconds, the order fitted, scale, rotation, mirroring, centre, field
size, how far the hint was off and the epoch, and with `fit_stars` how deep the catalogue stars of
the last fit went, how deep the search's went, and the sky tiles they came from
(`plate_fit_source_text` puts that into words: "the local catalogue", "the cache and the Gaia
archive"). A failure has a status and a sentence: `no_hint`
(no centre), `too_few_stars` (fewer than 8), `no_catalogue` (the catalogue's own message, such as
online queries being off), `no_match` (naming the radius and the scales tried), `out_of_time`,
`cancelled`.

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
refused. Its solution is a gnomonic projection without distortion terms against a catalogue of its
own, so it is not written into the image: its centre and scale become the hint (5 % tolerance on
the scale) of an ordinary run with a search radius of 0, and the solution is the plate solver's
own, with every check above (the test against chance first of all). The modes: `off` (the
default of the engine), `when_needed` (no centre in the hint, or the search around it ended with
`no_match` or `no_catalogue`, for example outside the local catalogue's coverage). This is the
default of the program, the command line, Python, the MCP tool and the plate solve step of
preprocessing. In `always` mode it runs first. Without a position the hint is tried next.
With a scale in the hint, the blind solver considers fields from the field width
it gives divided by 1.5 to times 1.5 (with the binning's further readings). The time budget
covers the whole run: the blind solver gets what is left, at most `blind_deadline` (30 s), with a
minute more for its own start (mapping its index), and the field at its position what is left
after it. A run without a position from it says why (`blind_problem`, and in the message); one
whose position the catalogue does not confirm fails with `no_match`, naming the position.
`PlateSolveResult::blind` holds the position, `hint_offset` is NaN without a centre in the hint.
The tests (`tests/blind_solver_test.cpp`) use blind solvers of their own for the modes and the
fake tool playing Skyshot for its command line and its answers; no test runs Skyshot.

**Limits.** Fields from about 10 arcminutes to several degrees are covered by the tests; smaller
fields hold few catalogue stars at the depth the solver asks for, and much larger ones strain one
tangent plane with low-order distortion. Without a blind solver, the centre must be known within
the search radius; a whole-sky search of the solver's own is not offered. Distortion beyond SIP order 5, fewer than 8 stars, or a sky the
catalogue does not cover (no local tiles and no online queries) fail with a message. No real image
is part of the tests: they use synthetic fields (`tests/plate_test_support.*`) made from a synthetic
sky with a realistic density of stars by magnitude, with noise, hot pixels, gradients, missing and
extra stars, mirroring, poles, RA 0, distortion up to order 4 and proper motion.

**Program, command line, Python, MCP.** Process › Astrometry › Plate Solve opens a window in the
workspace with the hint (centre in sexagesimal form; pixel scale, or focal length and pixel size,
prefilled from the header or an earlier solution, with a line naming the keywords they came
from), search radius and order; Run solves on a thread of the pool with Cancel, using the
catalogue access of the program (which may ask before going online), and writes the solution as
one step of the history. The window reads the latest figures ten times a second and shows them
as a sentence that wraps rather than being cut, a bar (determinate for the sky tiles, the spectra
and the trial fields, moving only where nothing can be counted) and the time since Run; the
console gets one line per stage. Below the buttons the window keeps from the start a place as
tall as a solution's summary, which holds the progress while it runs and the result afterwards,
so that the buttons do not move; a longer text, such as a failure of several lines, is cut and
whole in its tooltip (`SteadyText`, see Process windows). The window's layout keeps it at
least as large as its contents need
(`QLayout::SetMinimumSize`), and the floating window that holds it follows
`size_hint_changed`, so that no row is squeezed. The image window's title
bar shows RA and Dec next to the pixel coordinates and a "plate solved" cell with the summary.
`starbench-cli solve`, `starbench.solve` and the MCP tool `plate_solve` do the same; the summary
of each says down to which G the catalogue stars of the last fit went and where they came from.
The window keeps its settings as a process icon, which solves an image it is applied to through
the window (Process icons of commands).

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

## See also
