<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Packaging

How the packages of Starbench are made on each system, what the packaging files put into them, and
what is checked on the way. A normal build needs none of this, see [Building](building.md). What a
user does with a package is in [Getting started](../getting-started.md). The licences, the place
of the sources of a package and the steps of a release are described in
[Licensing](../licensing.md) and [Distribution review of bundled data](../data-licences.md).

## Files

| File | What it does |
|---|---|
| `cmake/StarbenchInstallDirs.cmake` | the folders of an installation and of a package on each system |
| `cmake/StarbenchPackaging.cmake` | installs the licence texts and the curves; with `STARBENCH_PACKAGE` sets up CPack |
| `cmake/StarbenchNotices.cmake` | the list of the software and data of other authors, and the files made from it |
| `cmake/StarbenchDeployQt.cmake` | copies Qt into the package with Qt's deployment support |
| `cmake/StarbenchDeployQtCross.cmake` | copies Qt and MinGW's run-time libraries into a Windows package made on Linux, where `windeployqt` does not run |
| `cmake/StarbenchPackageFinish.cmake` | the last install step: removes the system's ICU from an MSVC package, checks the files, adds ICU to the notices, signs the bundle on macOS |
| `cmake/StarbenchPackageSource.cmake` | the sentences in the notices that say where the sources of the package are |
| `cmake/StarbenchThirdPartySources.cmake` | makes the archive of the sources of the libraries that the build downloaded and compiled into the programs |
| `cmake/StarbenchQtCredits.cmake` | makes the acknowledgements of two libraries in Qt, after a check that the notices of the code in Qt list both |
| `cmake/StarbenchDebian.cmake` | the Debian package |
| `cmake/StarbenchReleaseCheck.cmake` | compares a release tag with the version and `CHANGELOG.md` |
| `packaging/smoke-test.sh` | the test of a finished package |
| `packaging/make-appimage.sh` | the AppImage, made from the Linux package |
| `packaging/build-qt-core.sh` | builds a Qt Core from its source, which the smoke test puts into a copy of the package |
| `packaging/fetch-qt-sources.sh`, `packaging/qt-sources.sha256` | the script downloads the source archives of the Qt modules in the packages and compares them with the SHA-256 sums in the list |
| `packaging/compliance.py` | checks the inventory of the data, the files of the project, the gathered sources, an unpacked package and the files for a draft release, see [Offline checks before publication](../licensing.md#offline-checks-before-publication) and [Releases](../licensing.md#releases) |
| `packaging/verify_release.py` | checks the files of a release against its tag, see [Verifying downloaded releases](../licensing.md#verifying-downloaded-releases) |
| `packaging/artifact_retention.py` | limits the days the package workflow keeps a package to those left for its sources, and checks after the upload that the package expires before its sources, see [Sources](../licensing.md#sources) |
| `packaging/licenses/` | licence texts and notices of software and data of other authors; `packaging/licenses/qt/` those of the code of other authors in Qt |
| `packaging/icons/` | the drawings of the icon and the images made from them |

## Packages

A package like the downloads is made with `STARBENCH_PACKAGE=ON`, which needs Qt 6.10 or newer
(the program itself builds with Qt 6.4) and copies Qt's libraries and plugins into the package;
use Qt's own binaries (from the Qt installer or aqtinstall), as continuous integration does. A
distribution's Qt also works for a local try with `-DQT_DEPLOY_USE_PATCHELF=ON` and `patchelf`
installed, but such a package only runs on systems like the one it was made on.
The configuration stops when Qt is another release than the one the notices of a package are written
for, unless `STARBENCH_PACKAGE_ANY_QT=ON` is set, see
[Checks while a package is made](#checks-while-a-package-is-made).

```sh
cmake --preset release -DSTARBENCH_PACKAGE=ON -DSTARBENCH_BUILD_TESTS=OFF \
  -DSTARBENCH_WITH_PYTHON=OFF -DCMAKE_PREFIX_PATH=<Qt prefix>
cmake --build --preset release
cpack --config build/release/CPackConfig.cmake -B build/release/out
bash packaging/smoke-test.sh build/release/out/starbench-*.tar.gz build/smoke <version>
```

The smoke test unpacks the package into the given directory and runs the programs there: both with
`--version`, `starbench-cli processes`, and `starbench --self-test` on Qt's offscreen platform.
Their environment holds only what they need to start, such as `HOME`, `PATH` and the folders for
settings and temporary files. The test checks that Qt and its plugins come from the package, and
that a copy whose Qt Core was replaced starts. Continuous integration builds the libraries from
source for packages (the `STARBENCH_FETCH_*` options), so that a package does not depend on
libraries of the machine that made it.

With `STARBENCH_PACKAGE=ON` the install rules and CPack make a package of both programs; on a
push to `develop` or `main`, continuous integration makes one per system after the tests have
passed, and on Linux an AppImage from it as well. It smoke-tests each
(`packaging/smoke-test.sh`) and keeps it as an artifact of the run. A
release makes the packages anew. The packages are not signed (macOS: an ad-hoc signature only) and
are not installers.

CPack names a package `starbench-<version>-<system>-<architecture>`. A generator with several
configurations needs `--config Release` for the build and `-C Release` for `cpack`.

What a package holds:

- **Layout.** Linux: a `.tar.gz` with `bin/` (the programs and `qt.conf`), `lib/` (Qt and ICU)
  and `plugins/`; the programs find `lib/` through an `RPATH` of `$ORIGIN/../lib` (a DT_RPATH,
  which also applies to the libraries those load); `share/` holds the desktop file and the icon
  as every installation on Linux does (see Icon below). Windows: a `.zip` with the programs,
  Qt's DLLs and `plugins/` side by side. MSVC builds use the system installation of the Visual
  C++ runtime and include `README-WINDOWS.txt` with installation instructions. macOS: a `.dmg` with
  `Starbench.app` (bundle identifier, version, icon, high-resolution flag; minimum macOS 13.3),
  Qt's frameworks inside and `starbench-cli` next to the program in `Contents/MacOS`. Every package
  holds `LICENSE.txt`,
  `AUTHORS.txt`, `THIRD-PARTY-NOTICES.txt` and `licenses/`.
- **Curves.** Every package holds the folder `data/curves/` of the repository, that is the basic
  subset of the Siril SPCC database, the Starbench mono profiles and the table of cameras: in
  `share/starbench/curves/`, on macOS in `Contents/Resources/curves/` of the bundle, see
  [Licensing](../licensing.md#curves-of-cameras-and-filters).
- **Qt.** `cmake/StarbenchDeployQt.cmake` uses Qt's deployment support
  (`qt_generate_deploy_script`): the generic tool on Linux, which copies only Qt's and ICU's
  libraries and leaves every other library to the system, `windeployqt` on Windows and `macdeployqt`
  on macOS. It needs Qt 6.10 or newer (for the choice of plugins) and a shared Qt; the program
  itself still builds with Qt 6.4. The packages carry Qt's platform plugins for the desktop and the
  offscreen platform, which `--self-test` uses in the smoke test. Which modules of Qt a package
  holds is described in [Licensing](../licensing.md#packages).
- **Qt's German texts.** For the standard buttons of the German program a package carries one file of
  Qt's module qttranslations, `qtbase_de.qm`, unchanged: in `translations/`, on macOS in
  `Contents/Resources/translations/` of the bundle. It is copied only when
  `packaging/qt-sources.sha256` lists the source archive of the module. Without that line the
  configuration warns, the package leaves the file out and the buttons stay English.
- **Notices.** `cmake/StarbenchNotices.cmake` holds the one list of the software and data of other
  authors in a build, made at configure time from what the build used: among others Qt's version and
  where its source is, the font, every library with its version (and commit, where the build
  downloaded it), what it is used for, its licence and where its source is, the reference spectra,
  the run-time libraries a package carries and the Gaia data, which are not part of it. Each entry
  names its licence texts, if it has any of its own; they are files of the repository: the
  libraries' texts are kept in `packaging/licenses/<library>/` as their releases carry them, and the
  configuration stops when a downloaded library's own text differs from that copy. From the list the
  build writes `notices/THIRD-PARTY-NOTICES.txt` in its build folder and `notices/notices_data.cpp`,
  a table of bytes compiled into the engine (with `LICENSE`, `AUTHORS` and the copyright line of the
  top-level `CMakeLists.txt`) that `starbench/notices.h` reads; `cmake/StarbenchPackaging.cmake`
  writes the package's `THIRD-PARTY-NOTICES.txt` from the same list with a header of its own and
  installs the texts that a package carries in `licenses/` instead of the notices. The graphical
  program's Help › Licences and `starbench-cli licences` show the table, so a program shows exactly
  the notices of the build it came from; `notices_test.cpp` and `about_dialog_test.cpp` compare the
  table with the file the build wrote and Starbench's licence with `LICENSE`. At install time
  `cmake/StarbenchPackageFinish.cmake` adds the ICU version that was copied (which the programs'
  table therefore does not list), and signs the macOS bundle.
- **Linux minimum.** The Linux package is built on Ubuntu 22.04 with GCC 12, so it needs glibc
  2.35 and the C++ library of GCC 12 or newer; Qt's binaries of 6.10 need glibc 2.34.
- **Not in a package.** The Python interface, the tests, external tools and their models, the
  Vulkan loader and the graphics driver.

## Checks while a package is made

The configuration stops, among other cases, when

- Qt is older than 6.10 or is a static build;
- Qt is another release than the one in `packaging/licenses/qt/THIRD-PARTY-CODE-IN-QT.txt`, or
  `packaging/qt-sources.sha256` names another one. With `STARBENCH_PACKAGE_ANY_QT=ON` the first
  is a warning and the second is not checked;
- `packaging/qt-sources.sha256` lists the source archive of qttranslations and the Qt has no
  `qtbase_de.qm`; with `STARBENCH_PACKAGE_ANY_QT=ON` this is a warning too;
- a licence text that the notices name is missing;
- a run-time library of MinGW that the package needs is not found.

It warns, among other cases, when the sources have changes that are not committed, and when a library
is used from the build machine instead of being built with the project.

The last install step (`cmake/StarbenchPackageFinish.cmake`) runs after every file is in place. No
package is made when

- the folder with the notices of the code in Qt is missing or empty;
- a Qt library, a plugin or a translation belongs to a module the step does not know, or the modules
  found are not the ones the notices name;
- a package made with MSVC holds a DLL whose name does not begin with `q`, or an installer, or a
  program other than the two of Starbench. An `icuuc.dll` beside the programs that is the same file
  as the one in the System32 folder of the build machine is removed before this check, since
  `windeployqt` can copy it from there;
- on Linux, the licence text for the ICU in the package fails its check: for ICU 73.2 the copy in
  `packaging/licenses/ICU-73.2.txt` has another SHA-256 sum than the step expects, for any other
  version the text of its major release cannot be downloaded, is too short or does not name
  Unicode, Inc. (see [Licensing](../licensing.md#packages));
- on macOS, `codesign` fails or the signature does not verify.

The step writes the list of the Qt files it found to `package/qt-files.txt` in the build folder.

`packaging/smoke-test.sh` takes the package, an empty folder and the expected version. It runs in Bash
on all three systems. Its checks, beside those named under [Packages](#packages):

- `starbench-cli processes` runs.
- On Linux, `ldd` and the dynamic loader's own report show that no Qt or ICU library comes from
  outside the package.
- The program finds Qt's German translation in the package, if the package has one.
- A copy of the package starts with its Qt Core replaced. On Linux the replacement is the file in
  `STARBENCH_TEST_CORE`, if that is set; `packaging/build-qt-core.sh` builds one. Without it, and on
  the other systems, the replacement is the same library with other metadata.
- On macOS, the signature of the bundle verifies.
- For an AppImage, the source archives of its launcher, which it holds, have the SHA-256 sums listed
  beside them, the licence text of libfuse, the start script and the icon are there, the desktop
  file is valid, and both programs start through the launcher too, without FUSE.

The tests `packaging.*` need no package. They check the files that packages and releases are made
from, see [Testing](testing.md#packaging-and-documentation).

## Sources and the Qt release

`cmake --build <build folder> --target starbench_third_party_sources` makes one archive of the
sources of the libraries that the build downloaded and compiled into the programs. The target
exists with `STARBENCH_PACKAGE=ON` when the build downloaded at least one of them, and needs GNU tar
and xz. The files in the archive are dated by the last commit of Starbench, or by
`SOURCE_DATE_EPOCH` if that is set. Made again from the same sources at the same commit of
Starbench, and with the same `SOURCE_DATE_EPOCH` if one is set, the archive is the same byte for
byte.

Three options tell the notices where the sources are: `STARBENCH_PACKAGE_SOURCE`,
`STARBENCH_PACKAGE_THIRD_PARTY_SOURCE` and `STARBENCH_PACKAGE_QT_SOURCE`. The package workflow sets
them. `cmake/StarbenchPackageSource.cmake` makes the sentences for all three, and the test
`packaging.package_source` checks what they say with and without these options. The third stands in the
entry of Qt.

The Qt release of the packages stands in three places: `QT_VERSION` in
`.github/workflows/package.yml`, `packaging/qt-sources.sha256` and
`packaging/licenses/qt/THIRD-PARTY-CODE-IN-QT.txt`, which `packaging/licenses/qt/generate.py` writes.
The test `packaging.qt_licences` fails when they differ.

`packaging/glslang-notices.py <source>` collects the copyright lines in a source folder of glslang
and compares them with `packaging/licenses/glslang/COPYRIGHT.txt`. The package workflow runs it on
the sources that the build downloaded. With `--write` the script writes the file anew; the steps
before that are described in [Licensing](../licensing.md#releases).

## AppImage

On Linux x86_64, build the additional AppImage from the CPack tarball. Use fresh work
directories without spaces. Install GCC, Make, Autoconf, Automake, Libtool, pkg-config,
Meson, Ninja, patch, curl, the zlib development headers, squashfs-tools and desktop-file-utils.
The script downloads and verifies three launcher source archives and writes the AppImage
next to the tarball. For an offline build, pass a directory containing those archives as
the third argument. See [the launcher sources](../licensing.md#linux-appimage).

```sh
bash packaging/make-appimage.sh build/release/out/starbench-*-linux-x86_64.tar.gz build/appimage
bash packaging/smoke-test.sh build/release/out/starbench-*.AppImage build/smoke-image <version>
```

The archives and their check sums are listed in `packaging/appimage/sources.sha256`, and
`packaging/appimage/build-runtime.sh` builds the launcher from them. The command line program in the
AppImage starts with `--cli` as the first argument.

## Debian package

With `STARBENCH_DEB=ON` (Linux only, not together with `STARBENCH_PACKAGE`) CPack makes a Debian
package for Ubuntu 26.04 or newer from the ordinary installation under `/usr`, linked against the
distribution's Qt and libraries (`cmake/StarbenchDebian.cmake`). `dpkg-shlibdeps` finds the
dependencies on libraries; the Vulkan loader, which volk opens at run time, is named by hand, a
Vulkan driver, Qt's Wayland plugin and Qt's translations are recommended, Python with numpy suggested
for scripts. The programs of such a build do not name its source folder (the curves are looked for under
`/usr/share/starbench/curves` only). `/usr/share/doc/starbench` holds `LICENSE.txt`, `AUTHORS.txt`,
`licenses/`, `copyright` (the list of the software of other authors with its licences),
`THIRD-PARTY-NOTICES.txt` of the build with the licence texts, the upstream changelog and a Debian
one, both compressed reproducibly.

A Debian package for Ubuntu 26.04 or newer is made with `STARBENCH_DEB=ON`. It installs under
`/usr` and uses Qt and the libraries of the distribution; a library that is not installed, or too
old, is built from source and linked into the programs. Build it on the oldest release it is for,
and give the maintainer that the package names:

```sh
cmake -S . -B build/deb -G Ninja -DCMAKE_BUILD_TYPE=Release -DSTARBENCH_DEB=ON \
  -DSTARBENCH_BUILD_TESTS=OFF -DSTARBENCH_WITH_PYTHON=OFF \
  "-DSTARBENCH_DEB_MAINTAINER=Name <e-mail address>"
cmake --build build/deb
cpack --config build/deb/CPackConfig.cmake -B build/deb/out
sudo apt install ./build/deb/out/starbench_*.deb
```

The libraries it uses are listed at the head of `cmake/StarbenchDebian.cmake`. The Python
interface is not part of the package; scripts in the program run in the system's Python
(`python3` and `python3-numpy`, which the package suggests).

The maintainer is given in the form `Name <e-mail address>`; the configuration stops without one, and
with a prefix other than `/usr`. `STARBENCH_DEB_RELEASE` is the number after the version, 1 by
default. The date in the changelog of the package is that of the last commit, or
`SOURCE_DATE_EPOCH`.

## Windows build with MinGW

The Windows programs can also be built on Linux, with MinGW-w64 (the posix thread model) and Qt
for Windows built with MinGW next to the Linux Qt of the same version; the head of
`cmake/toolchains/mingw-w64.cmake` says where each is looked for. The preset `windows-mingw` builds
the engine, both programs and the tests, without the Python interface. The tests run through Wine
(`cmake/toolchains/wine-run.sh`), if it is installed, with `ctest --preset windows-mingw`.
The preset `windows-mingw-package` builds the libraries from source and makes the package:

```sh
cmake --preset windows-mingw-package
cmake --build --preset windows-mingw-package
cpack --config build/windows-mingw-package/CPackConfig.cmake -B build/windows-mingw-package/out
```

The package also holds run-time libraries of MinGW, and the configuration warns about them. What a
package made with MinGW is for is described in
[Licensing](../licensing.md#packages-made-with-mingw).

A package carries the Qt release its notices were written for (see
[Licensing](../licensing.md#code-of-third-parties-in-qt)), and the configuration stops with another
one. To try the program with the Qt that is installed, add `-DSTARBENCH_PACKAGE_ANY_QT=ON` to the
first command; with another Qt release the configuration then warns not to publish the package.

The Qt for Windows is given with `-DSTARBENCH_MINGW_QT=<path>`, otherwise it is looked for in
`~/Qt/<version>/mingw_64`. The Qt of Linux is found through `qtpaths` or given with
`-DQT_HOST_PATH=<path>`.

## Icon

The icon shows the brightness profile of a star: a bell curve on a baseline with the star as a
point of light on its peak. The drawings are in `packaging/icons`: `icon.svg` on a grid of
1024, `icon-macos.svg` in the grid of macOS, and drawings of their own for 16, 20, 24 and 32
pixels (`icon-<size>.svg`), in which the baseline lies on two whole rows of pixels and the star is
a sharp dot, with a narrower bell so that the baseline shows beside it. `generate.py` there
renders them with Inkscape and writes the committed images: `png/starbench-<size>.png` (16 to
512), `starbench.ico` and `Starbench.icns`; it writes the two containers itself, and the path data
of the mark and the logo for the program (`app/src/branding_drawing.cpp`, see [GUI](gui.md)).
The program carries the PNGs as a resource and makes its window
icon from them (`program_icon()` in `style.h`), on macOS leaving the Dock to the bundle's icon;
`starbench.exe` carries the `.ico` as a resource (`app/windows/starbench.rc.in`, for the Microsoft
resource compiler and windres alike); `Starbench.app` has the `.icns` in `Contents/Resources`,
named by `CFBundleIconFile`; on Linux the install rules put
`app/linux/org.starbench_astro.starbench.desktop` into `share/applications` and the icon under
that name into `share/icons/hicolor` (the PNGs of 16, 24, 32, 48, 64, 128, 256 and 512 pixels and
`icon.svg` as the scalable one),
and the program gives the same name to Qt (`setDesktopFileName`), by which Wayland compositors
find the icon. `program_icon_test.cpp` compares the window icon, the `.ico` and the `.icns` with
the committed images, and `app.desktop_file` checks the desktop file where desktop-file-validate
is installed.

`python3 packaging/icons/generate.py` needs Inkscape 1.x and Pillow. With `--drawing` it writes only
`app/src/branding_drawing.cpp`.

## Continuous integration

| Workflow | When it runs | What it does |
|---|---|---|
| `.github/workflows/ci.yml` | a push to `develop` or `main`, a pull request | builds and tests on Ubuntu 24.04 and Windows, then calls the package workflow for a push; builds everything as Release |
| `.github/workflows/macos.yml` | a push to `develop` or `main`, a pull request | builds and tests on macOS, then calls the package workflow for a push |
| `.github/workflows/ci-platform.yml` | called by CI and macOS for each system | builds the test binaries and runs them in a separate job on the same platform |
| `.github/workflows/retry-macos.yml` | after the macOS or the Release workflow finishes | retries a macOS job if GitHub could not assign a runner |
| `.github/workflows/package.yml` | called by CI, macOS and Release | gathers the sources, then makes and smoke-tests the packages of the caller's systems, and the AppImage |
| `.github/workflows/release.yml` | a tag `v<major>.<minor>.<patch>` | checks the tag, waits for passed runs of `ci.yml` and `macos.yml` on the commit, makes the packages anew and drafts the release |

On a push to `develop` or `main`, these workflows make a package for each system whose tests passed.
A pull request is only built and tested: the update check on the Nightly channel reads the newest 100
artifacts of the repository, and packages of pull requests would push those of `develop` out of that
list. The log of failed tests is kept for 7 days in both cases.

Each Test job starts after its own Build job. The Actions cache transfers the binaries and
generated test files for that run, platform and build attempt. A retry of Test reuses the
same build. A small job deletes the entry once the tests have passed, since all caches of the
repository together may take 10 GB. If the entry is gone, Test builds the files again itself.

GitHub controls how long a job waits for a hosted runner. The retry workflow on the default
branch checks for GitHub's runner allocation error before requesting another attempt of
the missed macOS job and its dependants. It stops after three attempts in total. Only this
workflow and the jobs that delete the saved builds need Actions write access. None of them
checks out the code.

GitHub fails a run whose job got no runner, even if the job may fail (`continue-on-error`). macOS
therefore has a workflow of its own: without a runner that one fails and there is no package for
macOS, while CI passes. A release still needs a passed run of both. The Nightly check takes
the packages for macOS only from `macos.yml`, whose run numbers are its own.

Linux first. Windows and macOS are built and tested in continuous integration, and macOS is built
CPU-only. The tests there build RelWithDebInfo (the `ci` preset) with warnings as errors; a
further job builds everything on Ubuntu as Release, the default build type, with warnings as
errors as well, since GCC gives some warnings (`-Wmaybe-uninitialized` above all) only at `-O3`.

The job on Ubuntu tests the graphical program and the GPU code as well, on Mesa's software driver. The
jobs on Windows and macOS build without the graphical program.

A release tag is checked with
`cmake -DTAG=v<version> -P cmake/StarbenchReleaseCheck.cmake`: the version in the top-level
`CMakeLists.txt` and a section in `CHANGELOG.md` have to agree with it. How an entry is written there
is described in [Writing the documentation](documentation.md#the-list-of-changes).

## See also

- [Building](building.md)
- [Testing](testing.md)
- [Licensing](../licensing.md)
- [Getting started](../getting-started.md)
