# Licensing

Starbench is licensed under the GNU General Public License, version 3 or any later version
(`GPL-3.0-or-later`). This page explains the project's licensing and distribution practices.

## Code in this repository

Starbench's own code carries the following licence identifier.

```
SPDX-License-Identifier: GPL-3.0-or-later
```

[AUTHORS](../AUTHORS) lists project credits. The
[contribution terms](../CONTRIBUTING.md#licence-of-contributions) cover original
contributions. Third-party code, fonts, data and their notices keep their
respective terms. For example, the generated [glyph table](../engine/src/annotation/glyph_table.cpp)
uses `OFL-1.1` and the [reference spectra](../engine/src/spectra/measured_spectra_data.cpp)
use `CC-BY-4.0`. See the [distribution review of bundled data](data-licences.md) and the
notices in each package.

The following examples distinguish ported code from methods implemented independently.

- **Demosaicing** (`engine/src/frames/debayer.cpp`): RCD (ratio corrected demosaicing) by Luis
  Sanz Rodríguez, GPL-3.0 in its own repository (<https://github.com/LuisSR/RCD-Demosaicing>),
  and VNG by Ingo Weyrich after Dave Coffin's dcraw, both ported from librtprocess
  (<https://github.com/CarVac/librtprocess>, GPL-3.0-or-later). The changes are described next
  to the code.
- **Cosmetic correction** (`engine/src/frames/defects.cpp`): keeping a candidate hot pixel when
  the pixels of the other colours around it carry a star's light, judged on each axis apart,
  follows the idea of the cosmetic correction of Seti Astro Suite Pro
  (<https://github.com/setiastro/setiastrosuitepro>, GPL-3.0); the measures and limits are
  Starbench's.
- **Statistical Stretch and Star Stretch** (`engine/src/processes/statistical_stretch.cpp`,
  `star_stretch.cpp`): the methods, the curve of Star Stretch and the defaults follow the tools
  of the same names in Seti Astro Suite Pro (same address, GPL-3.0, by Franklin Marek). They are
  written anew on Starbench's midtone transfer function; no code was ported, so the packages
  carry no notice for them. The colour settings of Star Stretch follow VeraLux StarComposer
  (<https://gitlab.com/free-astro/siril-scripts>, GPL-3.0-or-later, by Riccardo Paterniti), also
  without ported code.

## Libraries linked into the engine

No library is vendored; code ported from other projects is named under [Code in this
repository](#code-in-this-repository). The file format libraries below are linked into the engine
when the corresponding format is built, and the GPU libraries when GPU support is built (see
[Building](developer/building.md)). An installed copy is used if there is one; otherwise the build
downloads a pinned release from the upstream location and compiles it.

| Library | Used for | Licence | Upstream |
|---|---|---|---|
| libXISF, with its bundled lz4 and pugixml | XISF | `GPL-3.0-or-later`; lz4 `BSD-2-Clause`, pugixml `MIT` | <https://gitea.nouspiro.space/nou/libXISF> |
| libtiff | TIFF | `libtiff` (BSD-style); its hash sets `MIT`; its LZW code is derived from software developed by the University of California, Berkeley | <https://gitlab.com/libtiff/libtiff> |
| LibRaw | camera raw files | `LGPL-2.1-only OR CDDL-1.0`, used under `LGPL-2.1-only`; DCB and FBDD in it `BSD-3-Clause`, pieces of the Adobe DNG SDK `MIT` | <https://github.com/LibRaw/LibRaw> |
| libpng | exporting PNG files (always built) | `libpng-2.0` | <https://github.com/pnggroup/libpng> |
| libjpeg-turbo | exporting JPEG files (always built) | `IJG AND BSD-3-Clause`: the IJG licence for the library, `BSD-3-Clause` for its build system; its SIMD code, built only in an installed copy, is under `Zlib`, which the IJG licence subsumes | <https://github.com/libjpeg-turbo/libjpeg-turbo> |
| zlib | XISF, TIFF and PNG compression, the files of Gaia DR3 for bulk download | `Zlib` | <https://github.com/madler/zlib> |
| zstd | XISF compression | `BSD-3-Clause OR GPL-2.0-only`, used under `BSD-3-Clause` | <https://github.com/facebook/zstd> |
| Vulkan-Headers | GPU support; headers only, nothing is linked | `Apache-2.0` for the C headers, including the video declarations | <https://github.com/KhronosGroup/Vulkan-Headers> |
| volk | GPU support: loads the Vulkan loader at run time | `MIT` | <https://github.com/zeux/volk> |
| glslang | GPU support: compiles kernels from GLSL to SPIR-V at run time | `BSD-3-Clause`, `BSD-2-Clause`, `MIT`, `Apache-2.0`; the preprocessor also under a permissive NVIDIA licence | <https://github.com/KhronosGroup/glslang> |
| SPIRV-Tools | only when an installed glslang depends on it; the downloaded glslang does not | `Apache-2.0` | <https://github.com/KhronosGroup/SPIRV-Tools> |
| Qt 6 (Core, Gui, Widgets, Network; Test for tests only) | the graphical program (Network for its MCP server on the loopback interface), linked dynamically from an installed Qt, never downloaded by the build; shipped in packages (see below) | `LGPL-3.0-only`, `GPL-2.0-only` or `GPL-3.0-only`; used under `LGPL-3.0-only` | <https://code.qt.io/cgit/qt/qtbase.git> |
| pybind11 | the Python interface (the extension module `starbench._engine`); headers only, nothing is linked | `BSD-3-Clause` | <https://github.com/pybind/pybind11> |
| Catch2 | tests only, not linked into the engine | `BSL-1.0` | <https://github.com/catchorg/Catch2> |

The Vulkan loader and the graphics driver are neither linked nor shipped. They belong to the system
and are opened when the program runs.

The Python interface runs in the user's Python and imports numpy (`BSD-3-Clause`) there; neither is
linked into the engine or shipped. pytest (`MIT`) is used by the tests only.

## Fonts

The graphical program carries its interface font, so that it looks the same on every system:
Inter 4.1 (<https://github.com/rsms/inter>), regular, medium, semibold and bold, as unchanged font
files in `app/fonts/` that the build compiles into the program as resources. The font is under the
SIL Open Font License 1.1 (`OFL-1.1`, `app/fonts/LICENSE.txt`), which allows it to be distributed
with a program under another licence; the font itself stays under the OFL. The font files carry no
SPDX line of this repository.

Annotation draws its letters into pictures from a table of outlines compiled into the engine
(`engine/src/annotation/glyph_table.cpp`, so the command line and Python have them too): the
characters it uses from Inter Regular and Medium and from Noto Serif 2.015 Italic
(<https://github.com/notofonts/latin-greek-cyrillic>), both under the OFL-1.1. The table is a
Modified Version of the fonts in the OFL's sense; neither font has a Reserved Font Name. It
carries the SPDX identifier `OFL-1.1`, and the notices of every package name both fonts and
append their licences (Noto Serif's is `packaging/licenses/noto-serif/OFL.txt`). Letters drawn
into a picture are not font software; the picture is the user's. The styles Poster and Chart draw
with the same table (the common names of Poster's callouts in Noto Serif Italic, its small
capitals in Inter Regular); no further font is shipped, downloaded or looked for at run time, so
the letters are the same on every system.

The logos in `packaging/icons` (`logo-on-dark.svg`, `logo-on-light.svg`, shown at the top of the
README) set the name "starbench astro" in Inter Medium and Regular, converted to outlines and not
changed otherwise. The OFL allows the font to be used in artwork of this kind; the logo is not a
font, so it is not under the OFL itself. The icon and the logos are the project's own artwork,
under `GPL-3.0-or-later` like the rest of the repository; the icon contains no lettering. The
program draws the logo from the same outlines, written as path data into
`app/src/branding_drawing.cpp` by `packaging/icons/generate.py`; its start picture and the
background of its workspace are drawn by the program itself (a star field from a fixed seed, the
mark, the logo, and texts in the interface font), with no other artwork.

## Packages

The packages that continuous integration and the release workflow make (see
[Packaging](developer/packaging.md) and "Releases" below) are binary distributions of Starbench and of the software of other authors they
contain. Besides the libraries compiled into the programs (the table above, without the tests' and
the Python interface's), a package ships:

- **Qt**, as shared libraries and plugins of Qt's own binary release with unchanged code, under
  `LGPL-3.0-only`: those of the module qtbase in every package, of Qt SVG (`qtsvg`, the library
  that the SVG image and icon plugins load) in the packages for Linux, Windows and macOS, and of
  `qtwayland` (the Wayland decoration and shell plugins; the rest of Qt's Wayland support is in
  qtbase since Qt 6.10) in the package for Linux. Every package also holds the German
  translation of Qt's own texts, the unchanged file `qtbase_de.qm` of the module `qttranslations`,
  under `BSD-3-Clause` (`licenses/qt/BSD-3-Clause.txt`). The package holds the LGPL text
  (`licenses/LGPL-3.0.txt`, next to the GPL in `LICENSE.txt`), names the Qt release and the
  source archives of exactly these modules (see "Sources" below), holds the notices of the code
  of third parties in Qt (`licenses/qt/THIRD-PARTY-CODE-IN-QT.txt`, see "Code of third parties in
  Qt" below) and, where the Qt installation has them, Qt's software bills of materials of these
  modules (`licenses/qt/*.spdx`). Users can replace the Qt libraries with their own build of the
  same release. Packaging may set the library paths of these files; on macOS it also removes local
  symbols and renews the signatures. On Windows, Qt's start-up code (QtEntryPoint) is compiled into
  `starbench.exe`, under `BSD-3-Clause` (`licenses/qt/QtEntryPoint.txt`).
- **Inter**, the interface font, inside the graphical program (see Fonts above), under
  `OFL-1.1`; the notices hold its licence text.
- **ICU** (Linux only), which Qt's binaries for Linux use, under the ICU licence (Unicode's
  licence for data files and software, with the notices of the parts ICU contains); the notices
  name its version, and the package holds the licence text of that version
  (`licenses/ICU-LICENSE.txt`). The release SDK uses ICU 73.2. The build checks the SHA-256
  of the [upstream text](https://github.com/unicode-org/icu/blob/release-73-2/icu4c/LICENSE)
  kept in `packaging/licenses/ICU-73.2.txt`. Local builds with other ICU versions still fetch
  the notice for that major release. Review its exact version and terms before distribution.
- **Curves of cameras and filters**, the folder `data/curves/` of the repository: the Siril SPCC
  subset and the Starbench mono profiles, each folder with its README on origin and licence (see
  "Curves of cameras and filters" below).

`THIRD-PARTY-NOTICES.txt` in every package lists each of these with version, licence and source,
followed by the licence texts. It is generated by the build from the sources it used, so it
names exactly what the package contains. External tools, models, the Vulkan loader and the
graphics driver are never part of a package.

The same list is compiled into the programs: the graphical program shows it under Help › Licences,
with the full text of each entry and of Starbench's own licence, and `starbench-cli licences` prints
it. The notice on ICU is the exception: it is added to the file of the Linux package when the
package is made, and the programs do not show it. The AppImage adds the notices of its launcher to
its file in the same way (see "Linux AppImage" below). One list in `cmake/StarbenchNotices.cmake`
produces the notices of the package, the copy that every build writes to
`notices/THIRD-PARTY-NOTICES.txt` in its build folder, and the table of the programs
(`starbench/notices.h`); the tests compare the programs' table with that file and Starbench's
licence with `LICENSE`. The licence texts of the libraries are kept in `packaging/licenses/`, one
folder for each, as their upstream releases carry them. Three files are the project's own
compilations from notices inside the sources: `glslang/COPYRIGHT.txt`, `libraw/INCLUDED-CODE.txt`
and `libtiff/INCLUDED-CODE.txt`. When the
build downloads a library, the configuration compares the texts taken from its release with the
downloaded ones and stops if they differ, so that a new release with a changed licence is not
shipped under the old text. A library taken from the system is listed with its installed version
and the text of the release the build would download; a package build warns about it, because a
package is meant to carry the libraries the build compiled.

The Windows builds published by CI use the system installation of the Microsoft Visual C++ v14
Redistributable (x64). The ZIP contains instructions in `README-WINDOWS.txt` for obtaining it
from [Microsoft](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist).
Both packaging and the check of the unpacked ZIP reject bundled runtime DLLs and installers.
See "Packages made with MinGW" below for the separate cross-build.

A Debian package (`STARBENCH_DEB=ON`, see [Packaging](developer/packaging.md#debian-package)) is
not among these packages: no workflow makes one. It uses Qt and the libraries of the distribution
and names them as dependencies. A library the build machine lacks is built from source and linked
into the programs; the notices name it, but such a build has no target for the archive of the
libraries' sources. Review this before passing such a package on.

### Linux AppImage

The Type 2 AppImage wraps the Linux tarball, including its notices and Qt plugins.
The launcher is separate from Starbench. It uses the [AppImage runtime](https://github.com/AppImage/type2-runtime)
(MIT), [squashfuse](https://github.com/vasi/squashfuse) (BSD) and the library part of
[libfuse](https://github.com/libfuse/libfuse) (LGPL 2.1). It links the last two statically.
The system provides glibc and zlib. The launcher does not bundle a privileged mount helper.

Run the AppImage with `--appimage-extract` in an empty directory. Under `squashfs-root/`,
`licenses/appimage/` holds the launcher notices and licence texts. `runtime-sources/`
contains the three pinned source archives, checksums and the offline build script, including
the step applying the runtime's mount helper patch. Follow `README-AppImage.txt` to modify
libfuse, relink the launcher and repack the result. To use a compatible replacement Qt,
change the libraries in the extracted `lib/` and start `./AppRun` from the extracted directory.

The Linux job checks the launcher sources against `packaging/appimage/sources.sha256`,
compares the extracted AppImage with the staged files, runs both programs without FUSE and
tests a replacement Qt Core. Before publication also try the ordinary mounted launch on a
Linux desktop with FUSE. When changing a pin, review the upstream licences and build steps.

### Sources

Whoever passes on a package passes on object code under the GPL (Starbench, libXISF) and the
LGPL (Qt), and must give its source in one of the ways of section 6 of the GPL-3.0, which the
LGPL-3.0 includes. The notices of a package say where each source is, and a release carries all
of it:

- **Starbench.** The notices name the place of the package's source: for a release, its page,
  with the verified `starbench-source.tar.gz` attached. The same archive is in the
  `starbench-sources` artifact of the run that built the packages. Other builds name the commit in Starbench's repository,
  `STARBENCH_REPOSITORY_URL` in `CMakeLists.txt` (<https://github.com/nitr57/starbench-astro>),
  with the words that the build was not told where the source is published and did not check
  that the commit is published there (or that the commit is not known, without git's history).
  `STARBENCH_PACKAGE_SOURCE` replaces that text. A package build warns when the sources have
  changes that are not committed, and its notices then say that the commit is not the whole
  source.
- **The libraries compiled into the programs.** The build target `starbench_third_party_sources`
  (`cmake/StarbenchThirdPartySources.cmake`) packs the sources of every library the build
  fetched and compiled into the programs, exactly as fetched and without git's files, into
  `starbench-<version>-third-party-sources.tar.xz`: libXISF with the LZ4 and pugixml it bundles,
  libtiff, LibRaw, libpng, libjpeg-turbo, zlib, zstd, Vulkan-Headers, volk and glslang, each in a
  folder named after the library and its version. The `README.txt` lists the folders, versions,
  upstream addresses and commits. A source that is a git checkout must be at the commit the
  build used and unchanged, or the archive is not made. The archive is the same, byte for byte,
  wherever it is made from the same sources: members sorted by name, owned by 0:0 without names,
  with the modes 644 and 755, dated at `SOURCE_DATE_EPOCH` or else at the time of Starbench's
  commit, compressed by xz in one thread; it needs GNU tar and xz. The entry of each library in
  the notices names its folder in the archive and where the archive is
  (`STARBENCH_PACKAGE_THIRD_PARTY_SOURCE`): the release's page, the run of continuous integration
  that made the package, or, by default, that target of the build that made the package, with
  the words that the build was not told whether the archive was made or where it is offered
  (cpack does not make it; the target is built on its own). The Linux source job
  covers all three systems, which fetch the same pins (macOS fewer of them).
  A library taken from the build machine is not in it, which is one more
  reason a package build warns about such a library.
- **Qt.** The notices name the source archives of the Qt modules in the package
  (`qtbase-everywhere-src-<version>.tar.xz` and so on) on Qt's download server, and, for a
  release, the copies attached to the release (`STARBENCH_PACKAGE_QT_SOURCE`).

Why a release carries Qt's sources too: section 6 of the GPL-3.0 lets object code be conveyed
with the source offered from another server, even one run by a third party, if the notices say
clearly where it is, but the one who conveys it "remains obligated to ensure that it is
available for as long as needed". Qt's download server keeps old releases (under
`official_releases/`, then under `archive/`), but nothing obliges Qt to keep them for Starbench.
Each release therefore attaches the source archives of the Qt modules in its packages
(`packaging/qt-sources.sha256`, fetched and checked against the SHA-256 sums Qt publishes by
`packaging/fetch-qt-sources.sh`; about 53 MB for Qt 6.10.3), and the notices name both places.
The notices explain that users may replace Qt with a compatible modified library and reverse
engineer the program to debug such changes. See [LGPL v3 §4](https://www.gnu.org/licenses/lgpl-3.0.html#section4)
and [GPL v3 §6](https://www.gnu.org/licenses/gpl-3.0.html#section6). CI test packages name the
run and request up to 30 days of storage. Release builds request up to seven days for
intermediate packages. The source upload requests 35 days. Each platform downloads that
artifact by ID and checks its contents. Just before the package upload,
`packaging/artifact_retention.py` checks the source ID, name, run and actual expiry in Actions.
It limits the package to the remaining whole days after reserving one hour for the upload.
If less than a day remains or the metadata is unavailable, rerun the workflow including
the source job. After upload it verifies both expiry dates. If this check fails, review the
uploaded package immediately and remove it if the source lifetime is insufficient.
Keep published release assets separately.

### Replacing Qt

Make a writable copy of the unpacked package. Use a compatible build for the same architecture
and ABI, with matching plugins. Keep the original layout and names.

- On Linux, replace the shared objects in `lib/` and plugins in `plugins/`. Preserve the
  versioned links. Run `QT_QPA_PLATFORM=offscreen bin/starbench --self-test` from the copy.
- On Windows, replace the Qt DLLs beside `starbench.exe` and the DLLs in the matching plugin
  folders. In PowerShell set `$env:QT_QPA_PLATFORM = 'offscreen'` and run
  `.\starbench.exe --self-test`.
- On macOS, copy `Starbench.app` off the disk image. Replace the Qt frameworks under
  `Contents/Frameworks` and the plugins under `Contents/PlugIns` in the copy. Keep framework
  links and install names intact. After local changes renew the ad hoc signature on your copy
  with `codesign --force --deep --sign - --timestamp=none Starbench.app` and verify it with
  `codesign --verify --deep --strict Starbench.app`. Run
  `QT_QPA_PLATFORM=offscreen Starbench.app/Contents/MacOS/Starbench --self-test`.

The smoke tests change only separate copies. On Windows the test appends a marker outside
the loaded DLL sections and checks the application and its plugin path. The MSVC package
check also inspects DLL imports of both programs, Qt and the plugins with DUMPBIN. It checks
for missing Qt libraries and checks the imported VC runtime names against the runner's
System32. This cannot establish that a different PC has the necessary runtime version.
On macOS the test changes the ad hoc signature of Qt Core, signs the copied application,
verifies the bundle and checks the loader trace. Test independently built compatible
replacements on both systems before release.

On Linux the usual CI run changes a non-loaded section of Qt Core. A release run instead
builds Qt Core from the pinned qtbase archive and checks its actual loader path. To repeat
this with CMake, Ninja, a C++ compiler and the GLib development headers installed, run
the following from the project root. Supply the directory of source archives, two new
working directories and the matching Linux package and version.

```sh
bash packaging/build-qt-core.sh sources qt-core
STARBENCH_TEST_CORE="$PWD/qt-core/build/lib/libQt6Core.so.6" \
  bash packaging/smoke-test.sh starbench-1.2.3-linux-x86_64.tar.gz smoke 1.2.3
```

This checks Qt Core with the other modules and plugins still supplied by the package.
The distribution checksums apply to the unmodified archives.

### Code of third parties in Qt

Qt contains code of other authors under their own licences (FreeType, HarfBuzz, PCRE2, zlib,
libpng, libjpeg-turbo, the Unicode data, the Wayland protocols and others), whose notices go
with Qt's binaries. `packaging/licenses/qt/THIRD-PARTY-CODE-IN-QT.txt` names every such
component of the Qt libraries and plugins a package can hold, with its version, where it is in
Qt, the packages it is in, its licence, the copyright Qt records, and its licence text. It is
written by `packaging/licenses/qt/generate.py` from Qt's attribution files (`qt_attribution.json`)
in qtbase, qtsvg and qtwayland at the tag of the Qt release in the packages, and was compared
with Qt's page "Licenses Used in Qt" for that release. It leaves out what no package holds:
the third-party code of modules that are not deployed (Qt Image Formats with libtiff and
libwebp, Qt SQL's SQLite, Qt Test), of other systems (Android, WebAssembly and its fonts), the
software OpenGL renderer that the Windows package leaves out, and Qt's build files. Where Qt's
binaries may use a system's library instead of the bundled one, or Qt does not say on which
systems code is used, the component is listed for every package: one too many rather than one
missing.

The file is the text of the Qt entry of the notices: the package holds it in `licenses/qt/`,
and Help › Licences and `starbench-cli licences qt` show it in a package. A package build stops
when the Qt it would carry is of another release than the file (with what to update), when
`licenses/qt` would be empty, and when the Qt libraries, plugins and translation copied
come from other modules than the notices name. With `STARBENCH_PACKAGE_ANY_QT=ON` the build warns in place of the
first of these stops; such a package is for trying the program and is not for publishing. The test
`packaging.qt_licences` checks that the file, the archives of `packaging/qt-sources.sha256` and the
Qt that `.github/workflows/package.yml` installs are of one release.

### Packages made with MinGW

The packages for Windows that are published are made with MSVC by continuous integration. The
preset `windows-mingw-package` makes a package with a MinGW cross compiler for testing; it is
not published, and its Qt is qtbase and the German translation, without Qt SVG. Such a package carries MinGW's
run-time libraries (`libstdc++-6.dll`, `libgcc_s_seh-1.dll`, `libwinpthread-1.dll`) as the
toolchain built them, without their debug information. The GCC Runtime Library Exception lets
Starbench keep its own licence for code compiled with GCC, but the two GCC libraries are themselves
object code under the GPL-3.0,
and their source is the toolchain's: GCC of that version with its provider's changes, and its
MinGW-w64 (for a distribution's cross compiler, its source packages of GCC and MinGW-w64), not
GCC's own release. The notices of such a package therefore name the toolchain (the first line of
its `--version`) and say so, and the package build warns that whoever passes such a package on
must be able to give those sources.

## Releases

Read the [distribution review of bundled data](data-licences.md), with its unresolved
permissions, before publishing.
The source job runs `python packaging/compliance.py --public` for tags and public builds.
It compares the copyright list in `packaging/licenses/glslang/COPYRIGHT.txt` with the pinned
glslang library sources, including platform variants. For a version change, review upstream
terms and NOTICE files before regenerating with `packaging/glslang-notices.py <source> --write`.
For a version change of LibRaw, compare the code of others that its `COPYRIGHT` names with
`packaging/licenses/libraw/INCLUDED-CODE.txt`, which holds their licence texts.
For a version change of libtiff, compare the copyright notices in its source files with
`packaging/licenses/libtiff/INCLUDED-CODE.txt`.
Each platform checks its unpacked package against the source upload and licence inventory.
The archive check compares each dependency with the pinned Git tree and its licence copies.
It accepts a checkout conversion to CRLF only where the dependency explicitly sets that
attribute. For tag builds, each runner records the hashes of its package and the shared
`SOURCE-SHA256SUMS`. Before creating the draft, the release job checks all four records,
the exact file set, Qt pins and the project archive against the tagged tree. The records stay
in Actions. These checks detect mixed or damaged artifacts and do not authenticate the builder.

A release is made from a version tag only, by `.github/workflows/release.yml`:

1. Raise the version in `CMakeLists.txt`, give `CHANGELOG.md` its section
   `## [<version>] - <date>`, and commit. `cmake -DTAG=v<version> -P
   cmake/StarbenchReleaseCheck.cmake` checks both before the tag is made. Push the commit to
   `develop` or `main`, so that continuous integration (`.github/workflows/ci.yml` and, for
   macOS, `.github/workflows/macos.yml`) builds and tests it.
2. Tag the commit `v<version>` and push the tag. The workflow checks the tag with the same
   script, and requires a run of each of these two workflows that passed on that commit, waiting
   for one that is still going; if one is missing it stops, since the packages are built without
   the tests. It then makes the packages of the three systems with the same steps as continuous
   integration
   (the reusable workflow `.github/workflows/package.yml`), with notices that name the release's
   page as the place of the sources, and the archive of the third-party sources; fetches Qt's
   source archives and checks them. It writes `SHA256SUMS` and runs `verify_release.py` against
   the assembled files, tag and run ID before creating a draft release with the version's
   section of `CHANGELOG.md` as its text. Only the job that
   creates the draft may write to the repository. The test check and the package jobs use
   the workflow token with read access to Actions for run results and artifact metadata.
3. Download the draft assets and verify `SHA256SUMS`. Check the package notices and all
   source links. Test the actual MSVC ZIP with the system runtime, the signed app copied
   from the DMG, the Linux tarball and the AppImage on the supported systems. Publish after review.
   Keep the source downloads available alongside the matching binaries.

A new Qt release for the packages needs three things that belong together: `QT_VERSION` in
`.github/workflows/package.yml`, the file of the code of third parties in Qt written anew with
`packaging/licenses/qt/generate.py <version>` (and its differences read: new components, changed
licences), and the SHA-256 sums of the new source archives in `packaging/qt-sources.sha256`, as
Qt publishes them beside each archive on download.qt.io. If the release moves code between
modules, the list of modules in `cmake/StarbenchDeployQt.cmake` follows; the package build
checks it. Review the bundled ICU version as well. If it changes, update the pinned licence,
checksum and package check together.

### Offline checks before publication

Run `python3 -B packaging/test_compliance.py` with CMake on the path. The tests use invented
data, including library layouts for the three target systems. From a Git checkout run
`python3 -B packaging/compliance.py --public --files` to check the data inventory and preview
the file checks on tracked and non-ignored new files. Review ignored and generated files
separately. The checks look for common private paths, credentials and accidental copies of
the former temperature sequence. They also flag common archive signatures, the original
sequence heading and individual SPCC profiles outside the expected locations. They do
not inspect the user's catalogue or import folders.

Run `python3 -B packaging/compliance.py --preview` to simulate the public source archive
without changing Git. It checks case and Unicode collisions and compares the files before
and after a temporary archive round trip. The preview includes non-ignored new files and
omits pending deletions. It cannot certify commit metadata, file modes or Git export rules.

For the initial publication only, `--public-start TREE` checks the new repository against the
previously reviewed Git tree ID before its first push. It expects one root on `develop`, a clean
checkout, the project's public author and committer, the agreed message and either no remote
or the single project origin. It checks every file against the committed blob. It makes no
network request. Review account ownership, signature details and server visibility separately.

The package check reads the GitHub repository, run ID and tag context from the Actions
environment. All three source locations in the notices must identify that run and, for a
release, its tag. The build records Qt files by module after deployment and signing. The
unpacked files must match their hashes and have corresponding source and licence notices.
The job log lists compiled libraries and the paths, hashes and licence references of shared
libraries. Check actual downloads and the ability to replace Qt on each target before release.

### Verifying downloaded releases

Use the reviewed checkout at the release tag. Keep the draft's `SHA256SUMS` separately.
The run ID is the number after `/actions/runs/` in the URL of the **release** workflow.
Replace the example version, ID and paths below before running the commands.

```sh
python3 -B packaging/verify_release.py draft-files --tag v1.2.3 --run 123456
python3 -B packaging/verify_release.py public-files --tag v1.2.3 --run 123456 \
  --fetch --trusted-sums draft-files/SHA256SUMS
```

The first command reads a directory containing only the ten attached downloads and
`SHA256SUMS`. Omit GitHub's automatically generated source snapshots. The second downloads
those assets from the public GitHub release with curl, without a GitHub token, into a new
directory. It checks that the public checksum file matches the reviewed draft. A failed
download may leave an incomplete directory. Use a new destination on retry.

Both commands compare hashes, the project files against the checked-out tag, the Qt archives
against their pins and the source references in the Linux and Windows notices against the
repository, tag and run ID. For the AppImage they verify the hash and Type 2 launcher header.
On macOS, mount the checked DMG read-only and rerun the first
command on the downloaded files with `--macos-volume /Volumes/Starbench` (use the actual
mount point). This compares the outer and inner notices and checks their references too.
The script does not run the applications, verify signing identities or check access to the
separate Actions artifact. Check these on the target systems and in the actual run.

## Extensions

Anything that is linked into the engine must be under the GPL or a licence compatible with it. There
are no closed C++ extensions.

## Scripts

Scripts of the user run as separate programs in the user's own Python and exchange files with
Starbench (see [scripts.md](scripts.md)); they are not linked with Starbench, and their authors
choose their licence. Scripts contributed to the Starbench repository are under
`GPL-3.0-or-later`. Starbench's stand-in for Siril's Python module follows the published interface
of `sirilpy` and contains no code of it.

## Other programs

Closed tools can be used through bridges only. A bridge starts the other program as a separate
process that the user has installed, hands it files and reads its results.

- Starbench does not ship such programs or any part of them.
- Starbench collects nothing of what they write for a user, and none of their output is in the
  repository or used as training data.

The bridges to GraXpert, StarNet, DeepSNR, Siril and the command line of the RC-Astro tools follow
this rule:

- **Not distributed.** None of these programs, and none of their AI models, is part of Starbench,
  its source or its packages. Starbench never downloads or installs them; the user installs them
  from their authors and tells Starbench where they are, or Starbench finds them where their
  installers put them. The settings, `starbench-cli tools` and the help of each bridge say which
  tool does the work and where it comes from.
- **Separate programs.** A bridge starts the tool as a separate process with command-line
  arguments and exchanges image files with it in a temporary folder. Starbench does not link to,
  load or include any part of a tool, so the tool's licence and Starbench's do not combine: GraXpert
  and Siril are free software under the GPL-3.0; StarNet and DeepSNR are distributed by their
  author as programs without source; the RC-Astro tools are commercial and need a licence of their
  own for each product, which the user buys from RC Astro.
- **StarNet's and DeepSNR's licence.** The two programs come from one author under agreements
  with the same terms. They let anyone use the program without a fee for processing
  astrophotographs, also commercially, and let other programs run its command-line program as a
  separate process for that. They forbid passing on or bundling the program or its model files
  without its author's written permission, using the program or its results to train models, and
  using or supplying the program, its parts or its results to develop, test, validate or improve
  other software, which names results kept as test data or reference results. Running the program
  for a user's image processing is excepted from that; a test of Starbench is not image
  processing. No test of Starbench therefore runs either program, and no result of either is in
  the repository: the tests use a stand-in that only imitates the command lines and writes
  invented results. Whether a bridge works with a user's installation shows where the user works:
  the Test button of the settings and `starbench-cli tools` read the program's version, and the
  process then runs on the user's own image.
- **The user accepts StarNet's and DeepSNR's licences.** Their licences ask a program that runs
  them to name the product, to make the full agreement available for review and to obtain the
  user's affirmative acceptance before the tool is used; acceptance of the same terms is not asked
  again, revised terms are. Starbench does this for both tools (`needs_licence_acceptance` in the
  registry), in each place a tool can run: the program shows the agreement in a dialog with Accept
  and Decline, `starbench-cli tools accept <tool>` prints it and asks the user to type "accept",
  Python has `starbench.external_tool_agreement` and `starbench.accept_external_tool_licence`, a
  call that states the user's acceptance. An assistant over the MCP server cannot accept. The
  user must check that the agreement belongs to the installed copy. Neither agreement may be
  passed on. Starbench holds no copy and its tests use invented text. Discovery uses product-specific
  folders. A shared file requires explicit selection. The original file can also be chosen
  to correct an automatic match in the dialog, with `tools accept <tool> --agreement <file>`
  or with `agreement_file` in both Python calls. Withdraw an acceptance to reset its saved
  selection. Starbench requires a readable agreement, records the date and a fingerprint
  and checks again before use. For a manually located agreement the
  fingerprint also covers the program. GraXpert, Siril and the RC-Astro tools ask for no such
  step. Their terms are accepted when they are installed or licensed.
- **Documented interfaces only.** The bridges are written from the tools' published documentation
  and the output of their help options, not from their source code.
- **Results.** What a tool makes from the user's image is subject to the tool's own terms, if they
  say anything about it; Starbench adds no terms of its own.

### Skyshot, the blind solver of the plate solver

The plate solver can run Skyshot (https://github.com/ashtree74/skyshot-solver), a blind plate
solver whose code is under the Apache License 2.0 (its research manuscripts under MIT, its
catalogues and training data under their own terms), as a separate program, in the same way as
the bridges above: not distributed, not linked, not loaded, and its index never downloaded by
Starbench. Starbench writes a list of star positions for it and reads its JSON answer, from its
documented command line (`docs/CLI.md` of skyshot-solver 0.1.0); that `ra` and `dec` of its
answer are the position of the image's centre was checked in its source code, which its licence
allows to be read. No code of Skyshot is in Starbench. The Apache License 2.0 is compatible with the GPL-3.0 in that direction, so a later
integration as a library (Skyshot plans a C interface) would be possible as well, with its
`NOTICE` file kept; for now none is made. Skyshot's terms ask nothing of the user before use.

### Which agreements were checked

The integration review covers the Linux x64 CLI packages StarNet2 2.6.2-0242 and DeepSNR
1.3.2-0147, each with a `LICENSE.txt` dated 7 September 2026. Sections 2 and 5 address
integration and distribution, sections 4 and 5 also restrict training and development.
Use the [publisher's CLI downloads](https://starnetastro.com/cli-tools/) and review the
agreement for the actual installation when versions change. The licence for an installer
and a user's acceptance inside Starbench are separate steps.

Even a version probe checks acceptance before starting the process. The bridge checks again
after waiting for its turn. In Python show the full `text` from `external_tool_agreement`
and pass that object's `fingerprint` when recording the user's affirmative decision.
Only select the complete original agreement for the installed product in the file chooser.
Installed terms remain accepted across a program update at the same agreement path if
their normalised text is unchanged.
For a manually supplied agreement the program is hashed again before acceptance, a version
probe or a run, even if its size and timestamp are unchanged. A change to either the program
or the selected text requires renewed acceptance. A hash cannot certify their provenance.
Regression tests use stand-ins, invented agreements and synthetic data.

## AI models and runtimes

Starbench does not load ONNX models or distribute model weights or inference runtimes. The
external tools above run in separate processes and manage their own models and dependencies.

## Star catalogue data

Plate solving and colour calibration use the Gaia catalogue (Data Release 3), which Starbench
fetches from ESA's Gaia archive when the user's work needs it (or, where the archive does not
answer, from the files of Gaia DR3 that ESA publishes for bulk download, or from VizieR at the CDS
in Strasbourg or one of its mirrors, which serve the same data), or reads from a local catalogue
the user built. The data are © ESA/Gaia/DPAC under the Creative
Commons licence CC BY-NC 3.0 IGO (<https://www.cosmos.esa.int/web/gaia-users/license>), which asks
for credit and excludes commercial use of the data.

- **Not bundled.** Neither the repository nor a package contains Gaia data. The tests answer with
  invented stars in the services' formats; the answers in `tests/data/catalogue/` have the layout
  of the services' real answers and made-up values.
- **Fetched on request.** Data reach the user's cache or local catalogue only through the user's
  own queries and downloads (see "Star catalogue" in the README for what is sent and when). A
  download of the whole sky or of a region stays on the user's computer for the user's own use;
  Starbench never uploads, shares or ships it. Starbench's licence does not cover the data; the
  user's use of them is under the data's own licence.
- **The data's terms bind whoever fetches them.** Fetching catalogue data and working with them
  is the user's own use of ESA's data: the credit the licence asks for and its exclusion of
  commercial use of the data are for the user to keep, also for a local catalogue kept for years.
- **Credit.** The README, the notices of a package and the program's settings give the credit
  and the acknowledgement that ESA asks for; work that uses the data should repeat it and cite the
  papers named in the README. The notices and the About window add the acknowledgement of VizieR
  that the CDS asks for.
- **Format.** The local catalogue's file format ([Star catalogue](formats/star-catalogue.md)) is
  Starbench's own and under no other licence than this repository's.

## H-alpha all-sky map

Gradient Removal by Reference can take the composite H-alpha map of D. P. Finkbeiner (ApJS 146,
407, 2003), made from the surveys VTSS, SHASSA and WHAM, as its reference. Starbench fetches a
cutout for the image's field from hips2fits, the cutout service of the CDS in Strasbourg, when
the user chooses it, through the access of the star catalogue (its cache, its switch for online
queries and its question).

- **Terms.** The CDS serves the map as the HiPS CDS/P/Finkbeiner, © CNRS/Unistra under the Open
  Database License (ODbL-1.0, doi:10.26093/cds/aladin/3a4t-avb); its general terms allow free
  use and ask to cite the DOI and the service. NASA's SkyView states the map itself as public
  domain. The paper asks work that uses the map to cite the three surveys and carry on their
  acknowledgements (to the National Science Foundation for VTSS, SHASSA and WHAM).
- **Not bundled.** Neither the repository nor a package contains the map; the tests answer with
  an invented one. A cutout reaches the user's cache only through the user's own step, and a
  step's history keeps the fitted model, not the map.
- **Credit.** The notices of a package (entry `halpha-map`) and the About window give the
  acknowledgements of the surveys, the paper and the CDS in full; the process's credit lines name
  the paper, its three surveys and the CDS. Work that uses a result should repeat the
  acknowledgements of the notices.

## Object catalogues of Annotation

Annotation names the objects and stars of a picture from three catalogues, none of which is in
the repository or a package. The program, the command line (`starbench-cli objects download`) and
Python (`starbench.download_object_catalogue()`) download them when the user asks, pinned by
length and SHA-256; a file that differs is refused and not kept.

- **OpenNGC** by Mattia Verga (<https://github.com/mattiaverga/OpenNGC>, release v20260501,
  `NGC.csv` and `addendum.csv`): CC BY-SA 4.0. Using it to label a picture is the user's use;
  the credit line that Annotation writes under the caption by default names it.
- **IAU Catalog of Star Names** of the IAU Working Group on Star Names (edition of 2022-04-04,
  `IAU-CSN.txt`): its header asks for the source to be named and releases the IAU's products
  under Creative Commons Attribution.
- **Bright Star Catalogue, 5th Revised Ed.** (D. Hoffleit and W. H. Warren Jr., 1991, `ybsc5.gz`
  locally, [VizieR V/50](https://vizier.cfa.harvard.edu/ftp/cats/V/50/ReadMe) online).
  It gives the Bayer and Flamsteed designations and positions of the bright stars. No licence
  is stated in the catalogue ReadMe. The HTTPS download of `catalog.gz` matches the earlier
  file byte for byte. Manual import recognises either filename by checksum and stores
  `ybsc5.gz`.

Further catalogues are optional sets, downloaded only for a user who ticks one in the window
(after a question that names each file, its server, its size and that no licence is stated) or
names one (`starbench-cli objects download --set <name>`,
`starbench.download_object_catalogue(sets=[...])`), pinned the same way. They are tables of
VizieR (CDS, Strasbourg), fetched from its mirror at `vizier.cfa.harvard.edu`, each with its
ReadMe: Sharpless VII/20, van den Bergh VII/21, Barnard VII/220A, Lynds VII/9 and VII/7A,
Strasbourg-ESO V/84, Arp VII/192, Hickson VII/213, UGC VII/26D, Abell VII/110A, and the
boundaries of the constellations VI/49. None of their ReadMes states a licence; the credit line
of a picture names every set it used, by its author and year. The ReadMe of the UGC asks that a copy
of it go with every machine-readable copy of the catalogue; Starbench stores it beside the table,
and the objects a layer keeps are a few facts of the table, not a copy of it. The Principal Galaxies
Catalogue (PGC) is not offered: the terms of its distribution could not be established.

The figure lines of the constellations are one more set (`constellation_lines`), downloaded in
the same way and only on the same request, never bundled: the file
`data/constellations.lines.json` of d3-celestial by Olaf Frohn (release tag v0.7.32,
https://github.com/ofrohn/d3-celestial), fetched from `raw.githubusercontent.com` with the data
readme and the repository's licence beside it. The lines are those of the IAU's constellation
charts, made with Sky & Telescope (Roger Sinnott and Rick Fienberg; the figures by Alan MacRobert),
which the IAU publishes under Creative Commons Attribution 4.0; d3-celestial is under the
BSD 3-Clause licence, whose notice is the stored licence file. Both allow a program to fetch the
data for its user and to draw them, with credit: the credit line of a picture with figure lines
names the IAU and Sky & Telescope with the licence and d3-celestial; the About box and Annotation's
credit say the same. The author of d3-celestial states that he changed some of the lines, and
answered on 2026-12-04 (issue 162 of the repository) that the IAU's data are credited under their
own licence in that short form.

A layer of Annotation keeps the objects of its picture's field in its settings, and a project
file saves them: a few hundred lines of designations, names, positions and sizes, facts taken from
these catalogues for that picture; with borders or names of constellations, also the corners of
the boundaries about the field; with constellation lines, the stars of the lines about the field,
a part of the figures under the same licences and credit. The tests use invented rows and
figures in their formats.

## Sharing a result

Keep the acknowledgements with the result, for instance in a caption or its accompanying
notes. If you crop the picture or hide the credit line, preserve any required attribution
elsewhere. Before sharing an editable project check the records stored in annotation layers.

- **Gaia DR3.** Use the ESA/Gaia/DPAC acknowledgement and references in the README.
  Check the [data licence](https://www.cosmos.esa.int/web/gaia-users/license) and
  [non-commercial terms](https://creativecommons.org/licenses/by-nc/3.0/igo/) for your use.
- **H-alpha.** Identify the map, the surveys and their funding as above. A possible notice
  for a public result based on the HiPS database is “Uses Finkbeiner (2003) via CDS hips2fits,
  [CDS/P/Finkbeiner](https://doi.org/10.26093/cds/aladin/3a4t-avb), © CNRS/Unistra,
  [ODbL 1.0](https://opendatacommons.org/licenses/odbl/1-0/).” Section 4.3 covers public use
  of a produced work. Sharing a database or a modified extract needs separate review.
  [VTSS](https://www1.phys.vt.edu/~halpha/ack.html) asks for contact before displaying or
  publishing its survey images. Check that guidance before showing the underlying imagery.
  Fitting a gradient to your own exposure does not put a survey image in the project history.
- **Annotation.** For [OpenNGC](https://github.com/mattiaverga/OpenNGC), credit Mattia Verga,
  link [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/), identify changes and
  check share-alike for adaptations. Credit other sets individually as described above.
  Check the catalogue's ReadMe before sharing records or extracted data. Availability through
  VizieR alone does not establish a right to redistribute a table.
- **Constellation lines.** You can use the following credit in a caption or accompanying
  notes. Add any changes you made to the lines.

  > Constellation lines based on the [IAU and Sky & Telescope charts](https://www.iau.org/IAU/Astronomy-FAQs/Constellations.aspx)
  > by Roger Sinnott and Rick Fienberg, with figures by Alan MacRobert
  > ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)).
  > Olaf Frohn modified some lines for [d3-celestial v0.7.32](https://github.com/ofrohn/d3-celestial/tree/v0.7.32)
  > ([BSD-3-Clause](https://github.com/ofrohn/d3-celestial/blob/v0.7.32/LICENSE)).
  > Starbench Astro projected the lines onto this image and clipped them to its field.

## Curves of cameras and filters

The colour calibration uses two folders under `data/curves/`.

- **[Siril SPCC subset](../data/curves/siril-spcc-database/README.md)** contains seven files with
  nine curves and supporting documentation. The collection is GPL-3.0-only. The CIE D50 and D65 data
  and Raspberry Pi graph underlying the IMX477 curves retain CC BY-SA 4.0. The folder's README
  records the revision, changes and credits. Its `LICENSE.md` is the upstream licence.
- **[Optional Siril database](https://gitlab.com/free-astro/siril-spcc-database)** comes directly
  from GitLab after confirmation. The RIT measurements are subject to CC BY-NC-SA 4.0.
  Redistribution rights for other data and three modified EOS 600D samples remain under review.
  The download grants no additional rights. Check the original terms before reuse.
- **[Starbench mono profiles](../data/curves/starbench/README.md)** use one CC BY 4.0
  quantum efficiency curve digitised from Alarcon et al. (2023), Figure 10, QHY600M Pro.
  The four other models use the IMX455 measurement as an approximation. The collection
  README and notices give the attribution and changes. The camera mapping table
  `cameras.tsv` is separate and licensed under GPL-3.0-or-later.

GPL version 3 is available for both the program and the Siril collection. Starbench's own code
remains `GPL-3.0-or-later`. The rights in the source data need separate review. In particular,
the original RIT camera database lists a non-commercial restriction. See the
[distribution review](data-licences.md) before sharing any source or binary package.
The notices of a package and of the programs (`starbench-cli licences`, Help ›
Licences) list the database with its commit and licence and carry the folder's README. The
engine's reader of the format is Starbench's own, written from the schema and documentation
that come with the database.

## Contributions

Contributions are accepted under `GPL-3.0-or-later`, without a contributor licence agreement and
without a sign-off requirement. See [CONTRIBUTING.md](../CONTRIBUTING.md).
