<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Broadband Star Colour

`broadband_star_colour` · Menu: Colour · Linear data: yes · GPU: CPU only

Broadband Star Colour gives the stars of a narrowband colour image the colours they would have
through broadband red, green and blue filters. Each star keeps its brightness, and the nebula around
the stars stays as it is.

## When to use it

- You combined H-alpha, O III or S II into a colour image, or used a colour camera behind a
  dual-band filter, and the stars look pink, teal or white. They show the colours of the lines and
  not their own.
- You have an image of the stars alone, such as a star removal leaves, and want to colour it before
  you put it back.
- Apply it to the linear image. The colours are measured as ratios of light, which a stretch
  changes.
- An astrometric solution makes the colours better, because the catalogue then knows the stars.
  [Plate Solve](../procedures/plate_solve.md) makes one. Without it, the process estimates the
  colours from the image.
- Not for an image taken through broadband filters: its stars have their colours already, and
  [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md) balances them.
  That process with **Typical star** also takes the common tint off the stars of a narrowband image,
  but changes the nebula with them.

### Which source to take

**Sources** decides where the colours come from:

| Sources | Take it when |
|---|---|
| Catalogue, then measured | the usual case: the catalogue where it knows a star, the light of the star itself for the others |
| Catalogue | only colours that rest on the catalogue are to be used; the other stars follow **Other stars** |
| Measured | the image has no solution, or only the light in the image is to count |

