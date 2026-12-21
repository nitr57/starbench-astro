<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Spectral curves

This page holds text moved from the former documentation and is not rewritten yet.

## When to use it

## In the program

## Method

## Siril curve database

<!-- MOVED FROM README.md 1826-1839 -->

To get the full set of 414 collection curves, choose **Import Curve › Download Siril SPCC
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

## Spectral colour calibration

<!-- MOVED FROM docs/architecture.md 5763-5876 -->

**Curves.** A `Curve` is a list of points (wavelength in nm, value) with an identifier, a name, a
kind and a source note. Its kind is `filter` (the transmission of a filter, or the relative
response of one channel of a colour sensor), `sensor` (quantum efficiency) or `white_reference`
(F_lambda on any scale). It stands for the function that joins the points by straight lines and is
0 outside them. The rules: at least two points, numbers finite, wavelengths from 100 to 3000 nm and
never falling, at most two points at one wavelength (a step, whose value is the one after it),
values at least 0, filters and sensors at most 1, not 0 everywhere. `integral` is the trapezoidal
rule on the curve's points, which is the exact integral of that function; `resampled` gives the
values at the wavelengths of a grid; `curve_product` samples the product of several curves at all
their points and at most `step` nm apart, for showing a channel's response.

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

`band_pass`, `narrowband_filter` and `black_body` make the same for other bands, lines, widths and
temperatures. Line wavelengths are those in air; the 0.2 nm to vacuum is far below the resolution
of the catalogue spectra. A black body of 5772 K matches the broad-band colours of the Sun only
roughly: the Sun's spectrum has absorption lines and the Balmer jump.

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

`default_white_reference` names `galaxy_sb`, the average spiral galaxy: a calibration should
start with it, so that the integrated light of a typical galaxy comes out neutral, as is usual
for deep-sky images; `sun_measured` or `black_body_5772` give the Sun's white instead.

Other tabulated curves are not bundled. The passbands of Gaia (ESA/Gaia/DPAC) are distributed
under CC BY-NC 3.0 IGO, whose non-commercial clause does not fit the GPL; the tabulated UBVRI
passbands (M. S. Bessell, PASP 102, 1990; Bessell and Murphy 2012) and the SDSS filter curves are
published without a licence that clearly allows redistribution.

**Collections of curves.** The two collections in `data/curves/` use the Siril SPCC JSON
format. The shipped data contain seven Siril profiles and seven mono sensor profiles.
`spcc_database.cpp` fetches a fixed archive directly from the Siril project on GitLab after
explicit consent. The transport caps the transfer at 4 MiB. The reader bounds the inflated
size and checks the SHA-256 of the entire tar stream before reading JSON in memory. It never
extracts paths or runs upstream scripts. The verified archive is saved atomically in
`spcc/<revision>.tar.gz` under the user's data directory and checked again on loading.
Published collections remain valid across installation. New lookups use the complete set of
407 Siril curves and seven Starbench curves. A failed transfer leaves existing data intact.
`curve_collection.cpp` reads them with the JSON parser of
the engine. A file holds one curve or a list of them; each has a type, which gives the kind:
`MONO_SENSOR` a sensor; `OSC_SENSOR` a filter, the response of one channel (`RED`, `GREEN`,
`BLUE`) of a colour sensor, which includes the sensor's efficiency, so that the sensor is then
`flat_qe`; `MONO_FILTER` a filter of a mono camera; `OSC_FILTER` and `OSC_LPF` a filter in front
of the whole camera and a camera's built-in filter, both filters that every channel's light
passes; `WB_REF` a white reference. Wavelengths in `nm`, `micrometer` or `angstrom` (as the
schema spells them, or with the plural or British spelling) and `m` become nm. Values are divided
by the file's `range` (1 or 100); where the values contradict it (a range of 1 with values up to
100, or a range of 100 with values below 1) they are read as they show, values up to 1 % above
the range become 1, and either is said in the curve's source note; white references are taken as
they are. Points out of order are sorted, points at one wavelength averaged, again with a note.
Anything else that breaks the format or the rules of a curve (a missing member, an unknown type or
unit, a colour sensor without its channel, a negative value, unequal numbers of wavelengths and
values) makes the file a `CurveError` that starts with its path; reading a folder gives the
problem and goes on with the next file, so one bad file hides nothing else.

