<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Colour Balance

`colour_balance` · Menu: Colour · Linear data: yes · GPU: bit-equal, fast variant

Colour Balance makes an image warmer, cooler or less green. It multiplies the red, the green and the
blue channel each by a factor you set: the manual white balance.

## When to use it

- The colours are off as a whole: the camera records more green than red and blue, or a filter dims
  one channel.
- Stars that should be white look tinted.
- Use it on the linear image, before the stretch. After a stretch the samples no longer grow in step
  with the light, so one factor no longer corrects dark and bright parts alike.
- Only the sky background has a tint: use [Neutral Background](neutral_background.md), which works on
  the level of the background.
- You want the colours from measured stars instead of by eye: use
  [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md).

## In the program

The window has the three factors and the switch **Keep brightness**. The preview computes the whole
image; a reduced version may appear first. The process can also be an adjustment layer (Layer › New
Adjustment Layer), so that you can change the factors later.

## Parameters

<!-- BEGIN GENERATED PARAMETERS colour_balance -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Red | `red` | real number from 0.01 to 100 | `1` | Factor for the red channel. Above 1 makes the image redder, below 1 less red. 1 leaves the channel as it is. |
| Green | `green` | real number from 0.01 to 100 | `1` | Factor for the green channel. Below 1 removes a green tint, which many colour cameras give. 1 leaves the channel as it is. |
| Blue | `blue` | real number from 0.01 to 100 | `1` | Factor for the blue channel. Above 1 makes the image bluer, below 1 warmer. 1 leaves the channel as it is. |
| Keep brightness | `keep_brightness` | `true` or `false` | `false` | On: the factors are scaled together so that their mean is 1, which changes only the colour and keeps the brightness of grey pixels. Off: the factors are used as given, so raising one also brightens the image. |

<!-- END GENERATED PARAMETERS colour_balance -->

Typical factors lie between 0.5 and 2. With `keep_brightness` on, only the ratios of the factors
count: 2, 1, 1 gives the same image as 4, 2, 2.

## Method

1. The factor of each channel is taken from the parameters. With `keep_brightness` on, all are divided
   by their mean.

   Code: `engine/src/processes/colour_balance.cpp`, function `factors_for`.

2. Every sample is multiplied by the factor of its channel. A channel whose factor is exactly 1 is
   copied.

   Code: `engine/src/processes/colour_balance.cpp`, type `ColourBalance`, function `compute`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $v$, $v'$ | a sample before and after the process |
| $c$ | the channel: red, green or blue |
| $g_c$ | the factor set for the channel: `red`, `green` or `blue` |
| $f_c$ | the factor that is applied |
| $n$ | number of channels with a factor: 3, or 2 for an image with two channels |

$$
v' = f_c \thinspace v
$$

Code: `engine/src/processes/colour_balance.cpp`, type `ColourBalance`, function `compute`.
Source: [S1].

With `keep_brightness` off, $f_c = g_c$. With it on:

$$
f_c = \frac{g_c}{\frac{1}{n} \sum_j g_j}
$$

Code: `engine/src/processes/colour_balance.cpp`, function `factors_for`.
Starbench's choice: a grey pixel keeps the mean of its channels, the measure of brightness that
[Arcsinh Stretch](arcsinh_stretch.md) uses as well.

The mean of the $f_c$ is then 1, so a pixel with the same value $v$ in all channels has the mean $v$
afterwards. The mean of a coloured pixel can change, and so can the luminance, which weights green
more than red and blue.

The product is computed in double precision and rounded once to a 32-bit float. The step is shared with
other processes; see
[Factor and offset for each channel](../methods/small-building-blocks.md#factor-and-offset-for-each-channel).

## Edge cases, NaN and colour

- NaN: stays NaN. Infinite values stay infinite.
- Values outside 0 to 1: nothing is clipped. A strengthened channel may go above 1; it is clipped only
  by a later step, such as a stretch, or when the image is saved as integers.
- Colour, alpha and further channels: a mono image stays as it is. An image with two channels uses Red
  and Green. Channels after the third stay as they are.
- Selection and mask: a selection mixes the new sample with the old one by its weight. A mask has one
  channel, so the process leaves it as it is.
- Header: the process changes how much light a sample stands for. The keywords of a
  [Flux Calibration](flux_calibration.md) are therefore removed.

## GPU

<!-- BEGIN GENERATED GPU colour_balance -->

The process has a reference path for a GPU device. Its result equals the CPU result bit for bit; every NaN counts as equal to every other NaN.

The process has a fast variant for a GPU device, which computes in 32-bit floating point. For input samples from 0 to 1, its result differs from the CPU result by at most 2E-06 in every finite sample. Input samples outside that range may give larger differences, in proportion to their size. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU colour_balance -->

The page [GPU exactness](../methods/gpu-exactness.md) says when the program takes which path. The preview
on a GPU device uses the fast variant, and Apply the reference path. If a channel's factor is above 4, the
fast variant hands the whole image to the reference path. With `keep_brightness` on, no factor reaches 3.

The bound of the fast variant follows from the rounding of the factor, of the product and of an offset,
which Neutral Background needs and which is 0 here, for factors up to 4. The analysis stands at the top of
`engine/src/processes/channel_scale_fast.comp`.
`tests/exact_gpu_processes_test.cpp` compares the bits of the reference path, and
`tests/fast_gpu_processes_test.cpp` checks the fast variant.

## From the command line and Python

- `starbench-cli apply colour_balance input.xisf output.xisf --red 1.3 --blue 1.1 --keep-brightness true`;
  see [Command line](../cli.md).
- `starbench.colour_balance(image, red=1.3, blue=1.1, keep_brightness=True)`; see
  [Python](../python.md). The image is changed in place.

## Sources

- [S1] G. Wyszecki and W. S. Stiles, "Color Science", 2nd ed., Wiley 1982, the treatment of chromatic
  adaptation. Used for: a factor for each channel, the von Kries coefficient rule.

## See also

- [Neutral Background](neutral_background.md), for a grey sky
- [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md), for factors
  measured from stars
- [SCNR](green_cast_removal.md), for a green cast that remains after the balance
- [Saturation](saturation.md), for stronger or weaker colours after the stretch
