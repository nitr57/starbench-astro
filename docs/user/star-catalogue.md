<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Star catalogue

Some steps need stars of the Gaia catalogue, among them Plate Solve and the calibrations of colour
and flux. This page says how to set where Starbench takes them from and how to download them
beforehand. The settings are in **Edit › Settings... › Star Catalogue**. What the catalogue is and
how it is read is described under [Star catalogue](../procedures/star_catalogue.md).

## The settings

| Setting | What it changes |
|---|---|
| Online queries | **Ask the first time** (at first), **Allowed** or **Never**. When asking, the question is **Ask for Gaia Data Online?** or **Ask for Survey Data Online?**, with **Allow** and **Not Now**; see [what is sent](../privacy.md#built-in-online-services) |
| Ask before downloading more than | A size in MB, 500 at first; 0 asks every time. The download window does not ask: it leaves out Gaia bulk files that take more than this size |
| Local Catalogue: Folder | The folder of a local catalogue; empty means the downloaded one. **Choose...** picks another |
| Local Catalogue: Download... | Opens the window that downloads the catalogue |
| Cache: Size | The size to which the cache is cut back after a query that went online, 2 GiB at first. A cache in the folder of the local catalogue is not cut back |
| Cache: Clear Cache | Empties the cache. It is off when the cache is empty, or is also the local folder |

The same tab has **Download Siril SPCC Database…**, see
[Spectral curves](../procedures/spectral_curves.md#siril-curve-database), and **Stellar Colour
Temperature**, see [Star colour temperature](../methods/star-colour-temperature.md).

The command line has `starbench-cli catalogue` for the same work, see
[Command line](../cli.md).

## Online queries

**Consent.** Nothing is sent unless a query needs stars that neither the local catalogue nor the
cache has. In the program the setting is "ask the first time" by default. The question names the
services it can ask and what a request carries;
[Privacy and support](../privacy.md#built-in-online-services) has the same list. It also says
that a first run in a new region can download hundreds of megabytes of the files of Gaia DR3
(sizes per file), and that it asks above the limit set. An answer "Allow" is kept and covers
star searches and H-alpha cutouts (Edit › Settings › Star Catalogue: ask, allowed, never). The
command line and Python ask the services because the user ran the query; `--offline` and
`online=False` send nothing.

## Downloading the catalogue

To work without a network, download the stars beforehand: Download... in Edit › Settings › Star
Catalogue opens a window for the whole sky down to a magnitude, or for a region (around the
active image, from its solution or the position in its header, or around coordinates you type)
with the spectra that colour calibration needs if you want them. Before anything is sent, the
window says what the download takes: the stars, the requests, the size and what is stored
already. Starbench first tries the Gaia DR3 bulk files for spectra. A few files cover a
region, and the window estimates their size. If Starbench cannot read them, it can send
individual Gaia source IDs to the Gaia archive and, if needed, to VizieR or its mirrors.
Start begins; a progress bar, the requests answered and, once it can tell, the time
left follow it, and Cancel Download stops it. The download goes on while you work and while the
window is closed; closing Starbench while it runs asks first. Every answer is stored as it arrives,
so a
download that was stopped, failed or was cut short by a restart goes on with Resume, which asks
only for what is missing; tiles stored down to the same magnitude or fainter are not fetched
again. The window shows where the data are and how much space they take, and Remove deletes
them after asking. Under "Ask the first time", Start counts as your permission for that download
(the setting stays); under "Never", nothing is downloaded and the window says so.

In the window, **Sky** chooses **Whole sky** or **Region** (centre and radius; **From Image** takes
the centre of the active image), and **Stars** sets **Down to** and **With spectra (for the colour
calibration)**. **Remove...** asks before it deletes.

The downloaded catalogue is the folder `catalogue` in Starbench's local data folder
(`~/.local/share/Starbench/Starbench/catalogue` on Linux, `~/Library/Application
Support/Starbench/Starbench/catalogue` on macOS, `%LOCALAPPDATA%\Starbench\Starbench\catalogue`
on Windows); the command line and Python use the same folder. The size limit of the cache never
deletes anything from it.

## How the download asks the archive

The archive is asked politely: one request at a time, with a pause of a second after each
answer. The archive returns at most 50000 rows to one query of an anonymous user, so each
request asks for as many sky tiles as are expected to hold about 40000 stars, by the number of
stars by magnitude and a rough model of how their density varies over the sky; a request whose
answer still reaches 50000 rows, in a field denser than expected, is split by what it brought
and asked for again, a single sky tile in parts, so the number of requests in the plan is the
least it takes. A request
the archive does not answer goes to VizieR and its mirrors, as for a query. When no service
answers a request for a fault of its own (such as "Unable to create connection to database") or
in time, the download waits a minute and asks again; after three such failures in a row it
stops and says to try again later, keeping what has arrived. The whole sky goes down to G = 16 at
most and without spectra; spectra are downloaded for a region only, at most 20000 of them (the
brightest, down to G = 15 or the limit). Typical sizes, estimated from the same count and model:

| Whole sky down to | Stars | Requests | Size | Pauses at least |
|---|---|---|---|---|
| G = 10 | about 355000 | 9 | about 22 MB | 8 s |
| G = 12 | about 2.5 million | 63 | about 134 MB | 1 min |
| G = 14 | about 14 million | 356 | about 738 MB | 6 min |
| G = 16 | about 63 million | 1635 | about 3.3 GB | 27 min |

The archive takes seconds to answer each request besides the pauses, and its answers take a
little more than the size stored: 61 bytes per star against 52. The whole sky is 49152
files, one per sky tile; on a file system with 4 KiB blocks they take about 200 MB more than
their size. A region of 3° down to G = 15 with spectra around Orion's belt is about 27000 stars
in one request (about 1.4 MB) and the spectra of the 20000 brightest of them, down to about
G = 14.6, in 400 requests of 50 (about 55 MB); near the centre of the Milky Way the same region
holds about 170000 stars, in 5 requests.

## The cache

**The cache.** In the program's cache location, beside the history folder (Linux
`$XDG_CACHE_HOME/Starbench/Starbench/catalogue`, macOS `~/Library/Caches/Starbench/Starbench/
catalogue`, Windows `%LOCALAPPDATA%\Starbench\Starbench\cache\catalogue`); the command line and
Python compute the same folder (`standard_catalogue_cache_folder`), so what one fetched the others
find. After a query that went online it is cut back to its budget (2 GiB unless set otherwise),
unless it lies in the folder of the local catalogue: the tiles used least recently (their files'
modification time, renewed on use) are deleted, never those of the query that just ran. Clearing it
deletes the catalogue's files only.

## See also

- [Plate Solve](../procedures/plate_solve.md)
- [Licensing of the catalogue data](../licensing.md#star-catalogue-data)
- [Built-in online services](../privacy.md#built-in-online-services)
