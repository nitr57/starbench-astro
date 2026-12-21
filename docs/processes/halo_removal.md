<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Halo Removal

This page holds text moved from the former documentation and is not rewritten yet.

`halo_removal` · Menu: Background · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 1307-1333 -->

Halo Removal (Background group) takes the round glow around bright stars out of a linear
image, after Gradient Removal and before stretching. Give the star's position in image pixels
(Star x, Star y; there is no default, and the step waits for it); the process finds its centre,
leaves its core as it is, measures the glow in rings around it with neighbour stars, spikes and
clipped pixels left out, and subtracts a model that follows the rings near the star and a smooth
power law farther out, down to nothing at the reach (found from the profile unless given). A cap
per ring keeps the model from taking more than the darkest part of each ring allows. Result: Halo
model shows what is subtracted. Reflection disc (off by default) also takes the round,
flat-topped reflection of the pupil about a bright star, with or without a hole, on or off the
star and coloured: it is sought within Disc bound of Disc x and Disc y (or of the star), fitted
with the halo, and subtracted only where its edge stands out all round. The step warns below its
line when no star stands at the position, the reach crosses the frame's edge, the image looks
stretched, many pixels end below the background or no disc stands out.
On the command line `starbench-cli
apply halo_removal <input> <output> --x <x> --y <y>`, in Python `starbench.halo_removal(image,
x=..., y=...)`, and over MCP `apply_process`, whose result holds the measured profile.
In its window, Pick on Image and a click on the star set the position (the process finds the
centre within 16 pixels; Esc stops picking, and other clicks stay the image's). While the window
is open the image shows the position, and once the Preview or Apply has measured, the centre, the
core, the reach, the ring of the background, what was left out and the disc found; below the
settings a plot shows the measured profile per channel, with that channel's own fit, on
logarithmic axes, grey once the settings, the layer or the image differ. With the disc, a second
Pick on Image sets Disc x and Disc y. Several stars are removed in one step, each measured with
the others' halos taken out: Add on Image adds a star with each click, Find Stars proposes the
brightest stars with a halo worth removing, and the list Stars chooses the star the plot shows
and removes one. Wing shape Shared measures one wing shape from all of them, each star with its
own brightness, which is steadier for the fainter stars; a star whose halo differs keeps its own.

## Parameters

<!-- BEGIN GENERATED PARAMETERS halo_removal -->

| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |
|---|---|---|---|---|---|---|
| Star x | `x` | | real number from -1 to 1000000 px | `-1` px | | The star's position across the image, in pixels from the left edge; -1 (the default) is not set, and the process asks for it. The process finds the centre near it (within 16 pixels). |
| Star y | `y` | | real number from -1 to 1000000 px | `-1` px | | The star's position down the image, in pixels from the top edge; -1 (the default) is not set. |
| More stars | `more_stars` | | text of at most 1000 bytes | empty | | The positions of further stars whose halos are removed in the same step, each as x, y in pixels, separated by semicolons ("812.4, 300; 1520, 988.5"); empty (the default) for the one star of Star x and Star y. Each star is measured with the models of the others taken out, so that halos that overlap are not taken twice. At most 15 positions.<br>Examples: `812.4, 300; 1520, 988.5` |
| Wing shape | `star_shape` | | one of `each`, `shared` | `each` | | Each star (the default): the wing of every star measured on its own. Shared: one wing shape measured from all the stars together, each star with its own brightness from its inner rings, which is steadier far from the stars; a star whose halo differs, or whose rings are too few, keeps its own. Only with More stars.<br>`each` (Each star): The wing of every star measured on its own.<br>`shared` (Shared): One wing shape from all the stars, with a brightness for each star. |
| Reach | `reach` | | real number from 0 to 20000 px | `0` px | | How far from the star the halo is removed, in pixels. 0 (the default) finds it from the profile, where the halo has faded well below the noise. A smaller reach leaves the faint outer halo; a larger one measures the background farther out. |
| Channels | `channels` | | one of `shared`, `independent` | `shared` | | Shared (the default): one halo shape from all channels, scaled for each. Independent: each channel measured on its own, for a halo whose shape changes with the colour.<br>`shared` (Shared): One shape measured from all channels together, with a brightness for each channel.<br>`independent` (Independent): Each channel measured and modelled on its own. |
| Strength | `strength` | | real number from 0 to 1 | `1` | | How much of the measured halo is subtracted, from 0 (nothing) to 1 (all, the default). |
| Result | `result` | | one of `corrected`, `model` | `corrected` | | Corrected image (the default), or the halo model: what is subtracted, in place of the image.<br>`corrected` (Corrected image): The image with the halo subtracted.<br>`model` (Halo model): The modelled halo of every channel, in place of the image: what is subtracted, 0 beyond the reach. |
| Free halo centre | `free_centre` | Fine tuning | `true` or `false` | `false` | | Off (the default): the halo is centred on the star. On: its centre is searched within Centre bound of the star, for a halo that optics tilted or placed off the axis have shifted aside, which leaves a dark crescent on one side otherwise. |
| Centre bound | `centre_bound` | Fine tuning | real number from 1 to 64 px | `12` px | `free_centre` is `true` | How far from the star the halo centre may lie, in pixels. Only with Free halo centre. |
| Cap per ring | `ring_cap` | Fine tuning | `true` or `false` | `true` | | On (the default): in each ring the model never rises above the darkest pixels of the ring, with their noise, so that the halo is never taken deeper than the ring allows. Off only to see what the model alone gives. |
| Pixel clamp | `pixel_clamp` | Fine tuning | `true` or `false` | `false` | | On: also keeps each pixel at or above its surrounding background (a 5 x 5 median), so that nothing ends darker than the sky. Off by default: it leaves an imprint of the noise and of the structure. The process says how many pixels it lowered. |
| Reflection disc | `disc` | Reflection Disc | `true` or `false` | `false` | | On: also finds and subtracts the reflection disc of the star, an evenly lit disc with a sharp edge, often with a dark hole in its middle and often coloured, that a reflection in the optics throws about it, on the star or beside it. Off (the default): the round halo alone. Where no disc stands out, none is subtracted, and the process says so. |
| Disc x | `disc_x` | Reflection Disc | real number from -1 to 1000000 px | `-1` px | `disc` is `true` | Near where the disc's centre lies across the image, in pixels from the left edge; -1 (the default) looks for it about the star. Only with Reflection disc. |
| Disc y | `disc_y` | Reflection Disc | real number from -1 to 1000000 px | `-1` px | `disc` is `true` | Near where the disc's centre lies down the image, in pixels from the top edge; -1 (the default) looks for it about the star. Only with Reflection disc. |
| Disc bound | `disc_bound` | Reflection Disc | real number from 1 to 256 px | `32` px | `disc` is `true` | How far from Disc x and Disc y (or from the star) the disc's centre may lie, in pixels. Only with Reflection disc. |

<!-- END GENERATED PARAMETERS halo_removal -->

## Method

<!-- MOVED FROM docs/architecture.md 841-842 -->

  - `halo_removal`: measures the round halo of one or more bright stars in rings about each and
    subtracts a model of it, the cores left as they are (section "Halo removal").

<!-- MOVED FROM docs/architecture.md 7059-7327 -->

`halo_removal` (`starbench/halo_findings.h`, `engine/src/processes/halo_removal.cpp`) removes the
round halo of bright stars from a linear image: the aureole of the point spread function,
scattered in the atmosphere and the optics, which falls with the distance as a power law and
covers the structure around the star. It follows the proposal of a study made for it on synthetic
frames (a fractal nebula, field stars, a clipped star with a power-law wing, spikes and
neighbours) and on real frames. The star's position has no default: Star x and Star y are -1,
not set, and the check refuses the set until both are given (`Process::check`); a position
outside the image is refused for that image (`Process::check_for`). The generic tests give the
position as they give Masked Stretch its Ceiling (`settings_for` in the Python tests,
`example_parameter_sets` in `tests/process_test.cpp`).

**The model.** Rings about the star, from 1.5 times its core to the reach, 1 pixel wide out to 50
pixels and 2 % of their radius beyond, with neighbour stars and other compact sources, spikes,
clipped pixels and pixels without a value masked. Per ring and channel, above a background plane
fitted with Tukey's biweight from the reach to 1.25 times it: the median, the half-sample mode,
the 10 % quantile, the scatter and the noise. The model is the free ring median where the median
stands at least 5 times its ring's scatter above the background, a power law
A (1 + (r / r0)^2)^(-alpha / 2) + b fitted to the modes (soft L1, weighted by the inverse
scatter) where it stands below 2 times it, a smooth step between that never moves back towards
the free median outward; the fit counts less its value at the reach, and its constant b, which
takes up structure that is flat over the rings, is never subtracted. The model rises from 0 at
the core to full at 1.5 times it and falls to 0 over the outer 15 % of the reach. With Shared
channels one shape comes from the sum of the channels and each channel has an amplitude (the
weighted median of the ratios of its ring medians to the shape, weighted by the pixels and the
squared shape over the squared scatter of the ring, which the study table favours slightly over
the noise). The core is 5/3 times the radius of a clipped star's
plateau or 2 widths at half height of another, at least 4 pixels. The star's peak is the
brightest pixel within 16 pixels of the given position that a neighbour supports: each pixel counts
with the lower of its own value and that of its brightest neighbour, the brighter winning among
equals, so that a hot pixel beside a clipped star never takes the place of its plateau. A star's top
counts as clipped
by the rule of `measure_stars` (5 pixels within 2 % of its height of the peak, more for a broad
star, and 50 noise widths high), the flat-top share taken of the height above the surroundings so
that a sky of any level beneath leaves it found. The thresholds are shared, the measurements they
judge are not: the noise is that of an annulus about the star (`measure_stars` takes the image's
noise from the detection) and the pixels near the top those connected to the peak (there, those of
the detected region in a window about it), so a star near the limits can be clipped for one and
not for the other. The centre is the point of best point symmetry
of the brightness, to 1/32 pixel. Reach 0 finds the reach where the fitted halo falls by less than
0.05 noise widths over a doubling of the radius. A free halo centre is searched within its bound
for the roundest rings.

**The reflection disc.** With Reflection disc (off by default) the process also takes the
defocused image of the pupil that a reflection between a filter or the sensor's window and the
sensor throws about a bright star: a disc of nearly even brightness with a sharp edge, often with
the hole of a central obstruction, often coloured, and off the star away from the optical axis.
Its model is P(q) = (1 - tanh((q - outer) / w)) / 2, less the same with the inner radius where
there is a hole, times an amplitude per channel; the centre, the radii and the softness w are
shared by the channels, as the study found best. The search runs within Disc bound (32 pixels) of
Disc x and Disc y, or of the star where they are not set: on the pixels to the reach in noise
widths, summed over the channels, less a preliminary power law, the medians of rings of one pixel
about each trial centre (a grid of an eighth of the bound, then finer) give a step filter
1.5 (I1 - O1) - 0.5 (I2 - O2) over windows of 3 and 6 rings, each step judged against those
within 8 windows of it, so that a curved profile or structure does not count as an edge. From the
best, wing and disc are fitted jointly, A W(r) + D P(q) + k per channel: the amplitudes and
constants solved for each geometry (variable projection, Golub and Pereyra 1973, with Kaufman's
Jacobian), the seven shared parameters (centre, radii, softness, r0, alpha) by Levenberg-Marquardt
with a soft L1 loss, on one thread, at most 30 000 pixels chosen by a hash. A hole is tried where
an edge stepping down inside stands out and lowers the loss. The edge must stand out all round: in
8 sectors the median of a band just inside it less that just outside, over its error; the lower
quartile, shrunk where the sectors' steps differ by more than half (as those of structure do),
must reach 5 for the summed channels (`halo_disc_edge_level`), and a channel's amplitude is
subtracted where its own reaches 3 and it is positive. A centre at its bound or an outer radius
at the largest the reach allows is a guess and counts as no disc. Otherwise nothing of the disc
is subtracted, the image is that of the option off to the bit, and a caution says so (and names
the bound or the limit where one stopped the fit). The rings of
the halo are measured on the image less the disc's model, and the disc's model has a cap of its
own: per ring of one pixel about its centre the halo's and the disc's model together stay at or
below the ring's 10 % quantile plus 1.2816 noise widths less the background's, the disc's part
lowered first. The findings (`HaloDisc`, `HaloRing::disc`) give the geometry, the significances,
the amplitudes fitted and subtracted and the share capped.

**Safety.** The cap per ring (on by default) keeps the model at or below the ring's 10 % quantile
plus 1.2816 noise widths, less the same of the background, at every pixel of the ring (the
interpolation between the radii of two rings as well; across the ring the cap moves with the trend
of the profile that the quantile was measured without, and never below 0): the halo is never taken
deeper than the darkest part of the ring rises above the darkest part of the sky. The quantile
alone, without the noise term, under-subtracts by about a noise width (study). Clipped samples, in
any channel, are never changed, wherever they lie; their level is taken from the channel's highest
sample in the box and, for a clipped star, from its plateau as well, the lower that holds 5 samples,
so that a hot pixel brighter than the clip level leaves the star and its bleeding columns found. The
model is never below 0: it adds no light. The pixel clamp (off by default) keeps the subtraction at
each pixel at or below both the pixel and its 5 x 5 median, less the background plane, so that no
pixel is taken below the plane, and reports the share it lowered. Cautions, also in the findings
(`HaloRemovalFindings`, with the profile per ring, the centre, the radii, the amplitudes, whether
the power law was fitted, each channel's fit, the profile of the summed channels of a shared shape,
and the masks for an overlay: neighbours as discs, spokes as angles,
clipped pixels and every pixel the masks left out as runs along the rows, each list cut at 100000
entries with `overlay_complete` saying so, so that a mask in many pieces keeps the findings small):
no star at the position (the halo is measured about it), the reach across the frame's edge
(judged from the halo's centre, about which the rings run), a free
centre at its bound, a background between 0.2 and 1 (a stretched image; above 1 the samples are not
scaled to the unit range, which says nothing of a stretch), and more pixels between the core's ramp
and the reach more than 2 widths below the plane than beyond the reach, by 8 % of them. The width is
the background's (noise and structure), within the reach the noise of the pixel's ring where that is
larger: the photon noise of a bright halo spreads the pixels near the star by itself, and one width
for all would warn about it. Where the halo cannot be measured nothing is subtracted (the image is
left as it is, a model is 0), with a caution. The window shows the cautions below the step, the
command line and Python (as UserWarning, from `starbench.apply` and `Document.apply` alike) pass
them on, and apply_process over MCP returns the
findings as `halo`, with null for what was not measured or fitted (the disc null without its
option).

**The window.** The process window keeps its generic form, with a panel (`app/src/halo_panel.h`)
in the way Crop has its frame: Pick on Image, a row below Star y, is a state the user switches on,
in which the left button on the target's view sets Star x and Star y to the point clicked (to a
tenth of a pixel, not moved to a peak: the process finds the centre within `halo_search_radius`,
16 pixels, which `halo_findings.h` exports for the window, and that circle is drawn about the
position) and ends the state; Esc over the image or in the window ends it too. Its marks are a
child widget of the view (`HaloOverlay`), transparent to the mouse while the state is off, so
that the image's tools keep their clicks; switching it on in one window switches it off in any
other on the same view, so that one picker owns the click and Escape. While it is on, an event
filter on the application follows Space wherever the focus is (Space held pans; it does not press
the focused button), since the view takes the focus only by a click. While another window's
preview is shown on the target the view is in that preview's coordinates (a crop moves every
point), so the marks are not drawn and picking does not start until it ends; the status line
says so (`ProcessWindow::image_hint`). The window measures nothing of its own: the preview's computation hands its findings to
the session (`ImageSession::preview_findings`, kept with the exact result of the latest request
and never given out for an earlier generation), and a step hands them over in
`StepResult::findings`; a step that ends on an image no longer the target is ignored. The panel
keeps the latest with the settings it was measured with and what it was measured on: the session,
the document's target (layer and part) and that part's samples, held weakly, which every change
of them replaces (for a step, the state it left, so that undo makes its measurement stale). It
draws the measurement in grey, with the circles back at the settings, once the settings differ in
anything but Result and Strength, which leave the measurement as it is, or the target or its
samples changed. A second measurement beside the preview would compute the same work again. The
cautions of a previewed measurement go to the message line, as a message of the preview. The plot
puts the radius and the brightness above the background on logarithmic axes, where the power-law
aureole is close to a line, with a floor at a tenth of the background's noise that stays there
(a short span raises the top). A channel shows its own fit (`HaloRemovalFindings::fits`); all
channels together show, with Shared, the rings of the summed channels the shape is measured from
(`HaloRing::shared_median`, `shared_fit`), since the median of a sum is not the sum of the
medians, and with Independent the sums of the channels' values. With Reflection disc the image
shows the circle of Disc bound before a measurement and the disc found after it (its edge, its
hole and its centre, dashed in the accent), the plot the disc's part of each ring (dash-dotted)
and the line below it the disc's place and radii; a second Pick on Image, below Disc y, sets Disc
x and Disc y by a click, in the same state as the star's. An icon keeps the position in
pixels: applied to another image it measures there, refused where the position lies outside that
image and with the caution "no star" where none stands at it.

