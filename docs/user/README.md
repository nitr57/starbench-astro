<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Using the program

This page holds text moved from the former documentation and is not rewritten yet.

- [Concepts](concepts.md)
- [Workspace](workspace.md)
- [Image windows](image-windows.md)
- [Opening and saving](opening-and-saving.md)
- [File browser](file-browser.md)
- [Preview and histogram](preview-and-histogram.md)
- [History and variants](history-and-variants.md)
- [Layers and masks](layers-and-masks.md)
- [Selections and tools](selections-and-tools.md)
- [Process windows](process-windows.md)
- [Settings](settings.md)
- [Preprocessing](preprocessing.md)
- [Star catalogue](star-catalogue.md)
- [External tools](external-tools.md)
- [Assistants](assistants.md)
- [Mosaics](mosaics.md)

## What Starbench offers

<!-- MOVED FROM README.md 37-59; 60-62 segments 1, 3; 63-73 -->

### What it is meant to become

Starbench is a workbench for processing deep-sky images, from the linear stack to the finished picture:

- **Processes in floating windows**, several open at once, each with a live preview. Every process
  names the image and layer it will act on. Process windows float above the main window as
  windows of their own, also on a second screen, and open where the window of their process was
  last; minimised (the button on their bar, a double click on it, or Ctrl+M) they lie on the
  workspace, and restored they float again where they were. The panels and tool bars float out
  as well. Image windows snap to each other and to the edges while you move or resize them (hold
  Shift to place them freely); process windows lie wherever you put them. Minimised windows
  always stay in front of the images. Several
  minimised windows can be selected, by Ctrl+click or a rubber band, to be moved, restored or
  closed together.
- **A history per image.** Every step is recorded and can be revisited; a sequence of steps can be
  saved as a process icon and applied to other images.
- **Layers, selections and retouching tools**, so the finishing work does not need a second program.
- **Images with names of their own, and copies in a moment.** Drag an image's name tab onto the
  workspace to try something on a copy that shares the original's pixels.
- **Easy to learn.** A workflow panel shows the next pending step for the active image, and process
  windows open with a few controls and the rest folded away.
- **GPU speed** where it helps, with a CPU implementation of every process as the reference.
- **Python scripts**, a command line and the same engine underneath all of them.
- **Bridges to other tools** (GraXpert, StarNet, DeepSNR, Siril, RC-Astro) that run them as separate
  programs. Starbench does not currently load
  ONNX models. Third-party tools and models are never bundled.
- **Its own calibration, registration and stacking**: masters from raw frames, calibrated lights,
  frames registered by their stars, frames normalised locally to a reference so that their
  gradients match, and stacks with rejection; or Calibration, Cosmetic Correction, Debayer,
  Star Alignment, Local Normalisation and Integration one by one, first in the list of
  processes, and Drizzle Integration for undersampled frames and raw colour frames. Frame Review,
  at the head of that list, looks through the frames quickly before they are stacked.
- **Channels**: colour images from red, green and blue or narrowband stacks, with presets for
  the usual palettes and the lightness of a luminance stack, or from the components of HSV, HSI,
  CIE XYZ, CIE L\*a\*b\* or CIE L\*c\*h\*; colour images split into channels or into those
  components, or their luminance extracted (File › Channels, and the group Channels
  of the tool panel).
