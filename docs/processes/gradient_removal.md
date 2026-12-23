<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Gradient Removal

`gradient_removal` · Menu: Background · Linear data: yes · GPU: CPU only

Gradient Removal makes an uneven sky even. It measures the brightness of the sky in many small
cells, lays a smooth surface through them that passes under stars, galaxies and nebulae, and
subtracts that surface from the image or divides the image by it.

## When to use it

- Light pollution or moonlight makes one side of the image brighter than the other: **Subtract**.
- The corners are darker because the flat frames did not take out the vignetting: **Divide**.
- The background has to be even before you stretch the image or make the sky grey with
  [Neutral Background](neutral_background.md).
- Apply it to the linear image, before stretching, and crop borders without data first.
- If a nebula fills most of the frame, the image alone does not show what is nebula and what is
  gradient. Use [Gradient Removal by Reference](reference_gradient_removal.md) there.

### Which method when

| Method in the window | Take it for |
|---|---|
| **Polynomial** | simple gradients, and images full of nebulae with sky left between them |
| **Flexible surface** | a gradient that a polynomial cannot follow, such as a light dome on one side together with dark corners |
| **By reference** | large faint nebulae, if you have a plate-solved image of the same sky, or an H-alpha image of a wide field |

Start with the polynomial of degree 2. If a gradient is left, look at **Result: Background model**
first: a surface that shows the shape of a nebula is too flexible already, and a higher degree or a
lower stiffness would take more of the nebula away.

## In the program

The window has the choice **Method** at its top. **Polynomial** and **Flexible surface** are the two
options of the parameter `model`, whose own row is not shown. **By reference** opens the settings of
[Gradient Removal by Reference](reference_gradient_removal.md) in the same window. **Result**,
**Background** and the pin stay as they are when the method changes, and **Reset** keeps the method.
While a step runs, and in the window of an adjustment layer, you cannot change to a method of the
other process. An icon or a step of the history opens the window with its method.

The preview always computes the whole image at full size.

### Choosing the sky yourself

**Background sampling** says what a selection means:

- **Automatic** measures the whole image. The selection limits where the result is applied, as in
  other processes.
- **Inside the selection** measures only the sky you selected.
- **Outside the selection** leaves the selected nebula or galaxy out of the measurement.

With the last two, the whole layer is corrected, and the selection is still there after the step.
They need a selection that is switched on. An adjustment layer takes **Automatic** only.

**Sampling grid** below the settings draws the cells on the image. It switches the preview on and waits
for the full preview. In the window of an adjustment layer it needs no preview: it shows what the layer
finds in the image below it, and is computed again after each change of the settings or of what lies
below. While another window shows its preview on the image, that grid is hidden.

| Mark | Meaning |
|---|---|
| green circle | the cell counts as sky |
| red cross | the cell was rejected as no sky; the flexible surface gives it a very small weight, or none if the clipping left too little of it |
| orange dashes | the cell is excluded, by you or by the selection |
| grey | too little data in the cell |

For a colour image a box beside it chooses the channel shown. With **Edit cells** on, click a cell
or drag over several to exclude them in every channel. If you start on a cell you excluded before,
the cells return to the automatic choice. **Clear exclusions** takes all your exclusions back and
leaves the selection as it is. In the window of an adjustment layer both change the layer at once, as
its other settings do.

The line below counts the cells used and gives the median absolute residual, the typical distance
between the cells and the surface, in units of the samples. It also warns of large gaps in the grid
and of large residuals.

### Keeping the background

The choice **Background** says what becomes of the fitted surface:

- **Not kept**: the image is corrected.
- **As a separate image**: the image is corrected, and the surface opens as a new image that is not
  saved yet.
- **As a layer that corrects**: the layer stays as it is. A new layer named Background directly
  above it holds the correction, with the blend mode Subtract or Divide. The image shows the
  corrected picture, and you can fade, mask or hide the correction. One undo takes the step back.

A step of the history and a process icon keep this choice.

The third way is for judging the correction. A process you apply next acts on the active layer,
which still holds the uncorrected samples, and after a stretch of that layer the correction no
longer fits. Merge the layer down before you go on, with Layer › Merge Down or Ctrl+E.

