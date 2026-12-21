<picture>
  <source media="(prefers-color-scheme: dark)" srcset="packaging/icons/logo-on-dark.svg">
  <img alt="starbench astro" src="packaging/icons/logo-on-light.svg" width="480">
</picture>

# Starbench Astro

Open-source astrophotography image processing for deep-sky images: GPU-accelerated and scriptable in Python.

> **Status: early development.** The engine reads and writes FITS, XISF and TIFF images, reads
> the raw files of cameras, exports PNG and JPEG files for sharing, measures their statistics and
> has a first set of processes:
> crop, rotate, resample, gradient removal, removal of the halo around a bright star, background
> neutralisation, linear fit (the levels of an image matched to a reference image), colour
> balance, SCNR (removal of a green or other colour cast), saturation, colour ranges (hue,
> saturation and lightness of eight ranges of hues and a free one),
> multiscale noise reduction and
> sharpening, multiscale detail (each scale from 1 to 128 pixels strengthened, weakened,
> removed or denoised on its own), deepening of dark structures (dust lanes, dark nebulae),
> unsharp mask,
> Gaussian blur, convolution with a kernel of a shape, a matrix or another image,
> stretches (among them an automatic stretch for linear
> images, a statistical stretch that can keep the colours, a detail-preserving stretch that
> takes a linear image to finished tones in one step without burning out cores and stars, a
> masked stretch that keeps the stars small, a stretch for the stars alone and a generalised
> hyperbolic stretch), Faint Stars to lift faint stars after a stretch,
> curves, dynamic range compression of bright
> galaxy and nebula cores, invert and pixel math, selections (masks) of the stars or of a
> range of brightness, colour or saturation that limit where the other processes act, and an
> editor of the header keywords. A graphical
> program, `starbench`, opens images and applies the processes with a live preview; a
> command-line program and a Python package give access to all of it.

See [Privacy and support](docs/privacy.md) for what Starbench stores, what online queries
send and how to share a bug report.

How to use the program, each process and the methods are described in [the documentation](docs/README.md).

## Platforms

Linux first. Continuous integration also builds and tests Starbench on Windows and macOS.
On macOS Starbench runs on the CPU only.

## Building

Requirements: CMake 3.24 or newer, a C compiler and a C++20 compiler, Ninja for the `dev` preset,
for the graphical program Qt 6.4 or newer (`qt6-base-dev`, `qt6-tools-dev` and `qt6-l10n-tools` on
Debian and Ubuntu), and for the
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

### Star catalogue

Plate solving and colour calibration use stars of the Gaia catalogue (Data Release 3 of ESA's Gaia
mission): positions, proper motions, G, BP and RP magnitudes and, for stars up to about G = 15,
sampled spectra from 336 to 1020 nm. Starbench takes them from, in this order:

1. a **local catalogue**, by default the **downloaded catalogue**: stars you download once (see
   below) and use without a network. Edit › Settings › Star Catalogue can name another folder
   instead, such as one made with `starbench-cli catalogue build`;
2. the **cache**, where stars fetched before are kept (2 GiB at most unless set otherwise in the
   same tab, which also has a Clear Cache button);
3. online, over HTTPS: the **Gaia archive** of the European Space Agency (`gea.esac.esa.int`);
   where it does not answer in time, the **files of Gaia DR3 for bulk download** that ESA
   publishes (`cdn.gea.esac.esa.int`); then **VizieR** at the CDS in Strasbourg
   (`vizier.cds.unistra.fr`), which serves the same data, then VizieR's mirrors at CfA (USA),
   IDIA (South Africa) and IUCAA (India). Each of those files holds a region of the sky, about
   210 to 235 MB of stars
   or 13 to 77 MB of spectra, so a first run in a new region can download hundreds of
   megabytes, once: Starbench keeps what it uses in the cache, in its own smaller form, and asks
   before it downloads more than a size you set (500 MB unless changed in the same tab). The
   first service that answers gives the stars; one that did not answer is
   left out for the rest of the query and asked last for ten minutes, and the progress says
   which service answered and why others were passed over. VizieR is slower for a field than the
   archive (it is asked for one sky tile and one spectrum at a time), so a calibration that
   falls back to it takes longer. When no service answers, the process stops with one message
   that names each service and its reason, rather than waiting.

What is sent, and when: a request goes online only when a process needs stars that
neither the local catalogue nor the cache has. It contains the part of the sky (as ranges of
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

## Documentation

- [Architecture](docs/architecture.md): engine, user interface, document model, compute layer
- [User interface principles](docs/developer/ui-principles.md)
- [Preprocessing](docs/procedures/preprocess.md): preprocessing from the command line, from Python and
  through the MCP server, with arrangement files and their scopes
- [Process icon files](docs/formats/process-icon.md): the file format of process icons
- [Scripts](docs/scripts.md): your own processes as Python scripts, also scripts written for
  Siril, and a walk through the sample script Finishing
- [Licensing](docs/licensing.md): what the GPL means for scripts, extensions, bridges and models
- [Provenance](docs/provenance.md): where code and algorithms may come from

## Contributing

See [how to contribute](CONTRIBUTING.md) and the [project credits](AUTHORS).

## Licence

Starbench is free software under the GNU General Public License, version 3 or (at your option) any
later version (`GPL-3.0-or-later`). See [LICENSE](LICENSE). It is distributed in the hope that it
will be useful, but without any warranty, as sections 15 and 16 of the licence say.

Starbench Astro is a non-commercial project. The optional Siril download includes
[RIT camera measurements](data/curves/siril-spcc-database/README.md) under CC BY-NC-SA 4.0.
The software retains its GPL licence. Check [data rights](docs/data-licences.md) before sharing.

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
