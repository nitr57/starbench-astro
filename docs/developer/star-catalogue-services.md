<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star catalogue services

This page describes the code that asks the online services for the stars of Gaia DR3 and for cutouts
of sky surveys, how a download runs, and how the colour calibration asks the catalogue. Other pages
hold the rest:

- [Star catalogue](../procedures/star_catalogue.md): how a query works, what a download plans and
  stores, and how tiles share a request.
- [Star catalogue files](../formats/star-catalogue.md): the files on disk.
- [Catalogue geometry](../methods/catalogue-geometry.md): tiles, moving stars, the density of the sky.
- [Privacy and support](../privacy.md) and [Distribution review of bundled data](../data-licences.md).

## Files

The public interface is `engine/include/starbench/star_catalogue.h`. The code is in
`engine/src/catalogue/`:

| File | What it holds |
|---|---|
| `star_catalogue.cpp` | queries, downloads and their plan; the walk along the services; `LayeredCatalogue`, which combines the local catalogue, the cache and the services |
| `service_chain.cpp` | the list of services, the limits of a request, the memory of failures |
| `gaia_archive.cpp` | requests to the Gaia archive and its answers |
| `gaia_bulk.cpp` | the files for bulk download: their list, reading in parts, MD5, gzip, ECSV |
| `vizier.cpp` | requests to VizieR and its answers |
| `fits_table.cpp`, `csv.cpp` | readers of a FITS binary table and of CSV |
| `tile_store.cpp` | `TileStore`: a folder of tiles, for the local catalogue and the cache |
| `healpix.cpp` | the numbers and geometry of the tiles |
| `sky_density.h` | the estimate of the number of stars |
| `curl_transport.cpp` | the transport of the command line |
| `sky_survey.cpp` | cutouts of all-sky surveys |

The program adds `app/src/catalogue_transport.cpp` (its transport), `app/src/catalogue_settings.cpp`
(settings, `CatalogueAccess` and the questions to the user) and `app/src/catalogue_download.cpp`
(`CatalogueDownloader` and its window). The Python transport is `PythonTransport` in
`python/src/catalogue.cpp`, with `urllib_transport` in `python/starbench/_catalogue.py`.

## The way of a request

1. `LayeredCatalogue::query` takes the tiles it needs from the local catalogue and the cache.
2. For missing tiles it calls `online`, which throws if there is no transport and otherwise asks
   `permit_online`, once per query.
3. `fetch_tiles` sends the groups of tiles one after the other, `fetch_spectra` the stars without a
   spectrum in batches of 50.
4. Each request goes through `ask_chain`. It tries the services in order until one gives a good answer. A
   service that failed in this query is left out. One that failed lately in the running program comes
   last.
5. What an answer brought is stored before the next request goes out: from VizieR each tile, from the
   files each tile once the file that completes it is checked. The spectra of VizieR are stored a batch at
   a time, and after a failure or a cancel those that came before it. If the service fails, the next one is
   asked only for the rest. A tile that is asked for in parts, since one answer cannot hold it, is stored when
   all its parts are there; until then the brighter tile of the first answer stays.

A download uses the same functions with a `Pacer`, which adds the pauses and repeats a request that no
service could answer.

These rules hold throughout:

- Requests for stars, spectra and parts of files go one at a time in the whole process
  (`network_mutex`). A query that is cancelled while it waits for its turn ends at once
  (`wait_for_turn`).
- A reader accepts an answer only in the form it knows. It checks columns, units, numbers and positions,
  and throws otherwise. Nothing of a bad answer is stored.
- Nothing of a file for bulk download counts before its end and its checksum are checked.
- Tiles and spectra are stored with the service they came from (`DataOrigin`).

### Errors

| Class | Meaning | What follows |
|---|---|---|
| `CatalogueTimeout` | no complete answer within the limits | next service; a part of a file is asked for up to three times first |
| `IncompleteAnswer` | a table that ends too early; a kind of `CatalogueTimeout` | next service |
| `CatalogueServiceError` | a fault of the service | next service |
| `CatalogueError` | any other failure, such as a refusal or an answer in another form | next service |
| `BulkLeftOut` | the user or the limit did not allow the files | next service, for the rest of the query or download; not remembered as a failure after it |
| `CatalogueCancelled` | the user cancelled | the query ends |
| `NotStored` | an answer could not be written to disk | the query ends with the cause; no service is left out |

When every service failed, `ask_chain` throws a `CatalogueServiceError` if one of the failures was a
timeout or a fault of the service, otherwise a `CatalogueError`. A download repeats its request only after
the first kind. A query passes both on as a `CatalogueError` and says what it has kept.

Which HTTP status counts as a fault of the service depends on the reader:

