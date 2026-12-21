<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# World coordinates

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

<!-- MOVED FROM docs/architecture.md 8181-8276 -->

`starbench/world_coordinates.h` (`engine/src/astrometry/`) holds an astrometric solution and the
reading and writing of its FITS keywords. The plate solver writes solutions; the colour
calibration and the command line read them. Everything there is a pure function.

**The model.** The gnomonic projection TAN of the FITS world coordinate system: Greisen &
Calabretta, "Representations of world coordinates in FITS", A&A 395, 1061 (2002, Paper I), and
Calabretta & Greisen, "Representations of celestial coordinates in FITS", A&A 395, 1077 (2002,
Paper II). A `WorldCoordinates` has the reference point on the sky (CRVAL, ICRS degrees), the
reference pixel (CRPIX), the matrix CD (degrees per pixel) and optionally SIP distortion
polynomials: Shupe et al., "The SIP Convention for Representing Distortion in FITS Image Headers",
ASP Conf. Ser. 347, 491 (2005). The forward polynomials A and B are exact; AP and BP, if a header
has them, only give the starting point of a Newton iteration on A and B, so that pixel to sky and
sky to pixel are inverses within rounding whatever AP and BP are. With LONPOLE 180, the only value
accepted, Paper II's rotation reduces to the familiar gnomonic formulas; the tests compare them
with the general route of Paper II (native spherical coordinates, then the rotation).

**Pixels.** The engine keeps rows from the top and puts the centre of the top-left pixel at
(0.5, 0.5); FITS counts the first pixel's centre as 1, so CRPIX = x + 0.5, with the second axis
counted from the top as Starbench stores images (crop moves CRPIX that way already). The matrix
maps pixel offsets to the tangent-plane coordinates (east, north) in that frame. *Mirrored* means
det CD < 0 as the image is displayed; the *rotation* is the position angle of the image's up
direction, east of north, from 0 to 360. `pixel_scale` is the square root of |det CD| in
arcseconds, `field_centre` the sky position of the image's centre and `field_radius` the largest
distance from there to a corner.

**Keywords.** `read_world_coordinates` takes CTYPE `RA---TAN`/`DEC--TAN` (with `-SIP`), CRVAL,
CRPIX, then CD, else PC with CDELT (defaults per Paper I), else CDELT with CROTA2 (Paper I §6.1),
RADESYS ICRS (or FK5 with EQUINOX 2000, which is ICRS within the precision of a plate solution),
CUNIT deg and LONPOLE 180. Anything else (another projection, TPV, a reference system that is not
ICRS, a degenerate matrix, SIP without A_ORDER) gives no solution and a sentence that says why.
`write_world_coordinates` first removes every world coordinate keyword
(`is_world_coordinate_keyword`), then writes WCSAXES, CTYPE, CUNIT, CRVAL, CRPIX, CD, RADESYS
'ICRS', LONPOLE and the SIP terms that are not 0. Numbers are written in their shortest form that
reads back exactly, so a solution survives saving as FITS and as XISF (FITSKeyword elements) bit
for bit; the tests save and load both.

**Approximate pointing.** `approximate_pointing` reads what acquisition programs write: RA and DEC
(degrees as numbers; text in sexagesimal form is hours and degrees), else OBJCTRA and OBJCTDEC
(sexagesimal, hours and degrees); FOCALLEN (mm), XPIXSZ or PIXSIZE1 (micrometres; per SBFITSEXT
1.0 XPIXSZ already includes binning, so binning is reported but not applied again), XBINNING; the
pixel scale is 206.264806 x pixel size / focal length. `observation_epoch` is the Julian year of
DATE-OBS (Julian day after Fliegel & Van Flandern, CACM 11, 657, 1968), else of MJD-OBS.

