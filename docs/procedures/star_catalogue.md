<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star catalogue

Some processes compare your image with a catalogue: a list of stars with their positions,
brightnesses, colours and spectra. This page says how Starbench finds the catalogue stars of an image,
which of its stores it asks first, and how it plans what is missing there.

## When to use it

You do not open the catalogue yourself. These ask it for the stars of your image:

- [Plate Solve](plate_solve.md), for positions
- [Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md),
  [Flux Calibration](../processes/flux_calibration.md) and [Broadband Star
  Colour](../processes/broadband_star_colour.md), for brightnesses, colours and spectra

You deal with it directly in three cases:

- You want to work without a network: see [Star catalogue](../user/star-catalogue.md) in the user guide.
- You want to change its settings: see [In the program](#in-the-program).
- You want a list of the stars around a position: ask on the [command line or in
  Python](#from-the-command-line-and-python).

What a service receives, and the terms of the data, are on
[Privacy](../privacy.md#built-in-online-services) and
[Licensing](../licensing.md#star-catalogue-data).

## In the program

Edit › Settings › Star Catalogue has, among others, the settings:

- **Online Services**: the fields Online queries (Ask the first time, Allowed, Never) and Ask before
  downloading more than; [Star catalogue](../user/star-catalogue.md) in the user guide explains them.
- **Local Catalogue**: the folder of the downloaded catalogue. Choose... names another one, Download...
  opens the download window.
- **Cache**: the largest size of the cache. Clear Cache empties it.

The download window takes the whole sky or a region (a centre and a radius, From Image for the active
image), the magnitude down to which stars are wanted, and With spectra for a region. It shows the plan
before you press Start. Remove... deletes what was downloaded.

While a process asks the catalogue, its messages say where the stars come from. If stars are missing,
the message names the part of the sky and the magnitude that are lacking.

## Method

`starbench/star_catalogue.h` (`engine/src/catalogue/`) gives the stars of Gaia DR3 (Gaia
Collaboration, Vallenari et al., A&A 674, A1, 2023; the mission: Gaia Collaboration, Prusti et
al., A&A 595, A1, 2016) in a cone: "the sources within r of a centre, with G up to a limit, at
most N, brightest first". Each source has its source_id, position (ICRS, epoch 2016.0), parallax,
proper motions, G, BP and RP and whether Gaia has its sampled mean BP/RP spectrum; on request the
spectrum itself, 343 values from 336 to 1020 nm in steps of 2 nm, flux and error in
W m⁻² nm⁻¹ (De Angeli et al., A&A 674, A2, 2023; Montegriffo et al., A&A 674, A3, 2023). With an
epoch, positions are brought there along the proper motions (on the sphere, so also across RA 0
and over a pole); a source without proper motion stays where it is.

**Layers.** `open_star_catalogue` combines a local catalogue (by default the downloaded catalogue,
see below; or a folder the user filled with `starbench-cli catalogue build`), the cache and the
online services. For every sky tile the cone touches, the first of these that holds the tile down to
the magnitude limit gives it: local, cache, online. Only tiles nobody has are asked for. When a tile
cannot be had (online queries off, no transport, the user said no), the error names the cone and the
limit, says which source lacks it (and down to which G the local catalogue has it) and what to do:
download that part of the sky where there is a network, with the region and limit to give the
download window (Edit › Settings › Star Catalogue › Download), `starbench-cli catalogue download` or
`starbench.download_catalogue`, or allow online queries. A query of the stored tiles alone
(`ConeQuery::stored_only`, which the plate solver's last fit uses) never goes online and never fails
for a missing depth: it answers as deep as the local catalogue and the cache hold every tile of the
cone, and its `complete_through` says how deep that is (minus infinity, without stars, where a tile
is not stored at all). `query_as_deep_as_stored` asks it after a query fails for the limits the
processes choose themselves (the automatic limits of Spectrophotometric Colour Calibration, whose
fit Match Fields uses too, of Flux Calibration and of Broadband Star Colour, and the plate solver's
search without a magnitude limit given), and passes the failure's message on with the stored answer;
where no star of the cone is stored, the first failure stands. A limit the user gives fails as
before.

**Sky tiles.** The tiles are the pixels of HEALPix (Górski et al., ApJ 622, 759, 2005), nested
scheme, order 6: 49152 tiles of about 0.84 square degrees each, equal in area, without trouble at
the poles or at RA 0. Gaia's source_id carries the nested HEALPix index of order 12 in its bits
from 35 up, so the sources of a tile of order 6 are one range of source_id, from
`pixel << 47` to `((pixel + 1) << 47) - 1`; a request needs no geometry on the archive's side,
which makes it cheap. The tiles of a cone are found from the 12 base pixels down, keeping a pixel
whose bounding circle meets the cone widened by a margin: 2 arcminutes plus 11 arcseconds per year
between the epoch and 2016 (the fastest stars of interest), so that a star that moves into the
cone by the epoch is not missed. Each stored tile knows down to which G it is complete.

Code: `engine/src/catalogue/star_catalogue.cpp`, functions `assemble`, `completeness` and
`query_as_deep_as_stored`. The mathematics of the tiles is on
[Catalogue geometry](../methods/catalogue-geometry.md#tiles-of-equal-area).

Requests are sequential: one at a time in the whole process (a lock), each for a group of tiles
that is expected to bring at most four fifths of the row limit, 40000 rows. The tiles are taken
in their nested order and added to a group while the sum of their expected stars stays within
that; a tile expected to hold more is a request of its own. The expected stars of a tile are the
mean of the whole sky by magnitude (`sky_density.h`, the count of the release's magnitude
distribution) times a rough model of the density relative to that mean
(`relative_sky_density`): a broad part that falls off as exp(-|sin b| / s) with galactic latitude
b and a thin part in the Milky Way's plane, exp(-|sin b| / 0.12), denser towards the galactic
centre by 1 + 0.6 cos l; the thin part's share and s depend on the limit (from none and 1 at
G = 8 to 0.43 and 0.58 from G = 16 on), and each part has a mean of 1 over the sphere. The model
agrees with counts of Gaia DR3 in sky tiles at galactic latitudes of 20° to 65° to about a tenth;
in the plane (up to about seven times the mean at G = 16 towards the centre) it is an estimate,
and the Magellanic Clouds and star clusters are not in it, which the margin of a fifth and the
splitting below absorb. The whole sky goes into 9 requests at G = 10, 63 at G = 12, 356 at
G = 14 and 1635 at G = 16; a cone of 3° at G = 15 is one request far from the plane and a
handful near the galactic centre.

A request that reaches the row limit makes its tiles complete only to just below the faintest G
it returned. Its tiles are grouped anew from what the answer held: each tile's stars down to that
G, scaled to the limit by the count by magnitude (or the model's estimate where that is more),
which gives at least two requests, each for fewer tiles; they are sent in the next round, and so
on until no request of several tiles reaches the limit. A single tile that still reaches it
(dense fields at faint limits) stays complete to that G, which the result reports
(`ConeResult::complete_through`), so that a caller sees how far the list is complete. Answers
are checked (columns, number of values, numbers, positions on the sphere); a malformed answer is
an error and stores nothing. Every tile is stored as soon as its answer is
in, and the spectra of every request for them likewise, so a later failure or a cancellation
loses nothing fetched. A request that gets no answer within its time limits
(`CatalogueTimeout`), or an answer that was cut off, goes to the next service of the chain; when
no service answers, the error names the request and every service with its reason ("The request
3 of 9, for the stars of 1 sky tile down to G = 15, failed: no online service could answer: ...")
and says what the requests before it fetched and that it is kept in the cache, so that the next
query asks only for the rest. `ConeQuery::accept` leaves out sources before
`max_sources` counts and before spectra are asked for, so that a caller that wants the stars of
an image (rather than of the cone around it) gets spectra only for those.

**The downloaded catalogue.** The user can fetch the stars beforehand, for use without a network:
the whole sky down to a magnitude, or a region (a centre and a radius) with or without spectra.
They go into the local catalogue, which the budget of the cache never trims, rather than into the
cache with a mark of their own: two folders with one rule each (the cache is trimmed, the local
catalogue never) need no flag in the format and no exception in the trimming, and a download
cannot be lost to a busy night of queries. Where a cache is set to the same folder as the local
catalogue, nothing is trimmed. The local catalogue is by default `catalogue` in the program's
local data location (Linux `$XDG_DATA_HOME/Starbench/Starbench/catalogue`, macOS
`~/Library/Application Support/Starbench/Starbench/catalogue`, Windows
`%LOCALAPPDATA%\Starbench\Starbench\catalogue`), which the command line and Python compute alike
(`standard_local_catalogue_folder`); the settings can name another folder.

- **Plan.** `plan_catalogue_download` runs before anything is sent and sends nothing. It lists
  the tiles of the request (all 49152, or those of the cone widened by two arcminutes), reads the
  summaries of the tiles that exist in the folder and in the cache, and says how many are stored
  down to the limit or fainter, how many the cache can give (they are copied) and how many are
  missing; the requests are the groups that a query would send first for the missing tiles,
  the least number of requests (more where an answer reaches the row limit and its tiles are
  asked for again; the window and the command line say "at least"). Stars are estimated per tile
  as the grouping estimates them (the count by magnitude times the model of the density) and
  bytes as a `.stars` file takes them, 64 bytes per tile and 52 per star; the file system adds
  its own rounding (about 200 MB for the 49152 files of the whole sky at 4 KiB per block).
  Spectra are counted exactly from the stored tiles where all of them are stored, otherwise
  estimated from the model down to the spectra's limit, 2752 bytes each, in requests of 50.
  Whole sky: G = 10 is 9 requests, about 355000 stars and 22 MB; G = 12 is 63 requests, about
  2.5 million stars and 134 MB; G = 14 is 356 requests, about 14 million stars and 738 MB;
  G = 16 is 1635 requests, about 63 million stars and 3.3 GB (2 requests at G = 8, 1 at G = 6).
  A cone of 3° around Orion's belt at G = 15 is one request for about 27000 stars, and the
  spectra of its 20000 brightest, down to about G = 14.6, 400 requests. The whole sky goes down
  to G = 16 at most: further down the size grows about fourfold every two magnitudes, and a tile
  in the densest parts of the Milky Way soon holds more than one request returns.
- **Run.** `download_catalogue` copies the tiles the cache has, then sends the grouped requests
  of a query for the rest and stores every tile as its answer arrives, so that a cancellation or a
  failure keeps what came; started again, the same download asks only for what is missing. Tiles
  stored down to the limit or fainter are left alone; one stored less far is fetched again. A
  request without an answer in time goes to the next service, as for a query. The figures are
  those of a query (`CatalogueProgress`: tiles k of n, request k of n, stars, bytes) plus the
  seconds since
  the start and, once ten requests of the step under way have been answered, the seconds the rest
  of the step takes at the pace so far; before that there is no estimate, since a slow first
  answer or a quick empty one would make it wild. Cancel is honoured between requests, during the
  pause and while an answer arrives. With spectra, the stars with one in the region's tiles down to
  the spectra's limit (15, or the limit if brighter) are taken brightest first, at most 20000 of
  them; spectra the folder or the cache has are not asked for again. They come first from the
  files of Gaia DR3 for bulk download that hold them, which bring every spectrum of their regions
  (all are stored), and the rest from the chain in the usual batches of 50; the plan estimates
  the files and their bytes (`CatalogueDownloadPlan::spectrum_files`, `spectrum_file_bytes`).
  Spectra of the whole sky are refused before anything is sent, with the reason and the
  size (down to G = 12 alone about 2.5 million stars, 50000 requests and 7 GB).
- **Politeness.** One request at a time in the whole process (the lock of queries), so that a
  download never has more than one query running at the archive, and a pause of a second after every
  answer but the last, which leaves the archive a gap after each answer however quick and keeps the
  small requests for spectra to at most one a second. Each request for stars asks for up to 50000
  rows and takes the archive seconds to answer; a longer pause would not lighten its load, which one
  request at a time bounds already, and would slow the hundreds of requests for the spectra of a
  region, so the pause stays at a second (`catalogue_download_pause`), which for the 1635 requests
  of the whole sky at G = 16 comes to 27 minutes. When no service of the chain could answer a
  request and one of them failed for a fault of its own (HTTP 500 or more, such as the archive's
  page "Unable to create connection to database", from VizieR and the files for bulk download also
  408 and 429, from VizieR also 404) or for no answer in time, the download waits a minute and sends
  the same request again, to every service once more; after three such failures in a row it stops,
  with the services' own words and "try again later", keeping what arrived. VizieR is asked for one
  tile and one spectrum per request: the requests of a group of tiles or a batch of 50 spectra
  follow each other, one at a time, and the pause comes after the group. Refusals of every service
  and a network that cannot be reached stop it at once. The pause and the clock are injectable
  (`CatalogueDownloadControl::wait` and `clock`), so the tests do not wait. The download uses the
  synchronous TAP interface, as queries do: every request is a set of source_id ranges planned to
  stay within the 50000 rows that the interface returns to an anonymous user, answered in seconds.
  The asynchronous job interface gives an anonymous user no more rows and less time (a minute per
  job); with an account of the archive's, jobs may return unlimited rows, which would allow a whole
  sky in a few jobs, but that needs the user's credentials, which Starbench does not handle.
- **Program.** `app/src/catalogue_download.cpp`: a downloader that the main window owns runs
  one download on a thread of its own, so it goes on while the user works and while the window is
  closed; closing the program while it runs asks once ("Stop and Quit" or "Keep Running") and
  then stops it and waits for it. The window (Download... in Edit › Settings › Star Catalogue)
  shows the plan of what it is set to, computed on a thread of the pool, and under "Ask the first
  time" takes Start as the user's permission for that download without changing the setting;
  under "Never" it sends nothing and says so. The last download asked for is kept in the
  settings, so after a restart the window shows it again with Resume.

## Mathematics

The position of a star at the date of an image, the tiles that a circle touches and the number of
stars to expect are on [Catalogue geometry](../methods/catalogue-geometry.md). This page has the
formulas of the planning.

| Symbol | Meaning |
|---|---|
| $G$ | The magnitude down to which stars are wanted |
| $t$ | A sky tile; there are 49152 |
| $n(G)$ | The number of stars on the whole sky down to $G$, by the table under [The whole sky](../methods/catalogue-geometry.md#the-whole-sky) |
| $D_t(G)$ | The density at the centre of the tile relative to the mean, see [In one direction](../methods/catalogue-geometry.md#in-one-direction) |
| $e_t$ | The number of stars expected in the tile |
| $c_t$ | The number of stars that an answer had for the tile |
| $G_t$ | The magnitude down to which a stored tile is complete |
| $G'$ | The magnitude down to which an answer that reached the limit of rows is complete |
| $M$, $S$ | The number of missing tiles, and the number of stars expected in them |
| $q$ | The number of requests of a plan, those for spectra included |
| $B$ | The size of the stars in bytes, without their spectra |
| $T$ | The least time of the pauses between the requests, in seconds |

### Which stars an answer holds

An answer is complete down to the least deep of its tiles, but never deeper than what was asked for:

$$
G_{\text{complete}} = \min \left( G, \min_t G_t \right)
$$

Code: `engine/src/catalogue/star_catalogue.cpp`, functions `completeness` and `assemble`.
Starbench's derivation: beyond the least deep tile, a part of the circle would lack stars that the
rest has.

It holds the stars down to that magnitude whose distance from the centre, at the date asked for, is at
most the radius. The brightest come first; stars of the same $G$ follow in the order of their number
in the catalogue. If a largest number of stars is given, the list is cut there. If the stored tiles
hold that number already, no further stars are asked for, since fainter stars would not enter the list.

### Which tiles share a request

The expected stars of a tile follow from the mean of the whole sky and the density in its direction:

$$
e_t = \frac{n(G)}{49152} \cdot D_t(G)
$$

Code: `engine/src/catalogue/star_catalogue.cpp`, function `estimated_tile_sources`.
Starbench's derivation: all tiles have the same area, so each holds the same share of a sky of even
density.

The tiles are taken in their order and share a request as long as

$$
\sum_t e_t \le 0.8 \cdot 50000
$$

Code: `engine/src/catalogue/star_catalogue.cpp`, functions `plan_requests` and `group_requests`.
Starbench's choice: the estimate may then be short by a quarter before an answer reaches the limit of
its rows. The model agrees with real counts to about a tenth where it was compared; the rest of the
margin is for the plane of the Milky Way, where it is coarser.

A request also has at most 32 runs of tiles that follow each other.

If an answer reaches the limit of rows, it is complete only down to $G'$. Its tiles are
grouped again by the same rule, now with

$$
e_t = \max \left( c_t \cdot \max \left( 1, \frac{n(G)}{n(G')} \right),
\frac{n(G)}{49152} \cdot D_t(G) \right)
$$

Code: `engine/src/catalogue/star_catalogue.cpp`, function `split_request`.
Starbench's choice: the code gives no reason for taking the larger of the two numbers.

### What a plan estimates

The plan of a download adds up the stars expected in the missing tiles, $S = \sum_t e_t$, and shows

$$
B = 64 M + 52 S, \qquad T = q - 1
$$

Code: `engine/src/catalogue/star_catalogue.cpp`, function `plan_catalogue_download`.
Starbench's derivation: from the lengths of the header and of a star in a [file of the
catalogue](../formats/star-catalogue.md), and a pause of one second between two requests.

`tests/catalogue_download_test.cpp` checks the numbers of requests and stars that the text above gives
for the whole sky down to $G$ = 10, 12, 14 and 16.

## Edge cases, NaN and colour

- **Limits.** The radius of a query is above 0 and at most 90 degrees, the magnitude limit from −2 to
  22. A download of the whole sky goes down to $G = 16$ at most, spectra to $G = 15$.
- **Poles and right ascension 0** need no care. The distances are taken on the sphere, and
  `tests/star_catalogue_test.cpp` checks the tiles of circles there.
- **A tile that is stored, but not deep enough**, counts as missing; see [Method](#method).
- **A star without a proper motion** stays at its position of 2016.0.
- **A star without a spectrum** is still in the list, without one.
- **Colour.** The channels of the image play no part.

## From the command line and Python

- `starbench-cli catalogue query --centre 83.82,-5.39 --radius 1 --limit 12` lists the stars of a
  circle. The other commands are `download`, `build`, `coverage` and `clear-cache`; see [Command
  line](../cli.md#star-catalogue).
- `starbench.query_catalogue((83.82, -5.39), 1.0, limit=12)` returns them. `plan_catalogue_download`,
  `download_catalogue`, `build_local_catalogue`, `catalogue_coverage` and `clear_catalogue` match the
  other commands; see [Python](../python.md#astrometry-and-the-catalogue).

## Sources

The papers on the catalogue, its spectra and the tiles stand in the text under [Method](#method).
Those of the geometry and of the star counts are on [Catalogue
geometry](../methods/catalogue-geometry.md#sources).

## See also

- [Star catalogue](../user/star-catalogue.md) in the user guide
- [Star catalogue files](../formats/star-catalogue.md), the format of the stored tiles
- [Star catalogue services](../developer/star-catalogue-services.md), for developers
- [Privacy](../privacy.md), [Licensing](../licensing.md) and [Distribution review of bundled data](../data-licences.md)
