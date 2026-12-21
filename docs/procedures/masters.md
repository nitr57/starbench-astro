<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Masters

This page is not written yet.

`masters` · Menu: not written yet · Command: not written yet · GPU: not written yet

## When to use it

## In the program

## Frames and files

## Parameters

<!-- BEGIN GENERATED PARAMETERS masters -->

`starbench-cli preprocess --set masters.<identifier>=<value>` takes these identifiers and values. The defaults are those of the settings themselves: a window, the presets of Preprocessing and the command of its own on the command line can start from others, and that command can name its options differently.

| Parameter | Identifier | Section | Type and values | Default | Meaning |
|---|---|---|---|---|---|
| Rejection | `rejection` | | one of `automatic`, `none`, `min_max`, `percentile_clipping`, `sigma_clipping`, `robust_sigma_clipping`, `winsorised_sigma_clipping` | `automatic` | How samples that stand apart from the others of their pixel, such as hot pixels and satellite trails, are left out before the mean.<br>`automatic` (Automatic): by the number of frames: none for 1 or 2, for 3 to 5 percentile clipping for flats and min/max for bias and dark frames, robust sigma clipping for 6 to 9, winsorised sigma clipping from 10.<br>`none` (None): every sample counts.<br>`min_max` (Min/max): leaves out the lowest and the highest samples of each pixel.<br>`percentile_clipping` (Percentile clipping): leaves out samples further from the median than a share of it; suits few frames far above zero, such as flats.<br>`sigma_clipping` (Sigma clipping): leaves out samples beyond the limits around the median, in standard deviations, while some are left out; finds outliers from about 20 frames.<br>`robust_sigma_clipping` (Robust sigma clipping): sigma clipping with the median absolute deviation as the spread: finds outliers among few frames, but leaves out more good samples.<br>`winsorised_sigma_clipping` (Winsorised sigma clipping): as robust sigma clipping, with a centre and spread that outliers move less; best from about 10 frames. |
| Scale Bayer sites separately | `cfa_sites` | Flats | `true` or `false` | `true` | Scale each of the four positions in a Bayer flat to the median of that position in the first flat. Keeps changes in the colour of the illumination out of the rejection. |
| Large-scale rejection | `large_scale_flats` | Flats | `true` or `false` | `false` | In flats, extend groups of rejected bright or dark pixels to cover their edges. Uses a second pass on the CPU. |
| Low limit | `sigma_low` | Fine tuning | real number from 0.5 to 10 σ | `4` σ | Sigma clipping: samples further below the centre than this many robust standard deviations are left out. |
| High limit | `sigma_high` | Fine tuning | real number from 0.5 to 10 σ | `3` σ | Sigma clipping: samples further above the centre than this many robust standard deviations are left out. |
| Lowest left out | `min_max_low` | Fine tuning | whole number from 0 to 20 | `1` | Min/max: how many of the lowest samples of each pixel are left out. |
| Highest left out | `min_max_high` | Fine tuning | whole number from 0 to 20 | `1` | Min/max: how many of the highest samples of each pixel are left out. |
| Low share | `percentile_low` | Fine tuning | real number from 0 to 1 | `0.2` | Percentile clipping: samples further below the median than this share of it are left out. |
| High share | `percentile_high` | Fine tuning | real number from 0 to 1 | `0.1` | Percentile clipping: samples further above the median than this share of it are left out. |

<!-- END GENERATED PARAMETERS masters -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

## See also
