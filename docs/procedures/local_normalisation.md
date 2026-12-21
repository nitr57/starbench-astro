<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Local Normalisation

This page is not written yet.

`local_normalisation` · Menu: Preprocessing · Command: not written yet · GPU: not written yet

## When to use it

## In the program

## Frames and files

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
| Rejection limit | `rejection_limit` | Stars | real number from 0.01 to 1 | `0.3` | | Limit of the robust Chauvenet rejection of the stars' flux ratios: smaller rejects more. |
| Aperture | `growth` | Stars | real number from 0.55 to 2.7 | `1` | | The radius of the photometry in half widths of the stars at a tenth of their maximum. The brightness scale is corrected for the light outside it, measured on single stars in a wider aperture. |
| Most stars | `most_stars` | Stars | whole number from 1 to 1000000 | `24576` | | At most this many of the brightest stars. |
| Saturation | `saturation` | Stars | real number from 0.01 to 1 | `0.75` | | Stars with a pixel above this share of the brightest sample do not count. |
| Least stars | `least_stars` | Stars | whole number from 3 to 1000 | `10` | | A frame needs this many star ratios for its brightness scale. |
| Without a scale | `unmeasured_scale` | Stars | one of `skip`, `mark_invalid`, `offsets_only` | `skip` | | What happens to a frame whose brightness scale cannot be measured, such as a frame in cloud.<br>`skip` (Skip): no data file; Integration then stops at the frame unless it may fall back to the global normalisation.<br>`mark_invalid` (Mark invalid): a data file marked invalid; Integration leaves the frame out.<br>`offsets_only` (Offsets only): the scale is set to 1, the offsets are fitted. |
| Lowest | `lowest_usable` | Samples | real number from 0 to 1 | `4.5E-05` | | Samples at or below this take no part, such as the black edges of registered frames. |
| Highest | `highest_usable` | Samples | real number from 0 to 1 | `0.85` | | Samples at or above this take no part, such as the cores of bright stars. |
| Sample spacing | `fill_spacing` | Samples | whole number from 8 to 64 px | `32` px | | Pixels between the samples of the background. |
| Normalised frames | `normalised_frames` | Outputs | `true` or `false` | `false` | | Also writes each frame normalised into the output folder, named with the suffix below, to look at; Integration needs only the data files. |
| Limit to 0 to 1 | `truncate` | Outputs | `true` or `false` | `true` | | Limits the normalised frames to 0 to 1. |
| Save the reference | `save_reference` | Outputs | `true` or `false` | `false` | | Saves the reference used into the output folder as local_normalisation_reference.fits. |
| Replace files | `overwrite` | Outputs | `true` or `false` | `false` | | Replaces data files and normalised frames that exist; without it a frame whose file exists fails. A frame is never replaced. |

<!-- END GENERATED PARAMETERS local_normalisation -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

## See also