**Several stars.** More stars (`starbench/halo_stars.h`) lists further positions after Star x
and Star y, as "x, y" pairs separated by semicolons, at most 16 stars in all (`halo_most_stars`);
a given reach applies to every star, Disc x and Disc y to the first. All are removed in one step,
with one model and one history step. The stars are found on the image as given and measured in the
order of their brightness (a clipped star before the others, by the radius of its plateau, the
others by their height; a position within 2 pixels of a star found before is the same star and is
measured once). Each is measured on the image less the latest models of the others (a full-size
buffer of their sum, which `Frame` subtracts from every sample it reads, the brightness in which
the compact sources are found included, for any number of channels; the models of the first
pass come in as they are made, Gauss-Seidel), and the passes repeat until no model changed by
more than half a noise width of its background (or a hundredth of the model where that is
larger), at most 4 (`halo_most_passes`, `halo_settled_change`), with a caution where they did not
settle. The final model of each pixel is the sum of the stars' models, in the order of the list,
and the clamp and the share below the background are taken per star. One star runs the code of
before: the result is the same bit for bit, which a test holds by digests taken from the version
before. Wing shape Shared measures one shape (alpha, r0) from the rings of all measured stars
together: per star its power-law rings as for its own fit, each star with an amplitude and a
constant of its own (iteratively reweighted for the soft L1 loss), the shape the one that makes
the sum over the stars of how much worse it fits than the star's own fit, per ring and at most 4
times the limit, least (a grid in alpha from 0.3 to 8 and ln r0, then one 20 times finer about
its best point). Each star then takes its amplitude of that shape from its inner rings, those
where its halo stands 5 scatters above the background (at least 3); its model keeps its free
rings near the core as before and follows the shared law outside. A star whose rings the shared
shape fits worse than its own by more than `halo_shape_misfit_limit` (1 per ring, while stars of
one shape stay below 0.5), or with fewer than 5 rings for the shape or 3 for the amplitude, keeps
its own shape, and the worst of them is left out of the joint fit until all that share it fit;
with fewer than two stars left nothing is shared, and a caution says so. Each star's findings are
an entry of `HaloRemovalFindings::stars` (with its index, its place in the order, whom it repeats,
whether it shares the shape, its misfit), the top-level fields those of the first star and the
cautions of the whole run, each prefixed with the star's number and position; `passes`,
`settled`, `change` and `HaloShape` say how the stars were separated. Shapes are not kept per
optical setup: that would need a store of shapes keyed by the instrument, a way to tell when it
applies (focal length, aperture, filter) and a measured spread of the shape between nights.
`propose_halo_stars` proposes stars for the list: the largest sources of the star detection on the
brightness, without spike pieces and hot pixels but with sources too large for a star, which a
wide halo makes, each found and its reach measured as steps 1 and 2 do (out to 512 pixels or 64
times the core), kept where the fitted halo at twice the radius where the rings begin stands 10
noise widths above the background (`halo_worth_level`; stars without a halo reach about 5 on the
test frames, the brightest stars of real frames 70 to 150) and the reach is at least 4 cores.
The window hides the row of More stars and shows the list in a row Stars below it, with Remove;
Add on Image, beside Pick on Image and one state with it, adds a star with each click; Find Stars
runs the proposal on a thread of the pool and adds the stars not listed (none within 16 pixels of
one listed), saying how many it found and added. The star chosen in the list gets the plot, the
readout and the full marks; the others show as small crosses with their reach. Pick on Image moves
the star chosen. Python has `remove_halo(image, **parameters)`, which returns every star's
findings, the separation and the shape as a dict besides changing the image (the cautions are
returned, not raised), and `propose_halo_stars(image, most=8)`; the command line prints each
star's message and cautions on the error stream, prefixed with the star, as for the other
measuring processes; MCP returns `stars`, `passes`, `settled`, `change` and `shape` in `halo`.

