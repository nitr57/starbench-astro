<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Command line

This page holds text moved from the former documentation and is not rewritten yet.

<!-- MOVED FROM README.md 2077-2135 -->

`starbench-cli devices` lists the GPU devices Starbench can use and marks the one it chooses when
none is given, or explains why there is none.

`starbench-cli --version` prints the version. `starbench-cli licences` lists Starbench and the
software and data of other authors in this build, each with the name the command takes, its
version and licence; `starbench-cli licences <name>` prints that entry with its licence texts, and
`starbench-cli licences starbench` the GNU General Public License.

`starbench-cli stats <file>` prints the statistics of every channel (including median and MAD);
`--with variance,average_deviation,biweight_midvariance,noise,extreme_positions,extreme_counts`
(or `all`) adds
columns, `--range <low,high>` leaves out the samples at or outside it, `--region <x,y,width,height>`
measures a rectangle and `--luminance` adds the luminance of a colour image.
`starbench-cli processes` lists the processes, `starbench-cli describe <process>` explains one and
its parameters, and `starbench-cli apply` runs one on an image file. For example, to stretch a
linear stacked image:

```sh
starbench-cli apply midtone_stretch stacked.fits stretched.tif \
    --black-point 0.002 --midtone 0.01 --samples u16
```

Some programs store counts of 0 to 65535 as floating-point numbers. When more than half of the
samples of such a file lie above 1, the program, `starbench-cli convert` and `apply` and Python's
`load_image` divide them all by 65535 to the range 0 to 1 and say so (Edit › Settings › Files,
`--as-stored` and `as_stored=True` keep them as stored); DATAMIN, DATAMAX and a HISTORY keyword
record it. Kept as stored, such an image is refused by the stretches and Curves.

or to let `auto_stretch` choose the black point and midtone from the image's background:

```sh
starbench-cli apply auto_stretch stacked.fits stretched.tif --samples u16
```

`starbench-cli convert <input> <output>` writes an image file in another format. An output ending
in .png, .jpg or .jpeg is an export for sharing, as File › Export writes it: 8 bits per sample
unless `--samples u16` (PNG only), `--quality` for JPEG and `--longest-side` to resample. Integer
samples that limit values outside 0 to 1 give a warning line with their counts. The
samples are written as they are, so a linear image is stretched first:

```sh
starbench-cli convert stretched.tif stretched.jpg --quality 92 --longest-side 2048
```

A process without parameters, such as `invert`, takes the input and the output alone
(`starbench-cli apply invert stretched.fits negative.fits`; in Python `starbench.invert(image)`).
A process that reads another image, such as `linear_fit`, takes its file as an option
(`starbench-cli apply linear_fit oiii.fits oiii_fitted.fits --reference ha.fits`; in Python
`starbench.fit_to_reference(oiii, ha)`, which returns the fitted lines). Statistical Stretch
writes to the error stream how many samples its black points clip to black; in Python
`starbench.statistical_stretch_clipping(image)` says it before the image is stretched. Pixel
Math reads the
files its expression names by their paths; in Python
`starbench.pixel_math_images(starless, expression, {"stars.fits": stars})` takes them as images:

```sh
starbench-cli apply pixel_math starless.fits combined.fits \
    --expression '1 - (1 - v) * (1 - image("stars.fits"))'
```

## GPU devices

<!-- MOVED FROM README.md 2137-2157 -->

