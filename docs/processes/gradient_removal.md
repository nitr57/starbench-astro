<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Gradient Removal

This page holds text moved from the former documentation and is not rewritten yet.

`gradient_removal` · Menu: Background · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1245-1286 -->

Gradient Removal is one window with the choice Method at its top: Polynomial and Flexible
surface fit the background of the image alone, By reference compares the image with a reference
of the same sky (below). Result and Background keep their choice when the method changes; Reset
keeps the method; Keep as Icon keeps the process of the method, and its icon, a step of the
history and "Open with These Settings" open the window with that method. The command line,
Python and the MCP tools keep the two processes, `gradient_removal` and
`reference_gradient_removal`.

With Polynomial or Flexible surface, Background sampling controls what a selection means.
Automatic measures the whole image and applies the correction through the enabled selection.
Choose Inside the selection to mark clear sky, or Outside the selection to protect a nebula
or galaxy from the fit. Both choices require an enabled selection and correct the entire
layer. A pixel with at least half the selection weight counts as inside. At least half the
cell must be in the sampling area. The selection stays available after the step.

Switch on Sampling grid for a channel of the full preview. Green circles show sky cells,
red crosses automatic rejections (strongly reduced weights for Flexible surface), orange
dashes exclusions and grey cells too little data. With Edit cells, click or drag to exclude
cells in every channel. Start on a manually excluded cell to restore automatic sampling.
Clear exclusions leaves the selection alone. Settings keep the exclusions by relative
position. Check the median absolute residual in image units and the warnings about gaps
before applying. If a gradient remains, inspect the background model before trying a more
flexible fit. An adjustment layer can use manual exclusions with Automatic.

Gradient Removal can keep the background it fits, under Background in its window. "As a separate
image" corrects the image as always and opens the fitted background (what Result: Background model
gives) as a new unsaved image beside it. "As a layer that corrects" leaves the layer as it is and
lays a new layer named Background directly above it that holds the correction with the blend mode
Subtract, or Divide for the correction Divide, so that the image shows exactly the corrected
image; fade, mask or hide that layer to judge the correction. It is one step, which undo takes
back at once. This way is for judging and tuning: a process applied next acts on the active layer,
which still holds the uncorrected pixels, and a stretch of it no longer fits the layer made from
the linear data, so merge the layer down (Layer › Merge Down, Ctrl+E) before going on, which gives
exactly the corrected image. Divide is a blend mode of every layer: the composite below divided
by the layer.

Gradient Removal warns when its polynomial may hold light of an object, such as a nebula that
fills much of the frame: the darkest cells of its grid then lie well below the fitted surface.
The warning, below the line of the step in its window, gives how far they lie and how far the
surface spans, in noise widths, and what to try; a gradient that the degree cannot follow gives
the same sign, and Method: By reference is the way to tell the two apart. The image is corrected
all the same.

## Parameters

