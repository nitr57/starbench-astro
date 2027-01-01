<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Frame weights

Used by: [Integration](../procedures/integration.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[Preprocessing](../procedures/preprocess.md),
[Local Normalisation](../procedures/local_normalisation.md),
[Frame Review](../procedures/frame_review.md),
[Star Measurement and Aberration Inspector](../procedures/star_measurement.md),
[Calibration](../procedures/calibration.md) and [Debayer](../procedures/debayer.md)

A frame weight says how much a frame is worth compared with the others of the same target. The
average of the frames, the choice of a reference and the review of a night all need such a number,
and several ways to measure it are described here once.

## Symbols

| Symbol | Meaning |
|---|---|
| $i$, $c$ | Number of a frame, and number of a channel |
| $x_i$ | Sample of frame $i$ after the [normalisation](normalisation-model.md) of the output |
| $w_{i,c}$ | Weight of frame $i$ in channel $c$; without indices, the weight of one frame in one channel |
| $k_i$ | Factor of the normalisation of frame $i$; with a local one, its value at the middle of the frame |
| $s_i$ | Scale (spread) of frame $i$, see [Median and scale of a frame](normalisation-model.md#median-and-scale-of-a-frame) |
| $\sigma$, $\sigma_i$ | Noise of one pixel of the frame |
| $v$ | Sample of the frame as it stands |
| $b$ | Smooth background of the frame at the sample |
| $f$ | Light of one star inside the ellipse of its fitted profile |
| $E$ | Area of that ellipse in pixels |
| $M^*$ | Median distance of the samples below the background from it |
| $F$ | Light of one star inside a circle |
| $A$ | Area of that circle in pixels |
| $S$ | Median light of the brightest stars |

FWHM is the full width of a star at half its maximum, in pixels.

## Which weight to take

Integration and Drizzle Integration take the weight that `weights` names:

| Value | Weight | Take it |
|---|---|---|
| `noise` | [Noise](#noise-and-spread) | when the sky was equally clear for all frames. Default of Integration and Drizzle Integration |
| `psf_signal` | [PSF signal](#psf-signal) | when some frames were taken through cloud or haze, or with soft stars. The presets of Preprocessing set it for Integration |
| `psf_snr` | [PSF signal to noise](#the-two-weights) | for the same, if the width of the stars should not count |
| `snr` | [Spread over noise](#noise-and-spread) | when the frame is filled by a nebula and shows few stars |
| `exposure_time` | [Exposure](#exposure-and-keyword) | when the frames differ only in their exposure |
| `keyword` | [A number from the header](#exposure-and-keyword) | when the frames carry a weight of their own in the header. Preprocessing refuses it |
| `formula` | [Your own formula](#weight-formulas) | when you want to combine measurements |
| `stored` | [Weights stored in the frames](#stored-weights) | to use the weights of an earlier run again |
| `none` | 1 for every frame | when the frames are alike |

Two other weights compare frames and are not offered for the average. The
[star signal](#star-signal) chooses the reference of Local Normalisation. The
[star weight](#star-weight) compares frames in Frame Review and Star Measurement, and Preprocessing
can leave out frames by it.

In a frame of sky and stars, noise weights do not notice thin cloud: it takes light from the stars
but leaves the noise of the sky nearly as it was. The PSF signal notices it.

## The weighted average

$$
\bar{x} = \frac{\sum_i w_{i,c} \thinspace x_i}{\sum_i w_{i,c}}
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `combine_kept`.
Source: [S1], chapter 4.

The sums run over the samples that the [rejection](pixel-rejection.md) keeps. If all of these have
the weight 0, the pixel becomes NaN. In Integration weights
count only with the combination `average`. The rejection does not use them, and neither do the
median, the minimum and the maximum. Drizzle Integration multiplies each weight by the share that
the drop of the sample has in the output pixel (`engine/src/frames/drizzle.cpp`, function
`drop_frame`).

The report and the files give each weight relative to the reference frame, whose weight is 1:

$$
\frac{w_{i,c}}{w_{0,c}}
$$

Code: `engine/src/frames/integration.cpp`, function `weigh_frames`.
Starbench's choice: the division changes nothing in the average, because it is the same for every
frame.

Here $i = 0$ is the reference. Each channel of a colour image has its own weights.

## Noise and spread

If every frame shows the same signal, the average has the least noise when each frame counts with
the inverse of its variance. The normalisation multiplies the noise by $k_i$, so

$$
w_{i,c} = \frac{1}{(k_i \sigma_i)^2}
$$

Code: `engine/src/frames/integration.cpp`, function `raw_weights`.
Source: [S1], chapter 4.

This is `noise`. With a normalisation that scales, it follows the transparency where a nebula fills
the frame: at half the light the spread is half, $k_i$ is 2 and the weight a quarter. In a frame of
sky and stars the spread is mostly noise, and thin cloud goes unnoticed.

`snr` compares the spread of the frame with its noise:

$$
w_{i,c} = \frac{s_i^2}{\sigma_i^2}
$$

Code: `engine/src/frames/integration.cpp`, function `raw_weights`.
Starbench's choice: the code gives no reason. The spread is measured after the smooth background is
taken off, so it grows with the light of the target.

$\sigma_i$ comes from the keywords `NOISE00`, `NOISE01` … of the frame if every channel has a
positive one. Calibration and Debayer write them before the frames are resampled. Otherwise it is
measured from the [multiresolution support](noise-estimation.md#from-the-multiresolution-support) of
a band of rows through the middle of the frame, of at least 32 rows and about $2^{22}$ samples. On a
registered frame, which is smoothed, this reads too low, and Integration says so. Drizzle
Integration measures the frames as they were before the registration. For a colour mosaic it does
not read the keywords and measures the noise of each colour.

## Exposure and keyword

- `exposure_time` takes the exposure for which the data of the frame stand: `TEXPTIME`, or else
  `EXPTIME`, or else `EXPOSURE`. For an integration that is the total of its frames.
- `keyword` takes the number in the header keyword that `weight_keyword` names.

Code: `engine/src/frames/acquisition.cpp`, function `total_exposure`;
`engine/src/frames/integration.cpp`, function `raw_weights`.
Starbench's choice: what counts is the exposure for which the data stand, and for an integration
that is the total.

A frame without a finite number above 0 there stops the run with an error that names it.

## PSF signal

The stars show best how good a frame is. Cloud dims them, bad seeing spreads their light, and a
bright sky buries the faint ones. PSF stands for point spread function, the shape a star takes in
the image. The PSF signal measures the light of the stars, how concentrated it is, and how restless
the background is, for each channel.

### The light of the stars

Each star is [found](star-detection.md) and [fitted](star-profiles.md) with an elliptical Moffat
profile of the fixed exponent 4. Its light is what stands above the background inside an ellipse:

$$
f = \sum_{v > v_b} (v - v_b)
$$

Code: `engine/src/frames/psf_signal.cpp`, function `channel_signal`.
Source: [S2].

$v_b$ is the background that the fit found at the star. The sum runs over the pixels whose centres
lie in the ellipse where the profile has fallen to a tenth of its peak. Along each axis of the star,
with the FWHM along that axis, this ellipse reaches

$$
\rho = \frac{\mathrm{FWHM}}{2} \sqrt{\frac{10^{1/4} - 1}{2^{1/4} - 1}}
$$

Code: `engine/src/frames/psf_signal.cpp`, function `tenth_per_half_maximum`.
Source: [S2] for the region at a tenth of the peak; the factor is Starbench's derivation: the Moffat
profile of exponent 4, solved for a tenth and for half of its peak.

The mean light in the ellipse is $f/E$, with $E = \pi \rho_1 \rho_2$ from the two axes. It is large
when the light is concentrated.

Stars at the edge, stars that the fit marks as saturated, and stars without light above the
background do not count. Of the others the 24576 brightest are taken.

The fixed exponent matters. With an exponent fitted for each star, the fit of a faint star near
bright ones could run wide and take in their light. In one scene of the tests this gave one of six
frames 2.4 times the weight of the others and 5.5 times their PSF signal to noise ratio. With the
exponent 4 the six agree within 5 and 8 %. These figures stand in a comment in
`tests/psf_signal_test.cpp`; the test asks that no frame falls below 1/1.15 of the highest.

A fit with the exponent 4 can run wide as well, on a background below the sky, and then adds up the sky
over its wide ellipse. Such a fit fails because it is
[wider than its window](star-profiles.md#the-window-and-its-limits). Counted, one gave its frame 2.3
times the PSF signal of the others beside the wings of a bright pair. On a sky that rises by half
across the frame such fits gave 1.6 to 8 times the right one (a comment in the same file).

**Sources in a row.** An aircraft leaves a flash of light at every blink, and a trail with steep sides falls
into pieces. Both are fitted as if they were stars, often as the brightest ones of the frame, and would raise
its weight. Sources that lie in a row across the image therefore do not count. A line is laid through every
pair of the 100 brightest sources, and the sources within half the median FWHM of it, at least 1.5 pixels, are
counted. With $m$ of them on the line, two of which gave it, it is a row if

$$
\sum_{k \ge m - 2} \frac{\lambda^k}{k!} \thinspace e^{-\lambda} \le 10^{-10}
$$

Code: `engine/src/stars/source_rows.cpp`, functions `chance_of` and `least_likely_row`.
Source: [S4] for the count along a line through two of the points; the test against chance is Starbench's
choice: in a cluster or along a galaxy many sources lie near many lines.

$\lambda$ is the number of sources that chance puts within that distance of the line. It follows from the
density of the sources in the whole image or from that in strips beside the line, whichever is higher. The
count is made among the 125, 250, 500 and 1000 brightest sources. A row has at least 6 sources, and the
middle half of them spans at least a fifth of the line, which the spikes of a bright star do not. Up to 8
rows are taken out, one after the other. The faint stars on the line are lost with them.

A few flashes in a frame are too few for a row and still count.

### The background

The samples below the smooth background show the sky and hardly any star. $b$ is the
[background](normalisation-model.md#the-background-of-a-frame) for a normalisation scale of 256
pixels, with 8 nodes per scale, cells of 32 pixels and every finite sample usable.

$$
M^* = \mathrm{median}\lbrace b - v : 0 < v < b \rbrace
$$

Code: `engine/src/frames/local_normalisation.cpp`, function `below_background_distances`;
`engine/src/frames/psf_signal.cpp`, function `channel_signal`.
Source: [S2]; $b$ from the medians of cells is Starbench's choice: the code gives no reason. It is
the background that Local Normalisation uses.

For a calm sky $M^*$ is 0.67 times the noise. Structure in the background makes it larger.
If no sample lies between 0 and $b$, $M^*$ is 0, and so is the weight `psf_signal`.

A second measure of the same distances, $N^*$, is 2.48308 times their
[MAD](robust-statistics.md#median-absolute-deviation). It enters no weight.

### The two weights

With the sums over all stars counted, `psf_signal` is

$$
w = \frac{c_1 \sum f \thinspace \sum (f/E)}{c_2 \thinspace \sigma M^*}, \qquad
c_1 = 8.0832 \cdot 10^{-6}, \quad c_2 = 9.0 \cdot 10^6
$$

Code: `engine/src/frames/psf_signal.cpp`, function `psf_signal_weight`.
Source: [S2].

and `psf_snr` is

$$
w = \frac{c_3 \left(\sum f\right)^2}{c_4 \thinspace \sigma^2}, \qquad
c_3 = 1.350 \cdot 10^{-7}, \quad c_4 = 4.987 \cdot 10^6
$$

Code: `engine/src/frames/psf_signal.cpp`, function `psf_snr`.
Source: [S2].

$\sigma$ is the noise from the keywords or measured, as [above](#noise-and-spread). The constants
are the same for every frame and drop out when frames are compared.

What a change of the conditions does to the two weights:

| Change | `psf_signal` | `psf_snr` |
|---|---|---|
| A share $t$ of the light arrives | $t^2$ | $t^2$ |
| Stars $z$ times as wide | $1/z^2$ | nearly unchanged |
| Noise $z$ times as strong | $1/z^2$ | $1/z^2$ |

Starbench's derivation: from the two formulas, with $M^*$ growing like $\sigma$. Stars that sink
into the noise make the change a little larger.

### Where it is measured

Registration softens the stars and lowers the noise. The PSF signal is therefore best measured
before it. [Calibration](../procedures/calibration.md) does so for frames of one colour and
[Debayer](../procedures/debayer.md) for colour frames, both with `measure_noise`. They write
$\sum f$, $\sum (f/E)$, $M^*$ and the profile, `Moffat4`, into the header, and registration carries
them on. Integration and Drizzle Integration read them there.

Code: `engine/src/frames/psf_signal.cpp`, functions `psf_signal_keywords` and `read_psf_signal`.
Source: [S2] for the keywords.

If the weights need the PSF signal, frames without it are measured. Integration then says that
registered frames give less exact weights; Drizzle Integration measures the frames as they were
before the registration.

Values measured with different profiles cannot be compared. If the frames of a run name different
profiles, those with another than `Moffat4` are measured anew. If all name the same older profile,
their values are used, with a warning. A frame without the values counts as `Moffat4`,
because it would be measured so. Values without a named profile count as a profile of their own.

### What is not from the source

Not from [S2] are:

- The background from medians of cells.
- A profile that is always the Moffat profile of exponent 4, with no choice of another.
- The stars from Starbench's own [star detection](star-detection.md).
- The noise of the
  [multiresolution support](noise-estimation.md#from-the-multiresolution-support).
- The light of the stars kept as measured, without robust Chauvenet rejection [S3]. A few bright
  stars carry most of the light of a field. A rejection cuts just these, and how many changes with
  the noise. On synthetic fields of one scene the weight then moved by up to 30 % from one noise
  pattern to the next, and by less than 2 % without the rejection. A rejection on the ratio of
  measured to fitted light still switched between no star and a seventh of the stars, a fifth of
  the light (`engine/src/frames/psf_signal.cpp`).

Hot pixels, hits of cosmic rays and failed fits are left out by the star detection already.

## Star signal

Local Normalisation ranks the frames before it chooses its reference. The star signal is a relative
of the PSF signal that measures the stars in circles:

$$
w = \frac{\sum F \thinspace \sum (F/A)}{\sigma \max(\bar{b}, \sigma)}
$$

Code: `engine/src/frames/local_normalisation.cpp`, function `star_signal`.
Source: [S2]; the circles and the mean below the background are Starbench's choice: the code gives
no reason. Local Normalisation measures the stars for its brightness scale in the same circles.

- $F$ is the light in a circle around the star less the background from a ring, as described in
  [the brightness scale from the stars](normalisation-model.md#the-brightness-scale-from-the-stars).
  The circle has the same area $A$ for all stars of a frame. Only stars usable in every channel
  count.
- $\sigma$ is measured on the frame, not read from the header.
- $\bar{b}$ is the mean of the samples at or below the background $b$ of the
  [PSF signal](#the-background). It grows with the brightness of the sky.

A frame counts with its weight against the highest of the frames, averaged over the $K$ channels:

$$
\frac{1}{K} \sum_c \frac{w_{i,c}}{\max_l w_{l,c}}
$$

Code: `engine/src/frames/local_normalisation.cpp`, function `compute_local_normalisation`;
`engine/src/frames/integration.cpp`, functions `against_highest` and `weigh_frames`.
Starbench's choice: against its own highest weight each channel has the same say, however bright it
is.

Integration and Drizzle Integration use the same average to find the frame of the highest weight. In
Local Normalisation `reference_criterion` can put the PSF signal or the number of stars in the place
of the star signal.

## Star weight

Star Measurement, Frame Review and Preprocessing compare frames by one number:

$$
w = \left(\frac{S}{\sigma \thinspace \mathrm{FWHM}}\right)^2
$$

Code: `engine/src/stars/star_field.cpp`, function `frame_star_weight`.
Starbench's derivation: against the noise of the sky, the signal to noise ratio of a faint star
grows as its light over the noise and over the width it is spread across, and a weight grows as the
square of that.

- $S$ is the median light, from the fitted profile, of the 20 brightest stars used, or of all if
  there are fewer.
- $\sigma$ is the noise from the
  [finest layer alone](noise-estimation.md#from-the-finest-layer-alone).
- FWHM is the median of the stars used.

Cloud lowers $S$, haze and a bright sky raise $\sigma$, and bad seeing or focus widens the stars.
Only the ratio between frames of one target and one instrument means something. The windows and the
command line show it relative to the best frame; Python and the MCP server return the number itself.

## Weight formulas

A formula combines measurements into a weight of your own. It is written like a formula of
[Pixel Math](../processes/pixel_math.md) with numbers in place of images. Integration and Drizzle
Integration use `weight_formula` when `weights` is `formula`. It starts as
`psf_signal / max(fwhm, 0.1)`. In Preprocessing the step Frame Review has a formula of its own,
which takes the place of the star weight.

| Name | Value |
|---|---|
| `stars` | Number of stars found, before poor fits are left out |
| `fwhm` | Median FWHM in pixels |
| `eccentricity` | Median eccentricity |
| `background`, `median` | Brightness of the background from the star measurement |
| `noise` | Noise of one pixel from the star measurement |
| `psf_signal` | The weight `psf_signal` before it is related to the reference |
| `snr`, `psf_snr` | The weight `psf_snr` before it is related to the reference |
| `exposure` | Exposure in seconds |

Code: `engine/src/frames/frame_weight.cpp`, functions `WeightFormula` and `evaluate`;
`engine/src/frames/integration.cpp`, function `prepare_formula_weights`.
Starbench's choice: the code gives no reason for the selection of the names.

The formula is computed for each channel. Only `psf_signal` and `snr` differ between the channels.
Integration and Drizzle Integration measure the stars if the formula names one of their values, and
the PSF signal if the header lacks it. Preprocessing takes the stars as its registration measured
them. An exposure that the header lacks is not a number; `if(finite(exposure), exposure, 1)` puts a
value in its place.

- A result of 0 in any channel leaves the frame out.
- A result that is negative or not finite stops the run with an error that names the frame.

[Frame Review](../procedures/frame_review.md) shows a formula relative to the largest value, also as
a step of Preprocessing. The numbers can differ there. `psf_signal` and `snr` are means over the
channels and need the PSF signal in the header. The noise in them comes from the header too; only
the window takes that of the star measurement for a frame of one channel that is no mosaic.

`exposure` is the exposure the data of the frame stand for: `TEXPTIME` before `EXPTIME` and
`EXPOSURE`, so the total for a frame that is a stack itself. Integration, Drizzle Integration and
Frame Review take the same.

## Stored weights

Weights can be written into copies of the frames and used again with `weights` set to `stored`. A
copy holds the keywords `SBWGT00`, `SBWGT01` … with the weight of each channel and `SSWEIGHT` with
their mean. In XISF files it also holds a double precision `PCL:ImageWeight` vector.

They are read in this order:

1. In an XISF file, a vector with one number per channel, in single or double precision.
2. `SBWGT00` and so on. If one is there, all channels need one.
3. `SSWEIGHT` alone, for every channel.

Code: `engine/src/frames/frame_weight.cpp`, functions `set_image_weights` and `image_weights`;
`engine/src/io/xisf_format.cpp`, functions `metadata_of` and `weight_element`.
Starbench's choice: the code gives no reason for the order. A weight for each channel says more than
their mean.

A frame without valid weights stops the run with an error that names it. Valid weights are finite
and not negative, for up to 100 channels. In Drizzle Integration the one weight of a colour mosaic
holds for each of its colours.

Preprocessing writes such copies with `weighted_copies` and a table of the weights with
`weights_csv`, see [Integration](../procedures/integration.md).

## Protection from odd weights

### Weights that overshoot

A noise keyword that does not fit, other camera settings or a frame without sky can give one frame a
weight far above the others, and the average is then almost that frame alone. `weight_overshoot`
says what to do with a weight above

$$
w > \lambda \thinspace Q_{3/4}
$$

Code: `engine/src/frames/integration.cpp`, function `protect_from_overshoot`.
Starbench's choice: such a weight is abnormal rather than good, and would make one frame most of the
result.

$\lambda$ is `weight_overshoot_limit` (10, from 2 to 1000). $Q_{3/4}$ is the upper
[quartile](robust-statistics.md#quantiles) of the positive weights of the channel; there must be at
least four.

| `weight_overshoot` | What happens |
|---|---|
| `none` | The weight counts as it is. The default |
| `median` | The frame gets the median weight of the channel, there only |
| `leave_out` | The frame is left out |

With `median` and `leave_out` a warning names each such frame.

### The least weight

A frame is left out if its weight in any channel is below the share `minimum_weight` (0.005) of the
highest weight of that channel. The highest weight is taken after the protection above.

### The reference

A reference must weigh more than 0 in every channel. If the one you chose does not, or is left out
by one of the rules above, the frame of the highest [weight over the channels](#star-signal) among
the rest takes its place. A warning names both. With `reference` set to `best` that
frame is the reference from the start.

### A frame that dominates

With `noise`, `snr`, `psf_signal`, `psf_snr` or `formula`, and at least three frames used, Integration
and Drizzle Integration name in a warning each frame whose weight in a channel is more than 3 times the
median of the frames used. Nothing is changed. Look at that frame for clouds, a gradient or a wrong noise
keyword. With `exposure_time`, `keyword` and `stored` there is no such warning.

## Edge cases

- **No stars.** The PSF signal, the star signal and both PSF weights are 0. The least weight then
  leaves the frame out, unless `minimum_weight` is 0.
- **No frame with a PSF signal.** If no frame weighs more than 0 in a channel, `psf_signal` and
  `psf_snr` stop with an error.
- **Noise or spread of 0.** `noise` and `snr` stop at a noise of 0, `snr` also at a spread of 0,
  with an error that names the frame. The PSF weights and the star signal are 0 at a noise of 0. The
  star signal is also 0 in a channel where $\sum F$ is not above 0.
- **No star used.** The star weight is not a number and is shown as missing.
- **NaN and infinity.** Such samples do not count in the light of a star, in $M^*$ or in $\bar{b}$.
- **Colour mosaics.** In Drizzle Integration the PSF signal needs frames of one colour or debayered
  frames. With mosaics, `psf_signal`, `psf_snr` and a formula that uses either are errors.
- **Every frame left out.** If no frame reaches the least weight in every channel, or none that does
  weighs more than 0 in all of them, the run stops with an error.
- **Weights with `formula` and `stored`.** A weight of 0 leaves the frame out even if
  `minimum_weight` is 0.
- **Local data marked invalid.** The frame weighs 0 and is left out. If it is the reference you
  chose, or if no frame has valid data, Integration stops with an error.

## Accuracy

All weights are measured on the CPU. The PSF signal is the same with any number of threads
(`tests/psf_signal_test.cpp`). On a device, `engine/src/frames/integration.comp` forms the weighted
average with the bits of the CPU; `tests/integration_gpu_test.cpp` compares it with `none`, `noise`
and `snr`.

With noise weights from the keywords, the noise of the average is within 5 % of the least that is
possible. Gradients of the sky change a noise weight by less than 2 %
(`tests/integration_test.cpp`).

What the tests allow for the PSF signal on synthetic star fields (`tests/psf_signal_test.cpp`):

| Case | Expected | Allowed |
|---|---|---|
| `psf_signal` of a frame through cloud, a third of the light, in Integration | 0.11 | 20 % |
| Noise weight of the same frame | 1 | 5 % |
| `psf_signal` with another noise pattern | 1 | 5 % |

At half the light, with stars 1.5 times as wide or with twice the noise, `psf_signal` changes as the
[table above](#the-two-weights) says, within 15 %. The sum of the light is 0.75 to 1.05 times the
true light of the stars: the ellipse holds 90 % of the light of a Gaussian star and 82 % of a Moffat
star of exponent 4.

## Sources

- [S1] P. R. Bevington and D. K. Robinson, "Data Reduction and Error Analysis for the Physical
  Sciences", 3rd edition, McGraw-Hill 2003, chapter 4. Used for: the weighted average and the
  inverse-variance weight.
- [S2] J. Conejero, E. L. Radice and R. Sartori, and J. Conejero, both cited in full in the
  paragraph below. Used for: the PSF signal, its two weights with their constants, the keywords and
  the form of the star signal.
- [S3] M. P. Maples, D. E. Reichart et al., "Robust Chauvenet Outlier Rejection", The Astrophysical
  Journal Supplement Series 238 (2018), 2. Used for: the rejection that Starbench leaves out.
- [S4] M. A. Fischler and R. C. Bolles, "Random sample consensus: a paradigm for model fitting with
  applications to image analysis and automated cartography", Communications of the ACM 24 (1981),
  381-395. Used for: finding sources in a row.

Sources: J. Conejero, E. L. Radice and R. Sartori, "New Image Weighting Algorithms in
PixInsight", PixInsight Reference Documentation, Pleiades Astrophoto 2022,
https://pixinsight.com/doc/docs/ImageWeighting/ImageWeighting.html (read 2026-12-11), for the
estimators, their constants, the region at a tenth of the maximum, the background at 256 pixels,
the most stars, the saturation threshold and the keywords. J. Conejero, "ImageAnalysis",
PixInsight Reference Documentation, Pleiades Astrophoto 2026,
https://pixinsight.com/doc/tools/ImageAnalysis/ImageAnalysis.html (read 2026-12-13 in the copy
installed with the program), for the elliptical Moffat profile of fixed β = 4 as the default PSF
type and its other types (fixed β and a Gaussian, none fitted per star).