Processes run on the CPU unless `--device` says otherwise: `--device gpu` uses the device that
`devices` marks, `--device gpu:<index>` a particular one. Processes with a GPU implementation are
marked in the list of `processes`, and `describe` states how far their GPU result may differ from
the CPU result; the others run on the CPU with a note. The processes with a GPU implementation
are `midtone_stretch`, `auto_stretch`, `statistical_stretch` (its luminance mode runs on the
CPU), `star_stretch` (its profile hardness and colour keeping need a device with 64-bit floating
point), `detail_preserving_stretch` (within 2e-5; images with samples that are not
finite run on the CPU), `masked_stretch`, `colour_balance`, `green_cast_removal`
(SCNR, which kept the identifier of its first version), `saturation`, `neutral_background`,
`curves`, `invert`, `linear_fit`, `gaussian_blur` (above radius 100 on the CPU), `unsharp_mask`,
`convolution` (where the CPU sums the kernel directly; large kernels, computed by Fourier
transform, run on the CPU) and `dynamic_range_compression`; all but the first five give
the CPU's result bit for bit, `dynamic_range_compression` within 2e-7 with an overdrive, Lightness
or Preserve hue. `dynamic_range_compression` needs a device with 64-bit floating point (the column
64-bit of `devices`); on others it runs on the CPU and says so, as it does with the median
smoothing, which has no GPU implementation.
`--gpu-accuracy fast` runs the fast variant of a process that has one (`describe` names it and its
tolerance), in 32-bit floating point, as the program's previews do; by default the result is the
one described above. If the device fails, `apply` writes no
output and says so; `--device cpu` runs the process on the CPU. For a single quick step, such as a
stretch, the CPU is usually faster, because the image has to travel to the device and back.

## External tools

<!-- MOVED FROM README.md 2159-2167 -->

`starbench-cli tools` lists the external tools, whether and where their programs were found, and
the version they report. Processes that run one are marked with `+` in `processes`; `apply` takes
`--external-tool <tool>=<program>` to set a program for the run and `--external-time-limit
<seconds>`:

```sh
starbench-cli apply graxpert_denoising stacked.fits denoised.fits --strength 0.5 \
    --external-tool graxpert=/opt/GraXpert/GraXpert
```

## Masters and calibration

<!-- MOVED FROM README.md 2169-2204 -->

`starbench-cli combine` combines raw frames into a master bias, dark or flat (a mean with pixel
rejection, reading the frames a strip of rows at a time within a memory budget), and
`starbench-cli calibrate` calibrates frames with such masters into a folder of new files:

```sh
starbench-cli combine master_bias.xisf --list bias.txt
starbench-cli combine master_flat.xisf flats/*.fits --normalisation multiplicative \
    --subtract master_bias.xisf
starbench-cli calibrate calibrated lights/*.fits --dark master_dark.xisf \
    --flat master_flat.xisf
```

The dark current is fitted to each light by default (`--dark-scaling optimise`, on its hot
pixels against their neighbours, so that stars and nebulae do not move it, and printed with its
standard error; with a master bias for a dark that contains the bias), or scaled by the exposure
times or subtracted as it is; the results are limited to 0 to 1 unless `--no-clip`, and the
covered areas of a sensor can be subtracted with `--overscan`. Pedestals are given and recorded
in 16-bit data numbers (`--pedestal 100`, or `--pedestal automatic` for the smallest one that
keeps the results above 0), the pedestal a file records is taken off every input, results can be
16-bit integers (`--sample-format uint16`), and the noise of each result is recorded as NOISE00,
NOISE01, ... for stacking. `--cosmetic` (with `--cosmetic-dark`, `--cosmetic-defect-list` and the
other `--cosmetic-...` options) replaces defective pixels within the run, as `cosmetic-correction`
does, before the noise is measured. `starbench-cli superbias master_bias.xisf superbias.xisf`
models a master bias without its noise (its large scale and the means of its columns, with
`--rows` also of its rows), for `--bias`.

`starbench-cli cosmetic-correction` replaces the defective pixels of calibrated frames (from a
master dark, a defect map, a defect list and what it finds in each frame), with `--line-pattern`
also removes the banding of each frame, and `starbench-cli debayer` makes the raw frames of a
colour camera into colour images; both write into a folder:

```sh
starbench-cli cosmetic-correction corrected calibrated/*.fits --dark master_dark.xisf \
    --line-pattern
starbench-cli debayer debayered corrected/*.fits --method rcd
```

## Stars, registration and optics

<!-- MOVED FROM README.md 2206-2246 -->

`starbench-cli stars` measures the stars of frames (count, FWHM in pixels and arcseconds,
elongation, eccentricity, noise, and a weight relative to the best frame; `--profile moffat`,
`--csv`), and `starbench-cli register` registers calibrated frames onto a reference by their
stars (any shift and rotation; the sharpest frame is the reference unless `--reference` names
one) and resamples them into a folder of new files. `--distortion` adds a distortion model,
`--align-channels` aligns the colour channels of colour frames each by itself (against the
colour fringes of atmospheric dispersion and lateral colour), `--ringing-limit` (0.3 by
default, as in the window) keeps dark rings away from bright stars, `--minimum-stars`,
`--maximum-fwhm-ratio`, `--maximum-elongation` and `--maximum-rms` leave out frames below those
limits, and `--record` keeps the transformations in a registration record (`--transforms-only`
writes only the record):

