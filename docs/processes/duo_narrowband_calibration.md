<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Duo Narrowband Calibration

`duo_narrowband_calibration` · Menu: Colour · Linear data: yes · GPU: CPU only

Balances a linear colour image taken through an H-alpha and O III filter. Each channel keeps
its own detail, including the different signals in green and blue.

## When to use it

- You have a stack from a one-shot colour (OSC) camera and want to keep working in RGB. Use
  **Physical** to keep a consistent line reference across fields. Use **Aesthetically balanced**
  to make a faint second colour easier to see in extended nebulosity.
- Start with a debayered, linear image. Remove gradients first and stretch afterwards.
  For independent line images use [Dual-Band Separation](dual_band_separation.md). For a
  broadband exposure use [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md).

## In the program

1. Open **Process › Colour › Duo Narrowband Calibration**. Under **Camera**, select the actual
   OSC sensor and protective glass. The window can suggest curves from the header. **Import
   Curve** adds a missing channel or filter and offers the optional curve database.
2. Select the measured dual-band filter curve if available. Otherwise leave **Filter curve**
   at **None** and enter the two full widths in nanometres. This assumes rectangular bands
   centred on the two lines, with equal peak transmission. It cannot describe a band shift in
   a fast telescope or unequal transmission at the two lines.
3. Choose **Gaia photometry** if the relative channel gains are unknown. A plate solution and
   enough unsaturated stars with spectra are needed. **Solve first** can find the solution.
   The stars measure the gains. The nebula's line reference sets the colours. Narrow stellar
   absorption features are blurred in Gaia spectra, which can bias the fit in very narrow bands.
4. Choose **Sensor and filter only** for equal gains, including starless data. This works
   offline without a plate solution. An earlier white balance or separate normalisation of
   the channels may invalidate the equal-gain assumption.
5. Choose the **Mode** and click **Apply**. The window shows the factors and, for Gaia, the
   stellar fit. At least 10 usable stars with Gaia spectra are needed for that fit. If
   there are too few, use a catalogue with spectra or choose **Sensor and filter only**
   when the channel gains are equal. There is no live preview. In **Aesthetically balanced**,
   start at the default strength of 0.6. A strength of 0 gives the physical result.

## Parameters

<!-- BEGIN GENERATED PARAMETERS duo_narrowband_calibration -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Calibration | `factors` | | one of `fit`, `response`, `given` | `fit` | | Gaia steps keep the final factors. Sensor-only steps keep the physical response and measure the balance again.<br>`fit` (Gaia photometry): Fit the channel gains on catalogue stars.<br>`response` (Sensor and filter only): Assume equal gains. Works without stars or a plate solution.<br>`given` (Given factors): Apply final factors directly, including any balance. |
| Mode | `mode` | | one of `physical`, `balanced` | `physical` | `factors` is `fit` or `response` | Choose a physical line reference or also balance the nebula's colours.<br>`physical` (Physical): Equal H-alpha and O III 500.68 nm energy flux gives grey.<br>`balanced` (Aesthetically balanced): Also bring the red and cyan contrasts closer together. |
| Balance strength | `strength` | | real number from 0 to 1 | `0.6` | `mode` is `balanced`, and `factors` is `fit` or `response` | At 0 keep the physical result. At 1 match the contrasts of extended red and cyan structures, with at most a fourfold relative change. |
| Colour sensor | `colour_sensor` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe duo_narrowband_calibration` prints it | `ideal` | `factors` is `fit` or `response` | Select the OSC sensor with its three response curves. Import missing curves or download the optional database under Import Curve. |
| Protective glass | `glass` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe duo_narrowband_calibration` prints it | `none` | `factors` is `fit` or `response` | The window or built-in filter in front of the sensor. |
| Filter curve | `front_filter` | Camera | one of a list that the program puts together when it runs; `starbench-cli describe duo_narrowband_calibration` prints it | `none` | `factors` is `fit` or `response` | Choose the dual-band transmission curve. None uses the two widths below. |
| H-alpha width | `ha_width` | Camera | real number from 1 to 50 nm | `7` nm | `front_filter` is `none`, and `factors` is `fit` or `response` | Full width of the band centred at 656.28 nm. |
| O III width | `oiii_width` | Camera | real number from 1 to 50 nm | `7` nm | `front_filter` is `none`, and `factors` is `fit` or `response` | Full width of the band centred at 500.68 nm. |
| Solve first if the image has no solution | `solve_first` | Stars | `true` or `false` | `false` | `factors` is `fit` | On: an image without an astrometric solution is plate solved first, from the position and scale in its header, and the solution is written into its header keywords. Off: such an image is refused. |
| Catalogue stars | `star_limit` | Stars | one of `automatic`, `magnitude` | `automatic` | `factors` is `fit` | Which stars of the field are asked for: automatically the brightest down to G = 15, where the catalogue's spectra end, or down to a brighter magnitude limit. Automatically, a catalogue that ends sooner, such as a local catalogue offline, gives the stars it holds, and a warning says how deep they go.<br>`automatic` (Automatic): Use up to 600 stars with spectra down to G = 15 or as deep as the catalogue goes.<br>`magnitude` (Magnitude limit): Use up to 600 stars with spectra down to the chosen magnitude limit. |
| Magnitude limit | `magnitude_limit` | Stars | real number from 6 to 15 mag | `13` mag | `star_limit` is `magnitude`, and `factors` is `fit` | The faintest stars asked for, in Gaia's G magnitude. A brighter limit asks for fewer stars and spectra. Used with Catalogue stars: Magnitude limit. |
| Saturation level | `saturation_level` | Fine tuning | real number from 0 to 1 | `0` | `factors` is `fit` | A star with a sample at or above this level in its aperture counts as saturated and is left out. 0 recognises saturated stars by their flat top alone. |
| Search radius | `search_radius` | Fine tuning | real number from 0.5 to 50 px | `3` px | `factors` is `fit` | How far from where the solution puts a catalogue star the star found in the image may lie. |
| Aperture | `aperture` | Fine tuning | real number from 1 to 5 FWHM | `2` FWHM | `factors` is `fit` | The radius of the circle in which a star's light is summed, in FWHMs of the stars. 2 holds nearly all of it. |
| Red factor | `red_factor` | Fine tuning | real number from 0.01 to 100 | `1` | `factors` is `given` | Final multiplier of this channel. |
| Green factor | `green_factor` | Fine tuning | real number from 0.01 to 100 | `1` | `factors` is `given` | Final multiplier of this channel. |
| Blue factor | `blue_factor` | Fine tuning | real number from 0.01 to 100 | `1` | `factors` is `given` | Final multiplier of this channel. |
| Kept curves | `kept_curves` | Fine tuning | text of at most 2000000 bytes that the program fills in; the window has no field for it | empty | | The imported curves these settings use, as they were when a step or an adjustment layer was made with them, so that it gives the same result whatever the folder of imported curves comes to hold. The program fills it in; empty, the curves are read from the folder. |
| Kept sensor response | `kept_response` | Fine tuning | text of at most 512 bytes that the program fills in; the window has no field for it | empty | | Physical factors saved for this sensor, glass and filter. A step can use them without the optional curve database. |

