<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Pixel rejection

Used by: [Integration](../procedures/integration.md), [Masters](../procedures/masters.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[Local Normalisation](../procedures/local_normalisation.md) and
[Preprocessing](../procedures/preprocess.md)

Several frames of the same field give several samples of every pixel. Pixel rejection finds the
samples that stand apart from the others, such as cosmic-ray hits, hot pixels and satellite trails,
and leaves them out before the rest are combined. It is shared because every command that combines
frames needs it.

## Symbols

These hold for the whole page. Symbols of a single method stand in its section.

| Symbol | Meaning |
|---|---|
| $v$ | A sample as it stands in the frame |
| $x_i$ | The sample of frame $i$ that is judged, after the normalisation for the rejection |
| $n$ | The number of samples of the pixel that are still kept |
| $m$ | The median of the kept samples; for an even $n$ the mean of the two middle ones |
| $c$, $s$ | The centre and the spread a method measures |
| $L$, $H$ | The limits below and above the centre in spreads, `sigma_low` and `sigma_high` |
| $\mathrm{SD}$ | The standard deviation of samples about their mean, divided by $n - 1$ |
| $\mathrm{MAD}$ | The [median absolute deviation](robust-statistics.md#median-absolute-deviation): the median of the distances of the kept samples from their median |
| $o_i$, $k_i$, $r_i$, $B_i$ | Offset, scale, reference level and local offset of the normalisation of frame $i$ |

## Which one to take

[Preprocessing](../procedures/preprocess.md) and [Masters](../procedures/masters.md) choose by the
number of frames; see [Automatic choice](#automatic-choice). For a choice of your own:

| Frames | Method |
|---|---|
| 3 to 5, far brighter than their noise, such as flats | Percentile clipping |
| 3 to 5, others | Min/max. For lights whose noise is mainly that of the light, averaged sigma clipping |
| 6 to 9 | Robust sigma clipping. It finds outliers among few frames and pays with some good samples |
| 10 or more | Winsorised sigma clipping, in Masters its robust form |
| 20 or more, few outliers | Sigma clipping also works and costs the fewest good samples |
| Many, with a sky that changes, as with moonlight or a moving gradient | Linear fit clipping |
| Many, with several outliers in one pixel | Generalised ESD |
| Normalised locally, from a sensor whose gain and read noise you know | Sensor noise clipping |

What some methods cost and find was tried on made-up samples with normal noise, at the default limits
of 4 and 3 (`tests/frame_combination_test.cpp`):

- Of ten good samples per pixel, robust sigma clipping leaves out 3 %, winsorised sigma clipping 0.7 %
  and its robust form 0.35 %.
- A single hit of 50 times the noise is kept by sigma clipping in every pixel with 6 and with 8 frames,
  and in none with 12. The three other methods leave it out each time.

If faint edges of satellite trails or clouds stay in the result, add
[large-scale rejection](#large-scale-rejection).

## Which command offers what

The names below are the values of the parameter `rejection`. One value has two meanings:
`winsorised_sigma_clipping` of Masters is `robust_winsorised_sigma_clipping` of Integration. The window
shows both as Robust winsorised sigma clipping.

| Method | Integration and Drizzle Integration | Masters |
|---|---|---|
| No rejection | `none` | `none` |
| [Min/max](#minmax) | `min_max` | `min_max` |
| [Percentile clipping](#percentile-clipping) | `percentile_clipping` | `percentile_clipping` |
| [Sigma clipping](#sigma-clipping) | `sigma_clipping` | `sigma_clipping` |
| [Winsorised sigma clipping](#winsorised-sigma-clipping) | `winsorised_sigma_clipping`, the default | |
| [Averaged sigma clipping](#averaged-sigma-clipping) | `averaged_sigma_clipping` | |
| [Sensor noise clipping](#sensor-noise-clipping) | `sensor_noise_clipping` | |
| [Robust sigma clipping](#robust-sigma-clipping) | `robust_sigma_clipping` | `robust_sigma_clipping` |
| [Robust winsorised sigma clipping](#robust-winsorised-sigma-clipping) | `robust_winsorised_sigma_clipping` | `winsorised_sigma_clipping` |
| [Linear fit clipping](#linear-fit-clipping) | `linear_fit_clipping` | |
| [Generalised ESD](#generalised-esd) | `generalised_esd` | |
| [Chosen by the number of frames](#automatic-choice) | in Preprocessing: `automatic` | `automatic`, the default |

- **Integration** has the parameter `clip`: with `low` or `high` only samples below or above the
  centre can go. The formulas below show both sides; the side that is switched off is not tested.
- **Masters** are means of frames whose outliers were removed first [S12]. Both sides are always
  tested.
- **Drizzle Integration** uses these methods for its first result, a stack without weights, made from
  at least three frames. Samples of the range rejection are left out of it beforehand. Its verdicts
  are not used further: every sample to be drizzled is judged by a test of its own against this first
  result. The table of Drizzle Integration has no cutoff and no parameters for linear fit clipping
  and generalised ESD; these run with the defaults of Integration.
- **Local Normalisation** uses them when it makes its reference from several frames.

## Judged samples

The rejection compares samples of different frames, so each frame is first brought to the level of
the reference frame:

$$
x_i = (v - o_i) k_i + r_i + B_i
$$

Code: `engine/src/frames/integration.cpp`, function `integrate_frames`;
`engine/src/frames/frame_combination.cpp`, function `combine_frames`.
Source: [S12] and [S2] for the normalisation against a reference frame; [S17] for a normalisation of
its own for the rejection. For $B_i$ see [the local map](normalisation-model.md#the-local-map).

In Integration the parameter `rejection_normalisation` chooses how $o_i$, $k_i$ and $r_i$ are
measured, apart from `normalisation`, which holds for the samples combined; see
[Normalisation model](normalisation-model.md). $B_i$ is 0 without local normalisation. With it,
$k_i$ and $B_i$ belong to the pixel. Masters have one normalisation, for the rejection and the mean
alike; a master to subtract is taken off $v$ first.

In Integration the rejection decides only which samples are left out. The samples kept are then
combined in the normalisation of the output and with the weights of their frames. Weights play no
part in the rejection.

## Passes

Most methods work in passes. A pass measures centre and spread, rejects, and is followed by another
one with the samples that are left:

| Method | Needs | Goes on while a pass rejects and |
|---|---|---|
| Min/max, percentile clipping | 1 sample | one pass only |
| Sigma, winsorised, averaged and sensor noise clipping | 3 samples | more than 3 samples remain |
| Robust and robust winsorised sigma clipping | 3 samples | at least 3 samples remain |
| Linear fit clipping | 5 samples | at least 5 samples remain |
| Generalised ESD | 3 samples | one test in several steps |

With fewer samples than it needs a method rejects nothing.

In Integration a pass of percentile, sigma, winsorised, averaged or sensor noise clipping can reject
every sample of a pixel; [Edge cases](#edge-cases) says what the pixel becomes. The two robust
methods, and all methods of Masters, never do so: a pass that would reject every sample rejects none
and is the last.

## Range rejection

Integration first leaves out samples at or beyond fixed values, before any other step and on the
sample as it stands in the frame. $R_L$ and $R_H$ are `range_low` and `range_high`. A
sample goes if one of these holds:

$$
v \le R_L, \qquad v \ge R_H
$$

Code: `engine/src/frames/integration.cpp`, function `integrate_frames`.
Source: [S1].

The parameter `range` switches the two sides. The low one takes away the empty edges of registered
frames, which are 0; the high one takes away saturated stars. Samples left out here do not count for
$n$, and the report counts them apart.

## Min/max

The kept samples are sorted by value. The `min_max_low` lowest and the `min_max_high` highest go.
Equal samples are ordered by frame, so every run takes the same ones. If no sample would be left,
none goes.

Code: `engine/src/frames/integration_pixel.cpp`, function `min_max`;
`engine/src/frames/pixel_rejection.cpp`, function `min_max`.
Source: [S4].

Trimming the extreme samples needs no measure of the spread, so it works with three frames. It
always costs good samples: in simulations of 3, 4 and 5 frames the result was 16, 9 and 7 % noisier
than the plain mean (`tests/frame_combination_test.cpp`).

## Percentile clipping

A sample goes if it is further from the median than a share of the median. The shares $p_L$ and
$p_H$ are `percentile_low` and `percentile_high`:

$$
m - x_i > p_L \lvert m \rvert \quad \text{(low)}, \qquad
x_i - m > p_H \lvert m \rvert \quad \text{(high)}
$$

Code: `engine/src/frames/pixel_rejection.cpp`, function `percentile_clipping`.
Source: [S1].

The limits are shares of the level of the pixel and not of its noise. With the default shares of 0.2
and 0.1 they lie 20 and 10 noise widths from the median where the level is 100 times the noise, as in
flats: good samples stay and strong outliers go. Where the level is 10 times the noise they lie only 2
and 1 noise widths away, and many good samples go. Where the median is near 0, as in dark frames with
the bias subtracted, most samples go. With a median of exactly 0 only samples equal to 0 stay.

## Sigma clipping

Centre and spread are the median and the standard deviation of the kept samples:

$$
c = m, \qquad s = \mathrm{SD}(x)
$$

Code: `engine/src/frames/integration_pixel.cpp`, functions `sigma_clipping`, `median_of_kept` and
`deviation_of_kept`; `engine/src/frames/pixel_rejection.cpp`, functions `sigma_clipping`,
`median_of_kept` and `deviation_of_kept`.
Source: [S1].

A sample goes if it is further from the centre than the limits allow. This is called the sigma test
below:

$$
\frac{c - x_i}{s} > L \quad \text{(low)}, \qquad \frac{x_i - c}{s} > H \quad \text{(high)}
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `sigma_test`;
`engine/src/frames/pixel_rejection.cpp`, function `reject_beyond`.
Source: [S1].

An outlier widens the spread it is judged by. One sample that lies the distance $u$ from $n - 1$
equal ones has $s = u / \sqrt{n}$ and lies $u$ from the median:

$$
\frac{u}{s} = \sqrt{n}
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `sigma_test`, which compares this quotient
with the limits.
Starbench's derivation: from the formula for $s$ above, with $n - 1$ equal samples and one far from
them.

However bright it is, such an outlier lies 3 spreads from the median with 9 frames and more only from
10 frames on. At $H = 3$ the method therefore usually keeps a single outlier among fewer than 10
frames. The methods below avoid this in different ways.

## Winsorised sigma clipping

Winsorising moves samples beyond a bound onto the bound. An outlier then still counts, but it cannot
widen the spread much. $C$ is the cutoff `winsorisation_cutoff` and $w_i$ a winsorised sample. Every
pass has three steps:

1. With $C > 0$, samples further than $C$ standard deviations from the median go first, with the
   same limit on both sides:

   $$
   \frac{\lvert x_i - m \rvert}{\mathrm{SD}(x)} > C
   $$

   Code: `engine/src/frames/integration_pixel.cpp`, functions `winsorised` and `sigma_test`.
   Starbench's choice: the cutoff is measured in the spread of the pass and applied before the
   winsorising, so that far outliers do not widen the spread.

   If this rejects something and three or fewer samples remain, the pixel is done.

2. From the median $c$ and the standard deviation $s$ of the rest, the samples are winsorised and
   measured again and again. The bounds act on the samples already winsorised:

   $$
   w_i \leftarrow \min(\max(w_i, c - 1.5 s), c + 1.5 s), \qquad
   c \leftarrow \mathrm{median}(w), \qquad
   s \leftarrow 1.134 \mathrm{SD}(w)
   $$

   Code: `engine/src/frames/integration_pixel.cpp`, function `winsorised`.
   Source: [S1], after [S4] and [S5].

   This ends when $s$ changes by at most 0.05 %, after at most 50 rounds.

3. The [sigma test](#sigma-clipping) with this $c$ and $s$ judges the samples themselves, not the
   winsorised ones.

The factor 1.134 makes up for what winsorising takes from the spread of normally distributed
samples. It is that of the source; the value derived under
[Robust winsorised sigma clipping](#robust-winsorised-sigma-clipping) is 1.133393.

## Averaged sigma clipping

A few samples of one pixel tell little about their noise. This method assumes that the noise grows
with the square root of the signal, as that of light does, and measures the factor $\gamma$ on a
whole row of the frames together. $N$ is the number of samples and $P$ the number of pixels of the
row that count:

$$
\gamma^2 = \frac{1}{N - 1} \sum_{\text{pixels}} \sum_i \frac{(x_i - m)^2}{m}
$$

Code: `engine/src/frames/integration_pixel.cpp`, functions `averaged_terms` and `factor`.
Source: [S2].

Here $m$ is the median of all judged samples of the pixel. A pixel counts if it has at least three
samples and $m > 0$. Each pixel is then clipped with the sigma test and

$$
c = m, \qquad s = \gamma \sqrt{c}
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `averaged`.
Source: [S2].

The median is taken anew after every pass; $\gamma$ stays. A row with $N < P + 16$ gives no factor,
and nothing is clipped in it. A pixel whose median is 0 or less is not clipped. With a region,
$\gamma$ is still measured on the whole rows of the frames.

Measuring on the row lets the method work with few frames. Measured on the pixel alone, one outlier
among $n$ samples, the others equal, would lie at most $\sqrt{n - 1}$ spreads from the median: 1.73
with four frames. The price has two parts:

- $\gamma$ is measured about medians that come from the same few samples, so it reads low: about 0.89
  of the noise with four frames. About 0.5 % of the good samples then go at limits of 4 and 3
  (`tests/integration_test.cpp`), more than the 0.14 % of normally distributed samples that lie
  beyond them.
- Outliers raise the factor of their row, a trail along the row most of all. There the method finds
  less.

Not from [S2] are: judging the samples after the normalisation; leaving out pixels whose median is 0
or less; and going on while more than three samples remain, as in sigma clipping. The threshold of
16 is Starbench's choice: below it a row tells too little about its noise.

## Sensor noise clipping

Here the spread is not taken from the samples but computed from the properties of the sensor.

| Symbol | Meaning |
|---|---|
| $G$, $\rho$, $S$, $F$ | Gain, read noise, scale noise and full scale: `sensor_gain`, `sensor_read_noise`, `sensor_scale_noise` and `sensor_full_scale` |
| $\tau(A)$ | The noise of the model at the signal $A$, both in data numbers |
| $A_i$ | The signal at the centre in data numbers of frame $i$ |
| $\mu_i$, $\sigma_i$ | The median of frame $i$ and the measured noise of one of its pixels |
| $e_i$ | The excess: the measured noise of frame $i$ divided by that of the model |

The model adds the read noise, the noise of the light and a noise in proportion to the signal, such
as errors of the flat:

$$
\tau(A) = \sqrt{\left(\frac{\rho}{G}\right)^2 + \frac{A}{G} + (S A)^2}
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `sensor_noise`;
`engine/src/frames/integration.cpp`, function `sensor_model_noise`.
Source: [S2] and [S3].

It speaks of data numbers of the single frame, so the centre $c = m$ is taken back through the
normalisation of each frame. Every sample then gets a spread of its own:

$$
A_i = F \cdot \max\left(\frac{c - r_i - B_i}{k_i} + o_i, 0\right), \qquad
s_i = \max\left( \frac{k_i e_i \tau(A_i)}{F}, 1.4826 \mathrm{MAD}(x) \right)
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `sensor_noise`.
Source: [S2] for a model evaluated at the level of each frame; the way back through the normalisation,
the excess and the lower bound are Starbench's choice: they fit the model to frames that differ from
it, as described below.

The [sigma test](#sigma-clipping) follows with $s_i$ in place of $s$.

**The excess** makes the model fit the frame. Registration smooths the noise of a frame, and gain or
read noise may not be known exactly:

$$
e_i = \frac{F \sigma_i}{\tau(F \max(\mu_i, 0))}
$$

Code: `engine/src/frames/integration.cpp`, functions `set_sensor_excess` and `sensor_model_noise`.
Starbench's choice: the measured noise decides the level, the model how it changes with the signal.

$\sigma_i$ is 1.4826 times the MAD of the samples of the frame less its smooth background. Samples
further than $3 \sigma_i$ from their median are then left out and the rest measured again, twice. The
background is a smooth surface through the medians of cells [S14]: up to eight cells along the longer
side of the frame, each at least 64 pixels across. Samples of the range rejection do not count.
Unlike the [noise estimate](noise-estimation.md) of a frame, $\sigma_i$ counts the smoothing by the
registration.

$e_i$ is 1 if either noise is not a positive number. A warning appears if it is above 2 or below 0.5
for any frame, because the settings of the sensor may then be wrong.

**The gain from the header.** With `sensor_gain_from_header`, $G$ is the median of `EGAIN` over the frames, which
capture programs write for some cameras, in e⁻/DN. If no frame has it, `sensor_gain` counts,
with a warning. The excess sets the level of the model, so with $S = 0$ only the ratio of read noise and light is
left to the settings, $\rho^2 / G$. A gain below 1 with the default read noise of 10 e⁻ makes it larger than it is
for most sensors of this kind: the limits in the stars become too narrow, and more good samples go than with the
defaults. So the measured noise limits the read noise. With $\hat\sigma_i = F G \sigma_i$ and
$\hat\mu_i = F G \max(\mu_i, 0)$ in electrons:

$$
\rho' = \min\left(\rho, \mathrm{median}_i \sqrt{\max\left(\hat\sigma_i^2 - \hat\mu_i - (S \hat\mu_i)^2, 0\right)}\right)
$$

The report of a run and the HISTORY of the result name $G$ and $\rho'$ as used, and whether `EGAIN` gave $G$.

Code: `engine/src/frames/integration.cpp`, function `take_gain_from_header`.
Starbench's choice: what the light does not explain can at most be read noise.

- **Registered and debayered frames** have less noise, so $\rho'$ comes out too low, down to 0. The limits in the
  stars then grow a little wider than they should be. At 0 the model follows the light alone, and the gain no
  longer matters. Under a bright sky that is nearly right.
- **A pedestal** left in the frames counts as light and lowers $\rho'$ as well. Without the header it raises $\mu_i$
  in the same way.
- **Different gains.** The median counts for all frames, with a warning.

`EGAIN` is not right in every file, which is why this is off by default. A program may write one value
whatever the gain is set to. And if it stores the counts of a 12- or 14-bit camera multiplied by 16 or 4, but writes
the gain for the counts of the camera, that gain is too high by this factor. Then the measured noise leaves room
for the read noise given, and the excess grows, by up to about 4 for 16 and 2 for 4. The warning above 2 therefore
mostly shows the first and mostly not the second. To correct it, switch the header off and enter both, the gain of
the camera divided by 16 or 4 and its read noise.

**The lower bound** $1.4826 \mathrm{MAD}$ is the spread of robust sigma clipping. It takes over where
the frames differ by more than the model allows, as in the cores of stars when the seeing changes. A
sample whose spread is not above 0 stays.

**What it needs.** The normalisation has to bring the frames to one level, for the sky and for the
stars. If the transparency or the exposure changes and the normalisation is `additive_with_scaling`,
often only the sky is at one level, and the cores of stars can be rejected. Local normalisation
follows the stars and avoids this.

## Robust sigma clipping

The spread comes from the MAD, which a few outliers hardly change; see
[Robust statistics](robust-statistics.md#median-absolute-deviation):

$$
c = m, \qquad s = 1.4826 \mathrm{MAD}(x)
$$

Code: `engine/src/frames/integration_pixel.cpp`, functions `robust_sigma` and `robust_test`;
`engine/src/frames/pixel_rejection.cpp`, functions `robust_sigma_clipping`, `mad_of_kept` and
`reject_outside`.
Source: [S6].

The factor 1.4826 makes the MAD of normally distributed samples their standard deviation. A sample
goes if $x_i < c - L s$ or $x_i > c + H s$.

The MAD of few samples varies much from pixel to pixel. Where it happens to be small, good samples
go. The method therefore finds outliers among few frames, but it costs more good samples than sigma
clipping: in simulations with normally distributed samples about 3 % with ten frames and 1.7 % with 15
(`tests/frame_combination_test.cpp`).

## Robust winsorised sigma clipping

It joins the robust start with winsorising. The first centre is the median and the first spread
$1.4826 \mathrm{MAD}(x)$. If the MAD is 0, the spread is instead

$$
s = \sqrt{\frac{1}{n - 1} \sum_i (x_i - m)^2}
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `robust_winsorised`;
`engine/src/frames/pixel_rejection.cpp`, function `winsorised_sigma_clipping`.
Starbench's choice: a MAD of 0, from many equal samples, would end the method although others differ.

Then centre and spread are improved together, for at most 50 rounds or until $s$ changes by at most
0.05 %. In every round the bounds act on the original samples:

$$
w_i = \min(\max(x_i, c - 1.5 s), c + 1.5 s), \qquad
c \leftarrow \mathrm{mean}(w), \qquad
s \leftarrow 1.133393 \mathrm{SD}(w)
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `robust_winsorised`;
`engine/src/frames/pixel_rejection.cpp`, function `winsorised_sigma_clipping`.
Source: [S4] and [S5] for the winsorising and its repetition; the factor is Starbench's derivation
below.

A sample goes as in [robust sigma clipping](#robust-sigma-clipping).

**The factor.** Take a normally distributed variable $Z$ with mean 0 and standard deviation 1,
winsorised at $\pm z$. $\Phi$ is the normal distribution and $\varphi$ its density. The mean of the
squared winsorised variable is

$$
\mathrm{E}\left[\min(\max(Z, -z), z)^2\right]
= 2 \Phi(z) - 1 - 2 z \varphi(z) + 2 z^2 (1 - \Phi(z))
$$

Code: `engine/src/frames/pixel_rejection.cpp`, function `winsorised_sigma_clipping`, which uses the
factor that follows from it.
Starbench's derivation: the integral of the squared winsorised variable over the normal density.

At $z = 1.5$ this is 0.778465. Winsorising thus shrinks the standard deviation to
$\sqrt{0.778465} = 0.882307$ of its value, and $1 / 0.882307 = 1.133393$ restores it.

**The two winsorised methods** differ in these points:

| | Winsorised | Robust winsorised |
|---|---|---|
| Cutoff before winsorising | yes | no |
| First spread | standard deviation | MAD |
| Bounds act on | the samples already winsorised | the original samples |
| New centre | median of the winsorised samples | mean of the winsorised samples |
| Factor | 1.134 | 1.133393 |
| Goes on while | more than 3 samples remain | at least 3 samples remain |
| Can reject every sample of a pixel | yes | no |

## Linear fit clipping

When the sky changes from frame to frame, as with moonlight or a moving gradient, the good samples of
a pixel spread out evenly instead of gathering around one value. Sorted by value they lie near a
sloping line. This method fits that line and rejects what lies far from it, where sigma clipping
would take the frames at both ends.

The kept samples are sorted by value, equal ones by frame. $x_{(\ell)}$ is the sample of rank
$\ell = 0 \dots n - 1$. The line, with the intercept $a$ and the slope $b$, is the one with the least
sum of absolute deviations:

$$
\min_{a, b} \sum_{\ell=0}^{n-1} \left\lvert x_{(\ell)} - (a + b \ell) \right\rvert
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `linear_fit`.
Source: [S1] for the use of this line, [S7] and [S8] for finding it.

The spread is twice the
mean absolute deviation from the line. With the limits $f_L$ (`linear_fit_low`) and $f_H$
(`linear_fit_high`), a sample goes if

$$
s = \frac{2}{n} \sum_{\ell=0}^{n-1} \left\lvert x_{(\ell)} - (a + b \ell) \right\rvert, \qquad
\frac{(a + b \ell) - x_{(\ell)}}{s} > f_L \quad \text{or} \quad
\frac{x_{(\ell)} - (a + b \ell)}{s} > f_H
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `linear_fit`.
Source: [S1] for the test against the line; the factor 2 is Starbench's choice: it sets the unit in
which the two limits count.

Every pass sorts and fits anew. The method ends for a pixel whose spread is at most $10^{-12}$ of its
largest absolute sample, because that is rounding.

## Generalised ESD

ESD stands for extreme Studentised deviate. It is a statistical test that asks how many samples of a
pixel are outliers, up to a share you give. It also finds outliers that hide each other by widening
the spread together.

### The test

The three parameters are $\eta$ (`esd_outliers`), $\alpha$ (`esd_significance`) and $q$
(`esd_low_relaxation`). The test takes out one sample after another, at most

$$
\min(\lfloor \eta n \rfloor, n - 2)
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `generalised_esd`.
Starbench's choice: the user gives the number as a share, and two samples always remain.

Before each step $\nu$ samples are left, first all $n$ of them. The one furthest from their mean
$\bar{x}$ is taken out, with the test value

$$
T_\nu = \max_i \frac{\lvert x_i - \bar{x} \rvert}{q_i \thinspace \mathrm{SD}(x)}
$$

Code: `engine/src/frames/integration_pixel.cpp`, function `generalised_esd`.
Source: [S9] for the statistic; the relaxation $q$ is Starbench's choice: it lets the user spare
samples below the mean.

Mean and standard deviation include this sample. $q_i = q$ for a sample below the mean and $q_i = 1$
for the others. $T_\nu$ is compared with a critical value, in which $t$ is the quantile of Student's t
distribution with $\nu - 2$ degrees of freedom at the probability $1 - \alpha / (2 \nu)$:

$$
\lambda_\nu = \frac{(\nu - 1) t}{\sqrt{(\nu - 2 + t^2) \nu}}
$$

Code: `engine/src/frames/integration_pixel.cpp`, functions `esd_critical_values` and
`student_t_quantile`.
Source: [S9] and [S10]; [S11] for the quantile.

The outliers are the samples of all steps up to the last one with $T_\nu > \lambda_\nu$. The others
come back. A step that stays below its critical value therefore does not end the test.

### What the parameters do

- $\eta$ limits how many samples can go. At the default of 0.3 nothing goes with three samples, and
  the test begins with four.
- $\alpha$ is about the chance of finding an outlier where there is none, from about 15 samples on
  and with $q = 1$ [S10]. A smaller value rejects less.
- $q$ makes the test more lenient below the mean.

## Large-scale rejection

A satellite trail or a cloud has faint edges. There each sample is too close to the others for any
test on a single pixel, although the core beside it was rejected. Large-scale rejection leaves out
the surroundings of large rejected areas too. It follows the pixel rejection, for each frame, each
channel and each side by itself.

$J$ is `large_scale_low_layers` or `large_scale_high_layers`, $g$ is `large_scale_low_growth` or
`large_scale_high_growth`. The parameter `large_scale` chooses the sides.

1. The samples the pixel rejection took on this side form a map of ones and zeros. Samples of the
   range rejection do not count.
2. The map $M_0$ is smoothed $J$ times, with the kernel $h = (1, 4, 6, 4, 1) / 16$ along rows and
   columns and the spacing $2^j$ between its taps. $X$ and $Y$ are column and row:

   $$
   M_{j+1}(X, Y) = \sum_{\delta=-2}^{2} \sum_{\varepsilon=-2}^{2} h_\delta h_\varepsilon
   M_j(X + 2^j \delta, Y + 2^j \varepsilon), \qquad j = 0 \dots J - 1
   $$

   Code: `engine/src/frames/large_scale_area.cpp`, function `large_scale_area_rows`;
   `engine/src/multiscale/starlet.cpp`, function `starlet_kernel`.
   Source: [S15] and [S16] for the smoothing, that of the [starlet transform](starlet-transform.md);
   its use on a map of rejected samples is Starbench's choice: small structures fade in it first.

   Beyond the edges of the frame the map continues mirrored.

3. The area where $M_J \ge \tfrac{1}{2}$ counts as large. It grows in every direction, as a square,
   by this number of pixels:

   $$
   g \cdot 2^{J - 1}
   $$

   Code: `engine/src/frames/large_scale_area.cpp`, function `large_scale_area_rows`.
   Starbench's choice: the growth is measured in half the size of the structures that count.

4. Every sample of the frame in the grown area that was still kept goes on this side.

Up to $J = 3$ every value of the smoothed map is a multiple of $2^{-8J}$, which a 32-bit float holds
exactly. The area is then computed in whole numbers, which is faster and gives the same area.

The kernel gives the narrowest rejected area that counts as large. A single rejected pixel reaches
$(11/64)^2 = 0.03$ with two layers and is not grown:

| Layers $J$ | 1 | 2 | 3 | 4 | 5 | 6 |
|---|---|---|---|---|---|---|
| Straight band, width in pixels | 2 | 4 | 7 | 13 | 26 | 52 |
| Square, side in pixels | 3 | 5 | 10 | 20 | 40 | 80 |

**Flats.** Masters has the switch `large_scale_flats` for flats. It uses the same function on both
sides, always with $J = 2$ and $g = 2$. If the grown areas would take every sample a pixel still
has, the pixel keeps the mean it had before.

## Automatic choice

The number of frames decides which method can work. `automatic` chooses:

| Frames | Masters | Preprocessing, for the lights | Reference of Local Normalisation |
|---|---|---|---|
| 1 or 2 | `none` | `none` | `none` |
| 3 to 5 | `percentile_clipping`; `min_max` for frames that are not normalised | `percentile_clipping` | `min_max` |
| 6 to 9 | `robust_sigma_clipping` | `robust_sigma_clipping` | `winsorised_sigma_clipping` |
| 10 or more | `winsorised_sigma_clipping` | `winsorised_sigma_clipping` | `winsorised_sigma_clipping` |

The names are those of each command: from 10 frames on Masters uses the robust winsorised method and
the other two the winsorised one.

Code: `engine/src/frames/frame_combination.cpp`, function `automatic_frame_rejection`;
`engine/src/preprocessing/preprocessing_settings.cpp`, function `automatic_integration_rejection`;
`engine/src/frames/local_normalisation.cpp`, function `rejection_for`.
Source: [S13] for percentile clipping below 6 frames; the rest is Starbench's choice: the reasons
follow.

The reasons for Masters and Preprocessing:

- Fewer than 6 frames give no usable spread. Percentile clipping needs none.
- Bias and dark frames are not normalised, and their level is only the offset of the camera. Shares
  of such a level say nothing about the noise, so Masters trims them with min/max instead.
- With 6 to 9 frames a single outlier hides in the standard deviation, as shown under
  [Sigma clipping](#sigma-clipping), but not in the MAD.
- From 10 frames on winsorising keeps an outlier from widening the spread, and the spread need not
  rest on the MAD of a few samples.

The reference of Local Normalisation takes winsorising from 6 frames on. It too removes a single
outlier among 6 to 9 samples. On eight made-up frames the result was a little less noisy than with the
robust method, and a faint trail stayed a little more visible.

## Edge cases

- **NaN and infinite samples** are left out before the rejection and counted apart. They do not
  count for $n$.
- **No spread.** If all kept samples are equal, only min/max rejects some. If only the MAD is 0, robust
  sigma clipping ends for the pixel, and the robust winsorised method starts from the standard
  deviation. In generalised ESD the steps end, and those already done still count.
- **All samples rejected**, by a method that can do so (see [Passes](#passes)) or by large-scale
  rejection. In Integration the pixel then gets the median of the samples left after the range
  rejection, in the normalisation of the output. If the range rejection left none, it is the median
  of those it took. The report counts these pixels.
- **NaN in the result.** A pixel becomes NaN if it has no finite sample, or if the weights of the
  samples kept add up to 0 in a weighted mean.
- **Colour.** Every channel is judged by itself, so a sample can go in one channel and stay in
  another.

Code: `engine/src/frames/integration.cpp`, function `integrate_frames`;
`engine/src/frames/integration_pixel.cpp`, functions `combine_kept` and `reject`;
`engine/src/frames/pixel_rejection.cpp`, function `combine`.

## Accuracy

Samples are judged and combined in double precision; the result is stored in 32-bit floating point.

- **CPU.** The result has the same bits for every number of threads and every memory budget
  (`tests/integration_test.cpp`, `tests/frame_combination_test.cpp`).
- **GPU, bit-equal.** The kernel `engine/src/frames/integration.comp` runs every method of the table
  under [Which command offers what](#which-command-offers-what), for Integration and for Masters, with
  the bits of the CPU (`tests/integration_gpu_test.cpp`, `tests/frame_combination_gpu_test.cpp`); the
  tests count every NaN as equal. Single pixels it cannot compute exactly go to the CPU. The CPU takes
  the whole run if the device has no 64-bit floating point or too little memory, with more than 512
  frames, or if settings or normalisations are too large or small for exact results. The report then
  says why.
- **Large-scale rejection** of Integration has the bits of the CPU on a device too
  (`tests/integration_gpu_test.cpp`): it takes part in both passes, and the CPU grows the areas between
  them. `tests/integration_large_scale_test.cpp` compares the areas in whole numbers with those of the
  smoothing in floats.
- **CPU only.** Large-scale rejection for flats, and averaged sigma clipping of a region narrower than
  the frames.

What the methods cost and find, as the tests hold it:

- Ten normally distributed samples at the default limits: sigma clipping rejects less than 0.1 % of
  them, and the mean is less than 1 % noisier than without rejection. Robust sigma clipping rejects
  more than 2 %, and the mean is more than 4 % noisier (`tests/frame_combination_test.cpp`).
- Three to five frames whose level is 100 times their noise: the noise after percentile clipping is
  within 1 % of that of the plain mean, and at least 8, 4 and 2 % below that of min/max for 3, 4 and 5
  frames (`tests/frame_combination_test.cpp`).
- One frame of eight with a trail whose halo is 1.5 times the noise: the pixel rejection leaves more
  than 60 % of what the halo adds to a plain mean. Large-scale rejection of the high side, with the
  default layers and growth, leaves less than a quarter of it, and an isolated hot pixel is not grown
  (`tests/integration_large_scale_test.cpp`).

## Sources

- [S1] Pleiades Astrophoto, reference documentation of the tool ImageIntegration of PixInsight,
  section "Pixel Rejection", cited in full below under winsorised sigma clipping. Used for: range
  rejection, percentile clipping, sigma clipping, winsorised sigma clipping and linear fit clipping.
- [S2] National Optical Astronomy Observatory, IRAF, help text "imcombine" (avsigclip and ccdclip) and
  the procedures `ic_aavsigclip` and `ic_mavsigclip` of `icaclip.gx`, read 2026-12-13 at
  https://github.com/iraf-community/iraf; no code taken. Used for: averaged sigma clipping and the
  noise model of sensor noise clipping; of the help text also the scale and zero options, for the
  normalisation of the judged samples.
- [S3] J. C. Shaw and K. Horne, "Noise model-based cosmic ray rejection for WF/PC images",
  Astronomical Data Analysis Software and Systems I, ASP Conference Series 25 (1992), 311. Used for:
  the noise model of sensor noise clipping.
- [S4] J. W. Tukey and D. H. McLaughlin, "Less vulnerable confidence and significance procedures for
  location based on a single sample: trimming/winsorization 1", Sankhya A 25 (1963), 331-352. Used
  for: min/max and winsorising.
- [S5] P. J. Huber, "Robust Statistics", Wiley 1981. Used for: measuring centre and spread together by
  repeated winsorising at 1.5 spreads.
- [S6] P. J. Rousseeuw and C. Croux, "Alternatives to the Median Absolute Deviation", Journal of the
  American Statistical Association 88 (1993), 1273-1283. Used for: the spread from the MAD.
- [S7] G. Bassett and R. Koenker, "Asymptotic Theory of Least Absolute Error Regression", Journal
  of the American Statistical Association 73 (1978), 618-622. Used for: the line of least absolute
  deviation.
- [S8] G. O. Wesolowsky, "A new descent algorithm for the least absolute value regression problem",
  Communications in Statistics - Simulation and Computation 10 (1981), 479-491. Used for: finding
  that line from point to point.
- [S9] B. Rosner, "Percentage Points for a Generalized ESD Many-Outlier Procedure", Technometrics
  25 (1983), 165-172. Used for: generalised ESD.
- [S10] NIST/SEMATECH, e-Handbook of Statistical Methods, section 1.3.5.17.3,
  https://www.itl.nist.gov/div898/handbook/eda/section3/eda35h3.htm. Used for: the two-sided form of
  generalised ESD and how far its significance can be trusted.
- [S11] NIST Digital Library of Mathematical Functions, <https://dlmf.nist.gov/>, 8.17.22 and
  8.17.4. Used for: the incomplete beta function, from which the quantile of Student's t is computed.
- [S12] S. B. Howell, "Handbook of CCD Astronomy", 2nd edition, Cambridge University Press 2006,
  chapter 4. Used for: masters as the mean of frames whose outliers were removed first, and the
  normalisation against a reference frame.
- [S13] robyx, "WBPP 2.4.0 released", PixInsight Forum, Pleiades Astrophoto, 2022-03-15,
  https://pixinsight.com/forum/index.php?threads/wbpp-2-4-0-released.18182/ (read 2026-12-13). Used
  for: the automatic rejection by the number of frames, percentile clipping below 6 frames.
- [S14] R. G. Keys, "Cubic convolution interpolation for digital image processing", IEEE
  Transactions on Acoustics, Speech, and Signal Processing 29 (1981), 1153-1160. Used for: the cubic
  convolution that carries the background between the cells.
- [S15] J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The Multiscale
  Approach", Cambridge University Press (1998), chapter 1. Used for: the smoothing with growing
  spacing.
- [S16] J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd edition, Springer
  (2006), chapter 2. Used for: its kernel, the B3 spline.
- [S17] Pleiades Astrophoto, reference documentation of the tool ImageIntegration of PixInsight,
  section "Image Normalization", generated 2014-02-18,
  https://pixinsight.com/doc/tools/ImageIntegration/ImageIntegration.html, no longer served there.
  Used for: a normalisation of its own for the rejection.

Winsorised sigma clipping, the method `winsorised_sigma_clipping` of Integration:

This is the
method as the reference documentation of the tool ImageIntegration of PixInsight describes it
in pseudo-code (Pleiades Astrophoto, generated 2014-02-18, section "Pixel Rejection",
https://pixinsight.com/doc/tools/ImageIntegration/ImageIntegration.html, no longer served
there and read in the copy of 2024-04-19 at https://web.archive.org; winsorising after J. W.
Tukey and D. H. McLaughlin, Sankhya A 25, 1963, and P. J. Huber, Robust Statistics, 1981).

Large-scale rejection, the parameters `large_scale` and those that begin with it:

A public description of the method was not found: the release notes of version 1.8.5 of
PixInsight (J. Conejero, "PixInsight 1.8.5 Released", PixInsight Forum, 2017-08-03,
https://pixinsight.com/forum/index.php?threads/pixinsight-1-8-5-released.10883/) name a
large-scale rejection of ImageIntegration by layers and growth for low and high values without
saying how. The method above is Starbench's, with those four parameters.
