<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Gradient Removal by Reference

This page is not written yet.

`reference_gradient_removal` · Menu: Background · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

## Parameters

<!-- BEGIN GENERATED PARAMETERS reference_gradient_removal -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Reference | `reference_source` | | one of `image`, `halpha_survey` | `image` | | What the image is compared with: another image of the same sky, or the H-alpha all-sky map, fetched for the image's field (online, or from the cache), for an H-alpha image of a field at least 3.2 degrees wide.<br>`image` (Image): An image of the same sky: in the program an open image, on the command line a file.<br>`halpha_survey` (H-alpha all-sky map): Fetched for the image's field from hips2fits at the CDS; for an image through the survey's filter. |
| Reference image | `reference` | | text of at most 1024 bytes: the name of an image | empty | `reference_source` is `image` | The image of the same sky without this night's gradients: in the program the name of an open image, on the command line the path of a file. It needs an astrometric solution and may have any size.<br>Examples: `Wide field` |
| Reference channel | `reference_channel` | | one of `matching`, `luminance`, `red`, `green`, `blue` | `matching` | `reference_source` is `image` | Which channel of the reference each channel of the image is compared with: the same channel (a grey reference for every channel, the luminance of a colour reference for a grey image), the luminance, or one channel, such as red for an H-alpha image.<br>`matching` (Matching): The same channel, or what matches it.<br>`luminance` (Luminance): The luminance of a colour reference.<br>`red` (Red): The red channel of a colour reference.<br>`green` (Green): The green channel of a colour reference.<br>`blue` (Blue): The blue channel of a colour reference. |
| Gradient scale | `gradient_scale` | | real number from 10 to 100 % | `20` % | | The size of the smallest structure taken for a gradient, in per cent of the longer side of the image. Smaller values follow a gradient more closely and leave the scale fewer structures to be fitted on; larger structures of the image stay where the reference shows them. |
| Reference gradient | `reference_gradient` | | one of `automatic`, `none`, `plane`, `curved` | `automatic` | | How to treat the reference's own gradient over its whole field. Automatic removes a plane from an open reference at least three times as wide as the image. It leaves narrower references and survey maps as they are.<br>`automatic` (Automatic): Removes a plane only from a wide enough open image. Leaves survey maps as they are.<br>`none` (As it is): For a reference without a gradient, or not much wider than the image.<br>`plane` (Remove a plane): A slope across the reference.<br>`curved` (Remove a curved surface): A second-degree surface, for a wide reference with a light dome. |
| Vignetting part | `vignetting` | | `true` or `false` | `false` | | Off (the default): the gradient is added light, subtracted. On: the scale may also vary smoothly over the image, for vignetting the flat frames left; the image is divided by that variation too. |
| Result | `result` | | one of `corrected`, `background`, `correction` | `corrected` | | Corrected image (the default); the fitted background model, to see what is removed; or the correction layer, which the blend mode Subtract of a layer above the image turns into the correction.<br>`corrected` (Corrected image): The image with its gradients removed.<br>`background` (Background model): The fitted surface of every channel, with the level kept.<br>`correction` (Correction layer): What is subtracted: the surface less the level kept. Not with the vignetting part. |
| Reference scale | `reference_scale` | Fine tuning | one of `fit`, `given` | `fit` | | Fit finds the scale between reference and image from the structures both show, or from the flux factors in both headers where the structures do not fix it. Given takes it from Given scales.<br>`fit` (Fit): From the structures both images show.<br>`given` (Given): From Given scales. |
| Given scales | `given_scales` | Fine tuning | text of at most 200 bytes | `1` | `reference_scale` is `given` | The scale of each channel, image over reference, separated by semicolons (red; green; blue), or one for all.<br>Examples: `0.8; 1; 1.3` |
| Tolerance | `tolerance` | Fine tuning | real number from 2 to 10 sigma | `3` sigma | | How far, in robust widths, a cell may differ from the model and still be fitted; cells beyond it, such as star halos, are left out. |
| Model | `model` | Recorded Model | one of `fit`, `given` | `fit` | | Fit compares the image with the reference. Given takes the model from Given model and reads no other image; every step stores its model in this form.<br>`fit` (Fit): Fits the model against the reference.<br>`given` (Given): Uses the model in Given model; no reference is needed. |
| Given model | `given_model` | Recorded Model | text of at most 32000 bytes | empty | `model` is `given` | The fitted model as a step stores it: the size and the nodes on the first line, then for each channel its level (and gains) and the correction at the nodes. |

<!-- END GENERATED PARAMETERS reference_gradient_removal -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU reference_gradient_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU reference_gradient_removal -->

## From the command line and Python

## Sources

## See also