```sh
starbench-cli stars calibrated/*.fits
starbench-cli register registered calibrated/*.fits
starbench-cli register registered calibrated/*.fits --distortion --maximum-elongation 1.3 \
    --record registration.json
```

`starbench-cli aberration` tells what the stars of one image say about the optics: their figures,
the median FWHM and eccentricity of each zone of a grid, a fit of FWHM over the field (tilt with
its direction, curvature, two worse sides) and of the elongations (tracking, or a pattern along
the radius), and a verdict in words; `--mosaic` writes a mosaic of crops from the corners, edges
and centre:

```sh
starbench-cli aberration light_0001.fits --profile moffat --mosaic corners.fits
```

`starbench-cli illumination` measures how evenly one image is illuminated, as Field Illumination
does: the falloff of each part with its corners, centre and slope, the tiles, the profiles, the
dust shadows, and for a flat-corrected image (or a stack whose frames were divided by a flat)
with `--flat`, or the master flat looked for as in the window, whether the flat corrected too
much or too little; it prints where the flat came from, the folders looked in and each file
that fits or does not, and why; of several that fit it takes none: give one with `--flat`.
`--situation stack` measures an image as a stack; `--bias` or `--dark` subtracts the offset of a
light first:

```sh
starbench-cli illumination calibrated_0001.fits --flat master_flat.fits
```

## Integration

<!-- MOVED FROM README.md 2248-2302 -->

`starbench-cli integrate` integrates registered frames into one image: each frame normalised to
a reference frame, weighted (by default by its noise, from the keywords `NOISE00`.. or measured)
and, if asked for, its outlying samples rejected (sigma clipping, winsorised sigma clipping,
averaged sigma clipping, linear fit clipping, the generalised extreme studentised deviate test, a
sensor noise model, percentiles, min/max, or the robust methods of `combine`; winsorised sigma
clipping by default). It
prints every frame's statistics and weight and the noise reduction, writes the noise of the result
propagated from the frames' noise (NOISE00..) and measured on it (MNOISE00..), and `--maps` also
writes the share of the frames rejected at each pixel below and above the centre:

```sh
starbench-cli integrate stack.xisf registered/*.fits --maps
starbench-cli integrate stack.xisf --list registered.txt --rejection sigma_clipping \
    --weights exposure_time --reference best --region 1000,800,512,512
```

`--weights psf_signal` weights each frame by its PSF signal: the light of its stars, measured by
fitted profiles, times their light per area, over the noise and the background below the stars, so
that a frame through cloud or with soft stars counts less even where its noise alone looks good;
`psf_snr` weights by the square of the stars' light over the noise. Calibration (mono frames) and
Debayer (colour frames) write the measurement into the keywords `PSFFLX00`.. before registration
resamples the frames; without them Integration measures the registered frames and says so. The
stars are fitted with a Moffat profile of exponent 4, which `PSFSGTYP` names (`Moffat4`); where
the frames name different profiles, Integration measures those of another profile anew. The
normalisation offers none, additive, multiplicative, additive with scaling and multiplicative with
scaling (`k v m0 / m`, `k` the ratio of the scales). `--large-scale low|high|both` rejects, after
the pixel rejection, a frame's samples around the large areas it lost (the faint halo and edges of
a trail or a cloud): each frame's rejection map is smoothed by `--large-scale-layers` starlet
layers (2), where it is at least half rejected the area counts as large, and it grows by
`--large-scale-growth` (2) times `2^(layers - 1)` pixels; an isolated rejected pixel is not grown.
The frames are then read twice and the run stays on the CPU:

```sh
starbench-cli integrate stack.xisf registered/*.fits --weights psf_signal --large-scale high
```

`integrate` and `drizzle` print the area all frames cover (`common area:`, with the frames that
limit it most) and record it in the header (`CAREAX`, `CAREAY`, `CAREAW`, `CAREAH` and the others);
`--common-area-share` sets the share of the frames every pixel of it needs (0.9) and
`--crop-to-common-area` writes the result cropped to it. `apply crop --common-area` crops a stack to
that record later, or an image without one to the largest rectangle whose pixels hold values:

