<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Procedures

A procedure is work that is not a process: it handles lists of frames, combines several images,
measures one, or changes only what the screen shows. This index has the page of each, under the place
where you find it in the program. What changes an image in one step is mostly a process; see
[Processes](../processes/README.md).

[Preprocessing](../user/preprocessing.md) in the user guide describes the window that runs all steps
from the raw frames to the stack.

## File › Preprocessing

| Procedure | What it does |
|---|---|
| [Preprocessing](preprocess.md) | Takes all frames of one or more nights and makes finished stacks of them |
| [Masters](masters.md) | Combines many bias, dark or flat frames into one image of the same kind; also opens from Calibration |

## Preprocessing

These commands are in the first group of the Process menu, in this order.

| Procedure | What it does |
|---|---|
| [Frame Review](frame_review.md) | Shows many frames one after another, so that you find the bad ones before you stack them |
| [Calibration](calibration.md) | Takes the bias, the dark current and the unevenness of the light path out of raw frames |
| [Cosmetic Correction](cosmetic_correction.md) | Finds defective pixels and cosmic-ray hits and replaces each by the median of its neighbours |
| [Debayer](debayer.md) | Makes a colour image of each raw frame of a colour camera |
| [Star Alignment](star_alignment.md) | Lays frames onto a reference by their stars |
| [Local Normalisation](local_normalisation.md) | Notes, place by place, how each frame has to change so that its stars and sky agree with a reference |
| [Integration](integration.md) | Combines registered frames into a single image, the stack |
| [Drizzle Integration](drizzle_integration.md) | Combines the frames of a registration onto a finer grid, without interpolating them |

## Channels

These commands are in the Process menu and also under File › Channels.

| Procedure | What it does |
|---|---|
| [Combine Channels, Split Channels, Extract Luminance](channels.md) | Makes one colour image from images in grey, or images in grey from a colour image |

## Astrometry

| Procedure | What it does |
|---|---|
| [Plate Solve](plate_solve.md) | Recognises the stars of an image and writes into it where on the sky it was taken |

## Stretch

The window is also under View › Adjust Display Stretch..., and the switch under View › Display Stretch.

| Procedure | What it does |
|---|---|
| [Display Stretch](display_stretch.md) | Brightens a linear image on the screen and leaves its samples as they are |

## Information

| Procedure | What it does |
|---|---|
| [Statistics](statistics.md) | Shows how bright an image is, how much its samples vary, how strong the noise is and what is clipped |
| [Star Measurement and Aberration Inspector](star_measurement.md) | Measures how wide and how round the stars are, and shows how this changes over the field |
| [Field Illumination](field_illumination.md) | Measures how evenly an image is lit, and tests how well a flat corrected it |

## The menu Astronomy

| Procedure | What it does |
|---|---|
| [Astronomy tools](astronomy_tools.md) | Tools that answer a question about your images or make a new image from several |

## The Layer menu and the painting tools

| Procedure | What it does |
|---|---|
| [Retouching](retouching.md) | Changes an image or a mask by hand with brush, eraser, clone stamp, healing brushes, gradient and fill |

## Without a window of their own

These pages describe what several commands and processes use, or what has no window.

| Page | What it is about |
|---|---|
| [Channel alignment](channel_alignment.md) | Laying the stacks of different filters onto each other, with Star Alignment |
| [The area all frames cover](common_area.md) | The rectangle of a stack in which enough frames have data, and cropping to it |
| [Line profile](line_profile.md) | The values of an image along a line, read by an assistant connected to the program |
| [Spectral curves](spectral_curves.md) | The curves of filters, sensors and light sources that several colour processes choose from |
| [Star catalogue](star_catalogue.md) | How Starbench finds the catalogue stars of an image, and which of its stores it asks first |

How the code runs these commands is on the developer page
[Preprocessing](../developer/preprocessing.md).
