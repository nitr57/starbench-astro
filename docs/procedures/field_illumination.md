<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Field Illumination

This page holds text moved from the former documentation and is not rewritten yet.

## When to use it

## In the program

<!-- MOVED FROM README.md 1473-1500 -->

Process › Information › Field Illumination measures how evenly the active image (or one pinned) is
illuminated, from the median background of cells of the image as Gradient Removal measures them:
how much darker the corners are than the centre (the falloff, in per cent and magnitudes, called
even below 2 %, slight up to 10 %, marked up to 25 %, strong above), where the falloff is centred
with its uncertainty, a slope across the image, each colour of a raw colour frame or each channel,
3 × 3 tiles, profiles along the radius and the diagonals, and dust shadows. Situation tells what
the image is: a light frame, a flat, a flat-corrected image or a stack, read from the header
(IMAGETYP, the calibration HISTORY, and for a stack NCOMBINE, STACKCNT, NSTACK, SNAPSHOT,
STACKED or the HISTORY of Integration, Drizzle Integration and Join Fields) unless chosen. A
light needs its master bias or dark (Bias or dark), or a header that says one was subtracted, or
the falloff is a lower bound. A stack is measured as it is: its header rarely says whether its
frames were divided by a flat, and the verdict says what it can and cannot tell (rejection and
normalisation change what the noise-based errors mean, dithering and turning blur dust shadows;
a mosaic has no single falloff and is not judged). For a flat-corrected image, or a stack whose
frames were divided by a flat, with its master flat, the window tests whether the flat corrected
too much or too little, and gives the offset that would explain it; this needs the image in the
flat's pixel grid, so test one calibrated frame rather than a cropped or registered stack where
you can. Flat (Look for it) looks for the master flat in the image's folder, the folder above,
and in both their subfolders named masters, master, master_calibration_files, calibration,
calib, flats, flat or process (in any case; nothing deeper, no links, no folder of more than
1000 entries, at most 32 headers): first the file the HISTORY names, else master flats with
"flat" in their names; a candidate must have the image's size and, where both headers say,
binning, camera and filter, and be a flat. A single fit is taken; of several none is, and each
is offered in Flat to choose from. The status line says where the flat came from: named by the
HISTORY, found beside the image or above it, or chosen. When an object covers the centre, or
the flat's shape cannot be told from a slope of the sky, the window says that it cannot judge,
and why. New Background and New Flattened open the smooth background and the image divided by it
as new images. The window changes nothing in the image.

<!-- MOVED FROM docs/architecture.md 14842-14858 -->

Process › Information › Field Illumination (`field_illumination_window.{h,cpp}`) shows
`inspect_illumination` ("Field Illumination" above) for the active image or one pinned, computed
on the pool and cancelled when a newer request replaces it. Situation is From the header, Light
frame, Flat or Flat-corrected image; Bias or dark and Flat choose among the open images, and the
flat of a corrected image is otherwise the one its HISTORY names, opened from the image's folder
(`illumination_flat_next_to`). The Map page shows the smooth background as per cent of the centre
in bands between contour lines (`field_contours`), labelled, with the centre of the falloff and an
ellipse of two standard errors when it is known, and the dust shadows as rings; Profiles shows the
radial profile to both sides and both diagonals. Beside them: the figures in monospace (falloff,
corners, centre, slope, colours, dust, correction), the 3 × 3 tiles, and the verdict in
translated sentences built from the findings. New Background and New Flattened open
`illumination_background` and `illumination_flattened` as new images.

`field_illumination_window_test.cpp` checks the engine's figures of a flat, the situation chosen,
the flat named by the HISTORY and the correction test it allows, the verdict without a flat, the
new images with the image unchanged, and with a computation the test ends: a late result of an
older request never shown.

## Method

<!-- MOVED FROM docs/architecture.md 5605-5706 -->

`inspect_illumination` (`starbench/illumination.h`, `engine/src/illumination/`) measures how evenly
an image is illuminated: a light frame, a flat, a flat-corrected image or a stack, read from the
header by `read_illumination_header` (IMAGETYP naming a flat; a stack's keyword or HISTORY, below;
the calibration HISTORY saying the frame was divided by a master flat, Starbench's, which names
the file, or that of Siril or Seti Astro Suite Pro or CALSTAT holding F, which name none; else a
light) unless the options name the situation. An offset is known to be removed when the HISTORY
says a master bias or dark was subtracted, or when the options give one; it is never guessed from
a pedestal keyword. Nothing here changes the image. The command line has it as `illumination`,
Python as `inspect_illumination`, the MCP server as `inspect_illumination`, and the program as
Field Illumination (Process › Information).

