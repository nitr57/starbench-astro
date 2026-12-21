<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Astronomy tools

This page holds text moved from the former documentation and is not rewritten yet.

## When to use it

## In the program

<!-- MOVED FROM README.md 1370-1430 -->

### Astronomy tools and image comparison

The **Astronomy** menu brings together tools that inspect images or open results in new
windows. They leave the source pixels alone.

- **Live Comparison** is also in View. Choose two images with matching pixel dimensions.
  To compare against a snapshot, open it as an image first. Move the divider by dragging or
  with the arrow keys. Both sides follow the same pan and zoom. Display Difference compares the
  displayed colours after each window's stretch, without overlays. Black means they look the
  same. For a numerical difference of samples use Pixel Math.
- **Image Quality Monitor** compares noise, median stellar FWHM and clipping against the
  first measurement of the active document. The two columns start out equal. Edit the image
  or run a full preview to see the current values change. Use the button below the figures
  to make the current measurements the reference.
  To compare different images, tick **Lock reference when switching images** and activate
  another image. The reference values remain even if you close the source image. Untick the
  box to resume comparisons within the active image.
  **Difference** shows the current value minus the reference. Lower values appear in green,
  higher ones in red. Compare images at the same pixel scale and stretch when judging noise
  and star width. Clipping differences use percentage points so that images of different
  sizes are comparable. A pixel reaching either limit in several channels counts once at
  that limit.
- **Exposure Analysis** reads the total from TEXPTIME or the exposure of a single frame.
  Enter the total yourself if the header is ambiguous. With independent, equally weighted
  exposures under the same conditions, four times the total time doubles the signal-to-noise
  ratio. The two calculations show the gain for a proposed extra time and the extra time
  needed for a chosen factor. Systematic errors and changes in sky brightness are outside
  this estimate.
- **Light Pollution Simulator** takes a reduced view of the active image and fits a quadratic
  background per channel. Change the horizontal and vertical slopes, curvature and mean sky
  independently. At 100 % the component is unchanged, at 0 % it is removed. Show the model
  alone to check where a nebula or vignetting might have influenced the fit. This is a
  brightness simulation. It cannot identify the cause of the background or predict its noise.
  Measure again to pick up edits or a change of display stretch.
- **Narrowband Studio**, also in File › Channels, compares four preset palettes with a custom
  mix of registered H-alpha, O III and S II images. Click a preset to start from it. Adjust
  hue, saturation and contribution per line. Optional normalisation scales the lines to
  the faintest contributing line's sampled 99th percentile. A separate RGB stars image
  becomes an editable layer. Save and load the mix as a `.sbpalette` file without image paths.
- **HDR Composition** takes registered linear long and short exposures of the same dimensions.
  It fits the long exposure to the short one in each channel using unsaturated levels. Between
  the two thresholds, the brightest channel of the long exposure controls a smooth transition
  to the short exposure for the entire pixel. Check that the short exposure still holds detail
  in the brightest cores.
- **PSF Matching** measures the stars in each plane of an RGB image. It needs at least three
  usable stars per channel. A Gaussian blur broadens the narrower planes towards the widest
  median FWHM. This trades resolution for more consistent star sizes across colours.
- **Split Stack** takes registered lights on the same brightness scale. It averages odd and
  even entries separately and opens both means and their signed difference (odd minus even).
  Check faint detail in both means with Live Comparison. A feature seen in both can still be
  a shared calibration artefact. The RMS difference includes all overlapping finite samples.
- **Comet Stacking** needs at least three lights registered on the stars, in time order at
  equal intervals and on a common brightness scale. Enter the first and last positions of the
  nucleus, counting the top left pixel as (0, 0). The tool subtracts the stationary median,
  aligns the residuals along the linear track and adds their median back at mid-track. It
  opens the stars, comet and combined image. A slow comet can leave signal in the star median.
- **Astro Detective** compares two linear images of one field. It aligns the stars, matches
  brightness and star widths, then searches the signed luminance difference for candidates
  that brightened or faded. Inspect the marked positions and the two inputs. The score ranks
  residuals against estimated scatter. It is not a detection probability. Changes in seeing,
  alignment errors and artefacts can all produce candidates.

## Method

## Mathematics

## Edge cases, NaN and colour

## From the command line and Python

## Sources

## See also
