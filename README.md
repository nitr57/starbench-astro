<picture>
  <source media="(prefers-color-scheme: dark)" srcset="packaging/icons/logo-on-dark.svg">
  <img alt="starbench astro" src="packaging/icons/logo-on-light.svg" width="480">
</picture>

# Starbench Astro

Open-source astrophotography image processing for deep-sky images: GPU-accelerated and scriptable in Python.

Starbench Astro takes images of the deep sky from the camera's frames to the finished picture. One
engine does the computing for the graphical program `starbench`, the command-line program
`starbench-cli` and the Python package `starbench`. Two lists say what it can do:
[Processes](docs/processes/README.md) are applied to an image, and
[Procedures](docs/procedures/README.md) are the rest, from calibrating and stacking frames to plate
solving and measuring.

> **Status: early development.** The [roadmap](docs/roadmap.md) says what is planned.

See [Privacy and support](docs/privacy.md) for what Starbench stores, what online queries
send and how to share a bug report.

## Platforms

Linux first. Continuous integration also builds and tests Starbench on Windows and macOS.
On macOS Starbench runs on the CPU only.

## Downloads

There are no releases yet. Until the first one, continuous integration makes packages for Linux
(AppImage and tar.gz), Windows (zip) and macOS (dmg) when the project version in `CMakeLists.txt`
changes, and keeps them for up to 30 days. In Actions, choose a successful CI run that changed the
version on `develop` and download the files under Artifacts (sign-in required). Avoid builds from
unreviewed pull requests.

