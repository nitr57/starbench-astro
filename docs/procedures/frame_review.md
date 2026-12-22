<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Frame Review

Frame Review shows many frames one after another, all at the same place, zoom and stretch, so that you
find those with clouds, trails, wind or lost guiding before you stack them. It can also measure the
frames, plot the numbers and reject frames by rules. It changes no image. Rejecting is only a mark,
until you leave the frames out of a list or move their files.

## When to use it

- Before [Integration](integration.md), to leave out bad frames; best before you spend time on
  calibrating and aligning them.
- To follow the sky, the focus or the guiding through a night in the plots.
- Inside [Preprocessing](preprocess.md), where its rules work on their own for every stack.
- Not to leave out every frame that is a little worse. Integration can give such frames a lower weight
  instead: see [Frame weights](../methods/frame-weights.md).

## In the program

Process › Preprocessing › Frame Review opens the window. The search of the Processes list also finds it
under "blink".

### Which frames it shows

**A list of its own.** Opened from the menu for the first time since the program started, the review
is empty; later it is as you left it. Add Files..., Add Folder... (with its subfolders), files dropped
on the window and Review... in the File Browser add frames. A frame that is there is not added again.

**The list of another window.** Review... above the list of Preprocessing, Calibration, Cosmetic
Correction, Debayer, Star Alignment, Local Normalisation, Integration or Drizzle Integration, or of
the dialog that makes a master, shows the frames of that list. The line above the frames says whose
list you see. If the review's own list holds rejected frames, the program asks before it replaces
them. If you add frames by hand to the list of another window, it asks too, because the review then
has a list of its own.

Remove Selected and Clear take frames out of the review. They never touch the files.

### Looking through them

| Key | Effect |
|---|---|
| Left or Up, Right or Down | the frame before, the next frame |
| Home, End | the first, the last frame |
| Space | plays the frames, or pauses |
| X | rejects the frame shown, or keeps it although a rule rejects it |
| C, held | shows the reference frame in its place |
| F, 1 | fits the frame into the view, shows actual pixels |

The wheel goes from frame to frame over the list and zooms over the picture. Rate sets how many frames
are played in a second, 0.5 to 30.

**Stretch.** One for all takes the [stretch](display_stretch.md) of the reference frame for
every frame, so a brighter sky or thin cloud stands out. The reference is the first frame, or the one
you choose with Set as Reference. Each frame stretches every frame on its own. Link Channels stretches
the colours together. Frames of a colour camera that are not debayered are shown grey, or with Mosaics
set to it in a quick colour.

You see a reduced copy of each frame, whose pixels are means of blocks, so that a thin trail stays
visible. If you zoom in further than the copy goes, the frame is read in full.

### Measuring and plotting

The list shows at once what the header holds. **Measure** adds the rest, for the frames in view first,
and **Stop Measuring** stops it. The numbers are kept until a file changes; **Measure Anew** measures
again.

Up to three plots stand below the frames, over the order of the list or over time. Each shows the
median, a band around it and a histogram at the side. A click on a point shows its frame. The menu of a
plot adds a rule there, or rejects every frame above or below a value by hand.

### Rejecting

- **By hand** with X or the box in the list. Marks by hand stand above the rules. They last until the
  program ends, or until Drop Hand Marks.
- **By rules**, for example FWHM above 3.5, or stars below 0.6 times the median. Rules act as soon as a
  frame is measured. The limit of a rule is a dashed line in its plot that you can drag. The list says
  which rule rejects a frame, and the rule how many frames it rejects and how many of them no other rule
  rejects.

What happens to the rejected frames is your choice:

- **Leave Out in ...** takes them out of the list the review was opened from. Star Alignment, Local
  Normalisation, Integration and Drizzle Integration untick them; Preprocessing, Calibration, Cosmetic
  Correction, Debayer and the dialog that makes a master remove them. Undo Review there takes it back as
  long as the list has not changed since. For a stack of a paused run of Preprocessing only your marks by
  hand are handed over: lights that you no longer reject come back, and what the rules reject, the run
  leaves out itself.
- **Add Kept** adds the kept frames of the review's own list to a window that you choose.
- **Move Rejected Files...** moves the files into a subfolder beside them, named "rejected" unless you
  change it. The program asks first. It deletes nothing and writes over nothing: a file whose name is
  taken there stays where it is. Move Back brings the files back while the window is open.

### Your own weight