<!-- END GENERATED PARAMETERS duo_narrowband_calibration -->

A Gaia step stores its final factors. **Given factors** applies these directly, including any
balance already made. A sensor-only step saves the physical factors for the chosen instrument.
It can be replayed without the optional Siril database and measures the nebular contrast again
when applied to a new image. A change to the sensor, glass, filter or active bandwidths needs
the corresponding curves again. Steps saved before the factors were stored still need them.

Both methods keep the curves imported from files. To repeat a Gaia fit, reopen its settings
from the history and change **Given factors** to **Gaia photometry**. The panel names the saved
curves and indicates any that have changed or disappeared. **Take Imported Curves** uses the
current versions for the next application. It replaces the three sensor channels together.
If a channel is missing, all three saved channels stay in use. The original step stays unchanged.

## Method

1. Calculate what each channel records from equal incident energy flux in H-alpha at 656.28 nm
   and O III at 500.68 nm. The [line response](dual_band_separation.md#mathematics) includes
   any O III at 495.89 nm and H-beta at 486.13 nm passed by the filter [S1] [S2].

   Code: `engine/src/processes/duo_narrowband_calibration.cpp`, function `line_reference`.

2. With Gaia, compare measured stars with their [synthetic photometry](../methods/synthetic-photometry.md)
   through the same curves. Fit the gains with the two slopes fixed at one. Green and blue
   through the O III band may have nearly identical predicted colours. Only stars with
   spectra enter the fit.

   Code: `engine/src/processes/spectrophotometric_colour_calibration.cpp`, function `fit_colour_to_catalogue`.

3. In the balanced mode, measure red and cyan contrast after physical calibration, across the
   same patches of sky. Adjust red relative to both green and blue together.

   Code: `engine/src/processes/duo_narrowband_calibration.cpp`, functions `contrasts` and `balance_duo`.

4. Multiply each channel by its own final factor. No background is subtracted.

   Code: `engine/src/processes/duo_narrowband_calibration.cpp`, function `compute`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $c$ | Red, green or blue channel |
| $H_c, O_c$ | Channel responses to unit energy flux in each line group, on a common scale |
| $g_c$ | Relative gain from the stellar fit, or one for equal gains |
| $w_c, f_c$ | Expected signal of the reference and the resulting physical factor |
| $D_R, D_C$ | Red and cyan contrast in sample units after physical scaling |
| $s, q$ | Balance strength and the additional relative red multiplier |

For a photon-counting detector each line contributes its wavelength times the sensor response
and transmissions at that wavelength, on a common scale. The O III group includes the weak line
at 1/2.98 of the strong line's energy flux [S2]. The hydrogen group assumes H-beta at 1/2.86 of
H-alpha wherever the filter passes it [S1]. Dust can change this last ratio.

$$
w_c = g_c (H_c + O_c), \qquad f_c = \frac{\min_j w_j}{w_c}.
$$

Code: `engine/src/processes/duo_narrowband_calibration.cpp`, functions `line_reference` and `response_factors`.
Starbench's derivation: multiplying each reference signal by its factor gives the same minimum
in all three channels. The fixed-slope [stellar fit](spectrophotometric_colour_calibration.md#the-factors)
folds the gain into that same correction.

**Physical** gives a defined white for this model. Channel overlap, continuum and nearby lines
such as N II remain in the image. RGB ratios do not give isolated line fluxes or an absolute
flux calibration. Stellar colours in this image are also limited by the two passbands.

In **Aesthetically balanced**, take medians of red and of the mean of green and blue in
9 by 9 patches on a symmetric grid of at most 256 by 256 patches. Mirrored patch positions
and horizontal and vertical neighbours give the same estimate after a quarter turn.
For each colour the contrast
is the 95th percentile of the medians minus the 20th. The median suppresses isolated bright
pixels and many stars. Large stars, halos and residual gradients can still affect it.

$$
q = \left(\min(4,\max(0.25,D_C/D_R))\right)^s.
$$

Code: `engine/src/processes/duo_narrowband_calibration.cpp`, function `balance_duo`.
Starbench's choice: the exponent gives a continuous adjustment between the physical reference and
equal contrast, with at most a fourfold relative change.

Multiply the red factor by $q$ and divide all three factors by their new maximum. Green and blue
keep their ratio. Their mean enters only the measurement. The calculated factors are positive and
the largest is one.

## Edge cases, NaN and colour

- Exactly three channels are required. The process refuses a missing sensor and a channel
  response below one percent of the strongest. The filter and protective glass must each
  transmit at least 10% of their own peak at both main lines. This rejects slight leakage
  from an unrelated band, for example through an O III and S II filter at H-alpha.
  A measured filter curve must dip below half the weaker line's transmission between the two
  main lines, to exclude a single broad passband.
- NaN stays NaN and infinities retain their sign. Contrast measurements use only pixels finite
  in every channel. Values outside 0 to 1 remain unclipped.
- The process keeps the physical balance with a warning if fewer than 32 patches or 16 pairs
  of horizontal or vertical neighbours are usable, if either contrast fails the noise check,
  or if balancing would take a factor below 0.01. A patch needs 41 usable pixels. Compact
  nebulae can cover too little of the field.
- Contrast must exceed four times the median absolute difference between neighbours. With
  quantised data that median can be zero even in pure noise. In that case the check uses the
  mean absolute difference instead. It must also be smaller than the mean absolute deviation
  of the patch levels from their median. Each difference or deviation is capped at the measured
  contrast before averaging to limit the influence of bright outliers.
- Selection and mask weights mix the corrected and original pixels. Measurements use the whole
  image. A previous broadband calibration and flux scale are removed from the header.

## GPU

<!-- BEGIN GENERATED GPU duo_narrowband_calibration -->

The process runs on the CPU only.

<!-- END GENERATED GPU duo_narrowband_calibration -->

The window, command line, Python and MCP use the same CPU calculation, including the final
multiplication.

## From the command line and Python

- `starbench-cli apply duo_narrowband_calibration in.xisf out.xisf --colour-sensor spcc.sony_imx477 --factors response --mode balanced --strength 0.6`
  uses the nominal 7 nm bands. See [Command line](../cli.md).
- `starbench.duo_narrowband_calibration(image, colour_sensor="spcc.sony_imx477", factors="response")`
  applies the physical reference with equal gains. See [Python](../python.md).
- `result = starbench.calibrate_colour(image, duo_narrowband=True, colour_sensor="spcc.sony_imx477")`
  fits the gains with Gaia. To repeat the result without the catalogue use
  `starbench.duo_narrowband_calibration(other, **result["parameters"])`.

## Sources

- [S1] D. E. Osterbrock and G. J. Ferland, "Astrophysics of Gaseous Nebulae and Active Galactic
  Nuclei", 2nd edition, 2006. Used for: the Case B Balmer decrement of 2.86.
- [S2] P. J. Storey and C. J. Zeippen, "Theoretical values for the [O III] 5007/4959 line-intensity
  ratio and homologous cases", MNRAS 312 (2000), 813-816. Used for: the O III ratio of 2.98.

## See also

- [Gradient Removal](gradient_removal.md)
- [Dual-Band Separation](dual_band_separation.md)
- [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md)
- [Colour Balance](colour_balance.md)
