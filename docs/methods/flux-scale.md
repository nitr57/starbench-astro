<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Flux scale

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Flux calibration

<!-- MOVED FROM docs/architecture.md 6541-6565; 6566-6567 segments 1, 3; 6568-6573 -->

**After the calibration.** The keywords hold only while one unit of the samples stands for the same
light. A process says so with `ProcessDeclaration::keeps_flux_scale`: true for those that move, crop
or resample the image (Crop, Rotate, Resample, Reproject to Sky Grid), blur, sharpen or denoise it,
take out stars or remove a gradient, the bridges to other programs for these tasks included, and for
Flux Calibration, which writes them; false for everything that scales or maps the samples (Colour
Balance, SPCC, Linear Fit, stretches, Curves, combinations of images) and for a process that does
not say, a script among them. `Process::apply` removes the keywords from the result of a process
that does not keep the scale (`remove_stale_flux_scale`), silently, since it also runs for previews,
layer renders and the history's recomputation. Whoever runs the step for a user says it once
(`report_flux_scale_removed`, a caution): a document's step, which the app's console shows as a
warning, and `starbench-cli apply` on the error stream; Python removes without a message, and
`read_flux_scale` then gives None. A document also removes them when an adjustment layer of such a
process is added or its settings change, since what the document shows then runs through the
process. The removal is part of the step: undo brings the keywords back. Layer properties that
change how layers mix (opacity, blend mode, further pixel layers) are not followed. Tests: every
registered process against its declaration with the list of those that keep the scale, the
document's steps with undo and redo, the console's warning.

**The header.** `write_flux_scale` writes, for a mono image PHOTZP, PHOTZPER (its error, mag),
PHOTPLAM (the pivot wavelength in angstroms, the HST keyword's unit) and PHOTMODE (the
passband: the curves' identifiers joined by " + "), for a colour image PHOTZP_R, PHOTZP_G,
PHOTZP_B, PHZPER_R/G/B, PHPLAM_R/G/B and PHMODE_R/G/B; then PHOTSYS = 'AB', FLUXCAL = 'ABSOLUTE'
(both of the ESO standard), FLUXCAT (the catalogue) and FLUXPSCL (the pixel scale in arcseconds
at which the zero points hold). PHOTZP, PHOTZPER, PHOTSYS, FLUXCAL and BUNIT are the ESO
standard's; PHOTPLAM and PHOTMODE the Hubble Space Telescope's; the per-channel names and
FLUXCAT and FLUXPSCL are Starbench's own (eight characters). `read_flux_scale` reads them back; where the image has a solution whose
pixel scale differs from FLUXPSCL (a resample since: interpolation keeps the samples' surface
brightness, so a star's summed samples grow with the number of its pixels), it moves the zero
points by 5 log10(FLUXPSCL / s) and gives the solution's scale. The "Keyword uses" table lists
them all. A FITS file of 16-bit integers stores the samples times 65535 (BZERO and BSCALE 1), so
a program reading such a file sees data units 65535 times larger; its PHOTZP would need 12.04
mag more, which Starbench does not write (it reads its own files back as they were).

## Edge cases

## Accuracy

## Sources