The field **Weight formula** replaces the usual weight by a formula of your own. Try
`stars / max(fwhm, 0.1)^2` and watch the plot change. The names are those of
[Weight formulas](../methods/frame-weights.md#weight-formulas). An invalid formula leaves the last valid
one in force, and the window remembers it. Clearing the field restores the usual weight. A stack that a
paused run of Preprocessing opened shows the weights and rules of that run instead.

## What it measures

| Measure | Identifier | From | Meaning |
|---|---|---|---|
| FWHM | `fwhm` | the image | Median width of the stars in pixels of the frame |
| Eccentricity | `eccentricity` | the image | Median of the stars; 0 is round |
| Stars | `stars` | the image | Number of stars found |
| Background | `background` | the image | Level of the background |
| Noise | `noise` | the image | Noise of one pixel |
| Weight | `weight` | the image | [Star weight](../methods/frame-weights.md#star-weight) or your formula, relative to the best frame |
| PSF Weight | `psf_weight` | the header | [PSF signal](../methods/frame-weights.md#psf-signal) as a weight, the mean of the channels |
| PSF SNR | `psf_snr` | the header | The same as a ratio of signal to noise |
| Airmass | `airmass` | the header | How much air the light passed through; 1 at the zenith |
| Focuser Temp. | `focus_temperature` | the header | FOCTEMP, or else FOCUSTEM |

[Calibration](calibration.md) and [Debayer](debayer.md) write the PSF signal into the header. Frame
Review does not measure it.

## Method

1. Read the values of the header (`header_measures`, `airmass_of`).
2. Find and measure the stars of each frame (`measure_image`).
3. Put the frames into groups: one for each filter with Per filter, else one for all (`group_frames`).
4. Compute the median and the spread of each measure in each group (`statistics_of`).
5. Turn each rule into a limit and reject what lies beyond it (`limit_of`, `apply_rules`).
6. Put your marks by hand above the rules (`combined_rejection`).

Code: `engine/src/preprocessing/frame_review_rules.cpp`, functions `header_measures`, `airmass_of`,
`group_frames`, `statistics_of`, `limit_of` and `apply_rules`; `app/src/frame_review_frames.cpp`,
function `measure_image`; `engine/include/starbench/frame_review_rules.h`,
function `combined_rejection`.

How stars are found and measured is described in [Star detection](../methods/star-detection.md) and
[Star profiles](../methods/star-profiles.md). To be quick, the window fits a sample of 500 stars where
there are more. Tests on synthetic star fields bound what this changes: the FWHM and the weight by 2 %,
the eccentricity by 0.02 (`tests/star_field_test.cpp`). The number of stars is always that of all stars found.

## Mathematics

| Symbol | Meaning |
|---|---|
| $z$ | Value of a measure for one frame |
| $N$ | Number of frames in the group that have a finite value |
| $z_{(1)} \le \dots \le z_{(N)}$ | These values in rising order |
| $\tilde z$ | Their median |
| $\sigma$ | Their robust spread |
| $q$ | The amount of a rule |
| $\ell$ | The limit of a rule |
| $n$ | Number of frames that a rule of the kind `worst` rejects |
| $X$ | Airmass |
| $a$ | Altitude of the target above the horizon in degrees |

### Median and spread

$$\sigma = 1.4826 \times \mathrm{median} \lvert z - \tilde z \rvert$$

Code: `engine/src/preprocessing/frame_review_rules.cpp`, function `statistics_of`.
Source: [S2], as in [Robust statistics](../methods/robust-statistics.md#median-absolute-deviation).

A few bad frames hardly move these two numbers, so they do not hide themselves.

### The limit of a rule

A rule has a measure, a side (above or below), a kind and an amount $q$:

| Kind | Text form | Limit $\ell$ |
|---|---|---|
| Value | `value` | $q$ |
| Times the median | `factor` | $q \tilde z$ |
| σ from the median | `sigmas` | $\tilde z + q \sigma$ above, $\tilde z - q \sigma$ below |
| Worst per cent | `worst` | the value of the last frame kept: $z_{(N - n)}$ above, $z_{(n + 1)}$ below, with $n = \lfloor q N / 100 \rfloor$ |

A frame is rejected if $z > \ell$ for a rule above, or $z < \ell$ for a rule below. A value equal to the
limit is kept, so `worst` can reject fewer frames than $n$ if values are equal. With $n = 0$ it rejects
none.

Code: `engine/src/preprocessing/frame_review_rules.cpp`, functions `limit_of` and `beyond`.
Starbench's choice: the code gives no reason for the four kinds.

A frame is rejected if any rule that is switched on rejects it. A new rule starts with 2 σ on the bad
side of its measure. There can be 32 rules. Changing the kind of a rule in the window keeps its limit
where it was (`amount_at`).

### Airmass from the altitude

If the header has no AIRMASS of 1 or more, the altitude from CENTALT or else OBJCTALT gives it:

$$X = \frac{1}{\sin\left(a + \dfrac{244}{165 + 47 a^{1.1}}\right)}, \qquad 0 < a \le 90$$

with the angle in degrees. The altitude is taken as the header gives it.

Code: `engine/src/preprocessing/frame_review_rules.cpp`, function `airmass_of`.
Source: [S1].

## Edge cases, NaN and colour

- **No value.** A frame without a value for a measure is never rejected by a rule on it, and leaves a gap
  in the plot.
- **Raw frames of a colour camera** are measured on cells of 2 × 2 pixels, and their FWHM is given in
  pixels of the frame.
- **PSF weight and PSF SNR** need the PSF signal and the noise of every channel in the header. For a frame
  of one channel that is no mosaic, the window takes the measured noise if the header has none. The step
  in Preprocessing leaves a gap.
- **Exposure in a weight formula** is that of a single exposure: `DIT`, or else `EXPTIME` or `EXPOSURE`. A
  stack whose header has only the total, `TEXPTIME`, has none. [Integration](integration.md) takes the
  total, so the two can differ for files that are stacks themselves.
- **Weights** are relative to the best frame measured so far, also with Per filter. A new best frame
  changes the numbers of the others.
- **A frame that changed on the disk** is read and measured again.

## In Preprocessing

As a step of [Preprocessing](preprocess.md), Frame Review looks at the registered lights of each stack
and leaves out what the rules reject. It has these parameters:

| Parameter | Identifier | Default | Meaning |
|---|---|---|---|
| Rules | `rules` | `fwhm above factor 1.5 on; stars below factor 0.5 on` | The rules as text, separated by semicolons |
| Per filter | `per_filter` | `true` | Median and spread for each filter; off, for the whole stack. The window starts with it off |
| Fewest lights | `least_lights` | 3 | A stack with fewer lights keeps all of them |
| Weight formula | `weight_formula` | empty | The formula for the measure `weight`; empty for the star weight |
| Review before integrating | `review` | `false` | Stops a run of the Preprocessing window so that you can look through the lights |

- FWHM, stars, eccentricity, background and noise are those that Star Alignment measured on the lights.
  The star weight is measured only if a rule that is on asks for it.
- A formula without a valid result for a light gives a warning, and no rule on the weight rejects the
  light. A formula without any positive weight in the stack stops the step.
- If the rules leave out every light of a stack, the step fails.

Code: `engine/src/preprocessing/preprocessing_settings.cpp`, function `make_frame_review_declaration`;
`engine/src/preprocessing/preprocessing_run.cpp`, functions `review_lights` and `measure_weights`.

## From the command line and Python

The window has no command. The rules work through Preprocessing:

```sh
starbench-cli preprocess --frames night_1 --output out \
    --set "frame_review.rules=fwhm above sigmas 2 on; stars below factor 0.6 on"
```

`--leave-out <light>` leaves a light out by hand and `--take-back <light>` takes that back. In Python
`starbench.Arrangement` has `set`, `leave_out` and `take_back` for the same. The review formula is stored
in the arrangement as `frame_review.weight_formula`, apart from that of Integration. See
[Command line](../cli.md) and [Python](../python.md).

## Sources

- [S1] G. G. Pickering, "The Southern Limits of the Ancient Star Catalogues", DIO 12 (2002), 3-27. Used
  for: the airmass from the altitude.
- [S2] P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", Journal of the
  American Statistical Association 88 (1993), 1273-1283. Used for: the spread of the measures.

The same in full, with what was read for the window:

- **Sources.** The airmass from the altitude: G. G. Pickering, "The Southern Limits of the
  Ancient Star Catalogues", DIO 12 (2002), 3-27. Read for comparison, at their versions of
  2026-12: Siril's documentation of sequences, the plot and the list of images (Team free-astro,
  GPL-3.0-or-later, https://siril.readthedocs.io/en/stable/Sequences.html,
  https://siril.readthedocs.io/en/stable/Plot.html,
  https://free-astro.org/siril_doc-en/co/Images_list.html) and Seti Astro Suite Pro (Franklin
  Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro,
  `src/setiastro/saspro/docs/blink.html` and `src/setiastro/saspro/blink_comparator_pro.py`).
  No code was taken. For the image list and its entry among the processes, at their versions
  of 2026-12: Siril's documentation of conversion (Team free-astro, GPL-3.0-or-later, 1.4.4,
  https://siril.readthedocs.io/en/stable/preprocessing/conversion.html) and Seti Astro Suite Pro
  (Franklin Marek, GPL-3.0, commit f7ae9f4 of 2026-12-09,
  `src/setiastro/saspro/blink_comparator_pro.py`, `src/setiastro/saspro/gui/main_window.py`,
  `src/setiastro/saspro/stacking_suite.py`).

## See also

- [Preprocessing](preprocess.md), which runs the rules for every stack
- [Integration](integration.md) and [Star Alignment](star_alignment.md)
- [Frame weights](../methods/frame-weights.md) and [Star profiles](../methods/star-profiles.md)
