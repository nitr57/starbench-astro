<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Background Extraction (GraXpert)

This page is not written yet.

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

## GPU

## Limits

## See also