| Service | Function | Status |
|---|---|---|
| Gaia archive | `refuse` in `gaia_archive.cpp` | 500 and above |
| Files for bulk download | `get_checked_part` | 408, 429, 500 and above |
| VizieR | `parse_asu_tsv` | 404, 408, 429, 500 and above; also some errors reported inside an answer |

## The services

**The archive.** The Gaia archive of ESA at `gea.esac.esa.int`, its public interfaces as
documented by ESA and the IVOA:
- Sources: TAP, synchronous, `POST https://gea.esac.esa.int/tap-server/tap/sync` with the form
  `REQUEST=doQuery&LANG=ADQL&FORMAT=fits&QUERY=...`, the query
  `SELECT TOP 50000 source_id, ra, dec, parallax, pmra, pmdec, phot_g_mean_mag,
  phot_bp_mean_mag, phot_rp_mean_mag, has_xp_sampled FROM gaiadr3.gaia_source WHERE source_id
  BETWEEN a AND b AND phot_g_mean_mag <= L ORDER BY phot_g_mean_mag ASC, source_id ASC`, or
  with `(source_id BETWEEN a AND b OR source_id BETWEEN c AND d ...)` for tiles that do not
  follow each other (at most 32 ranges). The answer is a FITS file (`application/fits`): a
  primary header without data, then a binary table with one row of 61 bytes per source, the
  columns named as in the query (source_id `K`, the positions, parallax and proper motions `D`,
  the magnitudes `E`, has_xp_sampled `L`), nulls as NaN, without `TNULLn`, `TSCALn` or `TZEROn`;
  an empty answer has `NAXIS2 = 0` and no data blocks. The engine reads it with a reader of its
  own (`catalogue/fits_table.h`, from the FITS Standard 4.0, section 7.3), which finds the columns
  by name, passes over others, reads big-endian `L`, `B`, `I`, `J`, `K`, `E` and `D` and refuses
  other types of the columns it needs. A table whose bytes end before its rows do was cut off on
  the way: it counts as an answer that did not arrive in time (the next service is asked, see
  below), never as a shorter table. With `FORMAT=csv` the answer is CSV with a header line, empty
  values for
  null, `true`/`false`, about 149 bytes a source, so FITS brings the same stars in about 2.4
  times fewer bytes. The two carry the same values: the CSV prints the shortest decimal that
  reads back as the table's double (positions, parallax, proper motions) or float (magnitudes),
  and the engine takes both through a double to the stored precision, so the stored tiles are
  the same to the bit from either. An error is HTTP 400 (or 500) with a VOTable whose
  `INFO name="QUERY_STATUS" value="ERROR"` holds the message, whichever format was asked for,
  and the error passes the message on. A format the service does not write gets HTTP 200 and the
  result as a VOTable with `QUERY_STATUS` `OK`: when an answer to a FITS request is neither a
  FITS file nor an error, the request is sent again with `FORMAT=csv`, and so are the rest of the
  query or download, which a progress message says once. The archive returns at most 50000 rows
  to one synchronous query of an anonymous user (`gaia_archive_row_limit`): its description of
  the limits of anonymous use says so, and its answers stop there. Neither a FITS nor a CSV
  answer says that it was cut (a VOTable answer would, with `QUERY_STATUS` `OVERFLOW`), so the
  query asks for at most that many rows and an answer of that many counts as cut. The service
  sends its answers uncompressed, also when the request accepts gzip.
- Spectra: DataLink, `POST https://gea.esac.esa.int/data-server/data` with
  `RETRIEVAL_TYPE=XP_SAMPLED&ID=<ids>&RELEASE=Gaia DR3&FORMAT=CSV&DATA_STRUCTURE=DATAMODEL_GAIA`,
  at most 50 source_ids per request (the limit the archive documents for anonymous use). The answer
  is CSV `source_id,solution_id,ra,dec,flux,flux_error` with the lists in parentheses; sources
  without a spectrum are left out, and an empty body means none of them has one.

