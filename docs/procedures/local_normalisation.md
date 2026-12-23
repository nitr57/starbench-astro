<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Local Normalisation

`local_normalisation` · Menu: Preprocessing · Command: `starbench-cli normalise` · GPU: the reference can be combined on a device, bit-equal; the rest on the CPU

The moon, light pollution and haze give every frame of a night another gradient. Local Normalisation
compares each frame with one reference and notes, place by place, by how much its brightness has to be
changed so that stars and sky agree. [Integration](integration.md) applies these notes when it stacks the
frames, and then judges outliers against frames that really look alike.

## When to use it

- Your frames have gradients that change through the night or from night to night: the moon, a town on the
  horizon, thin cloud. Use it after [Star Alignment](star_alignment.md) and before Integration.
- It is not needed for frames with an even sky or with the same gradient. One offset and one scale for each
  frame, as Integration takes on its own, are enough there.
- It does not remove a gradient. The stack gets the gradients of the reference; take them out with
  [Gradient Removal](../processes/gradient_removal.md) afterwards, or give a reference without one.
- [Drizzle Integration](drizzle_integration.md) does not take the data.
- [Preprocessing](preprocess.md) runs it on its own in the presets Balanced and Thorough.

Which reference to choose (`reference`):

- **Best frames integrated**, the default, suits most runs. Several frames bring less noise and fewer
  gradients of their own into the reference than one.
- **Best frame** saves the integration, but the noise and the gradients of that one frame go into the
  reference.
- **File** is for an image you trust, such as a frame without moon or an integration whose gradient was
  removed. It must be registered with the frames and have their size.

Which scale to choose (`scale`): structures larger than the scale follow the reference, smaller ones stay in
the frame. A smaller scale follows gradients that change within a part of the frame, but takes more of the
frame's own structures with it, such as satellite trails, which are better left to the rejection of Integration.

## In the program

Process › Preprocessing › Local Normalisation opens a window for a list of registered frames. Add Files...,
Add Folder..., Browse..., Add Open Images... or dropping files on the window fill the list. The check box in
front of a frame says whether it is used. Review... opens [Frame Review](frame_review.md) on the frames of the
list; those it rejects are unticked here. It is disabled while open images are in the list.

Set as Reference makes the selected frame the reference file and sets Reference to File. The field Reference
file can be used only then; its Choose... also offers the open images. Most frames and Best by are switched
off where the reference does not need them.

The list Files, New images, Files and new images says what the run makes:

| Choice | Result |
|---|---|
| Files | the data files in the output folder |
| New images | an open, unsaved image of each frame that was normalised; no files |
| Files and new images | both |

Integration needs the files. The images are there to look at. The field Suffix, which names the normalised
frames, can be used with new images or with Normalised frames on. If you add open images to an empty list and
no output folder is set, the list changes to New images.

**Normalise** starts the run. If something is missing, a line in the window says what. After the run the list
shows for each frame:

- **Star signal**: the measure of the frame against the highest one, at most 1. The heading follows Best by.
  With Best frames integrated an asterisk after the name marks the frames that made the reference. With a
  reference from a file the frames are not ranked, and the column stays empty.
- **Scale**: the brightness scale at the middle of the frame, how much it changes across the frame, and the
  aperture correction if one was applied.
- **Stars**: the stars the scale comes from.
- **Offsets**: the range of the offsets.
- **Outliers**: the share of the frame that was left out of its background.
- **Status**: `normalised`, `invalid` or `failed`, with the reason as the tooltip.

A summary, a line for each frame and the warnings go to the console. Cancel, or closing the window, which
asks first, stops the run; the files written stay and are complete.

The window keeps its options, a reference file, the suffix and the output folder for the next time, but not the
choice between files and new images, nor an open image as the reference. Keep as Icon stores all of them, with
the frames, on the workspace.

**In Integration** the section Local Normalisation takes the data: choose their folder, or that they lie beside
the frames. Two switches say whether they apply to the rejection and to the result.

## Frames and files

**Frames.** The frames must be registered. All must have the size and the channels of the first one that can be
read, and be at least twice the scale wide and high.

**Data files.** `input.xisf` gives `input.sbnorm` in the output folder. The file holds the brightness scale and
the offsets, not the image; [Local normalisation files](../formats/local-normalisation.md) describes it. Each
file also names its reference by a digest of its samples. Integration refuses frames that were normalised to
different references. A second digest, of samples of the frame itself, lets Integration warn if the frame was
registered or calibrated again since.

