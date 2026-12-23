<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Spectral curves

A spectral curve says how much light passes or counts at each wavelength: how much a filter lets
through, how well a sensor sees, or how bright a light source is. With the curves of your camera and
filters, Starbench can work out which colour a star should have in your image.

## When to use it

- You use [Spectrophotometric Colour
  Calibration](../processes/spectrophotometric_colour_calibration.md) or [Flux
  Calibration](../processes/flux_calibration.md) and want to describe your camera.
- You use [Broadband Star Colour](../processes/broadband_star_colour.md), [Dual-Band
  Separation](../processes/dual_band_separation.md) or [Continuum
  Subtraction](../processes/continuum_subtraction.md) with the curve of a filter.
- Your sensor or filter is not in the lists and you have its curve as a table: import it.

You do not need curves to start. Without a known camera the calibrations take ideal bands, which is
rougher.

## In the program

**Choosing a curve.** The windows of these processes have a list for each part of the camera. Choose
the maker first and then the model. **Others** at the end holds curves of the same kind that do not
belong to this part.

| List | What it offers first | Then |
|---|---|---|
| Sensor of a colour camera | Not known: ideal bands | the colour sensors whose three channels are there |
| Sensor of a mono camera | Not known: flat 300 to 1100 nm | the sensors of mono cameras |
| Filter in front | None; UV/IR cut, ideal 400 to 700 nm | filters for a whole colour camera |
| Glass of the sensor | Clear (anti-reflection only); UV/IR cut, ideal 400 to 700 nm | the filters built into cameras |
| Red, green or blue filter | the ideal band of the colour | mono filters whose description names the colour |
| Filter of a one-channel image in Flux Calibration, broadband filter of Continuum Subtraction | the ideal bands | all mono filters |
| White reference | the built-in white references; before them, in Broadband Star Colour, As the image's calibration | the other white references |

Curves that you imported stand in every list of their kind. Three curves of the Siril database that
another choice stands for are not offered. The five Starbench mono profiles share one curve, and all
five are offered; the names of four say that they are an approximation.

Code: `engine/src/processes/curve_choices.cpp`, functions `place` and `curve_choice`;
`engine/src/processes/camera_description.cpp`, function `colour_sensor_models`.