**The chain of services.** The archive's two services fail independently, and its DataLink service
at times accepts a connection and then sends nothing. Every request therefore goes along a chain
(`catalogue/service_chain.h`), for sources and spectra separately: the Gaia archive of ESA
(`gea.esac.esa.int`), then the files of Gaia DR3 for bulk download (`cdn.gea.esac.esa.int`, below;
only through a transport that can fetch parts of files), then VizieR at the CDS in Strasbourg
(`vizier.cds.unistra.fr`), then the mirrors of VizieR that the CDS lists with HTTPS, at CfA
(`vizier.cfa.harvard.edu`), IDIA (`vizier.idia.ac.za`) and IUCAA (`vizier.iucaa.in`); so some of
these servers stand outside the European Union. The first service whose answer is good gives the
data. A download of spectra asks the files first (below). The order follows from the sizes: for the
stars of a typical field (1° at G = 15, far from the Milky Way) the archive sends a few hundred kB
in seconds, the files 230 to 460 MB (one or two files of about 220 MB, 10 to 20 seconds at 30 MB/s,
a minute or more on a home line), VizieR a request per sky tile that takes it a minute or more each
when it answers at all. For spectra the archive's DataLink sends about 9 kB a spectrum, 50 a
request; the files 13 to 77 MB for every spectrum of their region, which pays where many spectra are
wanted (a download) and is the fall-back of a query; VizieR one request a spectrum. So the archive
stays first for queries, the files come before VizieR, and a download of spectra starts with the
files. A service that cannot be reached, refuses, answers with a fault of its own (HTTP 500 or more,
from VizieR and the files for bulk download also 408 and 429, from VizieR also 404 and an error line
that says something cannot be reached) or with something that is no good table, or is silent too
long, is left out for the rest of the query or download, and the running program remembers it for
ten minutes (`catalogue_service_rest`): within that time a new query asks it last, so that a hanging
service costs its silence once and not with every image; an answer of it clears the memory. When
every service failed and one of them for a reason that may pass (no answer in time, a fault of the
service), the error is a `CatalogueServiceError`, which a download waits for and sends again
(below); otherwise a `CatalogueError`, which stops it. The progress messages say which service
answered, which were left out and why ("The stars come from VizieR at the CDS in Strasbourg
(vizier.cds.unistra.fr); the Gaia archive of ESA (gea.esac.esa.int) could not answer (no answer from
gea.esac.esa.int in time ...)"). When no service answers, the error names each with its reason: "no
online service could answer: the Gaia archive of ESA (gea.esac.esa.int): ...; VizieR at the CDS ...:
...".

Each request carries time limits (`HttpRequest`), which the transports of the program and the
command line apply one by one; a Python callable gets the longer of those for the connection and for
silence as its one `timeout`. The connection may take 10 seconds. The archive's answer may keep
silent (until its first byte, and between bytes) for 20 seconds plus a second per 100 kB expected,
at most 90, and the whole request may take a minute plus a second per 20 kB expected, at most 5
minutes. VizieR works through a whole cone before its first row and its mirrors can be slow, so its
answers may keep silent for 90 seconds plus a second per 100 kB, at most 3 minutes, and take 3
minutes plus a second per 5 kB, at most 10. The size is expected from the rows asked for (about 0.15
kB a source, 20 kB a spectrum in VizieR's text).

**VizieR.** Its ASU interface, as VizieR's public documentation describes it (`catalogue/
vizier.h`): `POST https://<host>/viz-bin/asu-tsv` with ASU arguments, the catalogue I/355 (the
Gaia DR3 release of the CDS, a copy of the archive's tables):
- Sources: one request per sky tile, `-source=I/355/gaiadr3`, the columns Source, RA_ICRS,
  DE_ICRS, Plx, pmRA, pmDE, Gmag, BPmag, RPmag and XPsamp, a cone that holds the tile (`-c`,
  `-c.rd`: its centre and bounding radius plus two arcminutes), `Source=a..b` for its range of
  source_id, `Gmag=<=L`, `-sort=Gmag` and `-out.max` at the row limit. A constraint on Source
  applies only within a cone: the table answers a range or list without one with an error.
- Spectra: one request per source, `-source=I/355/xpsample`, `Source=<id>` and the columns
  Source, lambda, Flux and e_Flux: 343 rows, one per wavelength. VizieR goes through every row of
  a cone before it answers, and the table of spectra has 343 rows for each of 220 million
  sources, so a list of sources in a cone as wide as a tile takes far longer than a request by
  equality per source, which it answers at once.
- The answer is tab-separated text: comment lines starting with `#`, then for a table with rows
  the column names, units, a line of dashes and one line per row, padded with spaces, an empty
  value for a null. An error is a line `#INFO<tab>Error=...` with HTTP 200 (also when a mirror's
  database cannot be reached, which counts as a fault of the service). VizieR ignores a column
  or constraint it does not know and says nothing when `-out.max` cuts the rows, so the reader
  checks the columns and their units, the order by G, the tile and limit of every row, and treats
  an answer of `-out.max` rows as cut, as for the archive. Gzip is accepted where the transport
  can decode it.

**The files of Gaia DR3 for bulk download.** ESA publishes the tables of Gaia DR3 as static
files on a content delivery network, `https://cdn.gea.esac.esa.int/Gaia/gdr3/`
(`catalogue/gaia_bulk.h`): `gaia_source/GaiaSource_<first>-<last>.csv.gz` and
`Spectroscopy/xp_sampled_mean_spectrum/XpSampledMeanSpectrum_<first>-<last>.csv.gz`. The
documentation of the release describes the tables but not the files, so their layout is taken from
the files themselves:
- Each table is cut into 3386 files by ranges of the nested HEALPix index at order 8 (source_id /
  2^43): `<first>` and `<last>` are the first and last pixel, the ranges follow each other from 0
  to 786431, and both tables have the same ranges. A file holds about 534000 sources of every
  magnitude, so its region is wide far from the Milky Way (up to 4087 pixels, about 210 square
  degrees) and small in its plane (9 pixels); the median is 55 pixels. A sky tile of the
  catalogue (order 6) is 16 pixels of order 8, and most ranges do not start at a tile's edge, so
  a tile can lie in two files or more. Each folder has `_MD5SUM.txt`, a line
  `<32 hexadecimal digits>  <name>` per file; the folders' own pages are filled by a script, so
  the names come from that list, which the running program reads once.
- A file is gzip of ECSV 1.0 text (astropy's APE 6): header lines starting with `# ` give the
  delimiter `,` and, per column, its name, datatype, unit and, for lists, a subtype
  (`'float32[null]'`); then the column names, then a line per source, sorted by source_id.
  Strings and lists are in double quotes, booleans `"True"` and `"False"`, nulls `null`, reals
  the shortest decimals that read back as the column's float64 or float32 (`7.0E-4`).
  gaia_source has 152 columns, of which the engine reads the ten of its query and ref_epoch
  (2016.0); a file takes about 210 to 235 MB, about 2.9 times that uncompressed. The files of
  xp_sampled_mean_spectrum have source_id, solution_id, ra, dec and flux and flux_error as lists
  of 343 values in `W.m**-2.nm**-1`, about 3.3 kB a spectrum compressed, 13 to 77 MB a file.
- The CDN answers byte ranges. A file is read in parts of 8 MiB (`HttpTransport::get_part`, a GET
  with `Range`), each part passed at once through MD5 (RFC 1321), the gzip decoder (zlib) and the
  reader, which keeps only the sources down to the limit (or the spectra); nothing of the
  compressed file is kept, and the memory stays that of one part and the rows kept. A part that
  gets no answer in time is asked for twice more from the same byte, since the decoder's state is
  still there; a file whose reading stops otherwise (cancelled, the program closed) is read again
  from its start the next time, which costs at most that file. The checksum of the list and the
  gzip CRC of the file are checked before anything of the file counts; a damaged file, a
  missing one (HTTP 404), a header without the columns and units the engine reads, a source
  outside the file's pixels or a server that sends a whole file where a part was asked for
  are failures of this service, and the chain goes on to VizieR.
- What comes of a file is the engine form of the archive's answer to the bit: the reals are the
  shortest decimals of the same doubles and floats, and they go through a double to the stored
  precision as the archive's CSV does. Of the files read for the stars, every sky tile that lies
  wholly in them is stored down to the limit of the query (the cache, or the folder of a
  download, keeps the tiles around the field, unless it holds one deeper already), and of the
  files read for spectra every spectrum. Tiles and spectra record the origin "the files of Gaia
  DR3".
- How much may be read: `BulkFilePolicy` (`CatalogueSettings::bulk_files`,
  `CatalogueDownloadControl::bulk_files`). The lengths of the files are asked for first (a range of
  one byte); a request that would read more than `ask_above` (500 MB by default) calls `ask`, and
  without one, or with the answer no, the files are left out for the rest of that query or download
  and VizieR is asked, which is no failure of the files. The program asks the user with the sizes
  (Edit › Settings › Star Catalogue: "Ask before downloading more than", in MB, 0 for every time);
  the command line takes `--bulk-limit <MB>`; Python reads within the default. 500 MB lets a field
  far from the Milky Way through (one or two files of stars) and asks for a field in its plane,
  which can touch five files and more.
- The progress says the path and its size before the files are read: "Downloading Gaia's stars
  for this region of the sky from cdn.gea.esac.esa.int: 2 files, 460 MB, once; later runs use
  the stored copy (GaiaSource_...)"; the figures give the file under way, the files and their
  bytes (`CatalogueProgress::bulk_file`, `bulk_files`, `bulk_bytes`) and the bytes of the file
  that arrived (`answer`), which the bars of the program and of the calibration follow.
- The whole sky stays with the archive: its stars at G = 16 are 3.3 GB through TAP and about
  750 GB of files. The spectra of the whole sky are, by the program's estimate, about 30 million
  (as many as stars to G = 15), about 99 GB of files, which a download refuses as before.

## Downloads

`download_catalogue` fetches a part of the sky into the local catalogue. What it plans and stores is
on [Star catalogue](../procedures/star_catalogue.md).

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
  the same request again, to every service once more; after three such failures in a row it stops
  and gives the reason of the last one in the services' own words, keeping what arrived. VizieR is
  asked for one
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

## Progress

**Progress.** `QueryControl::progress` receives a sentence per request (as before, for the command
line and Python); `QueryControl::figures` receives a `CatalogueProgress` once the stored tiles are
known (local and cached tiles, tiles to fetch), before and after each request (the step: stars or
spectra; request k of n; tiles and spectra fetched; stars received), while an answer arrives
(`HttpTransport::post_reporting`: bytes received, and the total where the answer announces its
length, which an answer that the archive writes while it sends it does not), and with the answer.
The transport made with Qt Network reports what Qt's download progress gives; the default of
other transports reports the whole answer once it is there.

## HTTPS

**HTTPS.** The engine has no TLS of its own. A transport (`HttpTransport`) sends a request and
returns status, content type and body. The program gives one made with Qt Network
(`app/src/catalogue_transport.cpp`: the system's TLS and certificates, redirections only within the
same host, the request's time limits as timers of the connection, the silence and the whole request,
no cookies). The command line runs the curl program of the system (`curl_transport`, through the
layer that runs external tools: an argument vector, `--disable` so that no configuration file adds
anything, stopped on Ctrl-C; the limits as `--connect-timeout`, `--max-time` and `--speed-limit 1
--speed-time`); curl is part of Windows 10 and later, of macOS and of nearly every Linux system, and
`STARBENCH_CURL` names it otherwise. Parts of files are a GET with a range: Qt Network with `Range`
and `Accept-Encoding: identity`, stopped when more than the part arrives; curl with `--range`,
`--max-filesize` and `--dump-header` for `Content-Range`; in Python a callable that takes
`byte_range`. Python gives a transport written with urllib (which takes `timeout` and `time_limit`
and decodes gzip), or any callable; one that takes both `timeout` and `time_limit`, or `**kwargs`,
gets the limits in seconds, and its `TimeoutError` counts as no answer in time. Every request
carries the user agent `Starbench/<version>` and nothing else about the user or the computer. Cancel
stops a waiting request at once in the transports of the program and the command line, at whichever
service it waits; a query through a Python callable stops when the callable returns or raises.

## The engine form of the answers

The engine form is the same from either service: source_id, the position at epoch 2016.0 in
ICRS, parallax, proper motions (pmra times cos dec), G, BP and RP as floats, nulls as NaN, the
flag of a sampled spectrum, and the 343 fluxes and errors in W m⁻² nm⁻¹ from 336 to 1020 nm.
VizieR writes the archive's values with fixed decimals, so magnitudes read back as the archive's
float or one float step beside it, positions to 5e-12 degrees, parallaxes to 5e-5 mas, proper
motions to 5e-4 mas/yr and fluxes to 8 significant digits. The same made-up stars in the formats
of both services show this offline (`tests/catalogue_services_test.cpp`); the test that asks the
real services compares their answers for a tile and for a spectrum in the same way. Each stored
tile records where its stars came from, and each file of spectra where its spectra came from
(the format below). Data from VizieR carry, beside Gaia's, the acknowledgement the CDS asks for,
which the notices and the About window give.

## The stored files

`TileStore` reads and writes the tiles and spectra of a folder. The local catalogue and the cache use the
same class and the same format, which is described in
[Star catalogue files](../formats/star-catalogue.md#format). A damaged file counts as missing. Only the
cache is trimmed (`TileStore::trim`), and not when it is the folder of the local catalogue.

## Cutouts of sky surveys

`StarCatalogue::survey_cutout` gives a cutout of an all-sky survey for
[Gradient Removal by Reference](../processes/reference_gradient_removal.md), whose page describes the
map and the grid. It uses the transport and `permit_online` of the catalogue, but not the chain:

- `survey_cutout_request` makes the grid from the solution of the image. A side of the cutout has at most
  2048 pixels.
- `fetch_survey_cutout` first looks in the folder `surveys` of the cache, in a file named after the survey
  and a hash of the request.
- It then asks the first host of `survey_cutout_hosts` with a GET (`HttpTransport::get`), and the second
  when the first gives no usable answer or a status of 500 or above. Any other status than 200 ends the
  request. The limits are 10 seconds for the connection, 60 seconds of silence and 120 seconds in all.
- `read_survey_cutout` refuses an answer with another grid than the one asked for.
- The folder `surveys` keeps at most 256 MiB (`survey_cache_budget`). The files used longest ago go first.

**The request.** hips2fits, the CDS's cutout service, cuts a HiPS to any grid. One GET of
`https://alasky.cds.unistra.fr/hips-image-services/hips2fits` with the parameters
`hips=CDS/P/Finkbeiner`, `width`, `height`, `format=fits` and `wcs`, a JSON object holding NAXIS1/2,
CTYPE1/2 (RA---TAN, DEC--TAN), CRVAL1/2, CRPIX1/2 and CD1_1 to CD2_2. The service honours that grid
exactly, rotation and parity included (its answer gives the same grid as PC and CDELT); the shorter
form with ra, dec and fov puts the reference pixel half a pixel off, and the service refuses POST
(HTTP 405). Sent are the field's centre, size and orientation, and the name and version of Starbench
as the user agent; nothing else. The answer is a FITS image of 32-bit floats, its first row at the
grid's y = 0, NaN where the HiPS has no value; an error is a JSON object with a title and a
description (an unknown HiPS gives HTTP 400). The mirror alaskybis.cds.unistra.fr is asked where the
first host fails with HTTP 5xx, no answer or an unreadable file; any other status than 200 stops
with the service's own words. The limits: 10 seconds for the connection, 60 of silence, 120 for the
request; the step's
cancellation stops it. The service states no rate limit and at most 50 million pixels per cutout;
one step asks once.

## The fit of the colour calibration

[Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md) asks
the catalogue for the stars of the image.

In the code, the process is `spectrophotometric_colour_calibration`. It has two forms, chosen by its
parameter `factors`: "fit" asks the star catalogue (`ProcessDeclaration::uses_catalogue`), "given"
applies the factors of its parameters `red_factor`, `green_factor` and `blue_factor` with
`apply_colour_factors` and needs nothing else. `fit_colour_to_catalogue` does the fit: it reads the
image's solution (or, with `solve_first`, solves the image with the plate solver from the header's
hint), asks the catalogue for the stars of the field at the epoch of DATE-OBS, places them with
`sky_to_pixel`, keeps those inside the image with a spectrum (and, with `colour_index_stars`, those
with only a colour index), and calls `calibrate_colour_from_spectra` with the camera the parameters
describe and the white reference (or the typical star).

The result holds the counts of the cone, the stars, the report and the factors, and the parameters
of the "given" form with them (`with_fitted_factors`), which `Process::settle` returns: the history
keeps them, so a step recomputes, undoes, redoes and replays bit for bit without the catalogue, and
a process icon, which keeps the settings, fits anew. Applied with "fit" outside a document (the
command line), the process fits and applies in one go and reports the warnings through
`ExecutionContext::cautions` and the summary through `ExecutionContext::messages`.

The query asks for no more than the fit uses, since a wide field in the Milky Way down to G 15 holds
of the order of a hundred thousand sources, which the archive sends slowly. The first query, without
spectra and keeping only stars inside the image (`ConeQuery::accept`), goes down to the magnitude at
which the image's area is expected to hold twice `most_stars` where the sky is three times as dense
as the mean of the rough count by magnitude (`catalogue/sky_density.h`; about the Milky Way's
plane), from G 6 up and at most the limit of the settings: G 15, where the spectra end
("Automatic"), or a magnitude given. When fewer than `most_stars` of its stars have a spectrum (or,
with `colour_index_stars`, a colour index), the next query goes further down by as much as the count
by magnitude says the shortfall needs, with a margin of half again and at least half a magnitude, up
to that limit; the tiles of the brighter query stay in the cache, so a step asks only for what the
tiles lack. A field that the archive's row limit cut short stops the steps. Then a query with
spectra asks for the brightest `most_stars` stars inside the image that have one, in requests of 50.
The result's `magnitude_limit` is the last limit, or in a field that was cut
short the depth its stars reach; if those are fewer than `most_stars`, a warning says so. With
"Automatic", a catalogue that does not reach
the limit asked for (offline, with a local catalogue or a cache that holds the field only down to a
brighter magnitude; an online query not allowed or failed) gives the stars it holds:
`query_as_deep_as_stored` (`starbench/star_catalogue.h`) asks the stored tiles alone
(`ConeQuery::stored_only`) after the query fails, the steps stop there, the spectra come from what
is stored too, `magnitude_limit` is the depth reached, and a warning says how deep the stars went,
that the catalogue ends there and why. Too few stars down there still refuse, with the same
sentence; no stored star of the field gives the catalogue's refusal as before. A magnitude given is
kept: a catalogue that does not reach it refuses. For a field of about 13 square degrees and
`most_stars` 600 this is G 11.3 instead of 15: by the count by magnitude, a few thousand rows in the
Milky Way's plane instead of nearly a hundred thousand, in one request instead of several (a request
brings at most 50000 rows), and at most 12 requests for spectra. The messages of the queries
(`ExecutionContext::messages`: the limit, the request k of n, the tiles and stars so far) reach the
process window as the text of the running step, and the bar follows the tiles and the spectra.

With `colour_index_stars` (Use stars without a spectrum, on by default) the process counts a star of
the field when it has a spectrum or a colour index, asks for the spectra as before, and fills up to
`most_stars` with the brightest stars of the field without a spectrum (or whose spectrum did not
come); the stars with a spectrum come first. A catalogue that cannot give the spectra is then a
warning, and every star goes through its colour index; a field without a single spectrum calibrates
the same way and says so in a warning.

The graphical program gives a step the catalogue of its catalogue settings
(`ImageSession::set_catalogue_source`, opened on the GUI thread before the step starts); the step
settles and applies on a worker thread with the step's progress and Cancel, and its result carries
the fit (`StepResult::findings`), which the process window's panel shows
(`app/src/colour_calibration_panel.h`: Import Curve, the factors, the stars, the scatter and a plot
of measured against expected colours). The MCP tool `apply_process` runs it through the same step
and returns the settled parameters. `starbench-cli apply` opens the catalogue for it with `--local`,
`--cache` and `--offline`, only when the parameters need it; Python has
`starbench.calibrate_colour`, which fits (and applies, unless `apply=False`) and returns the fit as
a dict, while `starbench.spectrophotometric_colour_calibration` applies given factors.

## How to extend it

**A transport.** Derive from `HttpTransport` and write `post`. The comment of the class in
`star_catalogue.h` is the contract:

> Sends requests. Implementations must send the user agent catalogue_user_agent() and nothing that
> identifies the user or the computer, must follow no redirection to another host, and must give up after
> a time limit of their own, or after the limits of the request where it sets them
> (HttpRequest::connect_limit, silence_limit and time_limit).

The comment of `post` says which exception to throw. These functions are optional:

| Function | Without it |
|---|---|
| `post_reporting` | the progress of an answer is told once, at its end |
| `fetches_files` and `get_part` | the files for bulk download are left out of the chain |
| `get` | no cutouts of sky surveys |

`takes_limits` in `python/src/catalogue.cpp` gives a Python callable the limits if it takes both `timeout`
and `time_limit`, or `**kwargs`. `PythonTransport::send` passes the longer of the limits for the connection
and for silence as `timeout`.

**A service.** Add it to `catalogue_services`, with a value of `CatalogueService::Protocol` if it speaks
another protocol, and then:

1. Write a reader that gives `CatalogueSource` and `SampledSpectrum` and throws the classes above.
2. Call it in `ask_for_tiles` and `ask_for_spectra`, with limits from `set_request_limits`.
3. Give its data a `DataOrigin`. The number is part of the
   [file format](../formats/star-catalogue.md#format).
4. Let `FakeArchive` answer as the service does, and compare the stars with those of the other services.

`LayeredCatalogue::online` makes an `OnlineQueryNotice` when `permit_online` is set and the query has no
permission yet. It goes through `catalogue_services` in order and adds the host of each service to `hosts`.
A service with the protocol `gaia_bulk` is left out when `HttpTransport::fetches_files` gives false;
otherwise its host is also written to `bulk_host`. `host` is the first of `hosts`. The program makes its
question to the user from the notice (`app/src/catalogue_settings.cpp`). `fetch_survey_cutout` makes a notice
of its own, with the hosts of `survey_cutout_hosts` and the name of the survey.

**Another release of Gaia.** The names and numbers by which the services and the stored files tell a release
from another stand in `engine/src/catalogue/gaia_release.h`, for the sources in `gaia_sources` and for the
spectra in `gaia_spectra`. Changing them is not enough. These belong to the release too:

| What | Where |
|---|---|
| Columns, units and form of the files for bulk download, their number and sizes | `gaia_bulk.cpp`, `star_catalogue.cpp` |
| The grid of the sampled spectra | `SampledSpectrum`, the `.spectra` files, `SPECTRUM_WAVELENGTHS` in Python |
| The number of stars by magnitude | `sky_density.h` |
| The zero points of G, BP and RP, and the flux excess of a star without trouble | `star_colour.h`, `star_colour.cpp` |
| Names that carry the release or its epoch | `gaia_dr3_epoch`, `flux_catalogue_name`, `ra_2016` and `dec_2016` in Python, `has_xp_sampled` in the CSV of the command line |
| The texts of the program, the acknowledgement and the citations | [Licensing](../licensing.md), the README |

Gaia DR4, of 2 December 2026, differs in more than names:

- **No sampled spectra.** It [publishes mean spectra as coefficients only](https://arxiv.org/abs/2612.06191).
  Starbench would have to compute the sampled ones, or keep those of DR3.
- **Other source identifiers.** They are independent of those of DR3, and the table `dr3_neighbourhood` links
  the two. Spectra of DR3 cannot be found by the identifiers of DR4.
- **The epoch** is [J2017.5](https://www.cosmos.esa.int/web/gaia/dr4).
- **`gaia_source` is a selection** of the sources, by the quality of their astrometry and by their photometry.
  The number of stars by magnitude changes with it.
- **The files for bulk download** are [Parquet](https://arxiv.org/abs/2612.02808), not CSV.
- Not known yet: whether `gaia_source` has a column like `has_xp_sampled`, the tables at VizieR, and the zero
  points for `star_colour.h`.

A folder with the stars of another release needs `format 2` in its marker and a place of its own beside the
folder of DR3. Versions of Starbench that know format 1 only refuse such a folder. They would not notice another
release in format 1: they read the format of the marker but not its line `catalogue`, and would replace the
tiles by those of DR3.

**A survey.** Add an entry to `sky_surveys` in `engine/src/catalogue/sky_survey.cpp`.
Another HiPS survey is another entry of `sky_surveys()`: its HiPS, unit, resolutions, band and
credits.

## Tests

| File | What it covers |
|---|---|
| `tests/star_catalogue_test.cpp` | tiles, the archive's answers, queries, the chain, the cache, the transport with curl |
| `tests/catalogue_services_test.cpp` | VizieR's answers, the limits, the same stars from both services |
| `tests/gaia_bulk_test.cpp` | the files for bulk download |
| `tests/catalogue_download_test.cpp` | plan, pauses, failures and resuming of a download |
| `tests/sky_survey_test.cpp` | cutouts |
| `app/tests/catalogue_settings_test.cpp`, `app/tests/catalogue_download_test.cpp` | settings, questions, the program's transport, the download window |
| `python/tests/test_catalogue.py` | the Python functions and `urllib_transport` with a local server |

**Tests** (`tests/sky_survey_test.cpp`, the cases tagged `[survey]` in
`tests/reference_gradient_removal_test.cpp`, `python/tests/test_reference_gradient.py`,
`cli.apply_survey_reference*`, the MCP test "apply_process removes a gradient against the H-alpha
all-sky map"), with a fake hips2fits (`tests/survey_test_support.h`, and `fake_curl`) that reads the
grid from the URL and fills it with an invented map; nothing goes to the network. The request:
centre, size, rotation, parity, RA 0, near both poles, too wide a field, the URL's parameters and
that it carries the grid exactly; reading the answer and refusing another grid, size or a short
file; the cache (a second run asks nothing, also offline; a damaged file is asked again); offline, a
refused question, the mirror, both hosts down, HTTP 400, cancellation; the resolution of a field at
6', at 1 degree and mixed; the beam keywords; the credits.

### Test data

Making a `FakeArchive` clears the memory of failed services, so each test starts afresh.
`FakeArchive::set_mode` makes it fail in a chosen way.

**Tests.** No test uses the network, except two that must be asked for (below). The archive is
played by a stand-in (`tests/catalogue_test_support.h`) that answers the requests above from a
made-up sky in exactly the archive's formats (FITS tables written by a writer of the tests' own,
from the Standard, and CSV; it
can refuse FITS or cut a table short), and by a fake curl program (`tests/fake_curl.cpp`) for the
command line and Python. The format of the archive's answers was taken from real answers of the
archive; the Gaia data are under CC BY-NC 3.0 IGO and the repository holds none of them, so the
stand-in's sources are invented.

VizieR's reader is checked against answers in the layout of real answers of
VizieR and the archive, with made-up values (`tests/data/catalogue/`: 19 invented stars of a cone
of 6 arcminutes in both formats, an invented sampled spectrum in VizieR's, an answer without
rows, an unknown table and a mirror whose database could not be reached); the stars of both give
the same engine form within the precision above. One of the two asks the archive and VizieR, only
when
`STARBENCH_LIVE_CATALOGUE_TESTS` is set: it compares their answers for a sky tile and for the
spectrum of one of its stars within the same precision and keeps nothing.

The tests read made-up files in the exact layout (`tests/data/catalogue/gaia_bulk_*.csv`, the
invented stars and spectrum of the other answers, gzipped by the test) and compare them to the
bit with the archive's and VizieR's answers for the same stars, and serve the made-up sky as
files from the fake services; a test that runs only with `STARBENCH_LIVE_CATALOGUE_TESTS` reads
the first 10 MB of a real file of stars and 1 MB of one of spectra and compares a few stars and a
spectrum with the archive's answers.

Code: `engine/src/catalogue/star_catalogue.cpp` (`ask_chain`, `fetch_tiles`, `fetch_spectra`),
`engine/src/catalogue/service_chain.cpp` (`catalogue_services`, `set_request_limits`),
`engine/src/catalogue/gaia_bulk.cpp` (`get_checked_part`, `read_bulk_file`),
`engine/src/catalogue/vizier.cpp` (`parse_asu_tsv`),
`engine/src/catalogue/sky_survey.cpp` (`fetch_survey_cutout`).