**Normalised frames.** With `normalised_frames` each frame that was normalised is also written with the map
applied: `input_n.xisf`. A camera raw file gives a FITS file. A HISTORY entry names the scale and the
reference. These frames are there to look at: Integration takes the registered frames as they were, with their data files.

**The reference.** `save_reference` writes the reference used into the output folder as
`local_normalisation_reference.fits`. A HISTORY entry says how it was made. The command, Python and the MCP
server take any file name for it, but never one of the frames, not even with `overwrite`.

**Existing files.** Without `overwrite` a frame fails if a file it is to write exists, and an existing reference
file stops the run. A file is written under a temporary name and renamed when it is complete. If the normalised
frame cannot be written, the data file of an earlier run stays; if the data file cannot be put in its place,
the normalised frame of an earlier run stays too. A normalised frame of an earlier run is not removed when a
later run writes only data files or marks the frame invalid, so it can be out of date. The run then warns and
names the file, if it has the suffix that is set now.

## Parameters

<!-- BEGIN GENERATED PARAMETERS local_normalisation -->

`starbench-cli preprocess --set local_normalisation.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Reference | `reference` | Reference | one of `best_frames`, `best_frame`, `file` | `best_frames` | | What the frames are brought to. Its gradients are those of the result.<br>`best_frames` (Best frames integrated): an integration of the best frames by the measure below: a third of them, at least 3, at most the number below; little noise.<br>`best_frame` (Best frame): the best frame by the measure below.<br>`file` (File): the image named below, such as a frame set as the reference or an integration with its gradient removed. |
| Most frames | `reference_frames` | Reference | whole number from 3 to 1000 | `20` | `reference` is `best_frames` | At most this many of the best frames make the reference. |
| Best by | `reference_criterion` | Reference | one of `star_signal`, `psf_signal_weight`, `stars` | `star_signal` | `reference` is `best_frames` or `best_frame` | How the frames are ranked for the reference.<br>`star_signal` (Star signal): the light of the stars and how concentrated it is, against the noise and the background.<br>`psf_signal_weight` (PSF signal weight): the light of the stars inside their fitted profiles, as Integration's weights by the PSF signal judge it; slower.<br>`stars` (Stars): the number of stars: the clearest sky. |
| Scale | `scale` | Model | one of `32`, `48`, `64`, `96`, `128`, `192`, `256`, `384`, `512`, `768`, `1024`, `1536`, `2048`, `3072`, `4096`, `6144`, `8192` | `1024` | | Structures of the frames larger than this follow the reference: the gradients of the sky. Smaller ones, such as satellite trails, stay for the rejection of Integration to judge. Smaller scales follow the reference more closely but take more of the frames' own structures with them.<br>`32` (32 px): structures larger than 32 pixels follow the reference.<br>`48` (48 px): structures larger than 48 pixels follow the reference.<br>`64` (64 px): structures larger than 64 pixels follow the reference.<br>`96` (96 px): structures larger than 96 pixels follow the reference.<br>`128` (128 px): structures larger than 128 pixels follow the reference.<br>`192` (192 px): structures larger than 192 pixels follow the reference.<br>`256` (256 px): structures larger than 256 pixels follow the reference.<br>`384` (384 px): structures larger than 384 pixels follow the reference.<br>`512` (512 px): structures larger than 512 pixels follow the reference.<br>`768` (768 px): structures larger than 768 pixels follow the reference.<br>`1024` (1024 px): structures larger than 1024 pixels follow the reference.<br>`1536` (1536 px): structures larger than 1536 pixels follow the reference.<br>`2048` (2048 px): structures larger than 2048 pixels follow the reference.<br>`3072` (3072 px): structures larger than 3072 pixels follow the reference.<br>`4096` (4096 px): structures larger than 4096 pixels follow the reference.<br>`6144` (6144 px): structures larger than 6144 pixels follow the reference.<br>`8192` (8192 px): structures larger than 8192 pixels follow the reference. |
| Nodes per scale | `samples_per_scale` | Model | whole number from 1 to 32 | `8` | | Nodes of the smooth surface of the offsets per scale length. |
| Match brightness | `match_brightness` | Model | `true` or `false` | `true` | | Scales each frame so that its stars are as bright as the reference's, with a scale that changes evenly across the frame where its stars show such a change, as under a gradient of transparency; off keeps the scale at 1, offsets only. |
| Reject outliers | `outlier_rejection` | Outliers | `true` or `false` | `true` | | Leaves structures out of a frame's background that the reference does not show, such as satellite trails, planes and clouds, so that they do not bend the frame's offsets. |
| Frame limit | `frame_threshold` | Outliers | real number from 0.5 to 50 σ | `3.2` σ | | With outlier rejection: a structure counts when it stands this many noise widths above the frame's background. |
| Reference limit | `reference_threshold` | Outliers | real number from 0.5 to 50 σ | `3` σ | | With outlier rejection: and when the reference stands less than this many noise widths above its own background there. |
| Hot pixel radius | `hot_pixel_radius` | Outliers | whole number from 0 to 4 px | `2` px | | With outlier rejection: a structure that a median filter of this radius removes, a hot pixel, is no outlier; 0 for none. |
| Faintest star | `faintest_star_snr` | Stars | real number from 1 to 1000 | `40` | | The signal to noise ratio a star needs in the frame and in the reference to count for the brightness scale. |
| Rejection limit | `rejection_limit` | Stars | real number from 0.01 to 1 | `0.3` | | Limit of the robust Chauvenet rejection of the stars' flux ratios: larger rejects more. |
| Aperture | `growth` | Stars | real number from 0.55 to 2.7 | `1` | | The radius of the photometry in half widths of the stars at a tenth of their maximum. The brightness scale is corrected for the light outside it, measured on single stars in a wider aperture. |
| Most stars | `most_stars` | Stars | whole number from 1 to 1000000 | `24576` | | At most this many of the brightest stars. |
| Saturation | `saturation` | Stars | real number from 0.01 to 1 | `0.75` | | Stars with a pixel above this share of the brightest sample do not count. |
| Least stars | `least_stars` | Stars | whole number from 3 to 1000 | `10` | | A frame needs this many star ratios for its brightness scale. |
| Without a scale | `unmeasured_scale` | Stars | one of `skip`, `mark_invalid`, `offsets_only` | `skip` | | What happens to a frame whose brightness scale cannot be measured, such as a frame in cloud.<br>`skip` (Skip): no data file; Integration then stops at the frame, and Preprocessing leaves it out with a warning, unless Integration may fall back to the global normalisation.<br>`mark_invalid` (Mark invalid): a data file marked invalid; Integration leaves the frame out.<br>`offsets_only` (Offsets only): the scale is set to 1, the offsets are fitted. |
| Lowest | `lowest_usable` | Samples | real number from 0 to 1 | `4.5E-05` | | Samples at or below this take no part, such as edges of 0 around registered frames; Star Alignment writes NaN there. |
| Highest | `highest_usable` | Samples | real number from 0 to 1 | `0.85` | | Samples at or above this take no part, such as the cores of bright stars. |
| Sample spacing | `fill_spacing` | Samples | whole number from 8 to 64 px | `32` px | | Pixels between the samples of the background. |
| Normalised frames | `normalised_frames` | Outputs | `true` or `false` | `false` | | Also writes each frame normalised into the output folder, named with the suffix below, to look at; Integration needs only the data files. |
| Limit to 0 to 1 | `truncate` | Outputs | `true` or `false` | `true` | | Limits the normalised frames to 0 to 1. |
| Save the reference | `save_reference` | Outputs | `true` or `false` | `false` | | Saves the reference used into the output folder as local_normalisation_reference.fits. |
| Replace files | `overwrite` | Outputs | `true` or `false` | `false` | | Replaces data files and normalised frames that exist; without it a frame whose file exists fails. A frame is never replaced. |

<!-- END GENERATED PARAMETERS local_normalisation -->

A ratio is dropped if the number of ratios to be expected that far out is below `rejection_limit`, see
[leaving out odd ratios](../methods/normalisation-model.md#leaving-out-odd-ratios).

The window starts with the values of the table and then keeps the options you last used. The commands
differ from the table in these points:

| | `starbench-cli normalise` | `starbench-cli preprocess` |
|---|---|---|
| Whether it runs | | off in the preset Quick, on in Balanced and Thorough |
| `reference` | `--reference` takes `best_frames`, `best_frame` or the path of an image | `file` is refused, because an arrangement names no file for it |
| `reference_criterion` | `--best-by` | |
| `scale` | any number from 32 to 8192; the nearest value of the table is taken | lowered with a warning to the largest that fits the frames; without one that fits the step is left out with a warning |
| `match_brightness`, `outlier_rejection`, `truncate` | `--no-brightness`, `--no-outlier-rejection` and `--no-truncate` switch them off | |
| `lowest_usable`, `highest_usable` | `--lowest`, `--highest` | |
| `faintest_star_snr` | `--faintest-snr` | |
| `unmeasured_scale` | `--unmeasured` | with `skip` the light is left out of the stack with a warning, unless Integration has `local_fallback` |
| `save_reference` | `--write-reference <file>` | |
| `overwrite` | | no effect; the option `--existing` of the run decides |
| Suffix | `--suffix` | always `_n` |

Preprocessing normalises the lights of each stack for themselves and keeps the data in the folder `normalised`.
If two lights of a stack have the same name, the data lie beside the registered lights.

## Method

1. The frames are ranked by `reference_criterion`. With a reference from a file this step is left out.
2. The reference is integrated from the best frames, taken from the best frame or loaded
   (`compute_local_normalisation`).
3. The background of the reference is measured (`model_plane`), and its stars are found and measured
   (`measure_own_star_fluxes`).
4. For each frame the brightness scale is measured from the stars it shares with the reference
   (`brightness_scale`) and corrected for the light outside the circle of the measurement
   (`aperture_correction`).
5. The background of the frame is measured, a second time without its outliers if it has any (`model_plane`,
   `outlier_mask`), and gives the offsets at the nodes (`offset_nodes`).
6. The files are written.

Code: `engine/src/frames/local_normalisation.cpp`, functions `compute_local_normalisation`, `model_plane`,
`brightness_scale` and `aperture_correction`; `engine/src/frames/normalisation_model.cpp`, functions
`outlier_mask` and `offset_nodes`; `engine/src/spectra/star_photometry.cpp`, function
`measure_own_star_fluxes`.

## Mathematics

Each sample $v$ becomes $k(x, y) (v - C) + B(x, y)$. The scale $k$ is one number or a plane over the frame, $B$
a smooth surface. [Normalisation model](../methods/normalisation-model.md#the-local-map) gives this map and how
its parts are measured, for each channel on its own. The parameters enter there as follows:

| Parameter | Where | Symbol |
|---|---|---|
| `scale`, `samples_per_scale` | [the background](../methods/normalisation-model.md#the-background-of-a-frame) | $S$, $q$ |
| `lowest_usable`, `highest_usable`, `fill_spacing` | the same, steps 1 and 2 | named there |
| `frame_threshold`, `reference_threshold`, `hot_pixel_radius` | [what the frame alone shows](../methods/normalisation-model.md#what-the-frame-alone-shows) | $\tau_T$, $\tau_R$, named there |
| `growth`, `most_stars`, `saturation`, `faintest_star_snr` | [the brightness scale](../methods/normalisation-model.md#the-brightness-scale-from-the-stars) | $G$, the others named there |
| `rejection_limit` | [leaving out odd ratios](../methods/normalisation-model.md#leaving-out-odd-ratios) | $\lambda$ |
| `least_stars` | [a slope across the frame](../methods/normalisation-model.md#a-slope-across-the-frame) | named there |

Particular to this procedure are the reference and two numbers of the report.

| Symbol | Meaning |
|---|---|
| $v$, $C$ | A sample of the frame, and a constant taken off it, which is 0 in the data Starbench makes |
| $k(x, y)$, $B(x, y)$ | Brightness scale and offset at the position $x$, $y$ |
| $N$ | Number of frames that were ranked |
| $N_{\max}$ | The parameter `reference_frames` |
| $n$ | Number of frames in the reference |
| $W$, $H$ | Width and height of the frame in pixels |
| $k_c$, $g_x$, $g_y$ | Brightness scale at the middle of the frame, and its change per pixel along the rows and down the columns |
| $\Delta_k$ | Change of the brightness scale across the frame |
| $M$, $\omega$ | Number of samples left out as outliers in one channel, and their share |

### The reference from the best frames

$$
n = \min \left( N, \thinspace \max \left( 3, \thinspace
\min \left( \left\lceil \frac{N}{3} \right\rceil, N_{\max} \right) \right) \right)
$$

Code: `engine/src/frames/local_normalisation.cpp`, function `compute_local_normalisation`.
Starbench's choice: several frames carry less noise and fewer gradients of their own into the reference than one,
and what the reference shows at large scales, every normalised frame shows too. For the third and the limits of
3 and $N_{\max}$ the code gives no reason.

So 12 frames give a reference of 4, and from 58 frames on it holds 20 at the default. The frames are ranked by
one of three measures:

- `star_signal`: the [star signal](../methods/frame-weights.md#star-signal), which rises with the light of the
  stars and how concentrated it is, and falls with noise and a bright sky.
- `psf_signal_weight`: the [PSF signal weight](../methods/frame-weights.md#the-two-weights) of Integration. It
  fits a profile to every star and so takes longer.
- `stars`: the number of stars the star signal measures, which points to the clearest sky.

Each measure is taken against the best frame and averaged over the channels, as
[Star signal](../methods/frame-weights.md#star-signal) describes. Of equal frames the earlier one ranks first.

The $n$ frames are averaged with [noise weights](../methods/frame-weights.md#noise-and-spread) and the
[normalisation](../methods/normalisation-model.md#one-set-of-numbers-per-frame) `additive`. The best frame is
their reference. Outliers are left out by a [rejection](../methods/pixel-rejection.md) that depends on $n$:

| $n$ | Rejection |
|---|---|
| 1 or 2 | none |
| 3 to 5 | min/max |
| 6 or more | winsorised sigma clipping |

Code: `engine/src/frames/local_normalisation.cpp`, functions `compute_local_normalisation` and `rejection_for`.
Starbench's choice: with offsets alone the stars of the reference stay as bright as in the frames. A scale from
the spread of the samples would follow the noise of a frame as much as its brightness. Plain sigma clipping would
leave a single trail in a reference of 6 to 9 frames
([Automatic choice](../methods/pixel-rejection.md#automatic-choice)).

If only one frame could be ranked, it is the reference as it is.

### The change across the frame

$$
\Delta_k = \frac{\lvert g_x \rvert W + \lvert g_y \rvert H}{k_c}
$$

Code: `engine/src/frames/local_normalisation.cpp`, function `brightness_change`.
Starbench's derivation: the difference of the plane $k$ between the two opposite corners where it is largest and
smallest, as a share of $k$ at the middle.

It is 0 where one scale holds for the whole frame. A large value points to cloud, or to a frame taken low over
the horizon.

### The share of outliers

$$
\omega = \frac{M}{W H}
$$

Code: `engine/src/frames/local_normalisation.cpp`, function `compute_local_normalisation`.
Starbench's choice: the code gives no reason.

## Edge cases, NaN and colour

**What stops the run:**

- the list is empty, or no frame can be read,
- an option is out of its range, or `lowest_usable` is not below `highest_usable`,
- the suffix is empty or holds a folder separator, if normalised frames or new images are made,
- two frames would write the same file, or a file, the reference to be saved included, would replace a frame
  or the file the reference is read from; links to folders are followed,
- the output folder cannot be made, or none is given for the files of open images; the window asks for a
  folder whenever it writes files,
- the frames are smaller than twice the scale; the message names one that fits, if there is one,
- the reference cannot be integrated or read, has another size or other channels than the frames, or has no
  usable sample,
- the reference is to be saved, and its file exists without `overwrite` or cannot be written.

**What makes a single frame fail:** it cannot be read, has another size, has no usable sample, a file it is to
write exists or cannot be written, or its brightness scale cannot be measured (with `skip`, see below). The
others go on.

**Brightness scale not measured.** This happens where fewer than `least_stars` ratios are left or the scale lies
outside 0.05 to 20, as in a frame through cloud. One channel is enough. `unmeasured_scale` decides:

| `unmeasured_scale` | Take it if | What happens |
|---|---|---|
| `skip` | you want to look at such frames | The frame fails and gets no data. Unless `local_fallback` is on, Integration run on its own then stops, and Preprocessing leaves the light out |
| `mark_invalid` | such frames are not to be stacked | The data are marked invalid, no normalised frame is written, and Integration leaves the frame out. It stops if the frame is its marked reference, or if no frame has valid data |
| `offsets_only` | the stars are few, but the sky is clear | $k$ is 1 in all channels, the offsets are measured, and the run warns |

With `match_brightness` off no stars are needed and $k$ is 1 for every frame.

**Warnings.**

- The reference has fewer usable stars than `least_stars`. The scale of every frame then fails.
- The scale of a frame is not corrected for the light outside the circle: fewer than 10 single stars, single
  stars that are fewer than 20 % of those bright enough, or a correction beyond 1.1 or below 1/1.1. The frame
  is still normalised. Crowded fields cause this in many frames; if at least 3 frames, and more than half of
  those that did not fail, have too few single stars, the run says so once. See
  [the light outside the circle](../methods/normalisation-model.md#the-light-outside-the-circle).
- A file named as a normalised frame lies beside data written now, and this run did not write it. It can be of an
  earlier run. The warning names it, and nothing is removed.

Preprocessing puts them into the report of the step, those of a single frame with its name.

**NaN, infinity and 0** take no part in the measurement. In the normalised frames they stay as they are; a sample
of exactly 0 counts as a place without data.

**Values outside 0 to 1.** A normalised sample can fall outside. `truncate` limits the normalised frames to 0 to
1. The data files are not affected.

**Colour.** Every channel has a scale and offsets of its own, so a gradient with a colour is matched too.

[Normalisation model](../methods/normalisation-model.md#accuracy) says how exact scale and offsets are, and how
much of a structure follows the reference by its size.

## GPU

A device combines the best frames into the reference (`best_frames`), with the same kernel as
[Integration](integration.md) and the same bits as the CPU. The window, the MCP tool and Preprocessing take the
device of the Device menu, the command takes `--device`, and Python takes `device`. Everything else, the
ranking, stars, backgrounds and offsets, runs on the CPU, and with another reference nothing is left for the
device. The report says how many rows the device combined, or why the CPU did.
`tests/preprocessing_run_test.cpp` compares the data files of a run on the GPU with those of the CPU byte for
byte. See [GPU exactness](../methods/gpu-exactness.md#combining-frames).

On the CPU the data files are the same bit for bit for any number of threads and any memory limit
(`tests/local_normalisation_test.cpp`).

## From the command line and Python

- `starbench-cli normalise normalised input.xisf input_2.xisf input_3.xisf` writes the data files into the folder
  `normalised`, and `starbench-cli integrate` takes them with `--local-normalisation normalised`; see
  [Command line](../cli.md). The exit code is 3 if some frames were not normalised.
- `starbench.normalise_frames_locally(["input.xisf", "input_2.xisf", "input_3.xisf"], "normalised")` does the same
  and returns a report; see [Python](../python.md).
- `starbench.apply_local_normalisation(image, "normalised/input.sbnorm")` applies the data to an image in memory,
  and `starbench.measure_star_signal(image)` measures its star signal.

## Sources

The sources of the map, the backgrounds, the star ratios and the aperture correction stand under
[Normalisation model](../methods/normalisation-model.md#sources), those of the star signal under
[Frame weights](../methods/frame-weights.md#sources).

The method follows the published description of the kind of local normalisation that image
integration uses in amateur astronomy: a per-pixel linear map with a constant scale from star
photometry and an offset surface from multiscale median backgrounds, interpolated by a cubic
B-spline, with robust Chauvenet rejection of the star ratios (J. Conejero, E. L. Radice and R.
Sartori, "New Image Weighting Algorithms in PixInsight", PixInsight Reference Documentation,
Pleiades Astrophoto 2022, https://pixinsight.com/doc/docs/ImageWeighting/ImageWeighting.html,
on star-signal weights; the class reference of LocalNormalizationData in the PCL documentation
of PixInsight, Pleiades Astrophoto,
https://pixinsight.com/developer/pcl/doc/html/classpcl_1_1LocalNormalizationData.html, for the
form of the map).

[Bramich et al.](https://arxiv.org/abs/1210.2926) discuss spatial variation
in the brightness scale and sky background. [Landmann, sections C6–C7][landmann] describes
forming a reference from selected registered frames and applying the maps at rejection and
combination.

[landmann]: https://sh-cosmiccanvas.s3.us-west-2.amazonaws.com/Resources/20231210_PreprocessingOfRawImageDataWithPixInsight.pdf#page=29

## See also

- [Star Alignment](star_alignment.md), the step before
- [Integration](integration.md), which applies the data
- [Preprocessing](preprocess.md), which runs all steps
- [Local normalisation files](../formats/local-normalisation.md)
- [Normalisation model](../methods/normalisation-model.md) and [Frame weights](../methods/frame-weights.md)