**Bounds.** On the study's synthetic scenes (1024 x 1024, 8 realisations each, channel green, zones
20-60, 60-150 and 150-320 pixels, errors in sky noise widths, mean / spread), with a reach of 320
pixels: bright nebula bias 0.65 / 1.66, 0.24 / 0.75, -0.04 / 0.11, ring artefacts at 60-150 pixels
0.29, nebula removed -0.6 / 5.5 %; faint nebula 0.47, 0.01, -0.07, 0.15, -5.4 %; mixed wings 0.49,
0.17, -0.02, 0.26, -0.7 %; deep data (noise times 0.3) 1.46, 0.77, -0.11, 1.12, -0.7 %. The study's
best single method (half-sample-mode profile and power-law fit) gave on the bright nebula 1.8 / 2.1,
0.6 / 0.9, 0.05 / 0.14, 0.36, 3 / 6 %. With the reach found from the profile the bright nebula gives
1.13, 0.47, 0.13, 0.39 and 2.2 %. The error floor is the radial average of the structure under the
star, which no round statistic tells from the halo. The tests (`tests/halo_removal_test.cpp`) build
their frames in the test (a power-law halo of amplitude 0.4 and r0 8 on a sky of noise 0.001, 512 x
512) and hold the measured errors, mean and root mean square, with about twice their margin: a
smooth sky; the core of a clipped star against the radius of its plateau counted in the test, with
the core and every clipped pixel, a bleeding column among them, bit for bit, also beside a hot pixel
brighter than the clip; a star whose centre has no value; a channel without a range beside two with
one; a faint star on a bright sky and a faint flat-topped star that is not clipped; a ramp, a
sinusoid and a filament that keeps its light within 8 %; neighbours and spikes with the masks of the
findings; an off-centre halo found to half a pixel; the cap against a nebula over three quarters of
the rings (the dark quarter dug by 3.2 noise widths without it, 1.0 with it, and not left whole
either) and at every pixel, the cap moved by the trend and never below 0, the model nowhere below 0;
the taper against a model that is not 0 before it; shared and independent channels; model plus
corrected image equal to the input and the model against the true halo; holes; a star near the edge;
the automatic reach against the radius it should find, for two noise levels; the cautions and
refusals, each with its text; strength 0; the pixel clamp's floor and that it acts; the photon noise
of a bright halo, which gives no warning; what was not obtained (no fit, no sky); a periodic pattern
far out, where the measurements take one pixel in several, at several numbers of threads; the
overlay of a mask in many pieces, cut and said to be; threads and cancellation, also within the
centre search about a large plateau. The disc (amplitude 4 noise widths, outer radius 60, edges
1.5 pixels soft): on the star's centre with and without a hole, 14 pixels off with a hole of 22,
coloured, on a sloped sky, with a neighbour on its edge, faint (1.2 widths) and from a given
position beyond the default bound; measured centres within 0.1 pixels, outer radii within 0.2,
holes within 0.3 (a faint hole may stay unseen), amplitudes within 3 % (5 % for a hole on the
star's centre, whose wing takes part of it, 7 % for the faintest colour), and what is left against
the truth at most 0.16 noise widths of bias and 0.18 root mean square from the core's ramp to 180
pixels (0.9 for the disc off the star without the option); over clouds of about two noise widths
the disc is found and the root mean square left is 0.36 (0.25 without a disc, 0.87 with the
option off); on plain sky and on clouds without a disc nothing is found and the image is that of
the option off, bit for bit; threads, and model plus corrected image equal to the input. Several
stars, on 768 x 768 frames of saturated stars over faint clouds: two halos alike 50 pixels apart,
measured together, err within 40 pixels by 0.4 to 0.9 noise widths rms against 1.2 to 1.7 with one
star removed after the other, the bias within 0.52, 0.30 and 0.14 from the inner zone out; two
stars far apart give within each reach the result of each alone, bit for bit; four stars of one
shape with amplitudes 0.5 to 0.04 on clouds of 3 noise widths err within 60 pixels by 0.53 to 0.68
rms with the shape shared against 0.75 to 0.99 with each star's own, alike far out (the faintest
keeps its own shape where too few of its rings stand above the background); a star of another
shape (alpha 1.6, r0 20 among 2.7 and 8) keeps its own with a misfit above 10, and two stars of
other shapes share none, with the result of Each star bit for bit; a star near the corner;
a position given twice; threads; and the proposal on a field with and without halo stars.

