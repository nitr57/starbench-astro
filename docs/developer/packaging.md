<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Packaging

This page holds text moved from the former documentation and is not rewritten yet.

## Packages

<!-- MOVED FROM README.md 232-250 -->

A package like the downloads is made with `STARBENCH_PACKAGE=ON`, which needs Qt 6.10 or newer
(the program itself builds with Qt 6.4) and copies Qt's libraries and plugins into the package;
use Qt's own binaries (from the Qt installer or aqtinstall), as continuous integration does. A
distribution's Qt also works for a local try with `-DQT_DEPLOY_USE_PATCHELF=ON` and `patchelf`
installed, but such a package only runs on systems like the one it was made on.

```sh
cmake --preset release -DSTARBENCH_PACKAGE=ON -DSTARBENCH_BUILD_TESTS=OFF \
  -DSTARBENCH_WITH_PYTHON=OFF -DCMAKE_PREFIX_PATH=<Qt prefix>
cmake --build --preset release
cpack --config build/release/CPackConfig.cmake -B build/release/out
bash packaging/smoke-test.sh build/release/out/starbench-*.tar.gz build/smoke <version>
```

The smoke test unpacks the package into the given directory, runs both programs there in an
empty environment (`--version`, and `--self-test` on Qt's offscreen platform) and checks that Qt
and its plugins come from the package. Continuous integration builds the libraries from source
for packages (the `STARBENCH_FETCH_*` options), so that a package does not depend on libraries of
the machine that made it.

<!-- MOVED FROM docs/architecture.md 15074-15148 -->

With `STARBENCH_PACKAGE=ON` the install rules and CPack make a package of both
programs; continuous integration makes one per system after the tests have passed, smoke-tests it
(`packaging/smoke-test.sh`) and keeps it as an artifact of the run. The packages are not signed
(macOS: an ad-hoc signature only) and are not installers.

With `STARBENCH_DEB=ON` (Linux only, not together with `STARBENCH_PACKAGE`) CPack makes a Debian
package for Ubuntu 26.04 or newer from the ordinary installation under `/usr`, linked against the
distribution's Qt and libraries (`cmake/StarbenchDebian.cmake`). `dpkg-shlibdeps` finds the
dependencies on libraries; the Vulkan loader, which volk opens at run time, is named by hand, a
Vulkan driver and Qt's Wayland plugin are recommended, Python with numpy suggested for scripts.
The programs of such a build do not name its source folder (the curves are looked for under
`/usr/share/starbench/curves` only). `/usr/share/doc/starbench` holds `copyright` (the list of
the software of other authors with its licences), `THIRD-PARTY-NOTICES.txt` of the build with
the licence texts, the upstream changelog and a Debian one, both compressed reproducibly.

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
- **Qt.** `cmake/StarbenchDeployQt.cmake` uses Qt's deployment support
  (`qt_generate_deploy_script`): the generic tool on Linux, which copies only Qt's and ICU's
  libraries and leaves every other library to the system, `windeployqt` on Windows and
  `macdeployqt` on macOS. It needs Qt 6.10 or newer (for the choice of plugins) and a shared Qt;
  the program itself still builds with Qt 6.4. The packages carry Qt's platform plugins for the
  desktop and the offscreen platform, which `--self-test` uses in the smoke test, but no
  translations of Qt.
- **Notices.** `cmake/StarbenchNotices.cmake` holds the one list of the software and data of
  other authors in a build, made at configure time from what the build used: Qt's version and
  where its source is, the font, every library with its version (and commit, where the build
  downloaded it), what it is used for, its licence and where its source is, the reference
  spectra, the run-time libraries a package carries and the Gaia data, which are not part of
  it. Each entry names its licence texts, which are files of the repository: the libraries'
  texts are kept in `packaging/licenses/<library>/` as their releases carry them, and the
  configuration stops when a downloaded library's own text differs from that copy. From the list
  the build writes `notices/THIRD-PARTY-NOTICES.txt` in its build folder and
  `notices/notices_data.cpp`, a table of bytes compiled into the engine (with `LICENSE`, `AUTHORS`
  and the copyright line of the top-level `CMakeLists.txt`) that `starbench/notices.h` reads;
  `cmake/StarbenchPackaging.cmake` writes the package's `THIRD-PARTY-NOTICES.txt` from the same
  list with a header of its own and installs the texts that a package carries in `licenses/`
  instead of the notices. The graphical program's Help › Licences and `starbench-cli licences`
  show the table, so a program shows exactly the notices of the build it came from;
  `notices_test.cpp` and `about_dialog_test.cpp` compare the table with the file the build wrote
  and Starbench's licence with `LICENSE`. At install time `cmake/StarbenchPackageFinish.cmake`
  adds the ICU version that was copied (which the programs' table therefore does not list), and
  signs the macOS bundle.
- **Icon.** The application icon is the brightness profile of a star, a bell curve on a baseline
  with the star as a point of light on its peak, in teal on a dark tile; its colours are its own and
  not the accent of the interface. The drawings are in `packaging/icons`: `icon.svg` on a grid of
  1024, `icon-macos.svg` in the grid of macOS, and drawings of their own for 16, 20, 24 and 32
  pixels (`icon-<size>.svg`), in which the baseline lies on two whole rows of pixels and the star is
  a sharp dot, with a narrower bell so that the baseline shows beside it. `generate.py` there
  renders them with Inkscape and writes the committed images: `png/starbench-<size>.png` (16 to
  512), `starbench.ico` and `Starbench.icns`; it writes the two containers itself, and the path data
  of the mark and the logo for the program (`app/src/branding_drawing.cpp`, see Identity above). A
  second run writes the same bytes. The program carries the PNGs as a resource and makes its window
  icon from them (`program_icon()` in `style.h`), on macOS leaving the Dock to the bundle's icon;
  `starbench.exe` carries the `.ico` as a resource (`app/windows/starbench.rc.in`, for the Microsoft
  resource compiler and windres alike); `Starbench.app` has the `.icns` in `Contents/Resources`,
  named by `CFBundleIconFile`; on Linux the install rules put
  `app/linux/org.starbench_astro.starbench.desktop` into `share/applications` and the icon under
  that name into `share/icons/hicolor` (the PNGs from 16 to 512 and `icon.svg` as the scalable one),
  and the program gives the same name to Qt (`setDesktopFileName`), by which Wayland compositors
  find the icon. `program_icon_test.cpp` compares the window icon, the `.ico` and the `.icns` with
  the committed images, and `app.desktop_file` checks the desktop file where desktop-file-validate
  is installed.
- **Linux minimum.** The Linux package is built on Ubuntu 22.04 with GCC 12, so it needs glibc
  2.35 and the C++ library of GCC 12 or newer; Qt's binaries of 6.10 need glibc 2.34.
- **Not in a package.** The Python interface, the tests, external tools and their models, the
  Vulkan loader and the graphics driver.

## AppImage

<!-- MOVED FROM README.md 252-262 -->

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

## Debian package

<!-- MOVED FROM README.md 264-280 -->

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

## Windows build with MinGW

<!-- MOVED FROM README.md 282-296 -->

The Windows programs can also be built on Linux, with MinGW-w64 (the posix thread model) and Qt
for Windows built with MinGW next to the Linux Qt of the same version; the head of
`cmake/toolchains/mingw-w64.cmake` says where each is looked for. The preset `windows-mingw`
builds everything and runs the tests through Wine, if it is installed; the preset
`windows-mingw-package` builds the libraries from source and makes the package:

```sh
cmake --preset windows-mingw-package
cmake --build --preset windows-mingw-package
cpack --config build/windows-mingw-package/CPackConfig.cmake -B build/windows-mingw-package/out
```

A package carries the Qt release its notices were written for (`docs/licensing.md`, "Releases"),
and the configuration stops with another one. To try the program with the Qt that is installed,
add `-DSTARBENCH_PACKAGE_ANY_QT=ON` to the first command; such a package is not for publishing.

## Platforms

<!-- MOVED FROM docs/architecture.md 15067-15070 -->

Linux first. Windows and macOS are built and tested in continuous integration, and macOS is built
CPU-only. The tests there build RelWithDebInfo (the `ci` preset) with warnings as errors; a
further job builds everything on Ubuntu as Release, the default build type, with warnings as
errors as well, since GCC gives some warnings (`-Wmaybe-uninitialized` above all) only at `-O3`.