```sh
starbench-cli integrate stack.xisf registered/*.fits --common-area-share 1
starbench-cli apply crop stack.xisf stack_cropped.xisf --common-area
```

`integrate --device gpu` (or `gpu:<index>`) shares the rejection and the combination between a
GPU device and the CPU, with the same result, bit for bit, for every rejection; a device without
64-bit floating point leaves them to the CPU with a note. The device takes as many rows as the
speeds of both, measured during the run, say, and none where it would not make the run faster.
Where the processor can write the device's memory directly (resizable BAR, or memory shared with
an integrated or software device), the samples of the device's next rows go to it while it
combines the ones before. `combine --device gpu` does the same for masters, and so do Make Master
and the Preprocessing window with the device of the Device menu.

## Local normalisation, drizzle and preprocessing

<!-- MOVED FROM README.md 2304-2335 -->

`starbench-cli normalise` normalises registered frames locally to a reference (by default an
integration of the frames of the highest star signal) and writes a data file per frame into a
folder ([format](formats/local-normalisation.md)), with `--normalised-frames` also the
normalised frames; `integrate --local-normalisation <folder>` uses them, for the rejection and
the result unless `--no-local-rejection` or `--no-local-output` says otherwise. `--normalisation
local` and `--rejection-normalisation local` choose them for one side; without
`--local-normalisation` the data files are taken from beside the frames:

```sh
starbench-cli normalise normalised registered/*.fits --scale 1024 --write-reference reference.fits
starbench-cli integrate stack.xisf registered/*.fits --local-normalisation normalised
```

`starbench-cli drizzle` drizzles the frames of a registration record (`register --record`) onto a
finer grid, with the normalisation, weights and rejection of `integrate`, and writes the weight map
beside the result with `_weights`:

```sh
starbench-cli register registered calibrated/*.fits --record registration.json --transforms-only
starbench-cli drizzle drizzled.xisf registered/registration.json --scale 2 --drop-shrink 0.8
```

`starbench-cli preprocess` goes the whole way from raw frames to stacks as the Preprocessing
window does, from its arrangement file or from frames and folders, with settings for all and own
settings of a group, target or stack; `--check` and `--plan` run nothing, `--write` keeps the
arrangement ([details](procedures/preprocess.md)):

```sh
starbench-cli preprocess --frames night_1 --output out --plan
starbench-cli preprocess --frames night_1 --output out \
    --set "integration.sigma_high=2.5@stack:m31|L|60"
```

## Channels and mosaics

<!-- MOVED FROM README.md 2337-2386 -->

`starbench-cli combine-channels` makes a colour image from registered one-channel images: by
`--red`, `--green` and `--blue`, by a palette (`--preset sho`, each image's filter from its
header or given as `ha=Ha.fits`), by `--weights`, by a colour per image (`--colours "0, 180:0.8"`:
a hue in degrees, 0 red, 120 green, 180 cyan, 240 blue, and a strength), and with `--luminance`
the lightness of another image. Every palette is such a set of colours, and the Combine Channels
window shows each source's colour as a swatch with its hue and strength, the weights on demand.
The colour image keeps the header keywords its sources agree on (not FILTER) and the
astrometric solution of the solved ones when their solutions agree within half a pixel, as those
of registered stacks do; where they differ it has none, and a warning names the sources and by
how much. File › Channels does the same. `starbench-cli split-channels` saves the channels of a
colour image as three images named with `_R`, `_G` and `_B`, and `extract-luminance` its
lightness or luminance. Both channel commands take `--space hsv`, `hsi`, `xyz`, `lab` or `lch`
(`rgb` by default), as Python's `space=` does: split saves the components of that colour space
(`_H`, `_S`, `_V`; `_L`, `_a`, `_b`; and so on), and combine takes three images as those
components in their order:

```sh
starbench-cli split-channels M42.fits parts --space hsv
starbench-cli combine-channels M42_hsv.fits parts/M42_H.fits parts/M42_S.fits parts/M42_V.fits \
    --space hsv
starbench-cli combine-channels SHO.xisf ha=Ha.fits oiii=OIII.fits sii=SII.fits --preset sho
starbench-cli combine-channels HOO.xisf Ha.fits OIII.fits --colours "0, 190:0.9"
starbench-cli apply add_narrowband RGB.fits RGB_Ha.fits --source Ha.fits --hue 0 --strength 2
```

`starbench-cli lrgb` makes a new colour image with LRGB Combination from the files `--red`,
`--green` and `--blue`, with the lightness of `--luminance`; the settings are given as for `apply`
(`starbench-cli describe lrgb_combination`). To change a colour image, apply the process to it:

```sh
starbench-cli lrgb M42_LRGB.fits --red M42_R.fits --green M42_G.fits --blue M42_B.fits \
    --luminance M42_L.fits --saturation 0.4
starbench-cli apply lrgb_combination M42_RGB.fits M42_LRGB.fits --luminance M42_L.fits
```

Mosaics on the command line: put every field onto the grid of all of them with `apply
sky_grid_reprojection`, naming all fields with one `--fields` each time, so that every run plans
the same grid (`--placement refined` refines the placements from the stars of the overlaps);
`starbench-cli match-fields` matches them to each other and saves each corrected field in a
folder under its own file name (`--reference catalogue` ties the gains to the star catalogue,
with `--local`, `--cache` and `--offline` as for the colour calibration); then `starbench-cli
join-fields` joins them, `--seam line` along seam lines, `--maps` also saving the coverage and
field index maps:

```sh
starbench-cli apply sky_grid_reprojection P1.fits P1_grid.fits --fields P1.fits --fields P2.fits --placement refined
starbench-cli apply sky_grid_reprojection P2.fits P2_grid.fits --fields P1.fits --fields P2.fits --placement refined
starbench-cli match-fields matched P1_grid.fits P2_grid.fits --background plane
starbench-cli join-fields Mosaic.fits matched/P1_grid.fits matched/P2_grid.fits --feather 150 --maps
```

## Spectral curves

<!-- MOVED FROM README.md 2388-2409 -->