A colour from a spectrum is the most exact, one from the light in the image the least. Two narrow
bands say little about a star: they give the temperature of a black body that fits, and a star with
strong absorption lines or behind much dust differs from it. [Accuracy](#accuracy) gives numbers.

## In the program

Each star takes its colour from its Gaia spectrum, else from its colour BP - RP (through the
relation the field's stars with a spectrum show, or as a black body), else from its own light in the
image's channels, turned into the colour of the black body that gives that light. The image needs an
astrometric solution for the catalogue (or "Solve first if the image has no solution"); without one,
or with Sources "Measured", the stars' own light alone is used. With Sources "Catalogue" and no
solution, all stars follow "Other stars".

The window shows how many stars took their colour from which source. The history keeps the result,
so undo and redo need neither the catalogue nor the network. A replay runs the process again and
asks the catalogue as Apply does.

- **Broadband Colours** describes the camera the stars are to look as if taken with, and the white.
  It works as in [Spectrophotometric Colour
  Calibration](spectrophotometric_colour_calibration.md#the-camera). **As the image's calibration**
  takes the white reference that the image was calibrated with, else the average spiral galaxy.
- **Image Channels** describes the filters the image was taken through. The section is folded at
  first. It matters only for colours measured in the image. **As the image's calibration** takes the
  curves that the image's colour calibration left in the header. If there are none, the narrowband
  lines below it count, and a warning says so.

The window shows only the rows of the camera you chose. **Import Curve...** below the settings reads
a curve from a text file; see [Spectral curves](../procedures/spectral_curves.md).

There is no live preview. After **Apply** the window also shows how many stars were saturated, down
to which magnitude the catalogue was used, and how many stars have a measured colour far from that
of the catalogue. If the catalogue stars set the balance of the channels, a plot shows the measured
colours against the expected ones.

## Parameters

<!-- BEGIN GENERATED PARAMETERS broadband_star_colour -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Strength | `strength` | | real number from 0 to 1 | `1` | | How far the stars' colours go to the broadband colours: 1 all the way, 0 not at all. |
| Saturation | `saturation` | | real number from 0 to 4 | `1` | | The saturation of the new colours: 1 as the curves give them, 0 grey, above 1 stronger. |
| Reach | `reach` | | real number from 0.5 to 3 | `1.5` | | How far out from its centre a star takes its colour, as a factor of its fitted size: larger takes in more of the halo, smaller keeps to the core. |
| White reference | `white_reference` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `calibration` | | The spectrum that is to look white. As the image's calibration: the white reference its colour calibration made neutral, where the image remembers it, else the average spiral galaxy (Sb). |
| Camera | `target_camera` | Broadband Colours | one of `not_known`, `colour`, `mono` | `not_known` | | The camera the stars are to look as if taken with: not known (the ideal broad bands with a flat efficiency), a colour camera by its sensor, or a mono camera with red, green and blue filters. Set to `mono` by giving `target_sensor`, `red_band`, `green_band` or `blue_band`, unless given.<br>`not_known` (Not known): The camera is not known: each channel takes the ideal band (blue 400 to 500 nm, green 500 to 600 nm, red 600 to 700 nm) with a flat efficiency, a rough start.<br>`colour` (Colour camera): A one-shot colour camera: its sensor stands for the curves of its red, green and blue pixels.<br>`mono` (Mono camera with filters): A mono camera that took red, green and blue through three filters: the sensor's efficiency and the filters' curves, or narrowband lines. |
| Sensor | `target_colour_sensor` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal` | `target_camera` is `colour` | The colour sensor the stars are to look as if taken with, by maker and model. The curves of a colour sensor are the response of its red, green and blue pixels as the makers of cameras with that sensor publish them: the colour filters of the pixels and the sensor's efficiency together, so no sensor curve is added. The collection does not say which glass was in front when they were measured; where a curve ends (many end at about 700 nm, where the published graph ends) it counts as 0 beyond, as if a UV/IR cut were in front. Used with Camera: Colour camera. |
| Sensor | `target_sensor` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `flat_qe` | `target_camera` is `mono` | The quantum efficiency of the mono sensor the stars are to look as if taken with; Not known for a flat efficiency. Used with Camera: Mono camera with filters. |
| Protective glass | `target_glass` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `none` | `target_camera` is `colour` or `mono` | The window in front of that sensor: clear, a UV/IR cut (400 to 700 nm), or a camera's built-in filter. Used with Camera: Colour camera and Mono camera with filters. |
| Red | `red_band` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_red` | `target_camera` is `mono` | The broadband curve of the red channel the stars are to look as if taken through. Used with Camera: Mono camera with filters. |
| Green | `green_band` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_green` | `target_camera` is `mono` | The broadband curve of the green channel the stars are to look as if taken through. Used with Camera: Mono camera with filters. |
| Blue | `blue_band` | Broadband Colours | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_blue` | `target_camera` is `mono` | The broadband curve of the blue channel the stars are to look as if taken through. Used with Camera: Mono camera with filters. |
| Sources | `colour_sources` | Colour Sources | one of `catalogue_and_measured`, `catalogue`, `measured` | `catalogue_and_measured` | | Where the stars' colours come from: the catalogue first and the stars' own light for the others, the catalogue alone, or the stars' own light alone (without the catalogue).<br>`catalogue_and_measured` (Catalogue, then measured): The catalogue's spectra and colours, and the stars' own light for stars the catalogue does not give.<br>`catalogue` (Catalogue): Only the catalogue's spectra and colours.<br>`measured` (Measured): Only the stars' own light in the image's channels; the catalogue is not asked. |
| Other stars | `other_stars` | Colour Sources | one of `unchanged`, `median`, `white` | `unchanged` | | What the stars get whose colour no source gives: they stay as they are, take the median colour of the others, or turn white.<br>`unchanged` (Unchanged): They keep the colour they have.<br>`median` (Median colour): The median colour of the stars that got one.<br>`white` (White): The colour of the white reference. |
| Catalogue stars | `catalogue_depth` | Colour Sources | one of `automatic`, `magnitude` | `automatic` | `colour_sources` is `catalogue_and_measured` or `catalogue` | How deep the catalogue is asked: automatically down to the faintest star found in the image (G 19 at most), or down to a magnitude limit. Automatically, a catalogue that ends sooner, such as a local catalogue offline, gives the stars it holds, and a warning says how deep they go.<br>`automatic` (Automatic): Down to the faintest star found, G 19 at most, or as deep as the catalogue goes where it ends sooner.<br>`magnitude` (Magnitude limit): Down to the magnitude limit. |
| Magnitude limit | `magnitude_limit` | Colour Sources | real number from 6 to 19 mag | `17` mag | `catalogue_depth` is `magnitude`, and `colour_sources` is `catalogue_and_measured` or `catalogue` | The faintest stars asked for, in Gaia's G magnitude. Used with Catalogue stars: Magnitude limit. |
| Solve first if the image has no solution | `solve_first` | Colour Sources | `true` or `false` | `false` | `colour_sources` is `catalogue_and_measured` or `catalogue` | On: an image without an astrometric solution is plate solved first, from the position and scale in its header, and the solution is written into its header keywords. Off: such an image takes its stars' colours from their own light, or with Sources Catalogue from Other stars. |
| Typical star | `typical_temperature` | Colour Sources | real number from 2500 to 40000 K | `5000` K | `colour_sources` is `catalogue_and_measured` or `measured` | The temperature of the median star of the image, for measured colours when neither the catalogue nor the image's colour calibration gives the balance of the channels. |
| Channels | `channels` | Image Channels | one of `calibration`, `colour`, `curves`, `narrowband` | `calibration` | `colour_sources` is `catalogue_and_measured` or `measured` | The curves of the image's own channels, for the colours measured in the image: those of the image's colour calibration (else the narrowband lines below), a colour camera by its sensor (behind a dual-band filter, say), a mono camera's filter curves, or narrowband lines by their centre and width.<br>`calibration` (As the image's calibration): The curves of the image's colour calibration, else the narrowband lines below.<br>`colour` (Colour camera): A one-shot colour camera by its sensor, with the glass and filter in front.<br>`curves` (Mono camera, filter curves): The sensor's efficiency and a curve for each channel's filter.<br>`narrowband` (Narrowband lines): A band of a centre and width for each channel. |
| Sensor | `channel_colour_sensor` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal` | `channels` is `colour`, and `colour_sources` is `catalogue_and_measured` or `measured` | The image's colour sensor, by maker and model. The curves of a colour sensor are the response of its red, green and blue pixels as the makers of cameras with that sensor publish them: the colour filters of the pixels and the sensor's efficiency together, so no sensor curve is added. The collection does not say which glass was in front when they were measured; where a curve ends (many end at about 700 nm, where the published graph ends) it counts as 0 beyond, as if a UV/IR cut were in front. Used with Channels: Colour camera. |
| Sensor | `channel_sensor` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `flat_qe` | `channels` is `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | The quantum efficiency of the image's mono sensor; Not known for a flat efficiency. Used with Channels: Mono camera, filter curves. |
| Protective glass | `channel_glass` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `none` | `channels` is `colour` or `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | The window in front of the image's sensor: clear, a UV/IR cut (400 to 700 nm), or a camera's built-in filter. Used with Channels: Colour camera and Mono camera, filter curves. |
| Filter in front | `channel_front_filter` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `none` | `channels` is `colour` or `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | A filter in front of the whole camera, such as a dual-band filter in front of a colour camera. Used with Channels: Colour camera and Mono camera, filter curves. |
| Red filter | `red_channel` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_red` | `channels` is `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | The curve of the image's red filter. Used with Channels: Mono camera, filter curves. |
| Green filter | `green_channel` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_green` | `channels` is `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | The curve of the image's green filter. Used with Channels: Mono camera, filter curves. |
| Blue filter | `blue_channel` | Image Channels | one of a list that the program puts together when it runs; `starbench-cli describe broadband_star_colour` prints it | `ideal_blue` | `channels` is `curves`, and `colour_sources` is `catalogue_and_measured` or `measured` | The curve of the image's blue filter. Used with Channels: Mono camera, filter curves. |
| Red centre | `red_centre` | Image Channels | real number from 300 to 1100 nm | `656.28` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The centre of the line in the image's red channel (H-alpha: 656.28 nm, SII: 672.4 nm). |
| Red width | `red_width` | Image Channels | real number from 1 to 50 nm | `7` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The full width of the red channel's filter. |
| Green centre | `green_centre` | Image Channels | real number from 300 to 1100 nm | `500.68` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The centre of the line in the image's green channel (OIII: 500.68 nm, H-alpha: 656.28 nm). |
| Green width | `green_width` | Image Channels | real number from 1 to 50 nm | `7` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The full width of the green channel's filter. |
| Blue centre | `blue_centre` | Image Channels | real number from 300 to 1100 nm | `500.68` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The centre of the line in the image's blue channel (OIII: 500.68 nm). |
| Blue width | `blue_width` | Image Channels | real number from 1 to 50 nm | `7` nm | `channels` is `calibration` or `narrowband`, and `colour_sources` is `catalogue_and_measured` or `measured` | The full width of the blue channel's filter. |
| Most spectra | `most_spectra` | Fine tuning | whole number from 0 to 20000 | `2000` | | The most catalogue spectra asked for, those of the brightest stars of the image; the others take their colours from BP - RP. More take longer to fetch the first time. |
| Search radius | `search_radius` | Fine tuning | real number from 0.5 to 50 px | `3` px | | How far from where the solution puts a catalogue star the star found in the image may lie. |
| Disagreement | `disagreement` | Fine tuning | real number from 2 to 20 | `4` | | How far, in standard deviations, a star's measured colour may lie from its catalogue colour before it is reported (an emission-line star, a variable, a wrong match); the catalogue's colour is kept. |
| Lowest signal to noise | `lowest_signal_to_noise` | Fine tuning | real number from 0 to 1000 | `10` | | Stars measured with a lower signal to noise ratio in any channel take no colour from their own light. |
| Saturation level | `saturation_level` | Fine tuning | real number from 0 to 1 | `0` | | The sample value at which the sensor clips; samples at or above it are not measured. With 0 a star counts as saturated if its top is flat or two pixels of its circle reach the largest value of the image. |
| Faintest | `faintest` | Fine tuning | real number from 2 to 100 | `5` | | How far above the noise a star's peak must stand to be found, in noise widths. |
| Largest | `largest` | Fine tuning | real number from 4 to 128 px | `16` px | | The size beyond which bright spots count as extended objects, not stars, unless they are round as a bright star or thin as its spikes. |
| Kept curves | `kept_curves` | Fine tuning | text of at most 2000000 bytes that the program fills in; the window has no field for it | empty | | The imported curves these settings use, as they were when a step or an adjustment layer was made with them, so that it gives the same result whatever the folder of imported curves comes to hold. The program fills it in; empty, the curves are read from the folder. |

<!-- END GENERATED PARAMETERS broadband_star_colour -->

The lines of **Image Channels** are preset for H-alpha in red and O III in green and blue. If your
image has another palette and no calibration in its header, set them; otherwise measured colours are
wrong.

**Reach** widens the profile of each star. A larger value also colours the halo, up to where it
sinks into the noise or falls to a thousandth of the height of the star.

## Method

1. The stars are found and a profile is fitted to each; see [Star
   detection](../methods/star-detection.md) and [Star profiles](../methods/star-profiles.md).

   Code: `engine/src/processes/broadband_star_colour.cpp`, function `run`.

2. The stars of the catalogue that lie inside the image are matched with the stars found there.

   Code: `engine/src/processes/broadband_star_colour.cpp`, functions `ask_catalogue` and
   `match_stars`.

3. The light of each star is measured in each channel. A saturated star is measured in its wings,
   without its clipped pixels.

   Code: `engine/src/spectra/broadband_colours.cpp`, function `measure_channels`.

4. Each matched star takes its colour from its spectrum or its colour index.

   Code: `engine/src/processes/broadband_star_colour.cpp`, function `catalogue_colours`.

5. The measured light of each star is turned into a temperature. A star without a colour so far
   takes the colour of the black body of this temperature.

   Code: `engine/src/processes/broadband_star_colour.cpp`, function `measured_colours`.

6. In each pixel, the light above the local background goes over to the colour of the star at the
   same luminance. Where stars overlap, they share the pixel.

   Code: `engine/src/spectra/broadband_colours.cpp`, function `recolour_stars`.

### Sources, history and curves

In the code, the process is `broadband_star_colour`. It finds the stars with `measure_stars` and
takes each star's colour from the first source that has one: (1) its Gaia spectrum through the
target curves; (2) its BP - RP through the field's relation (`fit_colour_relation`, as in SPCC, over
the stars with a spectrum); (3) its BP - RP as a black body (`TemperatureScale::temperature`); (4)
its light measured in the image's channels (aperture photometry less a quadratic surface fitted to
the annulus, which follows a nebula), turned into the temperature of the black body whose colour
through the image's channel curves it has (`ChannelTemperature`, 2500 to 40000 K) and then into its
colour through the target curves; (5) otherwise it stays as it is, or takes the median colour, or
white. Stars whose BP and RP disagree with G (`bp_rp_excess`) skip sources 2 and 3. The channel
curves come from the keywords that SPCC leaves when it fits (CALWHITE, CALSENS, CALFRONT, CALRED,
CALGREEN, CALBLUE and CALGLASS, none where missing; `remember_calibration`; a colour camera is
written as its three channel curves and `flat_qe`), else from a colour camera or filter curves, else
from narrowband lines the parameters give.