**Cost.** The work lies in a few passes over the box of 1.25 times the reach about the star (the
masks, the star detection on its brightness, the clipped pixels, gathering the rings of the spokes,
of the background and of the profile, each in two passes, and the correction), plus, with Reach 0,
the rings of the automatic reach out to the farthest corner. Every measurement takes every pixel out
to 256 pixels from its centre and one in k * k beyond, k the radius over 256, chosen by a hash of
the position rather than on a grid, so that a periodic pattern of the image (a mask, a defect of the
sensor) is neither taken nor left whole: a ring keeps about 8000 pixels however far out it lies, so
the statistics need little memory for any reach, and a free halo centre runs as many trials at once
as an estimate of 256 MB of working memory allows (the pixels the trials sort; their buckets and
spare capacity come on top). What grows with the box is a byte of masks per pixel, the star
detection (a copy of the brightness and the detection's planes), the corrected image, and for a mask
in many pieces its lists for the overlay, at most 100000 entries each in the findings. As measured
once, on a frame of 10000 x 10000 pixels in three channels (1.2 GB of samples) and a smooth sky, the
step adds about the size of the corrected image with the reach found from the profile, and about 1.5
GB more with a reach of 4000 pixels and a free halo centre, whose box covers the frame. The passes
over rows and the trials of the centre search poll for cancellation; gathering the rings runs in
raster order on one thread, which keeps the result the same for every number of threads. Several
stars take a buffer of the image's size in 32-bit floats for the sum of the other stars' models,
each star's model over its box, and per pass about the measurement of each star once; the passes
settled within 2 to 4 on the test frames and on real ones. There is no
GPU path: the work is local to the star and is dominated by the measurement, which does not map onto
the GPU's kernels.

Sources: Infante-Sainz, Trujillo and Roman 2020 (MNRAS 491, 5317; arXiv:1911.01430), extended
profiles in rings with other sources masked; Bickel and Fruehwirth 2006 (Computational Statistics
& Data Analysis 50, 3500; arXiv:math/0505419), the half-sample mode; Racine 1996 (PASP 108, 699;
DOI 10.1086/133788) and King 1971 (PASP 83, 199), the power-law aureole; Moffat 1969 (A&A 3,
455), the form of the profile; Slater, Harding and Mihos 2009 (PASP 121, 1267; arXiv:0909.3320),
halo models scaled to each star and reflections off the axis; Golub and Pereyra 1973 (SIAM
Journal on Numerical Analysis 10, 413) and Kaufman 1975 (BIT 15, 49), variable projection for the
joint fit of the disc; Tukey's biweight for the background plane.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU halo_removal -->

The process runs on the CPU only.

<!-- END GENERATED GPU halo_removal -->

## From the command line and Python

## Sources

## See also