`starbench-cli curves` lists the curves over wavelength that the colour calibration from star
spectra uses: filters (or the response of one channel of a colour sensor), sensor quantum
efficiencies and white references. Most built-in ones are computed from formulas: ideal red,
green, blue and luminance bands, narrowband filters of 3 and 7 nm for H-alpha, [O III] and
[S II], a flat quantum efficiency, black bodies of 5000, 5772 (the Sun's temperature) and 6500 K,
and spectra flat in energy, photons and frequency. Five white references are measured spectra:
the Sun (`sun_measured`) and the light of elliptical, S0, Sa and Sb galaxies (`galaxy_sb`, the
average spiral galaxy, is the recommended white for deep-sky images). They come from the
REFERENCE-ATLASES collection of the Mikulski Archive for Space Telescopes (the ReDCaT Team at
STScI, doi:10.17909/t9-khb7-4049): the CALSPEC solar reference spectrum (Bohlin, Dickinson and
Calzetti 2001; Colina, Bohlin and Castelli 1996) and the Kinney-Calzetti galaxy templates
(Kinney et al. 1996), used under CC BY 4.0, averaged to 2 nm and rescaled; `--show` prints each
one's source. Curves of your camera and filters you import from text files; they are kept in the
folder `curves` of Starbench's data folder and listed with the built-in ones:

```sh
starbench-cli curves
starbench-cli curves --import "Red filter.csv" --kind filter --name "Red filter"
starbench-cli curves --import sensor.txt --kind filter --column 3 --identifier my_sensor_green
starbench-cli curves --show red_filter
starbench-cli curves --remove red_filter
```

## Star catalogue

<!-- MOVED FROM README.md 2434-2455 -->

`starbench-cli catalogue` gives stars of the Gaia catalogue (see Star catalogue above): `query`
lists the stars in a cone, brightest first, `download` fills the downloaded catalogue (the whole
sky with `--whole-sky`, or a region with `--centre` and `--radius`, with `--spectra` if wanted;
`--plan` says what that takes and sends nothing; progress goes to stderr, and the same command
after Ctrl-C or a failure asks only for the rest), `build` fetches a region into a local
catalogue folder of your choice, `coverage` shows what a catalogue folder (or the cache) holds,
and `clear-cache` empties the cache, which the command line shares with the program. Queries use
the local catalogue (`--local`, by default the downloaded catalogue) and the cache first and ask
the Gaia archive (or VizieR, where it does not answer) with the system's `curl`
program only for what is missing (`STARBENCH_CURL` names curl if it is not on `PATH`);
`--offline` sends nothing. `--centre` takes degrees or sexagesimal text with the right ascension
in hours:

```sh
starbench-cli catalogue download --whole-sky --limit 12 --plan
starbench-cli catalogue download --whole-sky --limit 12
starbench-cli catalogue download --centre 83.8,-5.4 --radius 3 --limit 15 --spectra
starbench-cli catalogue query --centre 05:35:17,-05:23:28 --radius 1 --limit 12
starbench-cli catalogue build ~/gaia-orion --centre 83.8,-5.4 --radius 5 --limit 14 --spectra
starbench-cli catalogue query --centre 83.8,-5.4 --radius 1 --spectra --csv \
    --local ~/gaia-orion --offline > stars.csv
```

## Plate solving

<!-- MOVED FROM README.md 2457-2470 -->

`starbench-cli solve <file> [<output>]` plate solves an image with the same stars, searching
around the pointing of its header unless `--centre` gives one; `--scale` (arcsec/pixel) or
`--focal-length` (mm) with `--pixel-size` (µm) give the scale, `--radius` the search radius in
degrees (2), `--order` the SIP order (2, 0 for none), `--timeout` the most seconds (120, 0 for no
limit). It prints the solution, the stars matched, down to which G the catalogue's stars of the
last fit went and where they came from, and the residual, and writes the image with the solution
to `<output>` when given. Without a centre, or without a match around it, it asks Skyshot (see
Plate Solve above) for the position: `--blind when_needed|always|off` (when_needed),
`--skyshot-index <folder>` and `--external-tool skyshot=<program>` where they are not set in the
environment:

```sh
starbench-cli solve M42.fits M42-solved.fits --centre 05:35:17,-05:23:28 --scale 1.2 --offline
```

## Annotation

<!-- MOVED FROM README.md 2472-2484 -->

`starbench-cli objects status` shows whether the object catalogue of Annotation is stored,
`starbench-cli objects download` fetches it through curl (the files, servers and licences are in
`starbench-cli objects --help`), and `starbench-cli objects install <file>...` takes files fetched
by other means. `starbench-cli objects sets` lists the further catalogues, and `--set
sharpless,constellations,constellation_lines` fetches or shows those instead; `--catalogues
sharpless` of annotate
draws their objects. `starbench-cli apply annotate` then annotates a solved picture; `--objects`
gives the objects as text instead, one per line, as a layer keeps them:

```sh
starbench-cli objects download
starbench-cli apply annotate M42-solved.fits M42-annotated.png --labels few --caption off
```

## Colour calibration, header and info

<!-- MOVED FROM README.md 2486-2513 -->

`starbench-cli apply spectrophotometric_colour_calibration` calibrates the colour of an image
with the same stars (see Spectrophotometric Colour Calibration above); it takes the catalogue
options `--local`, `--cache` and `--offline` besides its parameters, which `starbench-cli
describe spectrophotometric_colour_calibration` lists with the curves you can choose now. It
prints the factors it fitted, and `--factors given` with `--red-factor`, `--green-factor` and
`--blue-factor` applies factors without the catalogue:

```sh
starbench-cli apply spectrophotometric_colour_calibration M42.fits M42-colour.fits \
    --white-reference galaxy_sb --filters curves --red-filter my_red --local ~/gaia-orion
```

`starbench-cli header <file>` prints the header keywords of an image (`--json` with their
types, which process reads them and which belong to the astrometric solution, `--properties`
with the typed properties).
`starbench-cli header <input> <output> --edit "set FILTER = 'Ha'" --edit "remove AIRMASS"` (or `--edits <file>`, one edit per line) writes the image with the edited header to a
new file, as the process Image Header edits it; an existing output is replaced only with
`--overwrite`.

`starbench-cli info <file>` shows when the file says it was written (`written`: DATE of a FITS
file, in UTC, `XISF:CreationTime` of an XISF file). It
also shows the astrometric solution of an image that has one (centre,
pixel scale, rotation, whether it is mirrored, field radius, SIP order) or why its world
coordinate keywords cannot be used, else the pointing that the header's keywords give (see
Plate Solve above), with the keywords it comes from, and the epoch of DATE-OBS. An XISF file,
and a camera raw file with a series of exposures, can hold several images: `info` lists them, and
`info`, `stats`, `convert` and `apply` take `--image <index or id>` (the first by default). Of a Starbench project, an XISF file with layers
(`docs/formats/project.md`), the tools read the picture.