The declaration sets `settles_catalogue` false: `Document::apply` runs the step with the catalogue
and keeps the result (in memory or on disk) instead of settling per-star parameters, so undo and
redo need neither catalogue nor network; a replay runs the step again and asks the catalogue anew. A
step that asks no catalogue (the colours measured in the image alone) is computed again by the
history like any other, so the step keeps the imported curves it read, from its parameters and from
the header's calibration keywords ([Curves kept with a
step](../developer/process-declarations.md#curves-kept-with-a-step)); a replay with the catalogue
uses them too. The check refuses an imported curve that is neither available nor kept. The process
cannot be an adjustment layer, since it may ask the catalogue.

## Mathematics

| Symbol | Meaning |
|---|---|
| $j$ | channel: $R$, $G$ or $B$; for colours against green $R$ or $B$ |
| $S_j$, $S_{w,j}$ | light of the star and of the white reference through the broadband curve $j$ |
| $t_j$ | target colour of a star, as a natural logarithm against green and against the white |
| $C_j$ | the same colour as linear red, green and blue of luminance 1 |
| $Y(p_R, p_G, p_B)$ | luminance of three linear values; $Y(E)$ stands for that of $E_R$, $E_G$, $E_B$ |
| $x$ | colour index BP−RP |
| $T$ | temperature of a black body in kelvin |
| $d_j(x)$ | relation of the field |
| $F_j$, $\mathrm{var} F_j$ | light of a star measured in channel $j$ of the image, and its variance |
| $m_j$ | measured colour of a star against green, as a natural logarithm |
| $u_j$ | variance of $m_j$ after the gain is taken off |
| $\beta_j(T)$ | colour of a black body through the image's own channels against green, as a natural logarithm |
| $g_j$, $s_j$ | gain of the channel against green, as a natural logarithm, and its uncertainty |
| $e_j$, $\sigma_e$ | colour of a catalogue star expected in the image's channels against green, as a natural logarithm, and its uncertainty |
| $D$ | parameter `disagreement` |
| $M$, $Z$ | Gaia's magnitude G of a star, and zero point of the image |
| $M_1$ | second magnitude limit |
| $\Phi$ | light of a star in the brightness of the image, from its fitted profile |
| $i$ | a star of the image |
| $A_i$, $W_i$, $\epsilon_i$ | height, FWHM and elongation of its fitted profile |
| $r_{1}$, $r_{2}$ | distance of a pixel from the centre of the star along the longest and the shortest axis |
| $\sigma_1$, $\sigma_2$ | standard deviations of the profile along these axes |
| $q_i$ | square of this distance in units of the widened profile |
| $\rho$ | parameter `reach` |
| $P_i$ | fitted profile of the star at the pixel |
| $\nu$ | noise of one pixel in the brightness of the image |
| $\theta_i$, $Q_i$ | level at which the footprint of a star ends, and $q_i$ there |
| $h$ | fade at the edge of the footprint, 0 to 1 |
| $v_j$, $v_j'$ | sample before and after |
| $U_{i,j}$, $b_j$ | local background of star $i$, and the background shared by the stars at the pixel |
| $E_j$ | light above the background |
| $L$ | luminance that counts as light of the stars |
| $o_j$, $n_j$ | colour the light has, and colour it is to have, both of luminance 1 |
| $z$, $a$ | parameters `saturation` and `strength` |

### The colour a star is to have

The target colour is the light of the star through the broadband curves, compared with that of the
white reference:

$$
t_j = \ln\frac{S_j / S_{w,j}}{S_G / S_{w,G}}, \qquad j = R, B
$$

Code: `engine/src/spectra/broadband_colours.cpp`, type `TargetColours`, functions `spectrum` and
`log_colour`.
Starbench's derivation: from the [signal of a
channel](../methods/synthetic-photometry.md#the-signal-of-a-channel); the white reference has the
colour 0 by this definition.

The curves are those of `target_camera` with its sensor, glass and bands. $S_{w,j}$ comes from
`white_reference`. $S_j$ comes from the spectrum of the star, else from the black body of the
temperature $T(x)$ that belongs to its colour index, else from the black body of the [temperature
measured in the image](#the-temperature-from-the-image).

For a star with a colour index, the relation of the field adds $d_j(x)$ to $t_j$. It needs 20 stars
with a spectrum. The page [Star colour temperature](../methods/star-colour-temperature.md) explains
$T(x)$, $d_j(x)$ and the test that sorts out a disturbed colour index. Here the relation is found
from the matched stars and through the broadband curves.

For the image the colour is written as linear values of luminance 1:

$$
C = \frac{(e^{t_R}, \thinspace 1, \thinspace e^{t_B})}{Y(e^{t_R}, \thinspace 1, \thinspace e^{t_B})}, \qquad
Y(p_R, p_G, p_B) = 0.2126 \thinspace p_R + 0.7152 \thinspace p_G + 0.0722 \thinspace p_B
$$

Code: `engine/src/spectra/broadband_colours.cpp`, function `unit_luminance_colour`.
Source: [S2] for the weights of the luminance; the division is Starbench's choice: a star then
changes its colour and not its luminance.

A star without a colour follows `other_stars`: it stays as it is, takes $C = (1, 1, 1)$, or takes
the median of $t_R$ and of $t_B$ over the stars that have a colour.

### The temperature from the image

The light $F_j$ of a star is [measured in a small
circle](../methods/aperture-photometry.md#the-form-in-broadband-star-colour) above a curved
background. Its colour is

$$
m_j = \ln\frac{F_j}{F_G}
$$

Code: `engine/src/processes/broadband_star_colour.cpp`, function `measured_colours`.
Starbench's derivation: with the logarithm, a gain of a channel becomes an offset.

Only stars with a signal to noise ratio $F_j / \sqrt{\mathrm{var} F_j}$ of at least
`lowest_signal_to_noise` in every channel are used. The variance holds the noise of the pixels in the
circle and the [error of the curved
background](../methods/aperture-photometry.md#the-form-in-broadband-star-colour). The second is about
as large as the first, and for a saturated star about six times as large.

The channels of the image may have been multiplied, so $m_j$ is off by a constant $g_j$, the gain.
Three ways give it, tried in this order:

| Balance taken from | $g_j$ | $s_j$ |
|---|---|---|
| at least 3 catalogue stars with a measured colour, saturated ones left out | intercept of a line of slope 1 through $m_j$ against $e_j$ | scatter around the line, at least 0.01 |
| the white reference that the header names | minus the colour of the white reference through the image's channels | 0.05 |
| a typical star | median of $m_j$ over the stars that are not saturated, less $\beta_j$ at `typical_temperature` | 0.05 |

Code: `engine/src/processes/broadband_star_colour.cpp`, function `measured_colours`.
Starbench's derivation: each is the difference between the measured and the expected colour, for the
stars of the catalogue, for a white that the calibration has made neutral, and for the median star.
That 0.01 and 0.05 are the uncertainties is Starbench's choice: the code gives no reason.

- The first way is passed over with fewer such stars, or if the line fit refuses, for example
  because it rejects more than half of them.
- The second is passed over if the header names no calibration, if the image was calibrated with
  **Typical star**, or if the curve of the white is gone.
- The third needs a star that is not saturated. Otherwise no colour is measured.

If the white or the typical star has no finite colour through the image's channels, no colour is
measured either, and a warning says so.

The line is the [robust line fit](../methods/robust-line-fit.md#with-an-error-for-each-point) with
the slope held at 1. For a star with a spectrum, $e_j$ comes from the spectrum and $\sigma_e = 0$.
For one with a trusted colour index it is the plain black body, with $\sigma_e = 0.05$. Beside the
gains, the first way also takes out what the stars of the field have in common, such as a mean
absorption in H-alpha.

The temperature is the one whose black body comes closest to the corrected colour:

$$
T = \arg\min_{T'} \sum_{j = R, B} \frac{\left(m_j - g_j - \beta_j(T')\right)^2}{u_j}, \qquad
u_j = \frac{\mathrm{var} F_j}{F_j^2} + \frac{\mathrm{var} F_G}{F_G^2} + s_j^2
$$

Code: `engine/src/spectra/broadband_colours.cpp`, type `ChannelTemperature`, function `fit`;
`engine/src/processes/broadband_star_colour.cpp`, function `measured_colours`.
Source: [S1] for the idea of taking the black body that gives the narrowband ratio; the weighted sum
of squares is Starbench's choice: the code gives no reason. The two variances of $u_j$ are those of
the [line fit](../methods/robust-line-fit.md#what-the-callers-put-in).

$T'$ runs from 2500 to 40000 K. A star bluer or redder than that takes the end of the range. A
colour that does not change with the temperature is left out. With O III in green and in blue this
is blue against green, so the temperature rests on red against green alone. The channels in
$\beta_j$ are those of **Image Channels**.

For stars that the catalogue knows, the measured colour serves as a check. The star is reported if
in one of the two colours

$$
\lvert m_j - g_j - e_j \rvert > D \thinspace \sqrt{u_j + \sigma_e^2}
$$

Code: `engine/src/processes/broadband_star_colour.cpp`, function `measured_colours`.
Starbench's choice: such a star shines in a line, varies or is matched wrongly, and the catalogue's
colour is kept.

### The magnitude limit

With **Catalogue stars: Automatic** the first limit follows from the [number of stars
found](../methods/catalogue-geometry.md#the-magnitude-limit-for-a-number-of-stars). The matched
stars give the zero point of the image, and from it follows the magnitude of the faintest star
found, which sets the second limit:

$$
Z = \mathrm{med} \left(M + 2.5 \log_{10} \Phi\right), \qquad
M_1 = \min\left(19, \thinspace Z - 2.5 \log_{10} \Phi_{\text{min}} + 1.5\right)
$$

Code: `engine/src/processes/broadband_star_colour.cpp`, functions `zero_point_of`, `magnitude_of`
and `ask_catalogue`.
Starbench's derivation: the definition of a magnitude, solved for $Z$ and for $M$; the 1.5 is
Starbench's choice: through narrow bands, red and blue stars of the same magnitude differ by about
that much.

The median goes over the matched stars whose fit finds no flat top, and $\Phi_{\text{min}}$ is the
light of the faintest star found. The limit is rounded up to a tenth. With fewer than 3 stars for
$Z$ it is the first limit plus 2, again at most 19. The second limit is used only if it lies deeper
than the first. In a very dense field a single request does not bring all the stars; the program
then asks for the part of the sky concerned in several requests.

A star of the catalogue belongs to the nearest star of the image that is still free, within
`search_radius`, the brightest first. If its $M$ differs from $Z - 2.5 \log_{10} \Phi$ by more than
2.5 magnitudes, the match is dropped as wrong. Stars whose fit finds a flat top are not tested in
this way. Of the matched stars that have a spectrum, the brightest `most_spectra` take their colour
from it.

### How a pixel takes the colour

Every star gets a footprint from its fitted Gaussian profile, widened by `reach`:

$$
q_i = \frac{1}{\rho^2} \left(\frac{r_1^2}{\sigma_1^2} + \frac{r_2^2}{\sigma_2^2}\right), \qquad
\sigma_1 = \frac{W_i \sqrt{\epsilon_i}}{2.3548}, \quad
\sigma_2 = \frac{W_i}{2.3548 \sqrt{\epsilon_i}}
$$

$$
\theta_i = \max(\nu, \thinspace 0.001 \thinspace A_i), \qquad
Q_i = 2 \ln\frac{A_i}{\theta_i}, \qquad
P_i = A_i \thinspace e^{-\rho^2 q_i / 2}
$$

Code: `engine/src/spectra/broadband_colours.cpp`, function `recolour_stars`;
`engine/src/processes/broadband_star_colour.cpp`, function `run`.
Starbench's derivation: $Q_i$ is where the widened profile $A_i e^{-q_i/2}$ falls to $\theta_i$,
solved for $q_i$, and 2.3548 is the FWHM of a Gaussian of standard deviation 1. Where the footprint
ends is Starbench's choice: the thousandth of the height ends it in an image without noise; for the
noise as the end the code gives no reason.

The footprint holds the pixels with $q_i < Q_i$. Along an axis it reaches
$\rho \thinspace \sigma \sqrt{Q_i}$ from the centre, so a brighter star has a larger one, up to a
height of 1000 times the noise. Beyond that the thousandth decides, and the footprint no longer
grows. Stars not higher than $1.5 \thinspace \theta_i$ have none. At its edge the colour fades out
over the outer third:

$$
h = \max_i \thinspace \min\left(1, \thinspace 3 \thinspace \frac{\sqrt{Q_i} - \sqrt{q_i}}{\sqrt{Q_i}}\right)
$$

Code: `engine/src/spectra/broadband_colours.cpp`, function `recolour_stars`.
Starbench's choice: the code gives no reason.

The light of the stars in the pixel is what lies above the background, but no more than the widened
profiles allow:

$$
b_j = \frac{\sum_i P_i U_{i,j}}{\sum_i P_i}, \qquad
E_j = v_j - b_j, \qquad
L = \min\left(Y(E), \thinspace \sum_i A_i \thinspace e^{-q_i / 2}\right)
$$

Code: `engine/src/spectra/broadband_colours.cpp`, function `recolour_stars`.
Starbench's choice: the fitted profiles $P_i$ share the pixel and not the widened ones, so that the
halo of a bright star does not take over a faint neighbour.

$U_{i,j}$ is the curved background of the measurement. With fewer than 8 usable pixels in the ring
around the star it is the one level that the star's fit found, the same in all channels. Light
beyond the cap is more than the profiles of the stars explain, for example a bright knot of the
nebula, and keeps its colour.

The light has the colour $o_j$. It is to have the colour $n_j$, the mean of the colours of the stars
at this pixel, weighted by their profiles. A star that stays as it is counts with $o_j$:

$$
o_j = \frac{E_j}{Y(E)}, \qquad
n_j = \frac{\sum_{\text{coloured}} P_i \thinspace \left(1 + z \thinspace (C_{i,j} - 1)\right) + \sum_{\text{unchanged}} P_i \thinspace o_j}{\sum_i P_i}
$$

$$
v_j' = v_j + a \thinspace h \thinspace L \thinspace (n_j - o_j)
$$

Code: `engine/src/spectra/broadband_colours.cpp`, function `recolour_stars`.
Starbench's choice: the light moves from its own colour to the target at the luminance it has.

The luminance of the pixel stays: $o$ and $n$ both have the luminance 1, so $Y(n - o) = 0$. This
also holds for any `saturation`, because grey has the luminance 1 as well. If a channel would leave
the range from 0 to 1, the pixel moves towards the grey of its luminance; see [Colours outside the
range](../methods/colour-spaces.md#colours-outside-the-range). That is why a core clipped to 1 in
all channels stays white: at the luminance 1 there is no room for a colour. Its wings take the
colour.

### Accuracy

The numbers come from a simulation: a made-up field of 300 stars with a nebula, seen through H-alpha
and O III filters (`tests/broadband_star_colour_test.cpp`). They are the bounds the test sets. The
error of a colour is given as a natural logarithm, so 0.01 is about 1 %.

| Colour from | Stars | Error at most |
|---|---|---|
| spectrum | all | 0.003, with and without noise |
| relation of the field | along the main sequence, not reddened, 2600 to 10500 K | 0.08 |
| colour index as a black body | black bodies, not reddened, 2600 to 10500 K | 0.0001 |
| colour index as a black body | with strong lines or bands (types A and M), not reddened | 0.08 |
| light in the image | black bodies below 30000 K, not reddened, signal to noise ratio of 50 or more | 0.03 |
| light in the image | black bodies, not reddened, ratio from 15 to 30 | 0.06 as a root mean square |
| light in the image | reddened by dust, but not beyond a black body of 2500 K, ratio of 50 or more | 0.02 for red over green, 0.12 for blue over green |

| Recolouring | Bound |
|---|---|
| luminance of a pixel that is not clipped | relative change of at most $10^{-6}$ |
| colour of the nebula under single stars of G 12 to 14 | 0.01 |

The rows of the light in the image are measured with the balance from the header. A star that dust
makes redder than a black body of 2500 K takes the colour of that black body.

For stars of type A the colour measured in the image stays off. Their hydrogen line takes light out of
H-alpha, and a gain for the whole channel cannot make up for what only these stars show. Computed from
the spectra of the field, red over green comes out 0.11 too low and blue over green 0.25 too high, as
natural logarithms. The test holds the mean of these stars to that within the noise, 0.02 and 0.04.

On the CPU, the result does not depend on the number of threads.

The luminance holds within 1e-6, nothing outside the footprints changes, the nebula's colour under
stars within 1 %; the image of the stars alone (`removed_part`), the history without the catalogue,
the catalogue asked inside the image and only with consent, a mono image, threads and cancelling are
checked too.

## Edge cases, NaN and colour

- NaN and infinite samples: a pixel with one in any channel stays as it is.
- Channels: exactly three are needed. Combine the narrowband images with [Combine
  Channels](../procedures/channels.md) first.
- Outside the footprints no sample changes. With **Strength** 0 none changes at all.
- Samples outside 0 to 1 are not cut: the range in which a pixel has to stay is widened to its own
  samples.
- No star found: the image stays as it is, with a warning.
- A catalogue that does not answer is a warning and not an error. The stars then take their colours
  from their own light, if **Sources** allows it. If only the spectra are missing, the colour index
  takes their place.
- **Solve first** without a position in the header, or without success, is a warning as well.
- A pixel whose luminance does not lie above the local background stays as it is.
- A star counts as saturated if its fit finds a flat top, or if two pixels of its circle reach
  `saturation_level`. With a level of 0, the largest sample of the image takes its place.
- A curve chosen in the settings that is gone stops the process, even if the settings do not use it
  at the moment.
- If a channel curve that the header names is gone, no colour is measured in the image, and a
  warning says so. The same holds if the channels give no signal in the range of the spectra. If the
  white that the header names is gone, **As the image's calibration** takes the average spiral
  galaxy, and colours measured in the image without catalogue stars rest on the typical star; a
  warning says each.
- If the image was solved first, the solution is written into the header. The keywords of [Flux
  Calibration](flux_calibration.md) are removed.
- Selection and mask: the stars are found in the whole image. A selection mixes the result with the
  old samples by its weight.

## GPU

<!-- BEGIN GENERATED GPU broadband_star_colour -->

The process runs on the CPU only.

<!-- END GENERATED GPU broadband_star_colour -->

Apply, the command line, Python and the MCP server all compute the process on the CPU, whatever
device is chosen. [GPU exactness](../methods/gpu-exactness.md) gives the general rule.

## From the command line and Python

- `starbench-cli apply broadband_star_colour input.xisf output.xisf --saturation 1.2` uses the
  catalogue; see [Command line](../cli.md) for its options. What was found goes to the error stream.
- `starbench.broadband_star_colour(image, colour_sources="measured")` changes the image in place;
  see [Python](../python.md). In Python the process has no catalogue, so it refuses the other two
  sources.
- On the MCP server, `apply_process` gives the counts, the depth and the balance in `star_colours`.

## Sources

The idea of mapping narrowband star colours through black bodies follows R. Raupach, Planck Star
Color Mapping, https://github.com/DrRaupach/PSCM (GPL-3.0); no code used.

- [S1] R. Raupach, Planck Star Color Mapping, as above. Used for: the idea of the black body that
  gives the ratio of the narrow bands.
- [S2] Recommendation ITU-R BT.709-6 (2015), item 3.2. Used for: the weights of the luminance.

The sources of the spectra, of the temperature from the colour index and of the line fit stand on
the method pages.

## See also

- [Spectrophotometric Colour Calibration](spectrophotometric_colour_calibration.md), which leaves
  the curves and the white in the header
- [Combine Channels](../procedures/channels.md), to make the colour image
- [Dual-Band Separation](dual_band_separation.md), for a colour camera behind a dual-band filter
- [Star colour temperature](../methods/star-colour-temperature.md), [Synthetic
  photometry](../methods/synthetic-photometry.md) and [Aperture
  photometry](../methods/aperture-photometry.md), for the mathematics behind the colours
- [Star catalogue](../user/star-catalogue.md), for the catalogue
- [Process declarations](../developer/process-declarations.md), for how a step keeps its curves