**Cells.** The clipped-median cells of Gradient Removal, shared through
`processes/background_cells.h` so that both measure alike (Gradient Removal's results are
unchanged), at least 8 pixels wide, each channel and each place of a colour filter array apart.

**Falloff model.** M(u, v) = s (1 + g_x u + g_y v)(1 + a_2 r^2 + a_4 r^4), with u, v and r in
half diagonals and r measured from a free centre (p, q): an even polynomial in r, as Goldman and
Chen fit the falloff of a lens to a uniformly lit card (with the centre fixed to the image centre
there), times a plane for an uneven light source or the sky's gradient. It is fitted by damped
Gauss-Newton steps (Levenberg-Marquardt, the damping scaled by the diagonal of J^T J and changed by
factors of 10), 3-sigma rejection of cells for up to 10 rounds, with a Gaussian prior on the centre
of one half diagonal (0.01 when the centre is held); the standard errors follow from the
covariance of the fit and the scatter of the cells, through the derivatives of each figure. The
falloff is the mean of the four corners against the centre of the image. The centre is named only
where the falloff is at least 3 % and its error at most 0.1 half diagonals. In a light or a
corrected image, where a slope of at least 1 %, 3 standard errors and half the falloff is found
with a free centre, a shifted centre and a slope cannot be told apart: the centre is not named and
the slope comes from a fit with the centre held at the image centre. A tile whose cells stand more
than 1 % and 4 standard errors above the model, or whose cells the fit left out as too bright for
15 % or more of them, is named as a local excess (amplifier glow, a leak, light past the optics),
and the fit is repeated without it.

**Words.** Even below 2 %, slight up to 10 %, marked up to 25 %, strong above, the limits of what
a falloff calls for: below 2 % it hides in the sky's own gradients, above 25 % the corners lose more
than a quarter of their signal. A light frame without a known offset gives a lower bound, and the
report says so. When a quarter of the cells within a third of the half diagonal of the centre have
no level, or the cells there stand above what the outer cells predict, an object covers the centre
and the falloff is not judged.

**Dust shadows** (step 5 of `illumination.cpp`): a fine grid of 128 cells against the smooth
background and its neighbourhood; a group of cells below 2.5 times the robust scatter (at least
0.15 %), 3 cells or more, compact, away from the edges and at most a fifth of the longer side
across. On synthetic flats with rings of 0.8 to 3 % depth all were found with their depths within
0.1 %; in real master flats of one camera taken through several filters, shadows of 0.6 to 0.9 %
appeared at the same places from filter to filter, as dust on the sensor's window does, which is
why the verdict names them.

**Correction test.** With the master flat F of a corrected image C, the cells are fitted as
C = A + B (1/F - 1) + A (g_x u + g_y v): what follows the shape of 1/F is an error of the
correction, which scales with the sky; a slope is the sky's. B/A at the flat's dimmest part is the
error (positive: over-corrected, too bright where the flat is dim), named when at least 0.5 % and
3 standard errors; it also gives the offset that would explain it (an offset left in the lights,
or in the flat). The test is refused, with the reason, when the flat and the image differ in
size, when the flat falls off by less than 1 %, or when 1/F - 1 correlates with the plane by more
than 0.95 across the cells. The flat's dust shadows are looked for in the image: those still dark
mean the dust moved, those brighter mean over-correction there. A stack's dust shadows are not
compared with its flat, since the dithering smears them.