## preprocess

<!-- MOVED FROM docs/preprocessing.md 309-363 -->

```sh
starbench-cli preprocess [<arrangement>] [--frames <file or folder>]... [--output <folder>]
    [--preset quick|balanced|thorough] [--set <process>.<parameter>=<value>[@<scope>]]...
    [--on|--off <process>[@<scope>]]... [--check | --plan] [--write <file>] [<options>]
starbench-cli preprocess --resume <output folder> [--check | --plan] [<options>]
    [--leave-out <light>]... [--take-back <light>]...
starbench-cli preprocess --parameters <process>
```

The command starts from the arrangement file if one is given, or a new one, and changes it in this
order: `--preset`; `--frames` adds files, and every FITS, XISF, TIFF and camera raw file of a folder
and its subfolders, whose kind is recognised from IMAGETYP, the folder names and the file name, and
`--bias`, `--darks`, `--flats` and `--lights` add files of that kind; `--output`; `--existing
fail|replace|skip`, `--intermediate remove|keep-calibrated|keep-all`, `--format input|fits|xisf`,
`--memory <MiB>` and `--compare-content`; `--on` and `--off`; `--set`. A value is text as for
`apply`: `true` or `false`, a number with `.` as decimal separator, or the identifier of a choice.
Paths are made absolute.

`--check` prints the findings and `--plan` the findings, the steps and the keys of the groups,
targets and stacks; neither runs anything. `--write <file>` writes the arrangement and runs
nothing unless `--check` or `--plan` is given too. Without them the command runs the arrangement:
progress and the lines of the run's log go to the error stream (`--quiet` shows neither), the
report to the output, and `--report <file>` writes it into a file as well (JSON for a name ending
in `.json`). `--json` prints the report as `report.json` holds it, with `runnable`, `cancelled` and
`log`; for `--plan` the plan, and for `--check` the findings alone with their counts.
`--device cpu|gpu|gpu:<index>` runs the masters and the integrations on a GPU device with the
same results, `--threads <n>` limits the threads. Ctrl-C cancels the run; `--resume <output
folder>` goes on, and takes none of the options that change the arrangement. Plate Solve takes
the catalogue options of `solve`: `--local <folder>`, `--cache <folder>`, `--offline` and
`--bulk-limit <MB>`. `--leave-out <light>` leaves a light of the arrangement out of its stack by
hand and `--take-back <light>` takes it back, also with `--resume`; a light that is no frame of the
arrangement is refused.

```sh
# Look at the plan and the keys of its scopes.
starbench-cli preprocess --frames night_1 --frames night_2 --output out --plan
# Keep an arrangement with a preset, a process off and own settings of a stack.
starbench-cli preprocess --frames night_1 --output out --preset thorough --off frame_review \
    --set "integration.sigma_high=2.5@stack:m31|L|60" --write night_1.json
# Run it, and again into the same folder, replacing the results.
starbench-cli preprocess night_1.json
starbench-cli preprocess night_1.json --existing replace --report report.json
# Go on with a run that was cancelled.
starbench-cli preprocess --resume out
# Go on with a run that waits for the review, with a light left out by hand.
starbench-cli preprocess --resume out --leave-out night_1/lights/L_0012.fits
```

| Exit code | Meaning |
|-----------|---------|
| 0 | every step was done; for `--check` and `--plan`, nothing keeps the run from starting |
| 1 | a file could not be read or written: frames, the arrangement file, the report |
| 2 | wrong arguments, or problems keep the run from starting (nothing is written then) |
| 3 | a step failed, failed for some frames or was not run, or the final record was not saved |
| 4 | the run was cancelled |
