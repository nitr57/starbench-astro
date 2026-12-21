<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Background Extraction (GraXpert)

This page holds text moved from the former documentation and is not rewritten yet.

`graxpert_background_extraction` · Menu: External Tools · Needs: not written yet

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS graxpert_background_extraction -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Correction | `correction` | | one of `subtraction`, `division` | `subtraction` | How the background is taken out: subtracted (for light pollution and gradients) or divided (for vignetting that the flats did not correct).<br>`subtraction` (Subtraction): The background is subtracted.<br>`division` (Division): The image is divided by the background. |
| Smoothing | `smoothing` | | real number from 0 to 1 | `0` | How strongly GraXpert smooths the background model, from 0 (none) to 1 (most). |
| AI model version | `ai_version` | Fine tuning | text of at most 20 bytes | empty | The version of GraXpert's AI model, such as 1.1; empty for the newest one GraXpert has or can download. GraXpert keeps its models itself; Starbench neither downloads nor installs any.<br>Examples: `1.1` |
| Use the GPU | `use_gpu` | Fine tuning | `true` or `false` | `true` | Lets GraXpert run its AI model on a graphics card if it can use one (its own choice of device, independent of the device chosen in Starbench). Off runs it on the processor. |

<!-- END GENERATED PARAMETERS graxpert_background_extraction -->

## What Starbench does around the run

## External tools

<!-- MOVED FROM docs/architecture.md 11159-11187 -->

**The model fitted.** A process can say that it fits a model to the image and takes it off
(`Process::fitted_model`): Gradient Removal names its "Background" while Result is the corrected
image, with the parameters that give the model itself (Result: Background model) and the
correction layer (Result: Correction layer: the background less the kept level for Subtract, the
background over the level for Divide), and whether it divides. `Process::apply_keeping_model` gives
the corrected image and the model in one run. `Document::apply_keeping_model` keeps the model as
`ModelKept` says, in one step of kind process whose `ProcessStep::kept_model` records it, so that
the history's "Open with These Settings" and "Keep as Icon", process icons (`kept_model` in the
icon file), replay and Python's `HistoryStep.kept_model` carry the choice: `separate_image`
corrects the target and returns the model; `layer` leaves the target as it is and adds a pixel
layer named after the model directly above it, holding the correction layer with the blend mode
Subtract or Divide, clipped to the target unless the target lies alone at the bottom of the stack
(visible, normal, opaque, without mask or clipped layers), and masked by the selection where one
is on. The arithmetic makes the two ways agree: the corrected sample is computed as the blend of
the input with the correction rounded to a float, by the same function that blends layers, so the
composite equals the corrected image bit for bit, NaN and infinities included, and merging the
layer down gives it to the target exactly; with an inverted selection the mask holds 1 minus the
selection rounded to a float, and the composite agrees within that rounding of the weight. Where
the target is itself clipped and not normal, opaque and without mask, the layer acts on what the
target made of its base and the composite differs. The choice is no parameter of the process: the
command line writes one image per run and no layers, so it could not honour it; there Result gives
the corrected image, the background model or the correction layer, one per run. The program's
process window has a row named after the model, "Not kept", "As a separate image", "As a layer
that corrects", off while Result is not the corrected image or the target is a mask; the separate
image opens as the part taken out does ("M42_background"). The MCP tool `apply_process` takes
`keep_model`, Python's `Document.apply` `keep_model=`. The layer is for judging and tuning the
correction: a process applied afterwards acts on the active layer, which still holds the
uncorrected pixels, and a stretch of it no longer fits a correction made from the linear data, so
the layer is merged down before going on.

## GPU

## Limits

## See also