The packages are not signed by an identified developer, so Windows and macOS warn before the first
start.
[Getting started](docs/getting-started.md#installing) says how to install each package,
[what it needs from the system](docs/getting-started.md#package-contents-and-requirements) and how
Starbench [checks for updates](docs/getting-started.md#downloads).

## Getting started

Start `starbench`. To open an image, choose **File › Open**, double-click the empty workspace or
drop a file on the window; `starbench <file>...` opens files at the start. Starbench reads FITS,
XISF and TIFF images and the raw files of cameras.

Without an image of your own, choose **Help › Tutorials**: the
[tutorials](docs/getting-started.md#tutorials) use simulated images and go from moving around in an
image to stacking frames. [Using the program](docs/user/README.md) describes the windows, layers,
selections and settings.

On the command line, `starbench-cli processes` lists the processes and `starbench-cli describe
<process>` explains one with its parameters. This stretches a linear stacked image:

```sh
starbench-cli apply auto_stretch stacked.fits stretched.tif --samples u16
```

The same in Python, with the package of the build folder on `PYTHONPATH` ([Python](docs/python.md)):

```python
import starbench

image = starbench.load_image("stacked.fits")
starbench.auto_stretch(image)
starbench.save_image(image, "stretched.tif", samples="u16")
```

## Building

Requirements: CMake 3.24 or newer, a C compiler and a C++20 compiler, Ninja for the `dev` and
`release` presets, for the graphical program Qt 6.4 or newer (`qt6-base-dev`, `qt6-tools-dev` and
`qt6-l10n-tools` on Debian and Ubuntu), and for the
Python interface Python 3.10 or newer with its development files (`python3-dev` on Debian and
Ubuntu).

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

The `dev` preset is a build for working on the code, without optimisation: the program runs
several times slower in it. To use the program, build the `release` preset (`cmake --preset
release`, `cmake --build --preset release`), or configure a folder of your own without a preset
(`cmake -S . -B <folder>`), which builds optimised unless `CMAKE_BUILD_TYPE` says otherwise.

With these presets, `build/<preset>` holds the graphical program in `app`, `starbench-cli` in `cli`
and the Python package in `python`. [Building](docs/developer/building.md) describes the options,
among them `STARBENCH_FETCH_*`, which build libraries from source even when they are installed.
[Packaging](docs/developer/packaging.md) says how packages are made.

## Documentation

| Area | What stands there |
|---|---|
| [Getting started](docs/getting-started.md) | Installing, updates, tutorials |
| [Using the program](docs/user/README.md) | Windows, layers, selections, settings, assistants |
| [Processes](docs/processes/README.md) | One page per process, with its parameters |
| [Procedures](docs/procedures/README.md) | Preprocessing, plate solving, measuring, channels |
| [Methods](docs/methods/README.md) | The mathematics that several processes share |
| [Command line](docs/cli.md) | `starbench-cli` |
| [Python](docs/python.md) | The package `starbench` |
| [Scripts](docs/scripts.md) | Your own processes as Python scripts |
| [Formats](docs/formats/README.md) | The files Starbench reads and writes |
| [Developer documentation](docs/developer/README.md) | For those who change the program |
| [Star catalogue](docs/user/star-catalogue.md) | Downloading the stars for use without a network |

The legal documents:

| Document | What it says |
|---|---|
| [Licensing](docs/licensing.md) | What the GPL means for scripts, extensions, bridges and models |
| [Distribution review of bundled data](docs/data-licences.md) | Where the bundled data come from and under which licences |
| [Provenance](docs/provenance.md) | Where code and algorithms may come from |
| [Privacy and support](docs/privacy.md) | What is stored and sent, and how to share a bug report |

## Star catalogue

Plate solving and colour calibration use stars of the Gaia catalogue (Data Release 3 of ESA's Gaia
mission): positions, proper motions, G, BP and RP magnitudes and, for stars up to about G = 15,
sampled spectra from 336 to 1020 nm. Starbench takes them from, in this order:

1. a **local catalogue**, by default the **downloaded catalogue**: stars you download once (see
   [Downloading the catalogue](docs/user/star-catalogue.md#downloading-the-catalogue)) and use
   without a network. Edit › Settings › Star Catalogue can name another folder
   instead, such as one made with `starbench-cli catalogue build`;
2. the **cache**, where stars fetched before are kept (cut back after a query that went online to
   2 GiB, or to the size set in the same tab, which also has a Clear Cache button);
3. online, over HTTPS: the **Gaia archive** of the European Space Agency (`gea.esac.esa.int`);
   where it does not answer in time, the **files of Gaia DR3 for bulk download** that ESA
   publishes (`cdn.gea.esac.esa.int`); then **VizieR** at the CDS in Strasbourg
   (`vizier.cds.unistra.fr`), which serves the same data, then VizieR's mirrors at CfA (USA),
   IDIA (South Africa) and IUCAA (India). Each of those files holds a region of the sky, about
   210 to 235 MB of stars
   or 13 to 77 MB of spectra, so a first run in a new region can download hundreds of
   megabytes, once: Starbench keeps what it uses in the cache, in its own smaller form, and asks
   before it downloads more than a size you set (500 MB unless changed in the same tab); the
   download window does not ask and leaves such files out. The first service that answers gives
   the stars; one that did not answer is
   left out for the rest of the query and asked last for ten minutes, and the progress says
   which service answered and why others were passed over. VizieR is slower for a field than the
   archive (it is asked for one sky tile and one spectrum at a time), so a calibration that
   falls back to it takes longer. When no service answers, the process stops with one message
   that names each service and its reason, rather than waiting.

What is sent, and when: a request goes online only when a process needs stars that
neither the local catalogue nor the cache has, or when you start a download of the catalogue
yourself. It contains the part of the sky (as ranges of
Gaia source numbers, which stand for a sky position and radius, and for VizieR the centre and
radius of each sky tile), the faintest magnitude and, for spectra, the numbers of the stars, with
the user agent `Starbench/<version>`; from the files of Gaia DR3, only the names of the files of
the region. These requests include no image pixels, local file names or observer details.
Each service sees your network address. Requests go one at a time. The setting "Online queries" is
"Ask the first time" unless you change it: the first time stars are needed, a question says
what would be sent, and "Allow" keeps the answer. "Never" disables online queries for stars
and survey cutouts. A process that then lacks stars says which region to download and where.

The same access fetches the H-alpha all-sky map for Gradient Removal by Reference, when that is
its reference: the cache keeps each cutout (in its folder `surveys`), "Never" and `--offline`
leave only the cache, and the question names hips2fits at the CDS and what it is sent: the
centre, size and orientation of the image's field.

The Gaia data you download stay on your computer for your own use: their licence, CC BY-NC 3.0
IGO, asks for credit in work that uses them and excludes commercial use, and Starbench never
passes them on or ships them (see Gaia data below).

## Contributing

See [how to contribute](CONTRIBUTING.md) and the [project credits](AUTHORS).

## Licence

Starbench is free software under the GNU General Public License, version 3 or (at your option) any
later version (`GPL-3.0-or-later`). See [LICENSE](LICENSE). It is distributed in the hope that it
will be useful, but without any warranty, as sections 15 and 16 of the licence say.

Starbench Astro is a non-commercial project. The optional Siril download includes
[RIT camera measurements](data/curves/siril-spcc-database/README.md) under CC BY-NC-SA 4.0.
The software retains its GPL licence. Check the
[distribution review of bundled data](docs/data-licences.md) before sharing.

The software and data of other authors in a build, with their versions and licences, are listed
in a package's `THIRD-PARTY-NOTICES.txt`, under Help › Licences in the program and by
`starbench-cli licences`; all three come from one list ([details](docs/licensing.md#packages)).
The notices name where the source of everything in a package is; a release carries Starbench's
source, the sources of the libraries compiled into the programs and those of the Qt modules in
its packages ([sources](docs/licensing.md#sources), [how a release is
made](docs/licensing.md#releases)).

The names of other programs, products and their makers in the program and its documentation say
what Starbench works with or where a method it uses is described. They belong to their owners, some
of them as trade marks. Starbench is not connected with these makers, and they have not endorsed
it.

### Gaia data

The star catalogue's data come from the Gaia archive, its files for bulk download (or VizieR)
and are not part of Starbench; they are © ESA/Gaia/DPAC and distributed under the licence
[CC BY-NC 3.0 IGO](https://www.cosmos.esa.int/web/gaia-users/license). Starbench fetches them on
your request and keeps them in your cache or local catalogue, also when you download the whole
sky: they are for your own use there, and neither Starbench nor its packages contain or pass
them on. Whoever passes downloaded data on does so under the data's licence, not Starbench's.
Work that uses them should acknowledge them:

> This work has made use of data from the European Space Agency (ESA) mission
> *Gaia* (https://www.cosmos.esa.int/gaia), processed by the *Gaia*
> Data Processing and Analysis Consortium (DPAC,
> https://www.cosmos.esa.int/web/gaia/dpac/consortium). Funding for the DPAC
> has been provided by national institutions, in particular the institutions
> participating in the *Gaia* Multilateral Agreement.

and cite Gaia Collaboration, Prusti et al. (2016), A&A 595, A1 and Gaia Collaboration, Vallenari
et al. (2023), A&A 674, A1; for the spectra also De Angeli et al. (2023), A&A 674, A2 and
Montegriffo et al. (2023), A&A 674, A3. Where the data came through VizieR, the CDS asks for:

> This research has made use of the VizieR catalogue access tool, CDS, Strasbourg, France
> (DOI: 10.26093/cds/vizier). The original description of the VizieR service was published in
> A&AS 143, 23.

## About the name

Unrelated benchmark tools are also called "StarBench". This project is "Starbench Astro" wherever
that could be confused.