**Importing a curve.** **Import Curve...** has an entry for each kind: Filter..., Colour Sensor
Channel..., Sensor Quantum Efficiency... and White Reference... (the last one not in Dual-Band
Separation). A channel of a colour sensor has the efficiency of the sensor in it, a filter does not. Choose
a text file with wavelengths and values; [Curve files](../formats/spectral-curves.md#curve-files)
describes its form. The curve is among the choices at once. If the file cannot be read, a message
names the line and the reason. If a curve that you imported before has the same identifier, a
question asks whether to replace it: **Replace** takes the new curve, **Cancel** keeps the old one.
The question names both kinds if the old curve is of another kind than the new one, such as a filter
where you import a sensor, and it says so if the stored file of the old curve is damaged. For a
colour sensor import three curves with Colour Sensor Channel..., from files whose names differ
only in their ends `_red`, `_green` and `_blue`; the list then shows them as one sensor. Of curves
imported before version 0.2.1 Starbench does not know whether they are filters or channels; import them
again and choose **Replace** to say it. Until then three curves with such names count as a sensor;
curves imported as filters do not stand in the list of colour sensors.

**The camera from the header.** If the header of the image names the camera or its filters, the
windows of Spectrophotometric Colour Calibration, Dual-Band Separation and Flux Calibration say so, and
**Take Suggestions** puts them into the settings. In Flux Calibration it does not do so for an image of
one channel if the camera is a colour camera, which the process refuses there. See [Suggestions from
the header](#suggestions-from-the-header).

## Method

A curve is a list of points, each a wavelength in nanometres and a value. Between two points it is a
straight line, and outside the list it is 0. There are three kinds:

| Kind | Values |
|---|---|
| `filter` | the share of light that a filter lets through, or the response of one channel of a colour sensor, 0 to 1 |
| `sensor` | the quantum efficiency of a sensor, 0 to 1 |
| `white_reference` | the energy per wavelength of a light source, on any scale |

These rules hold for every curve: at least two points; finite numbers; wavelengths from 100 to 3000 nm
that never fall; values of at least 0, and not 0 everywhere; in a filter or a sensor no value above 1.
Two points at the same wavelength make a step; more than two are refused.

The curves come from three places: the built-in ones, the collections, and the ones you imported. An
imported curve cannot take the identifier of one of the others.

Code: `engine/src/spectra/curve.cpp`, type `Curve`; `engine/src/spectra/curve_files.cpp`, functions
`import_curve_file` and `available_curves`.

### How a file of a collection is read

A file holds one curve or a list of them. Its type says what the curve is:

| Type | Kind and part |
|---|---|
| `MONO_SENSOR` | the sensor of a mono camera |
| `OSC_SENSOR` | one channel (`RED`, `GREEN`, `BLUE`) of a colour sensor; it includes the efficiency of the sensor, so the sensor curve is then `flat_qe` |
| `MONO_FILTER` | a filter of a mono camera |
| `OSC_FILTER`, `OSC_LPF` | a filter in front of a colour camera, or the one built into it; the light of every channel passes it |
| `WB_REF` | a white reference |

- Wavelengths in `nm`, `micrometer`, `angstrom` or `m`, or a common spelling of these, become
  nanometres.
- Values are divided by the `range` of the file, 1 or 100. If the values contradict it, they are
  read as they show: as percent for a range of 1 with a largest value above 1.5 and up to 101, as
  shares for a range of 100 with no value above 1. Values up to 1 % above the range become 1. White
  references are taken as they are.
- Points out of order are sorted, and points at one wavelength are averaged.
- The note on the source of the curve says where values were read against the `range`, cut to 1 or
  averaged, and where points were sorted.
- A file that breaks the format is left out, and the other files are read. `starbench-cli curves`, a
  warning of `starbench.spectral_curves()` and the note in the windows with **Import Curve...** name the
  file and the reason. The same holds for imported curves.
- In the Starbench collection a file with one mono sensor can name other models in
  [`proxyFor`](../formats/spectral-curves.md#files-of-a-collection). Each of them becomes a sensor of
  its own with the same points. Its name says which sensor was measured, as in "Sony IMX533 (mono)
  [approximation from Sony IMX455 (mono)]".

The identifier is `spcc.` or `starbench.` and the name of the file in lower case, with one `_` for each
run of characters other than letters, digits, `-` and `.`. If a file holds several curves, the channel
or the name of the curve follows after a point, so there can be more curves than files. If two curves
of a file would get the same identifier, the later ones end in `-2`, `-3` and so on. A model from
`proxyFor` has its own name there in place of that of the file: `starbench.sony_imx533_mono`. A
curve whose identifier a built-in curve or another file has already is left out.

Code: `engine/src/spectra/curve_collection.cpp`, functions `read_collection_file`, `add_mono_proxies`
and `read_curve_collections`.

## Siril curve database

To get the full set of 412 collection profiles, choose **Import Curve › Download Siril SPCC
Database…** in the calibration or Dual-Band Separation window, or open **Edit › Settings ›
Star Catalogue**. Confirm the download from
[GitLab](https://gitlab.com/free-astro/siril-spcc-database) (about 2 MB). GitLab receives
your IP address and the download request. Starbench sends no images or sky positions.
Each download needs separate consent, independent of Gaia. The first download needs internet
access. Starbench verifies the revision and reuses the local copy without further requests.
Reopen other windows or restart other running clients to refresh their choices.

In the CLI, `starbench-cli curves --spcc-status` reports the local status and file path.
Use `starbench-cli curves --download-spcc --allow-download` or, in Python,
`starbench.download_spcc_database(allow_download=True)` to fetch the database. Both use curl.
`starbench.spcc_database_installed()` checks availability locally. The programs share the same
user data folder. Settings that refer to additional profiles need that database to use them.

## Built-in curves and collections

**Built-in curves.** The built-in curves are computed from formulas, except five measured white
references under CC BY 4.0 (below):

| Identifier | What it is |
|---|---|
| `ideal_red`, `ideal_green`, `ideal_blue` | rectangular bands of transmission 1 from 600 to 700, 500 to 600 and 400 to 500 nm |
| `ideal_luminance` | 400 to 700 nm, a filter that cuts ultraviolet and infrared |
| `narrowband_ha_3nm`, `_7nm` | 3 and 7 nm wide around H-alpha, 656.28 nm |
| `narrowband_oiii_3nm`, `_7nm` | around [O III], 500.68 nm |
| `narrowband_sii_3nm`, `_7nm` | around 672.4 nm, between the two [S II] lines 671.6 and 673.1 nm |
| `flat_qe` | quantum efficiency 1 from 300 to 1100 nm, for a sensor whose curve is not known |
| `black_body_5000`, `_5772`, `_6500` | Planck's law, F_lambda, 200 to 2500 nm every 2 nm, 1 at 550 nm; 5772 K is the nominal effective temperature of the Sun (IAU 2015 Resolution B3) |
| `flat_energy`, `flat_photons`, `flat_frequency` | F_lambda constant; photons per unit wavelength constant (F_lambda proportional to 1 / lambda); F_nu constant (1 / lambda^2, colour 0 of the AB system, J. B. Oke and J. E. Gunn, ApJ 266, 1983) |
| `sun_measured` | the Sun, measured: the CALSPEC solar reference spectrum `sun_reference_stis_002` (R. C. Bohlin, M. E. Dickinson and D. Calzetti, AJ 122, 2001; L. Colina, R. C. Bohlin and F. Castelli, AJ 112, 1996), measured to 960 nm and a solar model beyond; 300 to 1100 nm |
| `galaxy_elliptical`, `galaxy_s0`, `galaxy_sa`, `galaxy_sb` | the Kinney-Calzetti templates of E, S0, Sa and Sb galaxies (A. L. Kinney et al., ApJ 467, 1996), the integrated light of galaxies of those types; 300 to 992 nm |

*Measured white references.* The solar spectrum and the galaxy templates come from the
REFERENCE-ATLASES collection of the Mikulski Archive for Space Telescopes (Spectral Atlas Files for
Synphot Software, the ReDCaT Team at STScI, doi:10.17909/t9-khb7-4049), which the archive licenses
under CC BY 4.0; each curve's source note carries its attribution and changes, and the packages
carry `licenses/reference-spectra.txt` and the licence text. They are compiled in:
`engine/src/spectra/measured_spectra_data.cpp` is written by
`engine/src/spectra/make_measured_spectra.py` from the original FITS tables (read by a small
reader of its own, with the SHA-256 sums of the files it accepts), so the engine looks up no
files. The script averages each spectrum over 2 nm around every 2 nm, the spacing of the Gaia
spectra, from 300 nm, ahead of their 336 nm, to 1100 nm for the Sun and 992 nm for the galaxies,
whose data end at 993 nm (their files close with points falling off to zero, an edge of the
data, which is left out), and scales it to a mean of 1 from 500 to 600 nm. Nothing is
extrapolated: beyond 992 nm a galaxy template counts no light, so a channel that reaches past it
sees a little too little of that white reference. The Kinney-Calzetti Sc template ends at 766 nm
and is noisy over its last 30 nm, inside the red channels of many cameras, so it is not built in;
nor are the starburst templates (D. Calzetti, A. L. Kinney and T. Storchi-Bergmann, ApJ 429,
1994). Through the ideal bands the measured Sun lies within 0.03 in ln(red / green) and
ln(blue / green) of the 5772 K black body, and the galaxies are redder than the Sun, the
elliptical and S0 templates the reddest.

The white reference that a calibration starts with is `galaxy_sb`, the average spiral galaxy. The
integrated light of a typical galaxy then comes out neutral. `sun_measured` and `black_body_5772` give
the white of the Sun instead.

Other tabulated curves are not bundled. The passbands of Gaia (ESA/Gaia/DPAC) are distributed
under CC BY-NC 3.0 IGO, whose non-commercial clause does not fit the GPL; the tabulated UBVRI
passbands (M. S. Bessell, PASP 102, 1990; Bessell and Murphy 2012) and the SDSS filter curves are
published without a licence that clearly allows redistribution.

**Collections of curves.** The two collections in `data/curves/` use the Siril SPCC JSON
format. The shipped data contain nine Siril curves in seven files and five Starbench
mono profiles in one file. When loading the bundled collections, the reader ignores
obsolete per-model files left by an earlier installation.
`spcc_database.cpp` fetches a fixed archive directly from the Siril project on GitLab after
explicit consent. The transport caps the transfer at 4 MiB. The reader bounds the inflated
size and checks the SHA-256 of the entire tar stream before reading JSON in memory. It never
extracts paths or runs upstream scripts. The verified archive is saved atomically in
`spcc/<revision>.tar.gz` under the user's data directory and checked again on loading.
Published collections remain valid across installation. New lookups use the complete set of
407 Siril curves and five Starbench profiles. A failed transfer leaves existing data intact.

The Starbench mono file `Sony_IMX455_mono.json` holds one QHY600M Pro measurement.
The Starbench-only `proxyFor` array names the mono models that use it as an approximation.
Each keeps its own model for camera matching and its identifier derived from that model,
for example `starbench.sony_imx533_mono`. The display names identify the approximation.
The optional Siril database cannot declare such aliases.

Each curve keeps a `CollectionEntry` in its `CurveInfo`: the collection and file, the type, the
maker (`N/A` and empty become `Generic`), model, channel in words, quality marker (1 to 5, shown
in words: unknown provenance, scanned from a plot, a coarse table or ideal standard, a table of at
most 2 nm, own measurement) and data source; the source note says all of that.

The folder is found once: first relative to the programs' own file (the engine library or
executable, `../share/starbench/curves` on Linux, `curves` beside the programs on Windows,
`Contents/Resources/curves` in the macOS bundle, as cmake/StarbenchInstallDirs.cmake sets it),
then, for a build that is not a package, the source tree's `data/curves` and the install prefix;
`set_shipped_curve_folder` overrides it. `collection_curves` reads it on first use and keeps the
curves.

## Suggestions from the header

The header often says which camera took the image. Starbench turns that into suggestions for the
settings of the camera: its kind, its sensor, the filter in front of a colour camera, and the filters
of a mono camera. A suggestion changes nothing until you take it, with one exception under [Kind of
camera](#kind-of-camera).

These keywords are read:

| Keyword | What it says |
|---|---|
| `INSTRUME` | the name of the camera |
| `BAYERPAT` | a colour camera, by the pattern of its pixels; so does the colour filter array of an XISF file on the command line and in Python |
| `COLORTYP` | a colour camera, but only if it holds a pattern |
| `HISTORY` | a colour camera, if Starbench debayered the image |
| `FILTER` | the filter, as you named it in the capture program |
| `FILTER_R`, `FILTER_G`, `FILTER_B` | the filters of the three channels, written by [Combine Channels](channels.md) |

Code: `engine/src/processes/camera_suggestions.cpp`, function `suggest_camera`.

### Which sensor a camera has

**The camera table.** `data/curves/starbench/cameras.tsv` names, per camera, its maker, its name,
its sensor as the collections name it ("Sony IMX571", "Kodak KAF-8300"), colour or mono, and the
maker's page that states the sensor (docs/provenance.md).

**Comparing the names.** Names are compared by their letters and digits alone, in lower case. Parts in
brackets and words of drivers such as `ccd`, `camera` or `ascom` do not count. The name in the header
is read in several ways: as a whole and, if it has colons, in each part between them, and each of these
also without the name of the maker in front. A camera of the table is found

1. if its name, with or without its maker, equals one of these readings, or else
2. if a reading with a digit in it begins with the camera's name, and only the words `pro`, `air`,
   `duo`, `cool` or `plus`, numbers of one or two digits, or serial numbers follow; or if the camera's
   name begins with such a reading, and only those five words follow. A serial number has at least six
   characters from 0 to 9 and a to f, one of them a digit.

A sensor is suggested if all cameras that were found have the same sensor and kind, and exactly one
curve bears its name, for a colour sensor with all three channels. Otherwise the window names the
candidates or says that the name is not known.

Without a camera of the table, a colour sensor of the
collections whose model the reading
names exactly is found (the DSLRs and smart telescopes of the Siril database: "Canon EOS 600D",
"Seestar S50").

**A table of your own.** You can put a `cameras.tsv` with the same five columns into the folder of your
imported curves. Both tables are used, and yours comes first: an entry of yours replaces the one of
Starbench's table with the same maker and camera, however the two are written (upper or lower case,
spaces, hyphens). If the entries that remain give one camera different sensors, none is suggested. A table with a broken line is left out as a whole; the windows, a warning of
`starbench.camera_suggestions()` and `starbench-cli curves --suggest` name the line.

Code: `engine/src/processes/camera_suggestions.cpp`, functions `header_readings`, `match_camera`,
`camera_table` and `read_camera_table`.

### Kind of camera

A pattern in the header means a colour camera. This follows from the data and is certain, so the windows
of Spectrophotometric Colour Calibration, Flux Calibration and Dual-Band Separation take it by themselves
while nobody has changed them; they go back if the next image does not say the same.
If the table knows the camera as mono, header and table disagree and neither kind nor sensor is
suggested. Without a pattern the kind comes from the table, from the collections or from the filters
of the channels, and is not certain.

### Filters

- A filter is suggested if exactly one curve has the name in the header, with or without its maker.
  `R` alone fits the red filters of several makers, so nothing is suggested. `None` and `NoFilter`
  mean no filter.
- For a mono camera the filters come from `FILTER_R`, `FILTER_G` and `FILTER_B`. One `FILTER` in a
  colour image does not say which channel it belongs to.
- Three narrowband filters suggest narrowband lines at 656.28 nm for H-alpha, 500.68 nm for O III and
  672.4 nm for S II, all in air. Their widths are not in the header, so set those yourself. If two
  channels show the same line, or only some of them a line, nothing is suggested.

Code: `engine/src/processes/camera_suggestions.cpp`, function `suggest_camera`.

[Dual-Band Separation](../processes/dual_band_separation.md) takes the kind of camera, the sensor and
the filter in front, which becomes its filter curve with Mixing set to Curves, filter as a curve.
Broadband Star Colour shows no suggestions. The curves of an earlier calibration of the image are not
suggestions; Dual-Band Separation has the button Use Curves of Its Calibration for them.

## Mathematics

| Symbol | Meaning |
|---|---|
| $\lambda$ | Wavelength in nanometres |
| $\lambda_i$, $v_i$ | Wavelength and value of the point $i$ of a curve, $i = 1, \ldots, n$ |
| $c(\lambda)$ | The value of the curve at the wavelength $\lambda$ |

Between two neighbouring points the curve is the straight line through them:

$$
c(\lambda) = v_i + \frac{\lambda - \lambda_i}{\lambda_{i+1} - \lambda_i} \left( v_{i+1} - v_i \right)
\quad \text{for } \lambda_i \le \lambda < \lambda_{i+1}
$$

Code: `engine/src/spectra/curve.cpp`, functions `value_at` and `line_value`.
Starbench's derivation: the equation of a line through two points.

At the last point $c(\lambda_n) = v_n$, and outside the points $c(\lambda) = 0$. At a step the value
after it counts. The integral of this function is the sum of the trapezoids between its points,
without any error from a grid:

$$
\int c(\lambda) \thinspace d\lambda = \sum_{i=2}^{n} \frac{v_{i-1} + v_i}{2} \left( \lambda_i - \lambda_{i-1} \right)
$$

Code: `engine/src/spectra/curve.cpp`, function `integral`.
Starbench's derivation: the area under each straight piece is a trapezoid.

How a curve and a spectrum give the signal of a channel, and the formulas of the black bodies and of
the flat spectra, are on [Synthetic photometry](../methods/synthetic-photometry.md).

## Edge cases, NaN and colour

- **NaN**, infinite and negative values make a curve invalid; the file is refused.
- **Beyond the end of a curve** no light counts. If the curves of a colour sensor end before the near
  infrared and the glass is clear, the window of the calibration says so.
- **Values above 1** in the file of a filter or a sensor are read as percent, as the format of the file
  describes.
- **An imported file** whose identifier is taken by a built-in curve or one of a collection is
  refused. If an earlier import has the identifier, the windows ask before they replace that curve;
  the command line and Python refuse the file unless you give `--replace` or `replace=True`.
- **A curve that is no longer there** stops a process that needs it, with a message.

## From the command line and Python

- `starbench-cli curves` lists the curves, `--search <text>` looks for one, and `--show <identifier>`
  prints its points and its source.
- `starbench-cli curves --import filter.csv --kind filter --name "My filter"` imports a curve, and
  `--remove <identifier>` deletes an imported one. `--response colour_sensor` says that the curve is a
  channel of a colour sensor, `--response filter` that it is a filter.
- `starbench-cli curves --suggest input.xisf` prints what the header suggests, with the options of the
  process that take it.
- `starbench.spectral_curves()` lists the curves with their points as arrays, and
  `starbench.import_spectral_curve("filter.csv", kind="filter")` imports one.
- `starbench.camera_suggestions(image)` returns the suggestions.

[Command line](../cli.md#spectral-curves) and
[Python](../python.md#spectral-curves-and-colour-from-spectra) have the other options.

## Sources

**Sources.** The capture programs' keywords: the FITS Standard 4.0 (IAU FITS Working Group,
2016); N.I.N.A. by Stefan Berg and contributors (MPL-2.0, https://github.com/isbeorn/nina, and
https://nighttime-imaging.eu/docs/master/site/advanced/file_formats/fits/); the INDI library by
Jasem Mutlaq and contributors (GNU Library General Public License, version 2,
https://github.com/indilib/indi, `libs/indibase/indiccd.cpp`); the keywords of other programs as
headers show them.

INSTRUME names the camera (FITS Standard 4.0, section 4.4.2.2): N.I.N.A. writes the camera's name as
its driver gives it, the INDI library the device's name, ASCOM drivers often a generic one ("ASI
Camera (1)"), other programs the model with additions ("ZWO ASI6200MM Pro(ASCOM)", cut short as "ZWO
ASI6200MM Pro(AS", "ARTEMIS CCD: ATIK-383L (533)") or nothing useful at all.

The formulas of this page follow from the straight lines between the points; those of the signals have
their sources on [Synthetic photometry](../methods/synthetic-photometry.md#sources).

## See also

- [Spectral curve files](../formats/spectral-curves.md), the form of a file to import
- [Synthetic photometry](../methods/synthetic-photometry.md), what the curves are used for
- [Star colour temperature](../methods/star-colour-temperature.md), with the table that can be
  imported for it
- [Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md)
- [Distribution review of bundled data](../data-licences.md) and [Licensing](../licensing.md#curves-of-cameras-and-filters)
