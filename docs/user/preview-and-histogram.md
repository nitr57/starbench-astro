<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Preview and histogram

A preview shows what a process would do without changing the image. The Preview switch is in the
process window. The histogram panel (View › Histogram) shows the values of the active image.

## Preview a process

1. Open the process window. Preview is on from the start.
2. Change the settings. The view follows.
3. Press Apply. Apply always computes the whole image. Preview is off afterwards.

The view shows the image as it is until there is something to preview:

- While a setting is missing, such as the star in Halo Removal, until you have set it.
- In Histogram Stretch and Generalised Hyperbolic Stretch, whose first settings change nothing,
  until you change one.
- While a step runs on the image, until it has ended.

Preview is off at first where you switch it on yourself:

- in Crop, whose frame you drag on the image while Preview is off,
- in the window of one of your scripts,
- in a window opened from a step of the history, whose effect the image shows already,
- in a window opened with Help or with a workspace, or without an image.

To open every window with Preview off, clear **Switch on Preview when a process window opens** in
Edit › Settings, tab Workspace.

The view has a dashed border and says "Preview: not applied". While a newer result is computed it
says "(updating)". If a preview cannot be computed, the view shows the image unchanged with
"Preview failed", the reason, and the process window says why.

Ctrl+P (View › Preview On or Off) compares before and after. It switches the preview of the
process window in front. While an image window is in front, it switches the preview that is on,
or that of the process window opened last.

An image has one preview at a time. A preview from another window replaces it. Undo and redo
keep it and compute it again.

## Preview large images

On a large image, many processes first follow a slider on a reduced copy of the whole image,
layers and masks included. The title bar
("preview 1/4 of 6000 × 4000"), the mark in the view and the process window ("Preview: reduced
to 1/4") say so. The full preview follows when the settings rest. If it would take long, the
window shows a Full Preview button; press it.

Choose how fine the quick pass is in View › Preview Resolution. The setting is kept and applies to
all images.

| Choice | What you get |
|---|---|
| Automatic | About as many pixels as the view shows (default). |
| 1/2, 1/4, 1/8 | Blocks of 2, 4 or 8 pixels a side; coarser where the view shows fewer pixels, finer where a fine setting would show too little. |
| Full | No quick pass. |

Some processes work only on the full image, so they show no quick pass. A fine effect may look
weaker in a reduced preview. The full preview can differ from the result of Apply by the small
amounts described in [GPU results](../methods/gpu-exactness.md).

<a id="histogram-panel"></a>

## Read the histogram

The histogram panel shows the image as its view shows it, with all layers and a preview. It counts
the values from 0 to 1 of the whole image, before the display stretch and whatever is selected.
During a quick preview it shows an estimate across the whole image, marked ≈, until the full
preview replaces it with exact counts.

- The Log switch in the header draws it on a logarithmic scale.
- The first line gives the share of samples clipped at 0 and at 1.
- The second gives the median of each channel, or under the pointer the value and each
  channel's share there. If most samples lie above 1, as data numbers do, it says that the image
  is not scaled to 0 to 1.
- Nothing is counted while the panel is hidden, folded or behind a tab.

## Warn about clipping

The triangles in the Histogram panel and in [Curves](../processes/curves.md) switch warnings on
for an image. Blue marks shadows at or below 0, red highlights at or above 1, magenta both.
Choose RGB or one channel for the percentages and the overlay (colour images only).

Both places show the same switches. A warning lasts as long as the place where you switched it on
shows this image: closing or hiding Curves clears the warnings switched on there and keeps those of
the Histogram panel. The panel's own go when you fold or hide it, put it behind a tab or change to
another image.

New only counts just what the preview adds: each channel is compared with the same pixel before
the preview. It is available while a preview of the same size and channels is shown. A reduced
preview compares blocks, so a small bright star may appear only in the full preview. The
warnings use the values before the display stretch and do not change saved images.

In Curves the faint histogram shows the input of the selected curve and the brighter one the
preview. Switch on Preview for live counts.

## Limits

- There is no Preview switch in the window of an adjustment layer or of
  [Image Header](../processes/image_header.md), [Linear Fit](../processes/linear_fit.md),
  [Continuum Subtraction](../processes/continuum_subtraction.md),
  [Gradient Removal](../processes/reference_gradient_removal.md) with the method By reference,
  [Match Fields](../processes/field_match.md),
  [Reproject to Sky Grid](../processes/sky_grid_reprojection.md),
  [Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md),
  [Broadband Star Colour](../processes/broadband_star_colour.md) and
  [Flux Calibration](../processes/flux_calibration.md). Apply, and undo if the result does not
  suit.
- Preview is greyed out for processes that run an outside program, for a script until you allow
  it to run, while the result is a new image (except a mask image) and with no image open.

## See also

- [Process windows](process-windows.md)
- [Image windows](image-windows.md)
- [Selections and tools](selections-and-tools.md)
