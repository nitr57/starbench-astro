<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Using the program

These pages describe the graphical program. Starbench is a workbench for processing deep-sky
images, from the linear stack to the finished picture.

## Pages

- [Concepts](concepts.md): what a process acts on.
- [Workspace](workspace.md): the main window, panels, tool bars and named workspaces.
- [Image windows](image-windows.md): zoom, names, copies and minimised windows.
- [Opening and saving](opening-and-saving.md)
- [File browser](file-browser.md)
- [Preview and histogram](preview-and-histogram.md)
- [History and variants](history-and-variants.md)
- [Layers and masks](layers-and-masks.md)
- [Selections and tools](selections-and-tools.md)
- [Process windows](process-windows.md): settings, Apply, process icons.
- [Settings](settings.md)
- [Preprocessing](preprocessing.md)
- [Star catalogue](star-catalogue.md)
- [External tools](external-tools.md)
- [Assistants](assistants.md)
- [Mosaics](mosaics.md)

## What Starbench offers

- **Process windows**, several open at once, most of them with a live preview. A window names the
  image and layer it will act on. See [Process windows](process-windows.md) and the
  [list of processes](../processes/README.md).
- **A history per image.** You can go back to earlier steps. A step can be kept as a process icon
  and applied to other images, and a workflow can be made from the history. See
  [History and variants](history-and-variants.md).
- **Layers, selections and painting tools**, so that the finishing work can be done in the same
  program. See [Layers and masks](layers-and-masks.md) and
  [Selections and tools](selections-and-tools.md).
- **Names and copies.** Every open image has a name of its own. Drag its name tab onto the
  workspace to try something on a copy. See [Image windows](image-windows.md).
- **Help for getting started.** View › Workflows lists the steps of a workflow and selects the
  next one that is not done. Advanced settings in process windows start folded away.
- **The graphics card** where it helps, with a processor implementation as the reference. See
  [GPU results](../methods/gpu-exactness.md).
- **Python scripts and a command line** on the same engine. See [Scripts](../scripts.md),
  [Python](../python.md) and [Command line](../cli.md).
- **Bridges to other tools** (GraXpert, StarNet, DeepSNR, Siril, RC-Astro) that run them as separate
  programs. Starbench does not currently load
  ONNX models. Third-party tools and models are never bundled.
  See [External tools](external-tools.md).
- **Calibration, registration and stacking**: masters from raw frames, calibrated lights, frames
  aligned by their stars, frames normalised locally to a reference so that their gradients
  match, and stacks with rejection. Run it all in [Preprocessing](preprocessing.md), or use
  Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation and
  Integration one by one, and Drizzle Integration for undersampled and raw colour frames. They
  are in the first group of the tool panel, Preprocessing, headed by Frame Review, which looks
  through frames quickly before they are stacked.
- **Channels**: colour images from red, green and blue or narrowband stacks, with palette presets
  and the lightness of a luminance stack, or from the components of HSV, HSI, CIE XYZ,
  CIE L\*a\*b\* or CIE L\*c\*h\*. Colour images split into channels or those components, and their
  luminance can be extracted (File › Channels and the group Channels of the tool panel). See
  [Channels](../procedures/channels.md).
- **Astrometry and mosaics**: plate solving, annotation and joining fields. See
  [Mosaics](mosaics.md).
