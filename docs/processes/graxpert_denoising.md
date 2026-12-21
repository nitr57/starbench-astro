<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Denoising (GraXpert)

This page is not written yet.

`graxpert_denoising` · Menu: External Tools · Needs: not written yet

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS graxpert_denoising -->

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Strength | `strength` | | real number from 0 to 1 | `0.5` | How strongly the noise is reduced, from 0 (not at all) to 1 (GraXpert's full result). |
| Batch size | `batch_size` | Fine tuning | whole number from 1 to 32 | `4` | Number of tiles GraXpert denoises at once. Larger batches can be faster on a graphics card with much memory; too large ones run out of memory. |
| AI model version | `ai_version` | Fine tuning | text of at most 20 bytes | empty | The version of GraXpert's AI model, such as 1.1; empty for the newest one GraXpert has or can download. GraXpert keeps its models itself; Starbench neither downloads nor installs any.<br>Examples: `1.1` |
| Use the GPU | `use_gpu` | Fine tuning | `true` or `false` | `true` | Lets GraXpert run its AI model on a graphics card if it can use one (its own choice of device, independent of the device chosen in Starbench). Off runs it on the processor. |

<!-- END GENERATED PARAMETERS graxpert_denoising -->

## What Starbench does around the run

## GPU

## Limits

## See also