**What moves the pixels.** A solution belongs to the pixels as they are. Loading a FITS file whose
rows are stored bottom-up (ROWORDER, or the load option) reverses its rows and with them the
solution (`reverse_world_coordinate_rows`: CRPIX2 counted from the other edge, the second column
of CD negated, the SIP polynomials taken at -v, B and BP also negated), so that it is right for
the image as Starbench holds it; world coordinates that cannot be read are removed rather than left
wrong. Files are written top-down, so a solution is written as it is.

**Transforms that keep a solution exactly.** Crop moves CRPIX by the columns and rows cut away
(pixel coordinates count from the first pixel, Paper I), at the keyword level, so any projection
keeps working. More generally, `with_pixels_moved` gives the solution for content
moved by an invertible affine map p' = L p + o: the reference pixel goes to L r + o, CD becomes
CD L^-1, and because SIP measures its offsets u from the reference pixel (Shupe et al.),
u = L^-1 u' and the pair (A, B) becomes L (A, B)(L^-1 u'), which a linear substitution makes
again a pair of polynomials of the same order (each term expands by the binomial theorem); AP and
BP turn alike. It is exact within rounding for every L, and exact to the bit for flips and quarter
turns, whose L has entries 0 and ±1. `with_rows_reversed` is the case L = diag(1, -1). A transform
of the document's only pixel layer (move, flip, rotation, scale) moves the whole image and its
solution with it, in the same step of the history. Transforming one of several pixel layers
removes the solution, since that layer's pixels no longer lie where it says while the others' do,
and a wrong solution is worse than none; the program says so in the console, and undo brings it
back with the pixels. World coordinate keywords that cannot be read are removed with any transform
of a pixel layer. The tests check each kind by mapping known sky positions through the solution
before and after: the pixels agree with the map within 1e-6 pixel. XISF properties are not
touched: only the FITS keywords carry a solution.

**Images made from images.** `starbench/result_metadata.h` gives the header of an image made from
others, one rule for every producer: combining channels and replacing the lightness, splitting
channels and extracting the luminance, the part a star removal takes out as an image of its own, a
stack of frames, and in the program the same commands on open images (whose composite has no
header, so the document's is given), Duplicate (a copy of the document, header and all) and the
results of the command line and Python. The solution of the sources is carried over when every
source that has one has the result's size (and every source has it, when only some have a
solution: registered channels of which some were solved) and the solutions show the same field: over
the corners and the centre of the result, where one solution puts the sky of a pixel of the other
lies within `same_field_share` of the diagonal (0.2 %, at least `least_same_field_pixels`, 5 pixels)
of it. Solutions of registered images found one by one differ by less, most at the corners; images
that were not registered differ by their dithering. The result then gets the first solution in the
order of the sources (luminance, red, green, blue), its keywords as that source writes them, with a
note when the solutions differ by more than `solution_agreement_pixels`, half a pixel. Otherwise it
gets none, and the notes name the sources that differ, by how many pixels and arcseconds, or the
source of another size; the
program writes them into the console as a warning, the command line to standard error, a stack
into its report. The other keywords come in the first source's order: a keyword is kept when every
source has it with the same value (numbers as numbers, texts without trailing blanks), so OBJECT,
TELESCOP, FOCALLEN, XPIXSZ stay and DATE-OBS of different nights or EXPTIME of stacks of different
exposures go, rather than one source's value being passed off as the result's; the approximate
pointing (RA, DEC, OBJCTRA, OBJCTDEC) is kept from the first source when every source has it, since
it only starts a plate solver; COMMENT and HISTORY entries are kept when every source has the same
entry; a colour image made from one-channel images gets neither FILTER nor NCOMBINE. A single source
of the result's size gives every keyword as it is, world coordinates that cannot be read too. A
stack keeps the first frame's other keywords (they describe a frame of the series) and takes only
the solution from this rule. Anything that makes an image from a document passes the document's
header, since a render or a layer has none.

## Symbols

## Edge cases

## Accuracy

## Sources
