<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Preview and histogram

This page holds text moved from the former documentation and is not rewritten yet.

## Preview

<!-- MOVED FROM README.md 342-368 segment 3 -->

Preview shows the result of a process without changing the
image, marked with a dashed border and the words "Preview: not applied". On a large image a
preview first follows a slider on a reduced copy of the whole image, layers and masks included,
at the preview resolution of View › Preview Resolution (Automatic, about as many pixels as the
view shows; 1/2, 1/4, 1/8; or Full); the title bar and the process window then say so ("preview
1/4 of 6000 × 4000"), and the full preview follows once the settings rest, or with Full Preview
where it would take long. Apply always computes the whole image.

<!-- MOVED FROM README.md 383-461 segment 2 -->

A
preview that cannot be computed says so in the image and in the process window, with the reason.
Ctrl+P (View › Preview On or Off) switches the Preview of the process window in front on and
off, to compare before and after from the keyboard; while an image window is in front, it
switches the Preview that is on, or that of the process window opened last.

## Histogram panel

<!-- MOVED FROM README.md 342-368 segment 7 -->

Below the history, the histogram panel (View › Histogram) always shows
the histogram of the active image as you see it, a preview
included, with a Log switch in its header, the share of clipped samples, each channel's median
and, under the pointer, the value and each channel's share there.

## Estimates and clipping warnings

<!-- MOVED FROM README.md 370-381 -->

During a quick preview, ≈ marks an estimate across the whole field. Pointwise processes use
up to 384 × 384 samples spread across the image, independent of zoom. Processes that scale
use their reduced whole image. The full preview replaces the estimate with exact counts.
In Curves the faint histogram shows the input to the selected curve and the brighter one
shows the preview in the same colour coordinate.

The triangles in Curves and the Histogram panel switch on the same warnings for an image.
Blue marks shadows at or below 0, red marks highlights at or above 1, and magenta marks both.
Choose RGB or a single channel for the percentages and the overlay. **New only** compares
each channel to the same pixel before the preview when their dimensions and channels match.
Reduced previews compare blocks, so a small bright star may only appear in the full preview.
Warnings use the values before display stretch and leave saved images unchanged.

## The graphical program

<!-- MOVED FROM docs/architecture.md 12633-12665 -->

- **Histogram panel** (`histogram_panel.{h,cpp}`). A panel at the right below the history (View ›
  Histogram; it folds with the column) shows the histogram of the active image as its view shows
  the document: the image of `ImageSession::shown()`, the render of its layers or, while a process
  window shows a preview, the preview's whole result. It counts the sample values from 0 to 1 of
  the whole image, before the display stretch and whatever is selected, with
  `fine_sample_histogram` in the bins of the process windows (`histogram_plot.h`), and draws them
  with the compact `HistogramPlot`, the three channels of a colour image in their colours and one
  curve for a grey image. During the quick pass of a pointwise preview, which covers only the
  pixels in view, `Shown::image` is the last whole result (or the render), and the panel shows
  that until the exact result is there. The counting runs on the global thread pool, one
  computation at a time: the changes that come while it runs (`shown_changed`,
  `quick_preview_changed`, a few milliseconds apart while a slider is dragged) are coalesced, and
  when it ends the state shown then is counted. A result is shown only for the image the panel
  follows and when it is newer than the one shown, so a result of another image or of a closed
  one never replaces what is shown; tests replace the computation
  (`HistogramPanel::set_computation`) to end computations in the order they choose. While the
  panel is hidden, folded or behind another panel's tab nothing is counted; shown again it counts
  the state of then. The compact plot draws each channel as an area at 22 % of its colour,
  composed with Screen in the dark theme and Multiply in the light one so that the areas add up
  where they overlap, under its outline in the channel's pattern, with a solid grid in the
  divider colour and the values of its edges and quarters below the area. One line below the
  plot gives the share of all samples at 0 or below and at 1 or above, from the histogram's
  counts beyond and at its ends; one more gives, for the column under the pointer, its value and
  each channel's share of its samples, from the counts, and otherwise each channel's median from
  the statistics the session keeps with what it shows, a colour image's channels after a short
  bar of their colour (drawn where the line fits, its plain text otherwise). Log is a switch in
  the panel's header (`PanelHeader::add_switch`), stored in the settings
  (`histogram_panel/logarithmic`). Without an image the panel says "No image" in the muted line
  of every empty panel (`empty_panel_line`). `histogram_panel_test.cpp` checks its place and
  View entry, following the active image, a step, undo, a preview and closing, colour and grey
  images and the lines, the stored Log switch in the header, the clipped share and the line of
  values, that nothing is counted while it is hidden or folded, an arrangement stored without
  the panel, and that late results never replace newer ones.

<!-- MOVED FROM docs/architecture.md 13387-13410 -->

- **Preview.** A process window with Preview on asks the session of its target for a preview. The
  preview is the document's render after applying the process, computed as the step computes it
  (`Document::apply`, then `Document::render`) on a copy of the document, so that a preview and the
  applied result are the same, also with layers above or below the target. A process with a fast
  variant is previewed with it (`ComputeDevices::preview`): on the chosen GPU device, or, while the
  CPU is chosen, on the discrete or integrated device of the automatic choice if the variant
  outweighs the copies; such a preview agrees with the step within the declared tolerance. If the
  variant fails with `GpuError`, or there is no such device (a build without Vulkan, macOS), the
  preview is computed exactly as the step. Apply can adopt a completed full reference preview
  together with its document copy, history step, statistics, findings and messages. This requires
  the same request, source layers, target, metadata, selection and project revision. A different
  device, a fast or reduced pass, a fallback, external inputs or additional outputs require a new
  computation. The normal step completion code records the change and reports it.
  An image has at most one preview; another window's
  preview replaces it. Undo and redo keep the preview and compute it again from the new state. The
  view marks a preview with a dashed border in the accent colour and the words "Preview: not
  applied", "not applied, computing" before its first result, or "(updating)" while a newer result
  is computed and the last one stays shown, so that a preview that changes the size does not show
  the full image in between. A preview that fails (the process refuses the image, a GPU device
  fails) or that the process window cannot ask for (the parameters do not fit the image) shows the
  image unchanged with the words "Preview failed: the image is shown unchanged" and the reason below
  them and in the tooltip (`ImageSession::Shown::preview_failed`); the process window says why in
  its message line, or, for parameters that do not fit, in its problem line. The state ends when the
  parameters change or the preview is switched off.