Each curve keeps a `CollectionEntry` in its `CurveInfo`: the collection and file, the type, the
maker (`N/A` and empty become `Generic`), model, channel in words, quality marker (1 to 5, shown
in words: unknown provenance, scanned from a plot, a coarse table or ideal standard, a table of at
most 2 nm, own measurement) and data source; the source note says all of that. Identifiers are
`spcc.<file>` and `starbench.<file>` from the file's name in lower case with `_` for other
characters, with `.<channel>` or `.<name>` added when a file holds several curves, and `-2`,
`-3` for a name that repeats; one that is taken (also by a built-in curve) is a problem and the
curve left out. A colour sensor's three channels share a file and model.

**Lists of curves.** `engine/src/processes/curve_choices.h` makes the choice of each role
(`CurveList`: sensor, filter in front, glass, red, green, blue, white reference) from all
curves of its kind, by one rule in `place()`: a curve whose collection type belongs to the role
is listed (for a channel, a mono filter whose words name that colour; the glass, `OSC_LPF` and
the built-in UV/IR cut; the filter in front, `OSC_FILTER`), imported and built-in curves too;
every other curve of the kind stays valid and is offered under "Others"
(`OptionOffer::on_request`); copies of other curves are hidden (`OptionOffer::hidden`, listed
only while they are the value, with the reason in the table). Makers are shown in one spelling
(a table of spellings, `N/A` taken from the model's first word or `Generic`); the files and
identifiers stay as they are. Options carry the maker as their group, which the window shows as
two lists, maker and model (`ParameterForm`), and the CLI, MCP and Python as "Maker: model".

The folder is found once: first relative to the programs' own file (the engine library or
executable, `../share/starbench/curves` on Linux, `curves` beside the programs on Windows,
`Contents/Resources/curves` in the macOS bundle, as cmake/StarbenchInstallDirs.cmake sets it),
then, for a build that is not a package, the source tree's `data/curves` and the install prefix;
`set_shipped_curve_folder` overrides it. `collection_curves` reads it on first use and keeps the
curves.

## Suggestions from the header

<!-- MOVED FROM docs/architecture.md 6247-6336 -->