**Stacks.** A stack is recognised only from what says so, each keyword with where it comes from:
NCOMBINE above 1 (IRAF imcombine; Starbench's Integration and Drizzle Integration; Siril as an
alias; Seti Astro Suite Pro), STACKCNT above 1 (Siril), NSTACK above 1 and STACKED = T (Seti
Astro Suite Pro), SNAPSHOT above 1 (the published FITS keyword list of another implementation),
IMAGETYP naming a stack or a master light (Seti Astro Suite Pro writes 'MASTER STACK'), and the
HISTORY entries Starbench itself writes ("Starbench integrate_frames:", "Starbench
drizzle_frames:", "Join Fields:", the last a mosaic). A master flat, dark or bias counts its
frames too and is never taken for a stack of lights. Whether the frames were divided by a flat
is read from Starbench's calibration HISTORY, Siril's ("Calibrated with a master flat"), Seti
Astro Suite Pro's ("Calibrated: ... flat division") or a CALSTAT containing F; most stacks say
nothing, and the verdict says that it cannot be known (the stack is measured as it is, which is
what its flat left, or the whole falloff if there was none). A stack's zero point is not known
(a bias is refused: it belongs to the frames); samples of exactly 0, edges no frame covered, are
left out of the cells like missing ones. Rejection and normalisation make the noise-based errors
lower limits; local normalisation, which Starbench's HISTORY records, takes a falloff the frames
did not share; dithering and turning blur dust shadows and soften the falloff's centre, which is
not named as turned against the frames. A mosaic (Join Fields) has a falloff about each field's
centre: no falloff, centre, local excess, dust or correction test is made for it, only the map
and the tiles, and the verdict says why. The correction test of a stack holds only for frames not
turned against each other, and the flat's dust is not compared. Measured as a flat-corrected
image instead, a stack without zeros gives the same background figures bit for bit; only the
words differ.

**The master flat looked for** (`find_illumination_flat`, `illumination_files.cpp`): for a
flat-corrected image, and for a stack whose header names its flat or says one was used. The
folders are, in this order, the image's folder, its subfolders named in
`illumination_flat_folders` (masters, master, master_calibration_files, calibration, calib,
flats, flat, process; in any case), the folder above and its subfolders of those names (never the
image's own folder twice). One level only, no symbolic link followed, nothing else read. A
folder of more than `illumination_flat_most_entries` (1000) entries is passed over whole and
reported, so that what is found never depends on the order a file system lists entries in; at
most `illumination_flat_most_headers` (32) headers are read, and when that bound is reached
nothing is taken. The file the HISTORY names (its file name only: a path written on another
machine is not followed) is looked for in every folder, its case ignored; when no file so named
fits, image files with "flat" in their names that are masters (IMAGETYP saying master, a stack's
keyword, or "master" or "stacked" in the name) are looked at. A candidate fits when its width,
height and channels are the image's and, where both headers say, XBINNING/YBINNING, INSTRUME and
FILTER agree, and its IMAGETYP, where it has one, names a flat (not a dark flat). Exactly one
that fits is taken, and only if it is the named one or none is named; of several, none: they are
listed, each with its place, and the user chooses (Flat in the window, `--flat` on the command
line, `flat` in Python, `flat_file` in MCP). Every refusal carries its reason. The report keeps
the search and the flat's origin (chosen, named by the HISTORY, found) and place (beside the
image, a subfolder beside it, the folder above, a subfolder of that); the window's status line,
the command line and the result dictionaries say them in words.

<!-- MOVED FROM docs/architecture.md 5717-5729 -->

**Sources.** D. B. Goldman and J.-H. Chen, "Vignette and exposure calibration and compensation",
ICCV 2005, 899-906, section 3 (the even polynomial of the falloff, corners at r = 1);
K. Madsen, H. B. Nielsen and O. Tingleff, "Methods for non-linear least squares problems", 2nd
ed., IMM, Technical University of Denmark, 2004, section 3.2 (the damped Gauss-Newton step).
For stacks and the search (no code taken): IRAF, imcombine (iraf.readthedocs.io; NCOMBINE);
Siril (the Free-Astro team, GPL-3.0-or-later, https://gitlab.com/free-astro/siril),
`src/io/fits_keywords.c` (STACKCNT), `src/stacking/stacking.c` (the HISTORY of a stack),
`src/core/preprocess.c` (the HISTORY of calibration), and its documentation, "Path parsing"
(siril.readthedocs.io); Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
https://github.com/setiastro/setiastrosuitepro), `stacking_suite.py` (IMAGETYP, STACKED, NSTACK,
the choice of a master flat, the folder Master_Calibration_Files) and `stacking_intake.py`
(recognising masters) and the published FITS keyword list of another implementation
(SNAPSHOT, CALSTAT).

## Finding the flat

<!-- MOVED AND REWORDED FROM docs/architecture.md 5708-5715 segments 2 reworded, 3 reworded -->

Starbench never picks by date or name among several flats that fit, and says where its flat came
from.
Starbench's Join Fields HISTORY marks a mosaic.

## Mathematics

## Edge cases, NaN and colour

## From the command line and Python

## Sources

## See also
