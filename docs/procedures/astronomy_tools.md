<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Astronomy tools

The menu Astronomy holds tools that answer a question about your images or make a new image from
several. None of them changes the images you give it: results open as new, unsaved images.

## When to use it

| Your question or aim | Tool |
|---|---|
| How do two images, or two versions of one, differ to the eye? | [Live Comparison](#live-comparison) |
| Did a step lower the noise, widen the stars or clip pixels? | [Image Quality Monitor](#image-quality-monitor) |
| What would more exposure time bring? | [Exposure Analysis](#exposure-analysis) |
| How would the image look under another sky background? | [Light Pollution Simulator](#light-pollution-simulator) |
| Which colours suit my narrowband images? | [Narrowband Studio](#narrowband-studio) |
| How do I get back the burnt-out core from a short exposure? | [HDR Composition](#hdr-composition) |
| How do I remove coloured rims from stars that differ in width between the channels? | [PSF Matching](#psf-matching) |
| Is a faint structure real, that is, in both halves of my frames? | [Split Stack](#split-stack) |
| How do I get a sharp comet and sharp stars? | [Comet Stacking](#comet-stacking) |
| Did a star become brighter or fainter between two images? | [Astro Detective](#astro-detective) |

Narrowband Studio, HDR Composition, PSF Matching and Split Stack want registered images: use [Star
Alignment](star_alignment.md) first. Comet Stacking wants frames registered on the stars. Astro
Detective aligns its two images itself. HDR Composition and Astro Detective are made for linear
images.

## In the program

Each entry of the menu Astronomy opens one window. Choosing it again brings that window back. Live
Comparison is also in the menu View, and Narrowband Studio in File › Channels.

### Live Comparison

Choose the images Left and Right; they need the same width and height. **Split View** shows both with
a divider that you drag or move with the arrow keys. **Display Difference** shows where the displayed
colours differ; black means that they look the same. Both sides follow the same pan and zoom, and each
keeps the display stretch of its own window. Masks and selections are not shown. To compare with a
snapshot, open it as an image first. For the difference of the samples themselves use [Pixel
Math](../processes/pixel_math.md).

### Image Quality Monitor

It shows noise, median star width and the share of clipped pixels of the active image beside a
reference. The reference is the first measurement of the image. Change the image or run a full
preview, and the current values follow; the quick preview is not measured. **Difference** is current
minus reference, green where the value fell and red where it rose. For clipped pixels it is in
percentage points, so images of different sizes can be compared.

The button **Use current measurements as reference** sets a new reference. With **Lock reference when
switching images** the reference stays while you activate another image, also after its own image is
closed; the button is greyed out as long as the lock is on. Remove the tick to compare within the
active image again. Compare noise and star width only between images of the same pixel scale and
stretch.

### Exposure Analysis

Enter the total exposure time, or press **Read time from active image**. The window then shows how
much the signal-to-noise ratio gains from an additional time, and how much extra time a wanted gain
takes. If the header does not say clearly what the total is, the window asks you to enter it.

The time is read from `TEXPTIME`, or for a single frame from `EXPTIME` or `EXPOSURE`. A header that
records a stack without `TEXPTIME` gives no time. Nor does one without `TEXPTIME` whose `EXPTIME`
and `EXPOSURE` differ.

### Light Pollution Simulator

It fits a smooth sky background to each channel of a reduced copy of the active image and lets you
change its parts from 0 to 200 %: horizontal slope, vertical slope, curvature and mean sky. At 100 % a
part is unchanged, at 0 % it is removed. **Show fitted sky only** shows the background alone, where
you can see whether a nebula or vignetting went into the fit. The simulation cannot tell what caused
the background, and it does not simulate noise. Press **Measure active image** again after a change of
the image or of its display stretch. Nothing is written into the image.

### Narrowband Studio

Choose the images for H-alpha, O III and S II. Four preset palettes (SHO, HSO, HOO and H[HO]O) appear
beside your own mix; click one to start from it. Each line has a hue, a saturation and a strength.
**Normalise lines automatically** scales the brighter lines down to the faintest. An RGB image of the
stars becomes a layer of its own over the result, which you can change later. **Create Image** makes
the result in full size. **Save Palette…** keeps the mix as a `.sbpalette` file, which holds the
settings and no paths of images, and **Load Palette…** brings it back.

### HDR Composition

Choose a long and a short exposure of the same size, both linear. **Start blending** is the level at
which the result begins to change over from the long to the short exposure, 0.75 by default. From the
level of **Use short exposure only** on, 0.95 by default, it is the short one alone. Check that the
short exposure still shows detail in the brightest cores.

### PSF Matching

It blurs the sharper channels of an RGB image until the stars of all three are as wide as in the
broadest. You lose some resolution and get stars without coloured rims. Every channel needs at least
three usable stars.

### Split Stack

Give at least two registered frames on the same brightness scale. The tool averages the first, third,
fifth and so on, and separately the second, fourth and so on, and opens both means and their
difference. Look for a faint structure in both means, for instance with Live Comparison. Something
that is in both can still come from the calibration they share. The order of the list decides which
half a frame falls into.

### Comet Stacking

Give at least three frames that are registered on the stars, in the order of time, at equal intervals
and on the same brightness scale. Enter the position of the nucleus in the first and in the last
frame. Here the centre of the top left pixel is (0, 0); only the way from the first position to the
last counts, so positions counted from (0.5, 0.5) give the same images. The tool opens the stars, the
comet, and both together with the comet where it was at mid-time. A slow comet can leave some of its
light in the image of the stars.

### Astro Detective

Choose a reference and a comparison image of the same field, both linear, mono or RGB. The tool lists
stars that became brighter or fainter, with position, score and change. Here the centre of the top
left pixel is (0.5, 0.5). **Minimum score** sets how far a change must stand out, 5 by default. **Open
Difference** opens the difference image.

The score compares a change with the scatter around it. It is not a probability. Changes of seeing,
small errors of the alignment and artefacts give candidates too, so look at every one in both images.
Stars that are saturated or crowded, touch the edge or are wider than 32 pixels are not examined, so
a change of such a star can be missed.

## Method

The tools that compute more than a formula work in these steps:

- **HDR Composition** fits a line for each channel that takes the long exposure to the scale of the
  short one, by the pixels that lie between 0 and the first threshold in both. It then blends the two
  pixel by pixel.
  Code: `engine/src/channel_matching.cpp`, function `compose_hdr`.
- **PSF Matching** measures the median width of the stars in each channel and blurs the narrower
  channels with [Gaussian Blur](../processes/gaussian_blur.md).
  Code: `engine/src/channel_matching.cpp`, function `match_channel_psfs`.
- **Comet Stacking** takes the median of all frames, in which a comet that moves fast enough
  disappears. It subtracts this star image from each frame, shifts what is left so that the comet lies
  still, and takes the median again. The star image is subtracted before the shift, so that even a
  sharp star on the path of the comet leaves only its changes.
  Code: `engine/src/stack_analysis.cpp`, functions `combine`, `residuals` and `stack_comet`.
- **Astro Detective** finds the stars of both images, aligns them by [Star
  matching](../methods/star-matching.md), takes the brightness scale from stars found in both, brings
  the comparison image onto the grid of the reference, and blurs the sharper one. It subtracts the
  reference and looks at the place of every usable star of either image. A colour image counts by its
  [luminance](../methods/colour-spaces.md#luminance).
  Code: `engine/src/astro_detective.cpp`, functions `detect_changes`, `broaden` and `examine`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $t$, $\Delta t$ | The total exposure time, and an additional time |
| $g$ | The factor by which the signal-to-noise ratio grows |
| $I$, $I'$ | The reduced copy of the image, and the simulated image |
| $x$, $y$ | A position in the copy, counted from its centre in pixels |
| $B$ | The fitted sky background |
| $m$, $s_x$, $s_y$, $\kappa$ | Its mean, its two slopes and its curvature |
| $f_1$, $f_2$, $f_3$, $f_4$ | The sliders horizontal slope, vertical slope, curvature and mean sky; 1 for 100 % |
| $q_l$ | The level of the narrowband line $l$ |
| $L_c$, $S_c$, $H_c$ | A sample of the long exposure, of the short one and of the result in the channel $c$ |
| $a_c$, $b_c$ | Offset and slope of the line that takes $L_c$ to the scale of $S_c$ |
| $T_1$, $T_2$ | The levels Start blending and Use short exposure only |
| $p$, $v$, $w$ | The brightest channel of a pixel in the long exposure, its place between the thresholds, and the weight of the short exposure |
| $d$, $n$ | The difference of the two halves at a sample, and the number of samples finite in both |
| $N$, $k$ | The number of frames of a comet, and the number of a frame, from 0 |
| $\Delta x$, $\Delta y$ | The way of the nucleus from the first to the last frame in pixels |
| $R$, $C$ | The reference and the comparison image of Astro Detective, after alignment and blur |
| $F_R$, $F_C$ | The light of a star, measured in the two images before the alignment |
| $z$ | The scale from the reference to the comparison image |
| $G$, $D$ | The gain that takes $C$ to the brightness of $R$, and the difference image |
| $\rho$ | Half the larger of the two median star widths, but at least 1.25 pixels; over the pairs that count, in pixels of the reference |
| $\delta$, $A$ | The change of a star, and its height on the scale of the reference |
| $\sigma_D$, $\sigma_{\text{ring}}$, $\sigma_G$ | The scatter of the difference image, of the ring around a star and of the ratios behind $G$ |
| $\epsilon$ | The relative uncertainty of the gain |

### Exposure time

The first formula gives the gain from an additional time, the second the additional time for a wanted
gain:

$$
g = \sqrt{1 + \frac{\Delta t}{t}}, \qquad \Delta t = t \left( g^2 - 1 \right)
$$

Code: `app/src/observation_tools.cpp`, function `plan_exposure`.
Starbench's derivation: the signal grows with the time and independent noise with its square root, so
the ratio grows with the square root of the time; the second formula is the first solved for $\Delta t$.

Four times the time doubles the ratio. This holds for frames of equal weight under the same sky;
errors that do not average out are not in it.

### The parts of the sky background

The copy is made of the means of square blocks, so that its longer side has at most 800 pixels. The
background $B$ of a channel is the [polynomial](../methods/background-surfaces.md#the-polynomial) of
degree 2 of [Gradient Removal](../processes/gradient_removal.md). It is split into the mean $m$, two
slopes and the rest, the curvature $\kappa$:

$$
s_x = \frac{\sum x B}{\sum x^2}, \qquad s_y = \frac{\sum y B}{\sum y^2}, \qquad
\kappa = B - m - s_x x - s_y y
$$

The sums run over the pixels of the copy. The simulated image follows from the four sliders:

$$
I' = I + (f_1 - 1) s_x x + (f_2 - 1) s_y y + (f_3 - 1) \kappa + (f_4 - 1) m
$$

Code: `app/src/sky_simulator.cpp`, functions `fit_sky_preview` and `simulate`.
Starbench's derivation: $x$, $y$ and a constant are orthogonal on a full grid of pixels around its
centre, so each part can be found on its own.

### Mixing the lines

Each line gets a weight for red, green and blue from its hue, saturation and strength, by the formula
under [The colour](../processes/add_narrowband.md#the-colour). For the normalisation the level $q_l$
of the line $l$ is the sample that 99 % of the samples of a reduced copy do not exceed. The line is
multiplied by

$$
\frac{\min_j q_j}{q_l}
$$

Code: `app/src/narrowband_studio.cpp`, function `reference_level` and type `NarrowbandStudio`.
Starbench's choice: one factor for all three weights of a line keeps its hue, and taking the faintest
line as the measure means that no weight has to grow.

The minimum runs over the lines with a strength above 0 and a level above 0. A line whose level is not
above 0 is left as it is.

### Blending two exposures

The line with $a_c$ and $b_c$ is the one of [least absolute
deviations](../methods/robust-line-fit.md#of-least-absolute-deviations) through the samples of both
exposures. One weight $w$ serves all channels of a pixel:

$$
p = \max \left( 0, \max_c L_c \right), \qquad
v = \min \left( 1, \max \left( 0, \frac{p - T_1}{T_2 - T_1} \right) \right), \qquad
w = v^2 (3 - 2v)
$$

$$
H_c = (1 - w)(a_c + b_c L_c) + w \thinspace S_c
$$

Code: `engine/src/channel_matching.cpp`, function `compose_hdr`.
Starbench's choice: with one weight, a single saturated channel hands over the whole colour, and $w$
has no bend at either threshold. The result has the scale of the short exposure, so recovered cores
stay in the range of the display.

### Star widths

The blur that widens the stars of a channel is on [PSF matching](../methods/psf-matching.md#the-blur).

### The two halves

The difference $d$ is the mean of the odd frames minus that of the even ones. The window reports

$$
\mathrm{RMS} = \sqrt{\frac{1}{n} \sum d^2}
$$

Code: `engine/src/stack_analysis.cpp`, function `analyse_stack`.
Starbench's derivation: the definition of the root mean square.

### The path of the comet

To hold the nucleus still where it was at mid-time, the value for a pixel is read from the frame
$k = 0, \ldots, N - 1$ at a place shifted by

$$
(\Delta x, \Delta y) \cdot \frac{k - \frac{N - 1}{2}}{N - 1}
$$

Code: `engine/src/stack_analysis.cpp`, function `residuals`.
Starbench's derivation: a comet that moves evenly along a straight line, at equal intervals of time.

Between the pixels the value is interpolated linearly in both directions. The combined image is the
star image plus the median of these shifted residuals.

### Brighter and fainter stars

The gain is a median over the star pairs, and the difference image is

$$
G = \mathrm{median} \left( \frac{F_R}{F_C} z^2 \right), \qquad D = G \thinspace C - R
$$

from which its own median is subtracted. Pairs count if both stars are single, not saturated, not at
the edge, at most 32 pixels wide and at least 10 times as strong as the noise. At least five are
needed.

The change $\delta$ of a star is the mean of $D$ within $\rho$, minus the median in the ring from
$3 \rho$ to $5 \rho$. Its score is

$$
\frac{\lvert \delta \rvert}{\sqrt{\max(\sigma_D, \sigma_{\text{ring}})^2 + (\epsilon A)^2}}, \qquad
\epsilon = \max \left( 0.01, \frac{\sigma_G}{G} \right)
$$

Code: `engine/src/astro_detective.cpp`, functions `detect_changes` and `examine`.
Starbench's choice: alignment and blur make neighbouring pixels alike, so the noise is not divided by
the root of their number; the scatter of the pairs adds the uncertainty of the gain. For the numbers
the code gives no reason.

$\sigma_D$, $\sigma_{\text{ring}}$ and $\sigma_G$ come from the [median absolute
deviation](../methods/robust-statistics.md#median-absolute-deviation). The height $A$ is lowered by
the blur as [PSF matching](../methods/psf-matching.md#the-height-of-a-star-after-the-blur) describes.

A candidate must also have the right sign: stars found in the reference are tested for having become
fainter, stars of the comparison image for having become brighter. And the median within $\rho$ must
show at least half the change, which rejects single hot pixels.

`app/tests/astro_detective_test.cpp` puts known changes into made-up fields: they are found within
half a pixel, the gain is right within 0.05, and an unchanged field gives no candidate.

## Edge cases, NaN and colour

- **NaN** in one exposure of HDR Composition: the other one is taken. In the stacks, a frame without a
  value at a pixel does not count there. Where the comet image has no value, the combined image shows
  the stars alone. Astro Detective skips a star if any sample within $5 \rho$ is missing or outside
  the image.
- **Clipping.** In the Image Quality Monitor a pixel counts as clipped at 0 or below, or at 1 or
  above. If this happens in several channels, it counts once at that limit. HDR Composition does not
  clip its result.
- **Raw colour frames** are refused by Narrowband Studio, HDR Composition, the two stacks and Astro
  Detective. [Debayer](debayer.md) them first.
- **Exposures that do not fit together**, whose line does not rise, are refused by HDR Composition.
- **Solutions.** Narrowband Studio, HDR Composition and the stacks refuse images whose astrometric
  solutions contradict each other.
- **The same file twice** is refused by the stacks, also through a link.
- **Header.** The results of HDR Composition, PSF Matching and the stacks lose older measurements of
  noise and weight. HDR Composition, the stacks and Narrowband Studio remove a [flux
  scale](../methods/flux-scale.md#when-the-scale-is-removed) as well. The difference of Split Stack
  has no exposure time, because it is not an exposure.

## From the command line and Python

These tools exist only in the program. For parts of their work there are processes with a command and
a Python function: [Pixel Math](../processes/pixel_math.md), [Linear Fit](../processes/linear_fit.md),
[Gaussian Blur](../processes/gaussian_blur.md), [Combine Channels](channels.md) and [Star
Alignment](star_alignment.md).

## Sources

The code names no outside source for the tools themselves. Those of the methods they use are on [Star
matching](../methods/star-matching.md#sources), [PSF matching](../methods/psf-matching.md#sources),
[Robust line fit](../methods/robust-line-fit.md#sources) and [Add
Narrowband](../processes/add_narrowband.md#sources).

## See also

- [Star measurement](star_measurement.md) and [Statistics](statistics.md), which measure one image
- [Frame Review](frame_review.md), which compares the frames of a night
- [Integration](integration.md), the usual way to stack frames
- [Add Narrowband](../processes/add_narrowband.md), which adds one line to a colour image