The new layer is clipped to the layer it corrects, unless that one lies at the bottom of the stack,
visible, with the blend mode Normal, full opacity, no mask and no layer clipped to it. If the layer
to be corrected is itself clipped and has another blend mode, less opacity or a mask, the image can
differ from the corrected picture: the correction then acts on what that layer has made of the one
below it.

**Background** is switched off for a mask, for all layers at once, for an adjustment layer, and
while **Result** is not **Corrected image**.

### The warning about a nebula

After Apply, the window warns if the polynomial may hold light of an object, such as a nebula that
fills the frame. The message says how far the darkest cells lie below the surface and how far the
surface spans, both in noise widths, and what to try. The image is corrected all the same.

Compare **Result: Background model** with the image. If the model shows the shape of the object,
take a lower degree or **By reference**. A gradient that the degree cannot follow gives the same
sign; then take a higher degree or **Flexible surface**.

If there is no such warning, but the grid has large gaps or large residuals, the window says that
instead, with either surface.

## Parameters

<!-- BEGIN GENERATED PARAMETERS gradient_removal -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Model | `model` | | one of `polynomial`, `flexible` | `polynomial` | | The kind of surface fitted to the background. Polynomial (the default) for simple gradients and for images filled with nebulae; Flexible surface for gradients that a polynomial cannot follow, such as a light dome to one side together with darker corners.<br>`polynomial` (Polynomial): A polynomial surface of the chosen Degree: stiff all over the image.<br>`flexible` (Flexible surface): A smooth surface that bends wherever the background does, as far as Stiffness allows, and passes under stars, galaxies and nebulae. |
| Background sampling | `sampling` | | one of `automatic`, `inside`, `outside` | `automatic` | | Automatic measures the whole image and applies the result through any enabled selection. Inside or Outside uses the selection only to measure the sky and corrects the whole image. At least half the pixels of a cell must belong to the sampling area. Automatic rejection remains active.<br>`automatic` (Automatic): Measure the whole image.<br>`inside` (Inside the selection): Select patches of clear sky to measure.<br>`outside` (Outside the selection): Select nebulae or galaxies to protect them from the fit. |
| Excluded sampling cells | `excluded_cells` | Fine tuning | text of at most 10016 bytes | empty | | Cells excluded on the sampling grid. Empty for none, otherwise columns x rows, a colon and one digit per cell in row order (1 excludes, 0 leaves automatic rejection in charge). Other grid sizes use relative positions.<br>Examples: `2x2:0100` |
| Degree | `degree` | | whole number from 1 to 6 | `2` | `model` is `polynomial` | How complex the removed gradient may be. 1 removes a plain slope from one side to the other; 2 (the default) also a gentle curve, such as light pollution near the horizon or a brighter middle; 3 to 6 more and more complex shapes. Higher degrees follow the background more closely, but can also eat into large faint nebulae. Only for the Polynomial model. |
| Stiffness | `stiffness` | | real number from 2 to 100 % | `20` % | `model` is `flexible` | How stiff the flexible surface is: the size, in per cent of the longer side of the image, of the smallest bumps and dips of the background that it follows (with about half their height, less exactly near the edges of the image; larger ones closely). 20 % (the default) follows a light dome and the corners of vignetting. Raise it when nebulae lose their faint parts; lower it when a gradient is left. At 100 % it follows only shapes about as large as the image, such as vignetting. Only for the Flexible surface model. |
| Correction | `correction` | | one of `subtract`, `divide` | `subtract` | | Subtract for gradients that add light (light pollution, moonlight); Divide for gradients that dim the light (vignetting).<br>`subtract` (Subtract): Subtracts the fitted background: for light pollution, moonlight and sky glow.<br>`divide` (Divide): Divides by the fitted background: for vignetting and other dimming that the flat frames did not correct. |
| Result | `result` | | one of `corrected`, `background`, `correction` | `corrected` | | Corrected image (the default); the fitted background model itself, to see what is removed; or the correction layer, which the blend mode Subtract (or Divide) of a layer above the image turns into the correction.<br>`corrected` (Corrected image): The image with the background gradient removed.<br>`background` (Background model): The fitted background surface of every channel, in place of the image: what Subtract or Divide takes away.<br>`correction` (Correction layer): What is subtracted from the image (the background less the kept level) or what it is divided by (the background over the level), in place of the image. Laid above the image as a layer with the blend mode Subtract or Divide it gives the corrected image exactly. |
| Samples across | `samples_across` | Fine tuning | whole number from 4 to 100 | `24` | `model` is `polynomial` | Number of grid cells, each giving one background measurement, along the longer side of the image. More cells avoid objects better and follow the background more closely; fewer cells measure each point with less noise. Must be at least twice the degree plus 2. Only for the Polynomial model (the flexible surface always uses 64). |
| Tolerance | `tolerance` | Fine tuning | real number from 2 to 10 sigma | `2.5` sigma | | How far, in noise widths, a pixel may stand out from the sky in its cell, and a cell from the fitted surface, and still count as background. Smaller values leave out more stars, nebulae and galaxies; larger values keep more cells, which helps when the gradient is strong and the field is empty. |
| Keep background level | `keep_level` | Fine tuning | `true` or `false` | `true` | | On: the average background brightness is kept, only its unevenness goes. Off: the background ends up around 0 (only with Subtract; Divide always keeps the level). |