<!-- BEGIN GENERATED PARAMETERS gradient_removal -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Model | `model` | | one of `polynomial`, `flexible` | `polynomial` | | The kind of surface fitted to the background. Polynomial (the default) for simple gradients and for images filled with nebulae; Flexible surface for gradients that a polynomial cannot follow, such as a light dome to one side together with darker corners.<br>`polynomial` (Polynomial): A polynomial surface of the chosen Degree: stiff all over the image.<br>`flexible` (Flexible surface): A smooth surface that bends wherever the background does, as far as Stiffness allows, and passes under stars, galaxies and nebulae. |
| Background sampling | `sampling` | | one of `automatic`, `inside`, `outside` | `automatic` | | Automatic measures the whole image and applies the result through any enabled selection. Inside or Outside uses the selection only to measure the sky and corrects the whole image. At least half the pixels of a cell must belong to the sampling area. Automatic rejection remains active.<br>`automatic` (Automatic): Measure the whole image.<br>`inside` (Inside the selection): Select patches of clear sky to measure.<br>`outside` (Outside the selection): Select nebulae or galaxies to protect them from the fit. |
| Excluded sampling cells | `excluded_cells` | Fine tuning | text of at most 10016 bytes | empty | | Cells excluded on the sampling grid. Empty for none, otherwise columns x rows, a colon and one digit per cell in row order (1 excludes, 0 leaves automatic rejection in charge). Other grid sizes use relative positions.<br>Examples: `2x2:0100` |
| Degree | `degree` | | whole number from 1 to 6 | `2` | `model` is `polynomial` | How complex the removed gradient may be. 1 removes a plain slope from one side to the other; 2 (the default) also a gentle curve, such as light pollution near the horizon or a brighter middle; 3 to 4 more complex shapes. Higher degrees follow the background more closely, but can also eat into large faint nebulae. Only for the Polynomial model. |
| Stiffness | `stiffness` | | real number from 2 to 100 % | `20` % | `model` is `flexible` | How stiff the flexible surface is: the size, in per cent of the longer side of the image, of the smallest bumps and dips of the background that it follows (with half their height; larger ones closely). 20 % (the default) follows a light dome and the corners of vignetting. Raise it when nebulae lose their faint parts; lower it when a gradient is left. At 100 % it follows only shapes about as large as the image, such as vignetting. Only for the Flexible surface model. |
| Correction | `correction` | | one of `subtract`, `divide` | `subtract` | | Subtract for gradients that add light (light pollution, moonlight); Divide for gradients that dim the light (vignetting).<br>`subtract` (Subtract): Subtracts the fitted background: for light pollution, moonlight and sky glow.<br>`divide` (Divide): Divides by the fitted background: for vignetting and other dimming that the flat frames did not correct. |
| Result | `result` | | one of `corrected`, `background`, `correction` | `corrected` | | Corrected image (the default); the fitted background model itself, to see what is removed; or the correction layer, which the blend mode Subtract (or Divide) of a layer above the image turns into the correction.<br>`corrected` (Corrected image): The image with the background gradient removed.<br>`background` (Background model): The fitted background surface of every channel, in place of the image: what Subtract or Divide takes away.<br>`correction` (Correction layer): What is subtracted from the image (the background less the kept level) or what it is divided by (the background over the level), in place of the image. Laid above the image as a layer with the blend mode Subtract or Divide it gives the corrected image exactly. |
| Samples across | `samples_across` | Fine tuning | whole number from 4 to 100 | `24` | `model` is `polynomial` | Number of grid cells, each giving one background measurement, along the longer side of the image. More cells avoid objects better and follow the background more closely; fewer cells measure each point with less noise. Must be at least twice the degree plus 2. Only for the Polynomial model (the flexible surface always uses 64). |
| Tolerance | `tolerance` | Fine tuning | real number from 2 to 10 sigma | `2.5` sigma | | How far, in noise widths, a pixel may stand out from the sky in its cell, and a cell from the fitted surface, and still count as background. Smaller values leave out more stars, nebulae and galaxies; larger values keep more cells, which helps when the gradient is strong and the field is empty. |
| Keep background level | `keep_level` | Fine tuning | `true` or `false` | `true` | | On: the average background brightness is kept, only its unevenness goes. Off: the background ends up around 0 (only with Subtract; Divide always keeps the level). |

<!-- END GENERATED PARAMETERS gradient_removal -->

## Method

<!-- MOVED FROM docs/architecture.md 810-836 -->

  - `gradient_removal`: measures the background on a grid of cells (clipped medians, cells that
    are not sky rejected), fits a polynomial surface in a Legendre basis by Householder QR in
    double precision, and subtracts or divides it, keeping the background level. Its flexible
    surface (`processes/flexible_surface.{h,cpp}`) is a two-dimensional Whittaker smoother of
    the cell levels instead (thin-plate penalty in divided differences, band Cholesky), made
    asymmetric by reweighting against the neighbourhood of each cell and brought to the pixels
    by natural cubic splines; Result shows the fitted background instead of the correction, or the
    correction layer (the background less the kept level, or over it). The correction is rounded
    to a float sample and applied by the blend mode Subtract or Divide of `document/blending.h`,
    so that a layer holding it makes the composite equal to the corrected image bit for bit (see
    "The model fitted"). After a polynomial fit, for the corrected image or the correction layer,
    it checks whether the model holds light of an object (step 8 of its source): where the noise
    width is above 0, the model spans at least 3 noise widths and 10 times the measuring scatter
    of a cell level, and the darkest cells lie at least 0.4 noise widths and 5 measuring
    scatters below it, it reports a caution with the figures and what to try, and the figures as
    findings (`starbench/background_model_check.h`), which the window, the command line, `apply`
    in Python (as a UserWarning) and the MCP tool apply_process pass on; it changes no pixel.
    With `sampling=inside` or `outside`, `compute_step` passes the enabled selection and its
    inversion to the fit. A correction layer keeps them in its recomputation recipe and has no
    selection mask. A workflow uses the selection at the step on its target. At least half of
    each cell must be in the sampling area and half of those pixels must survive clipping.
    The optional `excluded_cells` map records columns, rows and row-major flags, sampled at
    relative cell centres on other grids. The exact preview supplies the grid edges and each
    channel's final decisions to `GradientGrid`. A missing quadrant or a square without
    full-weight cells at least three cells wide and a third of the shorter side triggers a
    coverage warning. A median absolute residual above four times the median measurement
    error and a float rounding floor triggers a fit warning. Both are advisory.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU gradient_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU gradient_removal -->

## From the command line and Python

## Sources

## See also