`starbench/camera_suggestions.h` (`engine/src/processes/camera_suggestions.cpp`) reads what an
image's header says about the camera and turns it into suggestions for the settings of the
calibration's camera: `suggest_camera(metadata, channels, curves, table, cfa_element)` gives one
`CameraSuggestion` per topic (the kind of camera, the sensor, the filter in front of a colour
camera, the filters of a mono camera's channels), each with a status (suggested, ambiguous,
unknown, unusable), whether it is certain, the keywords read, the header's text, the candidates
where there are several, a sentence, and the parameters that take it. `take_camera_suggestions`
sets them into parameters of the calibration or of Dual-Band Separation (whose colour camera
takes the kind, the sensor, and the filter in front as its filter curve with Mixing "filter as a
curve"); a finding's settings go in together or not at all. Nothing is ever set by the engine:
the caller decides.

**Keywords.** INSTRUME names the camera (FITS Standard 4.0, section 4.4.2.2): N.I.N.A. writes the
camera's name as its driver gives it, the INDI library the device's name ("ZWO CCD ASI2600MC
Pro"), ASCOM drivers often a generic one ("ASI Camera (1)"), other programs the model with
additions ("ZWO ASI6200MM Pro(ASCOM)", cut short as "ZWO ASI6200MM Pro(AS", "ARTEMIS CCD:
ATIK-383L (533)") or nothing useful at all. BAYERPAT (with XBAYROFF, YBAYROFF) records the
mosaic of a colour camera's frame; some programs write it for mono cameras too, which is why a
camera the table knows as mono wins over it (below). COLORTYP holds a pattern in some programs and
0 for mono in others: only a pattern counts. FILTER is the filter wheel's position as the user
named it ("L", "Ha", "OIII", "Red", "Position 5", "NoFilter"); a colour camera without a wheel
writes none. Starbench's debayer removes BAYERPAT and records itself in HISTORY ("Starbench
debayer: ..."), which counts as the pattern; an XISF file's ColorFilterArray element counts too
(`ImageFileInfo::cfa_pattern`, on the command line and in Python; the program's documents keep
the keywords only).

**The camera table.** `data/curves/starbench/cameras.tsv` names, per camera, its maker, its name,
its sensor as the collections name it ("Sony IMX571", "Kodak KAF-8300"), colour or mono, and the
maker's page that states the sensor (docs/provenance.md). The user's own `cameras.tsv` in the
folder of imported curves has the same five columns and is read first; a broken line is reported
(`camera_table(problems)`) and the rest still read. `read_camera_table` reads either.

**Matching.** `normalised_camera_name` keeps letters and digits in lower case, leaving out
bracketed parts, an unclosed bracket and what follows, and the words of drivers ("ccd", "cmos",
"camera", "ascom", "indi", "alpaca", "driver", "native", "usb", "x64", ...). The header's name is
also tried without the makers' names in front (those of the table, and "ZWO", "QHY", "ToupTek",
"Atik", "Artemis", "SBIG", "Moravian", ...) and in its parts between ':'. A camera of the table
matches when its name, alone or with its maker, equals one of these readings; only if none does,
when a reading with a digit is the start of its name followed only by the words of variants
("pro", "air", "duo", "cool", "plus"), or its name is the start of a reading followed only by
such words, a number of one or two digits (a driver's second camera) or a hexadecimal serial of six
characters or more ("QHY268C-1a2b3c4d"). A sensor is suggested when every camera that matches has
the same sensor and kind and the collections hold exactly one curve of that name (a colour sensor
with all three channels, or a mono sensor); cameras with different sensors are ambiguous and
listed. Without a camera of the table, a colour sensor of the collections whose model the reading
names exactly is found (the DSLRs and smart telescopes of the Siril database: "Canon EOS 600D",
"Seestar S50"). A filter is suggested when exactly one curve's name (with or without its maker's,
or its model where that names one filter) equals the header's after normalisation; "None" and
"NoFilter" suggest no filter. "R" alone fits the red filters of several makers and is ambiguous.

**Kind of camera.** A mosaic pattern says colour camera, and that finding is certain: it follows
from the data. When the table knows the camera as mono, the two disagree and neither the kind nor
the sensor is suggested. Without a pattern, the table or the collections give the kind (not
certain), and the channels' filters of a combined image give a mono camera.

**Channels of a mono camera.** Combine Channels records, for an RGB combination in which one
source alone makes a channel, that source's FILTER as FILTER_R, FILTER_G or FILTER_B
(`channel_filter_keywords`, `starbench/channels.h`); a colour image made from channels drops
those of its sources (`result_metadata`), since the producer writes them anew. Three narrowband
filters (recognise_channel_filter: H-alpha, O III, S II) suggest narrowband lines at 656.28,
500.68 and 672.4 nm (the widths are not recorded, so they stay); two channels of one line are
unusable, since the calibration cannot tell them apart. Otherwise each name is matched against the
collections' filters for that colour; one FILTER on a mono camera's colour image says nothing
of its channels and is shown as such.

**What is left out.** The keywords of an earlier calibration (CALSENS, CALRED, ...) are what
Dual-Band Separation's "Use Curves of Its Calibration" takes; they are not suggestions. The pixel
size (XPIXSZ) could tell apart cameras of one name with different sensors; no table entry needs
it.

**In the program.** `app/src/camera_suggestion_box.h` shows, above the calibration's Import Curve
and at the top of Dual-Band Separation's panel, one line per finding ("From the header: sensor
Sony IMX571 (camera ZWO ASI2600MC Pro).", "The header names the camera X, which the camera table
and the collections do not know."), the suggested sensor first, in a place of one line, so that
the window still fits a small screen (the other lines follow an ellipsis and stand in the
tooltip), and a button, Take Suggestions, which sets the suggested settings and is off while the
form has them; its tooltip names them. The lines follow the target
and its history. When the window gets a target, a certain suggestion (the colour camera of a
mosaic pattern) is taken by itself, and only into a form nobody has set: any change by the user,
Reset, and settings loaded from a process icon or a step of the history
(`ParameterForm::parameters_set`) end that for the window. The reason: the kind follows from the
data alone and
changes no result by itself (a colour camera with the sensor "Not known: ideal bands" and clear
glass has the curves of "Not known"), while it shows the row of the sensor to choose; a form taken
over that way goes back to its settings when the next target suggests nothing certain, so that
neither a reset nor a change of target brings a surprise. A sensor or a filter is never taken
without the button, since a wrong one changes the factors. Broadband Star Colour has no box.
`starbench-cli curves --suggest <image>` prints the findings with the options of `apply` that take
them, Python's `starbench.camera_suggestions(image or path, folder=None)` returns them as dicts,
and the MCP tool `image_header` adds them as `camera_suggestions`.

## Tests

<!-- MOVED FROM docs/architecture.md 6353-6359; 6360-6366 segment 1 -->

**Tests.** `tests/camera_suggestions_test.cpp` checks the normalisation, the spellings of capture
programs and drivers against a table of its own, names that fit cameras with different sensors
and names nobody knows, the colour sensors of the collections without the table, the certain
colour camera of BAYERPAT, COLORTYP, the XISF element and the debayer's record, a pattern on a
mono camera's header, the filters in front, the channels' filters (narrowband, curves, a bare
letter, a mix, some only, one FILTER), the keywords Combine Channels writes, the settings taken
into both processes, the reader of the table and the user's own table, and that every camera of
the shipped table finds itself with a sensor the collections hold.

## Mathematics

## Edge cases, NaN and colour

## From the command line and Python

## Sources

<!-- MOVED AND REWORDED FROM docs/architecture.md 6338-6351 segments 1, 2 reworded, 3, 4 reworded, 5, 6 reworded, 7 -->

**Sources.** The capture programs' keywords: the FITS Standard 4.0 (IAU FITS Working Group,
2016); N.I.N.A. by Stefan Berg and contributors (MPL-2.0, https://github.com/isbeorn/nina, and
https://nighttime-imaging.eu/docs/master/site/advanced/file_formats/fits/); the INDI library by
Jasem Mutlaq and contributors (LGPL-2.1-or-later, https://github.com/indilib/indi,
`libs/indibase/indiccd.cpp`); the keywords of other programs as headers show them. Read for this design: Siril's photometric colour calibration
(`src/gui/photometric_cc.c`, GPL-3.0-or-later, https://gitlab.com/free-astro/siril, and
https://siril.readthedocs.io, page "Spectrophotometric Color Calibration"); Seti Astro Suite Pro (Franklin
Marek, GPL-3.0, https://github.com/setiastro, `sfcc.py`). Also read: V. Peris and J. Conejero, "Spectrophotometry-based
Color Calibration in PixInsight", Pleiades Astrophoto, 2022,
https://pixinsight.com/doc/docs/SPCC/SPCC.html. [Siril's SPCC guide][siril-spcc-guide] explains
the roles of the sensor response and the filter curves.

<!-- LINK DEFINITIONS FROM docs/architecture.md 15169 -->

[siril-spcc-guide]: https://siril.readthedocs.io/en/stable/processing/color-calibration/spcc.html

## See also