<!-- END GENERATED PARAMETERS gradient_removal -->

`excluded_cells` has no row in the window; the sampling grid writes it. The exclusions are kept by
their relative position, so they stay in place when the number of cells changes.

Two combinations are refused with a message: a polynomial of degree $d$ with fewer than $2(d + 1)$
**Samples across**, and **Divide** without **Keep background level**.

## Method

1. The image is divided into cells, and the sky level of each cell is measured in each channel as a
   clipped median. A cell that shows more object than sky gets no level. See
   [Sky background](../methods/sky-background.md#in-the-cells-of-a-grid).

   Code: `engine/src/processes/gradient_removal.cpp`, function `run`;
   `engine/src/processes/background_cells.cpp`, functions `cell_grid` and `clipped_cell_measure`.

2. A surface is fitted to the levels of each channel. The polynomial leaves out cells far from it
   and is fitted again; the flexible surface gives such cells a very small weight.

   Code: `engine/src/processes/gradient_removal.cpp`, functions `fit_background` and `fit_flexible`.

3. The surface is subtracted, or the image is divided by it. The level of the sky is kept unless you
   switch that off.

   Code: `engine/src/processes/gradient_removal.cpp`, function `correct_pixel`.

4. The cells are compared with the surface, for the warnings and the sampling grid. This changes no
   sample.

   Code: `engine/src/processes/gradient_removal.cpp`, functions `check_background` and `check_grid`.

## Mathematics

The surfaces and the correction are described in [Background
surfaces](../methods/background-surfaces.md): [the
polynomial](../methods/background-surfaces.md#the-polynomial) with the rejection of cells [S1] [S2]
[S3], [the flexible surface](../methods/background-surfaces.md#the-flexible-surface) [S4] [S5] [S6],
and [subtracting or dividing](../methods/background-surfaces.md#subtracting-or-dividing). The
parameters are its symbols:

| Parameter | Symbol | Enters as |
|---|---|---|
| `degree` | $d$ | the highest sum of the powers of $x$ and $y$ in the polynomial |
| `samples_across` | $N$ | cells along the longer side; the flexible surface always has 64 |
| `stiffness` | $s$ | the parameter divided by 100, a fraction of the longer side |
| `tolerance` | $k$ | noise widths, both within a cell and between the cells and the surface |
| `correction` | $C$ | $S - L$, or $S / L$ |
| `keep_level` | $L$ | when off, $L = 0$ |
| `result` | | $J$ (**Corrected image**), $S$ (**Background model**) or $C$ (**Correction layer**) |

The two checks of step 4 are described here. They use these symbols, each for one channel:

| Symbol | Meaning |
|---|---|
| $g_i$ | sky level of cell $i$ |
| $S$, $S_i$ | the fitted surface, and its value at the centre of cell $i$ |
| $r_i$ | residual of cell $i$: $g_i - S_i$ |
| $\sigma_i$ | noise width of cell $i$: 1.4826 times the median absolute deviation [S7] of the samples left after the clipping |
| $n_i$ | number of these samples |
| $e_i$ | measuring error of $g_i$ |
| $\sigma$, $e$ | median of $\sigma_i$ and of $e_i$ over the cells with a level |
| $m$ | number of cells with a level |
| $r_{(j)}$ | the residuals of these cells in rising order, counted from $j = 0$ |
| $D$ | depth: how far the darkest cells lie below the surface |
| $\Delta$ | range: how far the surface spans |
| $\rho$ | median absolute residual of the cells that count as sky |

### Does the polynomial hold a nebula?

Where a nebula covers more cells than the sky does, the polynomial runs through the nebula and
leaves out the dark sky between its bright parts. Some cells then lie clearly below the surface.
Over an even sky they scatter closely around it.

The level of a cell is a median and scatters by its standard error:

$$
e_i = 1.2533 \thinspace \frac{\sigma_i}{\sqrt{n_i}}
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `run`.
Starbench's derivation: the [error of a median](../methods/robust-statistics.md#error-of-a-median)
of normally distributed samples, with $\sqrt{\pi / 2} = 1.2533$.

The depth is the median residual of the cells in the last fit, less the residual that a twentieth of
all cells stay below:

$$
D = \text{median}_{i \text{ in use}}(r_i) - r_{(\lfloor 0.05 (m - 1) \rfloor)}
$$

Code: `engine/src/processes/background_cells.cpp`, function `model_depth`;
`engine/src/processes/gradient_removal.cpp`, function `check_background`.
Starbench's choice: a surface that holds the nebula lies above the sky, so the darkest cells show
it.

The range is taken over all pixels of the image:

$$
\Delta = \max S - \min S
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `check_models`.
Starbench's choice: a surface that only follows the measuring scatter of small cells spans little,
and does not warn.

The process warns if the noise width is above 0 and both of these hold:

$$
\Delta \ge \max(3 \sigma, 10 e) \qquad \text{and} \qquad D \ge \max(0.4 \sigma, 5 e)
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `gradient_model_warns`.
Starbench's choice: on made images, with linear, curved and vignetting-like gradients and nebulae on
20 to 90 % of the frame, these limits separated the surfaces that held the nebula from the others
for degrees 1 and 2. The limits in $e$ keep a surface through the scatter of small cells from
warning.

The false warnings on those images came where the degree was too low for the gradient. The check is
made when **Result** is **Corrected image** or **Correction layer**, also when the correction is
kept as a layer. The flexible surface is not checked: it can hold a nebula that fills the frame
smoothly, and the depth does not show that.

### Does the surface fit, and is there sky everywhere?

The report of the sampling grid is made for both surfaces. Its residual is

$$
\rho = \text{median}_{i \text{ sky}} \lvert r_i \rvert
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `check_grid`.
Starbench's choice: it is the typical error of the surface on the sky.

Sky are the cells in the last fit, for the flexible surface those of weight 1. The residual counts
as large if

$$
\rho > \max\left(4 \thinspace \text{median}_{i \text{ sky}}(e_i), \enspace
2^{-19} \max_{i \text{ sky}} \lvert g_i \rvert\right)
$$

Code: `engine/src/processes/gradient_removal.cpp`, function `check_grid`.
Starbench's choice: a surface that fits leaves about what the measuring error leaves. The second
term, 16 times the precision of a 32-bit float, keeps rounding errors from being reported.

The gaps count as large if a quarter of the grid (left or right, upper or lower half) has no sky
cell, or if a square without a sky cell is at least three cells and at least a third of the shorter
side of the grid wide.

Code: `engine/src/processes/gradient_removal.cpp`, function `check_grid`.
Starbench's choice: no sky holds the surface there, which makes it risky.

### What the tests show

`tests/gradient_removal_test.cpp` corrects made images with stars, a galaxy and noise:

- Degree 2 takes a curved gradient of about 30 noise widths down to less than a fifth of one. A
  plane, degree 1, leaves more than 5.
- Vignetting that dims the corners to 70 % is divided out to within half a percent.
- With 12 cells across and a galaxy in the image, the error with a tolerance of 10 is more than four
  times that with 2.5.
- **Outside the selection** protects a faint nebula: the background removed at its centre is wrong
  by less than a tenth of its peak on average, with either surface.

For a light dome with dark corners, see [Accuracy](../methods/background-surfaces.md#accuracy).

## Edge cases, NaN and colour

- NaN stays NaN and infinite samples stay infinite. Neither is measured. **Background model** and
  **Correction layer** have their values at these pixels too.
- Nothing is clipped. With **Subtract**, samples darker than the surface less the level fall below
  0, and with **Keep background level** off about half of the sky does.
- Colour and further channels: every channel is measured, fitted and corrected by itself. The cells
  you exclude are excluded in all of them.
- A channel without any finite sample stays as it is. Its background model is the channel itself,
  and its correction layer is 0 for **Subtract** and 1 for **Divide**.
- Too few cells: the polynomial needs twice as many cells with a level as it has coefficients, which
  is $(d + 1)(d + 2)$, 12 for degree 2. The flexible surface needs three that do not lie on one
  line. With fewer, the process stops with a message, and the image stays as it was.
- Unless **Result** is **Background model**, **Divide** needs a level and a surface above 0 in the
  whole image. Otherwise the process stops with a message; use **Subtract**.
- Selection: a pixel counts as inside from half the selection weight up. A cell needs at least half
  of its pixels in the sampling area, and at least half of those must be left after the clipping.
- Mask: with Layer › Edit Mask the process corrects the mask of the layer like a mono image.
- Layers: the correction that is kept as a layer gives the same bits as the corrected image on the
  CPU, for both surfaces and both corrections, also after merging it down
  (`tests/gradient_removal_test.cpp`). With **Automatic**, the selection becomes the mask of the new
  layer; with the other two choices the layer has no mask. For an inverted selection the mask holds 1
  less the selection, rounded to 32-bit floats; the image then agrees within 1e-7 in the same test.
- Flux calibration: the keywords of [Flux Calibration](flux_calibration.md) are kept.

## GPU

<!-- BEGIN GENERATED GPU gradient_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU gradient_removal -->

Apply, previews, the command line, Python and the MCP server all compute the process on the CPU,
whatever device is chosen. The page [GPU exactness](../methods/gpu-exactness.md) gives the general
rule.

## From the command line and Python

- `starbench-cli apply gradient_removal input.xisf output.xisf --degree 2`; see
  [Command line](../cli.md). The warning goes to the error stream, and the output is written all the
  same.
- `starbench.gradient_removal(image, degree=2)`; see [Python](../python.md). The image is changed in
  place, and the warning comes as a `UserWarning`.

Neither call has a selection, so `sampling` stays at `automatic` there. In Python a document has
one:

```python
document = starbench.Document(image)
document.set_selection(nebula)
document.apply("gradient_removal", sampling="outside")
```

There the argument `keep_model` is the choice **Background** of the window: `"separate_image"`
corrects and returns the surface as a new image, `"layer"` lays the correction above the layer. The
MCP tool `apply_process` has the same argument. The command line writes one image per run; there
`--result background` gives the surface and `--result correction` the correction.

## Sources

- [S1] E. Bertin and S. Arnouts, "SExtractor: Software for source extraction", Astronomy and
  Astrophysics Supplement Series 117 (1996), 393-404, section on background estimation. Used for:
  the sky level of a cell and the rejection of cells.
- [S2] M. Abramowitz and I. A. Stegun, "Handbook of Mathematical Functions", National Bureau of
  Standards Applied Mathematics Series, U.S. Government Printing Office, 1964, formula 22.7.10.
  Used for: the polynomials of the surface.
- [S3] G. H. Golub and C. F. Van Loan, "Matrix Computations", 4th ed., 2013, chapter 5. Used for:
  the least-squares fit of the polynomial.
- [S4] P. H. C. Eilers, "A perfect smoother", Analytical Chemistry 75 (2003), 3631-3636. Used for:
  the flexible surface.
- [S5] P. H. C. Eilers and H. F. M. Boelens, "Baseline correction with asymmetric least squares
  smoothing", report, Leiden University Medical Centre, 2005. Used for: the weights that let the
  flexible surface pass under objects.
- [S6] Riccardo Paterniti, VeraLux Nox 1.0.1 (GPL-3.0-or-later),
  <https://gitlab.com/free-astro/siril-scripts>. Used for: the idea of applying [S5] to the sky
  background. No code was taken.
- [S7] P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", Journal of the
  American Statistical Association 88 (1993), 1273-1283, section 1. Used for: the median absolute
  deviation as the width of the noise.

## See also

- [Background surfaces](../methods/background-surfaces.md), the mathematics of the surfaces
- [Gradient Removal by Reference](reference_gradient_removal.md), for nebulae that fill the frame
- [Neutral Background](neutral_background.md), for a sky colour that is the same everywhere
- [Layers and masks](../user/layers-and-masks.md) and [Blend modes](../methods/blend-modes.md), for
  the correction as a layer
