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

## What it is meant to become

Starbench is a workbench for processing deep-sky images, from the linear stack to the finished picture:

- **Processes in floating windows**, several open at once, each with a live preview. Every process
  names the image and layer it will act on. Process windows float above the main window as
  windows of their own, also on a second screen, and open where the window of their process was
  last; minimised (the button on their bar, a double click on it, or Ctrl+M) they lie on the
  workspace, and restored they float again where they were. The panels and tool bars float out
  as well. Image windows snap to each other and to the edges while you move or resize them (hold
  Shift to place them freely); process windows lie wherever you put them. Minimised windows
  always stay in front of the images. Several
  minimised windows can be selected, by Ctrl+click or a rubber band, to be moved, restored or
  closed together.
- **A history per image.** Every step is recorded and can be revisited; a sequence of steps can be
  saved as a process icon and applied to other images.
- **Layers, selections and retouching tools**, so the finishing work does not need a second program.
- **Images with names of their own, and copies in a moment.** Drag an image's name tab onto the
  workspace to try something on a copy that shares the original's pixels.
- **Easy to learn.** A workflow panel shows the next pending step for the active image, and process
  windows open with a few controls and the rest folded away.
- **GPU speed** where it helps, with a CPU implementation of every process as the reference.
- **Python scripts**, a command line and the same engine underneath all of them.
- **Bridges to other tools** (GraXpert, StarNet, DeepSNR, Siril, RC-Astro) that run them as separate
  programs. An open interface for ONNX models is planned. Starbench does not currently load
  ONNX models. Third-party tools and models are never bundled.
- **Its own calibration, registration and stacking**: masters from raw frames, calibrated lights,
  frames registered by their stars, frames normalised locally to a reference so that their
  gradients match, and stacks with rejection; or Calibration, Cosmetic Correction, Debayer,
  Star Alignment, Local Normalisation and Integration one by one, first in the list of
  processes, and Drizzle Integration for undersampled frames and raw colour frames. Frame Review,
  at the head of that list, looks through the frames quickly before they are stacked.
- **Channels**: colour images from red, green and blue or narrowband stacks, with presets for
  the usual palettes and the lightness of a luminance stack, or from the components of HSV, HSI,
  CIE XYZ, CIE L\*a\*b\* or CIE L\*c\*h\*; colour images split into channels or into those
  components, or their luminance extracted (File › Channels, and the group Channels
  of the tool panel).

## Platforms

Linux first. Continuous integration also builds and tests Starbench on Windows and macOS.
On macOS Starbench runs on the CPU only.

## Downloads

There are no releases yet. A release will be on the repository's Releases page with the packages
of the three systems, `SHA256SUMS` with their checksums, and the sources of the libraries
compiled into the programs and of the Qt modules in the packages
([details](docs/licensing.md#sources)). Between releases, CI creates artifacts only when
the project version in `CMakeLists.txt` changes. It publishes `starbench-sources` first.
It contains the exact Starbench source, the sources of the libraries compiled into it,
the Qt archives and their checksums. Packages
are available for up to 30 days and expire before their sources. In Actions, choose a
successful CI run that changed the version on `develop` and download the files under
Artifacts (sign-in required). Avoid builds from unreviewed pull requests.

Use **Help › Check for Updates** for a one-time check. In **Edit › Settings › Updates**,
choose **Stable** (the default, published GitHub releases) or **Nightly** (the latest
available package from a successful CI push to `develop`). There is no fixed nightly schedule.
Two builds can share a version number, so Nightly packages also compare CI run numbers.
Other builds use the build date when checking for Nightlies.

On first start, choose the channel (**Stable** is preselected) and whether to
[check on startup](docs/privacy.md#update-checks). **Only Manually** or closing the
dialog saves the channel and leaves automatic checks off. When enabled, Starbench checks
once per normal desktop start and shows each new update once.
The popup opens the release or CI run in your browser on request. Download and install
the package yourself using the instructions below.

- `starbench-<version>-linux-x86_64.AppImage` is a single executable file. Make it executable
  and start it as shown below. Add `--cli` before any command-line arguments to run the CLI.
- `starbench-<version>-linux-x86_64.tar.gz`: unpack it anywhere and start `bin/starbench`, or
  `bin/starbench-cli` for the command line. `share/` holds the entry for the application menus
  (`applications/org.starbench_astro.starbench.desktop`) and the icon (`icons/hicolor`); to see
  Starbench in the menus, copy both into `~/.local/share` and put `bin` on the `PATH`.
- `starbench-<version>-windows-x86_64.zip`: unpack it (Extract All) and start `starbench.exe`, or
  `starbench-cli.exe` for the command line. If Windows reports a missing MSVCP140 or VCRUNTIME140
  DLL, follow `README-WINDOWS.txt` in the ZIP to install or update the runtime.
- `starbench-<version>-macos-arm64.dmg`: open it and drag Starbench into Applications. The
  command-line program is inside the application, at
  `/Applications/Starbench.app/Contents/MacOS/starbench-cli`.

For example, in the directory containing the downloaded AppImage (adjust the version):

```sh
chmod +x starbench-0.2.0-linux-x86_64.AppImage
./starbench-0.2.0-linux-x86_64.AppImage
./starbench-0.2.0-linux-x86_64.AppImage --cli --version
```

If FUSE is unavailable, add `--appimage-extract-and-run` as the first argument. To keep
an editable copy, run with `--appimage-extract` in an empty directory and start
`./squashfs-root/AppRun`. The two Linux downloads contain the same programs and Qt libraries.

A package holds the programs, the Qt libraries they use, the licence (`LICENSE.txt`) and
`THIRD-PARTY-NOTICES.txt`, which names every piece of software of other authors in the package
with its licence and where its source is, the licence texts in `licenses/` (those of the code of
other authors inside Qt in `licenses/qt/`), and the measured spectra the colour calibration uses
(CC BY 4.0, attribution in `licenses/reference-spectra.txt`). External tools and their models
are never part of a package. `starbench --self-test` checks an unpacked package: it starts the
graphical system, creates the main window and says whether that worked, without reading or
changing your settings.

The packages are not signed, so the system warns before the first start:

- **Windows**: SmartScreen says "Windows protected your PC". Choose "More info", then "Run
  anyway".
- **macOS**: Gatekeeper refuses to open the program because Apple cannot check it for malicious
  software. Open System Settings › Privacy & Security, where the message about Starbench has an
  "Open Anyway" button, and confirm. Up to macOS 14, Control-clicking the program in Finder and
  choosing Open does the same. Alternatively, `xattr -dr com.apple.quarantine
  /Applications/Starbench.app` in Terminal removes the download mark.
- **Linux**: no warning; if the file manager does not start the program, start it from a
  terminal.

What each package needs from the system:

- **Linux**: x86_64 with glibc 2.35 and the C++ library of GCC 12 or newer, for example Ubuntu
  22.04, Debian 12, Fedora 36 or newer. The package is built on Ubuntu 22.04 for that reason. The
  graphical program also needs the libraries every desktop has: OpenGL and EGL, fontconfig,
  xkbcommon and, on X11, XCB with xcb-cursor (`libxcb-cursor0` on Debian and Ubuntu, not always
  installed), or Wayland. The AppImage launcher also uses the system zlib and, for a
  mounted launch, FUSE with `fusermount3` or `fusermount`.
- **Windows**: 64-bit Windows 10 or 11 on x86_64. Both programs need the current
  [Microsoft Visual C++ v14 Redistributable (x64)][vc-runtime].
  Install it separately if needed. You can transfer the installer to an offline PC.
- **macOS**: macOS 13.3 or newer on Apple silicon (arm64); there is no package for Intel Macs. The
  macOS package runs on the CPU only.
- **GPU support** (Windows and Linux) uses the system's Vulkan 1.2 driver, which comes with the
  graphics driver on Windows and with Mesa (`mesa-vulkan-drivers`) or the vendor's driver on Linux.
  Without one, Starbench runs on the CPU.

[vc-runtime]: https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist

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

FITS support is always built in. XISF, TIFF and camera raw support are built by default. Their
libraries (libXISF, libtiff, LibRaw, zlib and zstd) are used when they are installed; otherwise they
are downloaded at configure time, which needs git and network access, and built with the project. To
leave a format out, set `STARBENCH_WITH_XISF`, `STARBENCH_WITH_TIFF` or `STARBENCH_WITH_RAW` to
`OFF`, for example `cmake --preset dev -DSTARBENCH_WITH_TIFF=OFF`. The options
`STARBENCH_FETCH_XISF`, `STARBENCH_FETCH_TIFF`, `STARBENCH_FETCH_RAW`, `STARBENCH_FETCH_ZLIB` and
`STARBENCH_FETCH_ZSTD` (all `OFF` by default) build the respective library from source even when it
is installed. zlib is needed without those formats too: the star catalogue undoes the gzip of the
files of Gaia DR3 with it.
Exporting PNG and JPEG files is always built, with libpng (1.6 or newer) and libjpeg-turbo, used
when installed and otherwise downloaded in the same way; `STARBENCH_FETCH_PNG` and
`STARBENCH_FETCH_JPEG` build them from source even when they are installed. An installed libjpeg
that is not libjpeg-turbo is not taken.

GPU support is built by default except on macOS; `STARBENCH_WITH_VULKAN=OFF` leaves it out. It
needs the Vulkan headers (1.3.272 or newer) and glslang (14.0.0 or newer), which are used when
installed and otherwise downloaded and built like the format libraries, and volk, whose source is
always compiled with the project (from an installed volk or downloaded).
`STARBENCH_FETCH_VULKAN_HEADERS`, `STARBENCH_FETCH_VOLK` and `STARBENCH_FETCH_GLSLANG` force the
download. The program does not link the Vulkan loader: it runs on machines without a graphics driver
and uses the GPU where a Vulkan 1.2 driver is installed (on Linux, for example, Mesa's
`mesa-vulkan-drivers`). The tests use the Khronos validation layer when it is installed
(`vulkan-validationlayers` on Debian and Ubuntu).

The graphical program is built by default and needs an installed Qt 6 (Core, Gui and Widgets, and
Test for its tests), which is never downloaded: from the system's packages, or from the Qt
installer with `CMAKE_PREFIX_PATH` pointing at it. `STARBENCH_WITH_APP=OFF` leaves the program
out, and without Qt the configuration stops and says so. Its translations (`app/translations`)
are compiled with Qt's Linguist tools (`qt6-tools-dev` and `qt6-l10n-tools` on Debian and
Ubuntu; the Qt installer brings them); `STARBENCH_WITH_TRANSLATIONS=OFF` builds a program that
shows English only. After a change of the texts in the source, `cmake --build <folder> --target
update_translations` brings the `.ts` files up to date, and Qt Linguist or a text editor fills
in the new translations.

The Python interface is built by default; `STARBENCH_WITH_PYTHON=OFF` leaves it out, and without
Python's development files the configuration stops and says so. It uses pybind11 (3.0 or newer),
the installed one if there is one, otherwise a pinned release that is downloaded;
`STARBENCH_FETCH_PYBIND11` forces the download. A different interpreter is chosen with
`-DPython_EXECUTABLE=<path>`. The Python tests need numpy and pytest in that interpreter; without
them they are reported as skipped (with `STARBENCH_REQUIRE_PYTHON_TESTS=1` in the environment, as
in continuous integration, that is an error).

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

On Linux x86_64, build the additional AppImage from the CPack tarball. Use fresh work
directories without spaces. Install GCC, Make, Autoconf, Automake, Libtool, pkg-config,
Meson, Ninja, patch, curl, the zlib development headers, squashfs-tools and desktop-file-utils.
The script downloads and verifies three launcher source archives and writes the AppImage
next to the tarball. For an offline build, pass a directory containing those archives as
the third argument. See [the launcher sources](docs/licensing.md#linux-appimage).

```sh
bash packaging/make-appimage.sh build/release/out/starbench-*-linux-x86_64.tar.gz build/appimage
bash packaging/smoke-test.sh build/release/out/starbench-*.AppImage build/smoke-image <version>
```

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

## Graphical program

To try Starbench without an image of your own, choose **Help › Tutorials** or **Start with a
tutorial** on the empty workspace. The Fundamentals picker shows how many tutorials
you have completed on this computer and marks each completed tutorial with a tick.
Choose **Continue** to return to the current exercise while its practice image is still open.
Each new tutorial starts with a simulated star field.

1. **Navigating the image** takes you from the whole field to a pair of stars and back.
   Zoom around the pointer with the wheel and drag the image to explore the nebula.
2. **Buttons on the image edge** highlights each of the four buttons at the bottom left.
   Fit the image into the workspace, inspect individual pixels, fit the window around the
   image and return to a whole ratio. Each click also reveals the keyboard shortcut.
   Right-click the name tab and choose **Duplicate**, or drag the tab onto empty workspace.
   Double-click the copy’s name tab, enter a new name and press Enter.
3. **Discover the nebula** guides you through finding a faint nebula, comparing two views,
   applying the display stretch and undoing and redoing the edit. Click the highlighted
   **Display Stretch** in the image title bar to toggle it or right-click to adjust it.
   The optional exercise explores exporting the brightened view. You can also go straight
   to **Next tutorial**.
4. **Your first process preview** lets you try a midtone setting on the simulated nebula,
   switch the preview off for comparison and apply the result as a single edit.
5. **Working with layers** uses a duplicate with Screen blending. Change its opacity and hide
   and show the copy to see how much it contributes.
6. **Understanding masks** starts with a selection around the arc. Duplicate the layer and
   turn the selection into a mask on the copy. Preview and apply Histogram Stretch to the
   copy. Hide the tint to inspect the sky. Switch the mask off to see the brightened sky,
   then on to reveal the original sky again. Show the tint, select the mask thumbnail and
   invert the mask to see the brightening move from the arc to the sky.
7. **Reading the histogram** shows how many pixels appear black as you move the black point.
   Recover the shadows and adjust the midtone, all in the display.
8. **Preprocessing and stacking** uses five simulated lights and three frames each of dark,
   bias and flat. Step through the four previews to spot sensor glow, electronic banding,
   vignetting and a dust shadow. Each preview has its own display stretch. On Masters, see
   which frames go into each master and what the program subtracts from the flats. Follow
   the marked pages through calibration, star alignment, integration and the check. Run the
   plan, read the reports and compare the stack with the first light.
   The practice window uses its own temporary folder and leaves your saved arrangement alone.
   Closing it removes the temporary files. Save the new image to keep the stack.

Switching to another image pauses the instructions. Close hides the Learn panel and leaves
your images open. The completion marks persist across restarts. The practice images and the
current step stay in this session.

`starbench [file...]` opens the files; the build puts the program into `<build>/app`. Process
windows come from the Process menu. Preview shows the result of a process without changing the
image, marked with a dashed border and the words "Preview: not applied". On a large image a
preview first follows a slider on a reduced copy of the whole image, layers and masks included,
at the preview resolution of View › Preview Resolution (Automatic, about as many pixels as the
view shows; 1/2, 1/4, 1/8; or Full); the title bar and the process window then say so ("preview
1/4 of 6000 × 4000"), and the full preview follows once the settings rest, or with Full Preview
where it would take long. Apply always computes the whole image. A process window's rows
read label, number, slider, the numbers of all rows in one column and the sliders in the next. Above
its buttons the target line names what the window acts on ("Target: M31", muted "follows the active
image"); the pin at the end of the line keeps the window on that image whichever image is active
("Target: M31 · pinned") until you release it or close the image, and the Apply button then simply
reads "Apply". The "?" button beside Reset, or F1, opens the help of the process below its
settings: its whole description and what each setting does, as text to read and copy; the button
or Escape closes it, and Help in the context menu of the tool panel (or F1 there) opens a window
with it open. A process that takes up the method, an idea or code of another free program names
it in a quiet line above its settings ("Method: Star Stretch of Seti Astro Suite Pro,
Franklin Marek"); Help › About Starbench lists them all under Acknowledgements. Every applied step
goes into the image's history: Edit › Undo (Ctrl+Z) and Redo
(Ctrl+Shift+Z) move through it, and the history panel at the right, below the layers (View ›
History, Ctrl+Shift+H), lists the steps in order, with their times when known. It marks the
current state and shows where each state is kept. Click a reachable state to restore it.
Double-click a compatible process step to open its settings or use its context menu to keep
it as a process icon. Below the history, the histogram panel (View › Histogram) always shows
the histogram of the active image as you see it, a preview
included, with a Log switch in its header, the share of clipped samples, each channel's median
and, under the pointer, the value and each channel's share there.

During a quick preview, ≈ marks an estimate across the whole field. Pointwise processes use
up to 384 × 384 samples spread across the image, independent of zoom. Processes that scale
use their reduced whole image. The full preview replaces the estimate with exact counts.
In Curves the faint histogram shows the input to the selected curve and the brighter one
shows the preview in the same colour coordinate.

The triangles in Curves and the Histogram panel switch on the same warnings for an image.
Blue marks shadows at or below 0, red marks highlights at or above 1, and magenta marks both.
Choose RGB or a single channel for the percentages and the overlay. **New only** compares
each channel to the same pixel before the preview when their dimensions and channels match.
Reduced previews compare blocks, so a small bright star may only appear in the full preview.
Warnings use the values before display stretch and leave saved images unchanged.

The Crop window draws its frame on the image while it is open and its preview is off, with the
image outside it shaded: drag inside to move it, a handle to resize it (Shift keeps the
proportions), just outside a corner to turn it (Shift in steps of 15°). The fields follow at once
without computing the image; Escape takes back a drag, then the changes made on the image; Enter
applies. Crop, Rotate and Resample say below their settings how large the result will be and how
much memory a layer of it takes.
Crop's To the Area All Frames Cover sets the rectangle to the area of a stack that every frame
covers, as Integration recorded it; for an image without that record it looks for the largest
rectangle whose pixels all hold values (the empty border of a mosaic, a border of zeros), and
says so where the border cannot be told from the picture. Apply makes it a crop like any other,
which Undo takes back.
When a crop changes the
size, the view shows each size as you last left it, and a fitted view for a size it never showed. A
preview that cannot be computed says so in the image and in the process window, with the reason.
Ctrl+P (View › Preview On or Off) switches the Preview of the process window in front on and
off, to compare before and after from the keyboard; while an image window is in front, it
switches the Preview that is on, or that of the process window opened last. The
display stretch is a switch of each image window that you set (View menu, or a click on its
cell in the bar of the image window; Ctrl+A switches it on and off; in a text field or a list
Ctrl+A selects as usual): on, the image is brightened for the screen; off, it is shown as it is.
A stretch applied to the image switches it off, so that the result is not brightened a second
time; undoing that stretch switches it on again and redoing it off again, until you set the switch
yourself. A preview is brightened like the image before the step, so that it shows what the step
changes; the preview of a stretch is shown as the stretch leaves the image, which is the picture
Apply gives. A new window starts with it off and shows the samples
as they are, except for an XISF file saved with a screen stretch (its display function, which other
programs write): its window starts with the display stretch on and shows the image as the file says
until the image changes. Saving as XISF records the display stretch the window applies, so that the
file opens as it was shown; with the display stretch off the file gets none. View › Stretch
Channels Together, on by default, brightens the colours of a colour image together, which keeps
their balance; unchecked, each colour by itself, which shows the background of an image with a
colour cast grey before colour calibration. The window's bar then reads "display stretch auto, per
channel", and a file saved so opens so again.
The window Display Stretch (View › Adjust Display Stretch, the group Stretch of the Processes
panel, or the right button on the cell) adjusts the display stretch of the active image window. It
shows the histogram of what the window shows with the transfer curve over it, and handles and
fields for black point, midtone and white point, for all channels together or for red, green and
blue each. Automatic, the default, follows the image by its statistics with Background target and
Shadow clipping (0.25 and 2.8, as before); Stronger sets 0.40 and 2.0, which brings out faint
structure and gradients. Moving a point sets the stretch by hand, starting from what automatic
showed; set by hand it stays as it is while the image changes, the bar reads "display stretch set
by hand", and a file saved as XISF opens with it again. Every change shows at once, without
computing the image. Copy To gives the display stretch to every other image window or to one of
them, and Keep as Icon keeps it as a process icon that gives it to the image it is dropped on, with
no step. Apply to the Image makes the step that gives the picture shown (Auto Stretch with the same
settings for an automatic stretch, Histogram Stretch with the points for one set by hand, each
channel by itself where they differ), which, being a stretch, switches the display stretch off; it
is refused while a selection is on, while a mask is chosen and for an image of several layers. An
undo of the step switches the display stretch on again as it was. Histogram Stretch has the option
Each channel
by itself for this, and in Python `starbench.display_stretch_settings(strong=True)` gives the
settings of Auto Stretch for the stronger picture. `starbench-cli info`
shows the display function of an XISF file. Number fields use a point as the decimal separator
whatever the system's language; a typed comma works too. Older states that do not fit into memory
are recomputed or written to the history folder and come back exactly as they were; Edit › Settings
chooses the folder (by default `history` in your cache folder) and how much memory and disk space
the history may use, and how much memory the layer composites of all open images may keep
(Automatic: a quarter of the computer's memory, at least 2 GiB; the image in front keeps its
composites first), so that changing, showing or hiding a layer computes only the layers above
it; its Appearance tab chooses the theme of the interface, dark or light, and the
accent colour, teal or violet, which every open window shows at once; the workspace is near
black in the dark theme and a mid grey in the light one. The workspace shows the logo in a grey
just above it
and, while no image is open, how to open an image and the images opened last, which open with a
click (File › Open Recent lists more). A picture with the logo and the step being loaded
shows while the program starts. Both can be switched off in the Appearance tab (Workspace
background: Logo or Plain; Show the start picture), the start picture also for one run with the
environment variable `STARBENCH_NO_START_PICTURE=1`; `STARBENCH_START_PICTURE_STEP_TIME=3000` holds
every step of the start for that many milliseconds, to look at the picture (a click ends it).
`--history-directory <folder>` and
`--no-history-directory` choose the folder for one run; `--self-test` checks the installation (see
Downloads). Steps and previews run on the graphics card if the computer has one (a discrete or an
integrated GPU with a Vulkan driver), otherwise on the CPU; the Device menu chooses, and the program
starts with what you chose last. A software Vulkan driver (such as lavapipe), which computes on the
processor more slowly than the CPU itself, does not appear there; the command line, Python and the
MCP tools can still name it. Results on a GPU agree with those on the CPU within the tolerance
each process states. Previews on a GPU may use a faster variant in 32-bit floating point, within a
tolerance of its own; steps use it only for Masked Stretch, whose result then lies within 0.0001 of
the exact one, and the console says so; choose the CPU in the Device menu for the exact result.

Every image window has a strip along its left edge. The **name tab** at its top shows the image's
name, at first the file name without its extension ("M31" for M31.fits; its tooltip gives the file);
double-click it (or File › Rename, or its context menu) to give the image a name of its own, which
titles, buttons, panels, the console and assistants use from then on. Names of open images differ: a
second file with a taken name, such as M31.xisf beside M31.fits, gets a number in brackets ("M31
[2]"). Save As names an image after its new file unless you named it yourself. The Open and Save As
dialogs start in the folder you opened or saved an image in last, also after a restart. Drag the
name tab onto the empty workspace, or choose File › Duplicate, to open a copy of the image with its
layers, selection and zoom; it shares the original's pixels, has no file until you save it, and its
history starts with "Copy of *name*". File › Duplicate with History (also in the tab's context menu)
takes the history along: the same steps, with undo and redo, the first state saying where it
began and whose it was ("Opened (history of *name*)", or "Copy of *first* (history of *name*)" for
a copy of a copy), independent of the original from then on. Dropped on another image's name
tab, it shows that image at the same zoom and around the same place (View › Match View of does the
same), to compare the two.
Four buttons at the bottom of the strip, also in the View menu, fit the window to the image at its
zoom (Ctrl+Shift+F), zoom to fit the workspace (Ctrl+0), zoom to the largest of 1:1, 1:2, 1:3 … that
fits, which shows whole pixels without resampling blur (Ctrl+Shift+R), and show actual pixels
(Ctrl+1). The mouse wheel zooms around the pointer by whole ratios, one per notch (… 1:3, 1:2, 1:1,
2:1, 3:1 …), and so comes back to that fit from either side. Zoomed in beyond the window, the view
shows scroll bars, which move it as dragging the image does.

File › Export writes the image as it is composed, its layers flattened, to a PNG or JPEG file for
sharing; the image keeps its own file, name and unsaved changes. After the file, a small dialog
asks for 8 or 16 bits per sample (PNG) or the quality (JPEG, 92 at first; from 90 up the colours
keep their full resolution, which small stars need), the longest side in pixels (empty for the
image's size; the image is resampled to it) and As shown, which applies the window's display
stretch so that the file looks as the window does. While the window shows the image stretched and
As shown is off, the dialog says in one line that the file will look darker than the screen. The
samples are taken as sRGB and the file is tagged so: PNG with its sRGB chunk, JPEG with a small ICC
profile that Starbench makes from the numbers of the sRGB standard (IEC 61966-2-1). Values outside
0 to 1 are clipped, and an image in data numbers is divided by 65535 first. Whenever a file is
written with integer samples (Save As with 8, 16 or 32 bits, Export, the frame windows' integer
outputs), the status line and the console say how many samples were limited, with the highest and
lowest; a floating-point format keeps them. No header keyword goes
into the file, since FITS headers can name observers, sites and instruments; only a comment names
the program. The dialog keeps its choices, the format and the folder for the next export. Starbench
does not open PNG and JPEG files, so Save As keeps to FITS, XISF and TIFF, which hold the samples,
the header and the display function the program works with.

**File › Save** updates an open Starbench project. For a new image or a picture opened from
disk, the first save opens **Save As**. Subsequent saves use the file and sample format you
chose. If another window or program has changed the file, choose **Save As** and a different
name to keep both versions. Save As asks before replacing an existing file, including when
Starbench adds or changes the extension.

For XISF, tick **Compress losslessly** in **Save As** or choose a losslessly compressed
format in the system file dialog. This preserves the samples in the chosen format. Choose
32-bit floating point to avoid rounding or clipping to 16-bit integers. **Save** keeps the
compression choice.

Choose **XISF with layers (Starbench project)** to keep the composite and the editable
project in one file. Compatible XISF readers can open the composite as a 32-bit floating-point
image. If you enable **Compress losslessly**, the reader also needs to support Zstandard with
byte shuffling (`zstd+sh`). Leave it off for direct row access or for readers without that
support. Layers, masks and snapshots are always compressed.

Starbench reopens the [project](docs/formats/project.md) with its layers, masks, groups,
adjustment layers, selection and view. The title bar marks it "(project)". Saving a flat picture
leaves the image marked as modified if it has a selection, even when the selection is switched
off. Save a project to keep the selection. Saving the file in another program may discard the
layers. If the layers remain but the composite has changed, Starbench asks whether to
open the layers as saved or the changed picture. An XISF file of several images, or a camera raw
file with a series of exposures, opens each in a window of its own, named after the file and the
image's id; above eight images Open asks first.

**Named workspaces.** File › Workspaces › Save Workspace As stores a session in a
`.sbworkspace` file. Save each edited image first, as a Starbench project to include its
layers and variants. A workspace keeps paths to the files, small previews, window positions,
zoom, view centres, display stretch, the panel arrangement, process windows and process
icons. For unchanged files it remembers how you scaled the data numbers and whether you
opened the saved layers or the changed XISF picture. It also keeps the reusable settings
of each process window. Separate tools such as batch windows have their own files.
Keep the workspace private if the paths, settings or previews contain personal information.

Use Open Workspace or Recent Workspaces to switch. Only one workspace is active at a time.
The active image opens first. Choose Load Image in another preview to load the full picture
and its pinned processes. Missing or changed files remain visible as previews. Choose
Locate Image to select the file again. Pinned processes stay with the original file.
Save Workspace updates the active workspace, including previews still waiting to load.
Close Workspace returns to the ordinary process icons. Clearing the recent list leaves
the files on disk.

**Working over several sessions.** Save as an XISF with layers (Starbench project) to keep
the history of your edits. History shows earlier steps above the saved state. Hover for details
or double-click a compatible process to open its settings. Undo starts at the saved state.
Right-click a step to edit its comment. Click **+** in the History header to capture the
current state. A diamond marks the snapshot in the list. Double-click it to rename it or
right-click to open it as a new image, restore it in place or delete it. Restoring keeps the
current state as another snapshot and starts a fresh undo history. Save the project after
making changes. Each snapshot stores the picture, editable layers and selection and can add
considerably to the size of the file and the memory needed to open it.

To revisit a later step, right-click that step and choose **Recompute to Here in a New Image**.
Starbench starts from the nearest earlier snapshot on the same branch. It checks the whole
range first. A brush stroke, an external tool or a process needing another image, for example,
blocks the run. Recomputing a selection uses the layer visibility and mask switches recorded
for that step. If an older project lacks those settings, you can still use the saved selection,
but Starbench stops before running any steps in that range. The new image uses the installed
processes, so results can differ from the original. Opening the file alone never starts a run.

**View › Variants** shows the branches of one image with thumbnails and comments. Choose
**Branch from Current** or right-click a state in History and choose **Branch from Here**.
Give the branch a name and continue editing it. The original keeps its current edits.
You can also branch from a snapshot. An archived step needs a matching snapshot or a
repeatable sequence from one. Starbench warns before recomputing.

Double-click a variant to switch. Each keeps its layers, selection, workflow and edit history.
When you leave an unchanged variant loaded from a project, Starbench can release its pixels.
Select a variant and use **Compare with** to see two results in Live Comparison, aligned at
the top left. The comparison reads only the two pictures. **Open Settings** brings a process
step from the selected variant to the current one. **Make Main** marks your preferred result.
To delete a variant, switch to another first. Its children stay in the tree. Save as a
Starbench project to keep the tree and the current variant together. The composite in the
XISF file shows the current variant.
Undo and redo stay available as you switch within a session. After reopening, each variant
starts a new undo history at its saved state.

**View › Workflows** follows the active image. Choose a template or drag processes and process
icons into the list. Use the menu to add manual checks and the step menu to edit a name, group,
note or layer target. Drag steps to change their order. History › Create Workflow from History
lets you choose which applied steps to include. Edits without reusable settings become manual
instructions. A pixel or mask edit imported from history keeps its original target, even when
you change the method in Gradient Removal. If the layer is missing, choose a replacement in
the step editor or select **Active target** to follow your current selection of layer or mask.
**Apply to All Fields** is unavailable for a step bound to one target.

Open a step, inspect its preview and apply it in the process window. Mark other
tasks done from the step menu, or skip them. Reopening the project brings back the image's
own workflow and progress, including any saved parameter draft. The template stays independent.
Use Current Settings for Template on a step to adopt its draft before saving a template or
exporting a `.sbworkflow` file. Review comments, expressions and file paths before sharing
projects or templates. A plain picture export leaves out the archive and workflow.

Curves are edited in a plot over the histogram of the image: click to add a point and drag it,
double-click or Delete to remove one, or use the keyboard (arrow keys, with Shift in fine steps)
and the number fields below; with Pointer on, the samples under the pointer in the image are
marked on the curve. Each of twelve targets keeps a curve of its own, and the row of buttons
below the plot chooses the one you edit: under Channels RGB (every channel alike; the one channel
of a grey image) and R, G or B alone for the colour balance of the shadows or the highlights;
under Brightness the luminance or the CIE lightness L* with the colour kept; under Colour the CIE
axes a* (green to red) and b* (blue to yellow), whose middle is grey, and, with the lightness
kept, the chroma c* (how colourful a pixel looks, one scale for every colour), the relative
chroma c*% (the chroma as a share of the most its lightness and hue allow, which fills colours of
every hue evenly up to their limit and keeps the CIE hue), and the hue H and saturation S of HSV.
A line under a button marks a changed curve, the other changed curves are drawn pale behind the
one you edit, Reset Curve and Reset All Curves set them back, and one Apply applies them all in
one step, in a fixed order (the channels, RGB, the luminance, L*, a*, b*, c*, c*%, H, S). The
histogram behind the curve shows the quantity of the target as the curves before it leave the
image, and a strip of colours along the axes helps to read the hue, a* and b*; on a grey image
the targets of colour and the single channels are kept but not applied. Curve shape joins the
points of all curves alike: Akima's gently bending curve, the default, which may go slightly
beyond the points; a monotone curve that never does; the smoother cubic spline, which swings
furthest; or straight lines. Settings stored without a curve shape keep the monotone curve they
were made with; commands and scripts that name none get Akima. Range limits all curves to a range
of tones: drag the two small handles below the plot to the lower and the upper limit (with Shift
to set the softness) or type the numbers in the section Range. By default the curves fade out
beyond the limits. Inward softness keeps both transitions inside the chosen range, each up to
half its width. The plot dims where the curves act less. Gaussian blur smooths the automatic
mask across neighbouring pixels before inversion and brush edits. Set the radius to 0 to turn
it off. Limit by chooses which value to measure, initially luminance. For example, you can
apply a saturation curve just to the bright parts. Invert Range reverses the mask. Show Range
tints the pixels the curves leave alone. Reset Range clears the automatic limits and blur.

In Curves, open Range and turn on Mask Brush to paint on the preview. Add includes areas,
Remove protects them, and Eraser restores the automatic range underneath. With the full
range, every pixel starts included. Choose size in image pixels, hardness, opacity and flow.
Use [ and ] (Ö and # on a German keyboard) to change size. Hold Shift with those keys to
change hardness. Alt+drag with the left or right mouse button changes size horizontally or hardness
vertically. Ctrl+Alt+drag also works. Escape restores the settings from before the drag.
Switch Show Range off to see the effect of the curves. A blurred or painted mask uses a
full-resolution preview to keep the radius and strokes in image pixels. Changing or resetting
the limits keeps the strokes. Undo, Redo and Clear affect only the brush edits for this image.
Escape cancels a stroke. Apply uses the same mask. Process icons omit image-specific strokes.

Drag an edge of a stretch window to give the histogram more height or width. The window
keeps its size when you change settings or reopen it.

For a gentle first stretch of a linear image, choose **Stretch › Balanced Stretch**. The upper
plot shows the input histogram and the curve shared by all channels. The lower plot predicts
the result. Start with **Target median** at 0.20. Increase **Shadow reserve** if faint dust
disappears into black, or reduce **Strength** to leave more room for further adjustments.
Switch off **Automatic white point** to keep white at 1. Check both ends of the histogram
with Preview before applying the stretch. You can also use it as an adjustment layer.

Histogram Stretch and Generalised Hyperbolic Stretch have targets as well, in a row of buttons
below their histogram: RGB, the stretch of every channel alike, and R, G and B, a stretch of the
red, green or blue channel's own, which acts before the stretch of every channel, as the single
channels' curves come before RGB in Curves (the inverse of the hyperbolic stretch undoes both in
the reverse order). The handles, the rows and the histogram are those of the target you edit, the
other changed stretches are drawn pale, Reset Stretch and Reset All Stretches set them back, and
one Apply applies them all; on a grey image the single channels' stretches are kept but not
applied. Settings made with Each channel by itself, the earlier way of giving Histogram Stretch's
channels their own points, keep their meaning.
Detail-Preserving Stretch, in the Stretch group, takes a linear image to finished tones in one
step: it puts the black point a few noise widths below the sky and brings the sky to Background
target, and where the surroundings of a pixel are brighter than the sky its curve moves up with
them, so that the core of a galaxy, a bright nebula and the stars stay below white with their
structure while the faint parts keep the contrast of the plain stretch. Highlight protection
says how far (0 is the plain midtone stretch), Contrast recovery how much of the plain
stretch's contrast areas of medium brightness keep, Scale separation how large the surroundings
may be; colours are carried over from the linear image, and Colour saturation weakens or
strengthens them. It reports what it measured, and
`starbench.detail_preserving_stretch_settings(image)` says it before the image is stretched.
When the stretch leaves the core of a galaxy
or a bright nebula as a pale blob, Dynamic Range Compression, next to Curves in the Tone group,
enhances the local contrast at several scales, the more the closer to white, so that the nucleus
and the dust lanes show again, and then brings the background back to its brightness; its fine
and broad ringing corrections lift dark rims around stars and dark halos around a core. Its
Smoothing can take, instead of the fast wavelets, the medians of discs at each scale, which leave
shallower dark rings around stars on the sky and keep sharp edges, at a far higher cost in time
(on the processor only). Invert, also
in the Tone group, turns the image into its negative (every value v becomes 1 - v), to look for
faint structure dark on a light ground in a stretched mono image or to invert a mask (with Layer
› Edit Mask); it has nothing to set, so Ctrl+I, its entry in the Process menu and the tool
panel apply it at once to the active image as a step you can undo, with no window. Pixel math
expressions are typed into a field that checks them when you pause, underlines a mistake where
it is and says what is wrong; Examples and Reference list what the language offers.
An expression can read other open images of the same size by name: `image("Ha")` is the sample
of the image Ha at the same pixel, `image("Ha", r)` its red channel, and `median(image("Ha"))`
its median. A grey image gives its one channel to every channel of a colour result. The
Reference list starts with the open images of the target's size; a double click writes the name
correctly quoted (a quotation mark in a name is doubled). With Result set to "Make a new image"
the target stays as it is and the result opens as a new image, whose channels the expression
says: `by_channel(image("Ha"), (image("Ha") + image("OIII")) / 2, image("OIII"))` makes a colour
palette from two grey images. The history keeps what such a step made, and a process icon reads
the images open under the names it holds; an expression that reads another image cannot be an
adjustment layer. Pixel Math clips nothing: when the expression gives samples above 1 or below 0,
the line of the step says how many, with the highest and lowest (counted over the whole image,
before a selection or mask), and how to keep the result within 0 to 1 (`clamp(..., 0, 1)`, or a
factor to scale by); infinite samples and samples without a value that the expression made, such
as by a division by 0, it counts apart.

A selection limits where processes act: the Selection menu makes one with Select Stars or Select
by Range (previewed over the image before you make it, and combined with the selection there is
if you like), or from another open image of the same size, and inverts, clears,
feathers, grows, shrinks and switches it off and on; each of these is a step you can undo. While
an image has a selection, its window says so at the bottom left, in the status line and in the
title, and the target line of a process window reads "Target: *image* through the selection".
The selection symbol beside the window buttons stays visible even when the overlay is hidden.
Click it to switch the selection off or on without losing its shape. Right-click it to open
the Selection menu for that image. In a narrow window, hover over the symbol for its status.
Both the selection and Display Stretch use the accent colour while switched on.
The Selection menu lets you show protected areas as a tint, view the selection in grey or
hide the overlay. Choose the tint with Overlay Colour and Overlay Opacity. The Tint slider in
the Layers panel adjusts the same opacity from 0 to 100 % for all images. It starts at 25 %
and remembers your choice. Without a selection, the overlay shows the active layer's mask,
even while you edit the layer's pixels. The label at the bottom left names the masked layer.
If you also have a selection, click the mask thumbnail to edit and view the mask or the image
thumbnail to return to the selection view.

A selection can also be a grey image of its own, a mask image, to work on with any process before
it is used. Select Stars and Select by Range make one by default (Result: Make a mask image,
named like "M42_star_mask"; Select in the target image makes the selection at once), and
Selection › Selection as Image opens the selection there is, however it was made. Neither changes
the image. Drag the mask image by its name onto a layer in the layers panel to make it that layer's
mask, or with Shift held onto an image to make it that image's selection; it needs the same size,
so after a crop or a rotation make it again.

An image is a stack of layers. The layers panel at the right above the history panel (View › Layers,
Ctrl+Shift+L; both fold away together; its header says how many layers there are and how much memory
they take) lists them from the top: an eye to show or hide each, a small picture or the mark of an
adjustment layer, its mask, its name and, at the right, its blend mode when it is not Normal and its
opacity when it is not 100 %; an adjustment layer or a group says what it is on a second line. Click
a layer to make it the one processes act on, or its mask to act on the mask; double-click or F2
renames, dragging reorders, and the blend mode and opacity of the active layer are set in the row
above the list. The 23 blend modes are listed in groups by what they do: darkening (Darken,
Multiply, Colour burn, Linear burn), lightening (Lighten, Screen, Colour dodge, Add), contrast
(Overlay, Soft light, Hard light, Vivid light, Linear light, Pin light), difference (Difference,
Exclusion, Subtract, Divide) and colour (Hue, Saturation, Colour, Luminosity); each one's tip says
in a sentence what it does to the picture below. They work on linear data as well: a neutral layer
leaves samples above 1 as they are, and no mode clips to 0 to 1. Panels you arranged yourself
stay where you put them; View › Default Arrangement puts the layers above the history. The Layer menu, the panel's buttons and its context menu add a
copy of the image or an empty layer, an adjustment layer, duplicate (Ctrl+J), rename, move (Ctrl+]
and Ctrl+[), hide and remove layers, and add a mask from the selection or from the grey of another
open image of the same size (Mask from Another Image, which replaces a mask), invert or remove it.
Layer › Add Mask from Selection turns the selection into a mask on the active layer and
clears the selection in one step. Undo restores the selection and any previous mask.
Selection › Hide Selection and Selection › Show Selection as Tint control the overlay for
all images. Turning a selection into a mask preserves that setting.
Press **M** to hide or show the active layer's mask overlay without changing the mask's
effect. You can also right-click the layer and choose **Hide Mask** or **Show Mask**.
The next overlay choice in the Selection menu applies to all layers again.
**Edit Mask** selects the mask for editing. Click the layer thumbnail to edit pixels again.
The framed thumbnail and the label below the layer name show whether you are editing the
pixels or the mask, even when the mask is disabled.
Shift+click a mask in the layers panel, or Layer › Disable Mask, to switch it off without removing
it: the layer then shows as without it, a cross marks the mask's picture and the row says "Mask
off"; Shift+click again, or Enable Mask, switches it on. Like the eye, this is no step: undo and
redo leave it as it is, and merging and flattening treat a mask that is off as none.
New Layer from Another Image lists the other open images and adds what the one you choose shows (its
layers flattened, without the display stretch) as a layer named after it above the active layer; it
is a copy, so changing or closing that image afterwards does not change it. It needs the same width
and height and, where both headers give a pixel scale (a plate solution, else focal length and pixel
size), the same scale within 1 %: images of other pixels must be registered to each other first. A
grey image goes into a colour one as the same grey in every channel, a colour image into a grey one
as its luminance (0.2126 R + 0.7152 G + 0.0722 B, which the history and the console say), and the
entries that do not fit say why. Dragging an image's name tab onto another image's strip (below its
name) or picture does the same, and dropping it on a layer in the layers panel makes its grey the
mask of that layer, as Mask from Another Image does; while you drag, the status line says what
letting go will do, or why it cannot, and a drop that was refused says why in the status line and
the console. Layer › New Image from Layer, also in the panel's context menu, or dragging a row of
the layers panel onto the empty workspace, opens a new image named "*image* - *layer*" that holds
only the pixels of that layer, without its mask and opacity, with the image's header; of a group,
what its layers make on their own over black. An adjustment layer has no pixels of its own, so the
command says so instead; the image itself does not change.
Each of these is a step you can undo, except showing and hiding: that is looking, so it adds nothing
to the history and keeps the steps you can redo, and undo and redo leave what is shown and hidden as
it is. With more than one layer, process windows say which layer they act on ("Target: *image* ›
*layer*"), and so does the image window. An **adjustment layer** keeps a process with its settings
and applies it live to the layers below it, so the pixels stay as they are: New Adjustment Layer
offers the processes that keep the image size and run with their defaults (not Halo Removal, which
needs the star's position first), and opens the process window bound to the new layer, whose target
line says so ("Bound to *image* › *layer*"). That window has no Apply button and no
pin, because the layer acts continuously: a change shows at once and is stored in the layer by
itself once you stop changing it, and one editing run is one step you can undo. "Flatten into
*layer*" in the window, or Layer › Flatten Adjustment Layer, puts what the layer does into the
pixels below it; double-clicking the layer opens the window again. Merge Down (Ctrl+E) merges the
active layer into the one below it and Flatten Image (Ctrl+Shift+E) makes one layer of all, dropping
hidden layers; the image looks the same before and after each, and where it would not, the entry is
off and says why. Layer › Clip to Layer Below (Ctrl+Alt+G), or Alt+click on the line between two
rows, clips a layer to the layer below it: it then acts only on that layer and shows only where that
layer shows, by its opacity and mask; the row is indented with a small arrow down to that layer, and
the same entry releases it again. Save as "XISF with layers (Starbench project)" to keep the
layers editable. Saving a flat picture leaves the layered image marked as modified. The MCP tool
`save_image` defaults to a project for layered or edited images saved as float32 XISF. Use
`project: false` for a flat XISF. The result reports the layer count in `flattened_layers` when
the file holds only the composite.

You can also draw a selection: choose Rectangle (R), Ellipse (E), Lasso (L) or Polygon Lasso
(Shift+L) in the tool bars above the workspace or at the top of the Selection menu, and drag in
an image window. Before the first click, hold Shift to add to the selection (+), Ctrl to
subtract (−) or both to intersect (×). The pointer shows the corresponding sign.
Drag an ellipse from its centre or a rectangle from a corner.
Press C while resizing either shape to switch between the centre and a corner of its bounding
box for that drag.
For either shape, hold Alt during the drag to rotate around the centre or Ctrl to move the
shape. Release Alt or Ctrl to resume resizing along the rotated axes. If you held a modifier
at the first click, release it and press it again to use it during the drag. Shift snaps
rotations to 15° steps and makes a circle or square when resizing. Release the mouse button
to select or press Escape to cancel.
The polygon lasso takes a corner per click and closes with a double-click or Enter;
Backspace takes back a corner, Escape cancels. Edges are soft by the share of each pixel inside
the shape, and the Feather field softens them further. The Magic Wand (W) selects with a click
the pixels similar to the one you click, within the tolerance in the options bar: only those
connected to it (Contiguous) or all over the image, measured as the window shows them or on the
sample values, with the same Shift and Ctrl combinations. It compares the values smoothed over a
few pixels (Smooth, 2 px unless you change it), so that a click on a noisy background takes the
background rather than stopping at every noisy pixel; 0 compares single pixels. Pointer (P)
gives the view back its usual dragging. The line under the tool bars says what the chosen tool
does, and what it would act on, at every moment. Each group of tools is a bar of its own with a
grip at its start: drag it to another edge of the window or out of it, or hide it in View › Tool
Bars; View › Default Arrangement puts everything back. View › Lock Arrangement holds the panels
and the tool bars where they are and at their sizes, so that nothing is moved by accident: their
headers, handles and the lines between them no longer drag, while folding, showing and hiding
them still work. The first bar is the Main Tool Bar, in a
row of its own under the menus: Open, Save As, Undo, Redo and Show Selection Only, the three
commands of the menus with their names beside their symbols (the arrow beside Show Selection Only
offers the other ways of showing the selection). View › Labelled Buttons switches these three
off and on; off, the first bar holds Undo and Redo alone, in the row of the other bars.

To retouch, paint with the Brush (B) or the Eraser (X), in the tool bars or the Layer menu. The
brush paints on the active layer, or on its mask when you chose the mask in the layers panel;
the options bar says which, and holds the size, hardness, opacity and flow and the value to paint
(Ctrl+click on the image picks it; a mask takes a grey, with White and Black at a click). The
eraser hides the active layer where you paint, through its mask (added if it has none), so that
the layers below show; the bottom layer has nothing below it and cannot be erased, nor can a
layer whose mask is switched off (on the mask itself the eraser paints black). [ and ]
change the size and, with Shift, the hardness (Ö and # on a German keyboard do what the
brackets do). Alt+drag on the image changes the brush without painting: sideways its size, up
softer and down harder; use Ctrl+Alt+drag where the desktop takes Alt with the mouse for moving
windows. Escape cancels a stroke, and each stroke is a step you can undo. The Gradient
(G) paints a linear or radial gradient where you drag, on the same target, from the start value
to the end value in the options bar (white to black on a mask); Shift keeps 45° steps. Layer ›
Fill with the Brush's Paint (Shift+F) fills the layer or mask with the brush's paint, limited by
the selection.

The Clone Stamp (S) paints the active layer with pixels from another place of the image, to
cover a satellite trail, a hot pixel or a small star: Ctrl+click where the pixels are to come
from, then paint. They are copied whole, without interpolation, so their noise stays as it is.
With Aligned (the default) the source keeps its distance from the brush from stroke to stroke;
without it every stroke starts again at the source. Source "This layer" takes the layer's own
pixels, "Image" what the layers up to the active one show together, so that you can retouch on
a layer of its own. A marker shows where the pixels come from while you paint.

The Healing Brush (J) shares the source and alignment settings of the Clone Stamp. Ctrl+click a
clean patch with similar texture, then paint over the artefact with a brush a little wider than
the defect. The tint marks the stroke. When you release the button, the brush matches each
channel to the surrounding background while retaining the fine detail of the source. Undo
reverts the whole stroke.

For a small defect, choose Layer › Spot Healing Brush (Shift+J). Make the brush slightly wider
than the defect, then click once or paint along a trail. Source chooses between the active
layer and the image up to that layer. Esc cancels an unfinished stroke. The source point and
alignment of the manual Healing Brush stay as you left them.

On release the brush looks outside the repair for nearby texture and adjusts it to the local
brightness and colour. From 40 px in diameter, a strong central defect with a clear margin
can be repaired more narrowly to preserve the nebula around it. Where a broad repair crosses
a filament, matching light and dark bands on opposite sides guide the fill. Detail hidden
entirely by the defect cannot be recovered.

The Move tool (V, in the tool bars or the Layer menu) moves the active layer where you drag it,
by whole pixels, with its mask; Shift keeps the move horizontal or vertical, Escape cancels, and
the arrow keys move it by 1 pixel (with Shift by 10), each press a step you can undo. Layer ›
Transform flips the layer, turns it by 90° or 180°, and with Free Transform… (Ctrl+T) moves,
scales and rotates it by numbers in a small window, with the new frame drawn on the image until
you apply it; Lanczos-3 interpolation is the default, kept from ringing around stars. The image
keeps its size: where the layer no longer covers it, it becomes transparent, and the bottom layer
black. Whole-pixel moves, flips and quarter turns copy the pixels exactly.

The tool panel at the left (View › Tool Panel, Ctrl+Shift+T) lists the processes in groups, with the
ones you used last at the top; type into its search field (Ctrl+F, or Find Process at the top of the
Process menu) and press Enter to open the first match. The Process menu lists, below Find Process,
the processes used last and all processes by name, then the groups of the panel. Its group Channels,
also in the Process menu, holds the commands of File › Channels: Combine Channels, Split Channels
and Extract Luminance. They make new images rather than change one, so they cannot be kept as
process icons; nor can Statistics, Star Measurement, Aberration Inspector and Field Illumination
in the group Information, which only tell about an image.
Beside them is LRGB Combination, a process: it gives a colour image the lightness of a luminance
image and the colour of red, green and blue images chosen among the open images, with curves for
the lightness and the saturation and a noise reduction of the colour, or makes a new colour image
from them; a luminance ratio method suits linear images. Its process icons keep the names of the
images and read the images open under those names when they are applied. Dual-Band Separation,
a process too, takes H-alpha and O III of a dual-band image apart, and Continuum Subtraction
keeps only the line of a narrowband image (see below). Add Narrowband, a process as well, puts
a one-channel image such as H-alpha or O III into a colour image in a colour you choose by hue
and strength, as one step of that image's history: Add for linear images, Screen for stretched
ones, Lighten where it should only brighten; the source's sky level is measured and taken off
first, so that it does not tint the image.
"Keep as Icon" in a process window keeps the process with its settings as a process
icon on the workspace, and a process dragged out of the tool panel becomes one with its defaults.
The button can be dragged too, as the icon it would make: onto the workspace to place the icon
there, onto an image to apply the settings as one step, onto another window of the process to
load them there, or onto the Layers panel to add them as an adjustment layer (a process icon or a
process from the tool panel can be dropped there too).
Dragged onto an image instead, a process opens for that image, and so do Plate Solve and the
measuring windows.
Double-click an icon to open it, drag it onto an image to apply it as a step you can undo, or drag
it onto the window of the same process to load its settings there. An icon applied to an image
runs in the window of its process, which opens (or, already open, takes the icon's settings) so
that its progress, Cancel and result are in sight. A process without settings,
such as Invert, has no window: double-clicking its icon applies it, and dragging it from the tool
panel onto an image applies it to that image. The context menu applies several
selected icons to the active image in order, and stops with a clear message at the first that fails.
The windows of Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation,
Integration and Drizzle Integration have "Keep as Icon" too: their icon keeps the options and the
window's other settings (for Calibration also the masters, for Cosmetic Correction its master
dark, defect map and defect list, for Local Normalisation the reference file, an open image there
by its name) and the files it works on: the lights or frames in their order, each switched on or
off and the reference as you set them, Drizzle's record, and the output folder or file.
Double-clicking it opens the window with all of them again; files that are no longer there are
named, and the others are loaded. An icon saved by an earlier version leaves the window's files as
they are. It is never applied to an image.
So has Plate Solve: its icon keeps the search radius, the distortion order, and a centre or scale
you typed; what the header gave stays "from the image". Dropped on an image or applied from its
menu, it solves that image in the Plate Solve window, with its progress and Cancel.
Icons last for the run: File › Save Process Icons… and Load Process Icons… keep them and bring
them back, and with "Keep the process icons between runs" in the settings (off at first) they are
kept in your data folder and are there again at the next start. The files are of one kind
([format](docs/formats/process-icon.md)).

The Help menu, the last of the bar, opens one window with three tabs. About shows the version, the
licence and the system information: the versions of Starbench and Qt, the operating system and
the platform plugin, the compiler and the build type, each GPU device with its driver and Vulkan
version, the device in use, the threads, and where the settings, the history, the star catalogue's
cache and the process icons are kept. Copy omits local paths. Before sharing a bug report,
check the copied text and any relevant log excerpts for personal details, file names and keys.
Licences lists Starbench and the software and data of other authors in this build, with
version and licence, and shows the full text of each; Acknowledgements gives the credit that the
Gaia data and the reference spectra ask for. On macOS, About Starbench is in the application menu.

File › Preprocessing... goes the whole way from raw frames to stacks, colour images and solved
results in one window, with the same engine as `starbench-cli preprocess`. Its pages, listed at
its left, are the frames (added, dropped or browsed, sorted into kinds and groups), the masters and
their use for each group of lights, each process with its switch, Check and Run. Each process has
its settings for all and, where one group, target or stack needs them, own settings for that one;
the presets Quick, Balanced and Thorough set the values for all and lock nothing. Check lists what
keeps the run from starting and what may surprise, each finding leading to its place; Run shows
each step with its state, time and report. Load... and Save... read and write the arrangement
([details](docs/preprocessing.md)); an arrangement of the earlier window is refused.
Check and Run inspect earlier runs in the background. Changing the output folder with Check
open refreshes its findings. Once preparation starts, the output folder stays fixed for the run.

Cosmetic Correction and Debayer, in Process › Preprocessing between Calibration and Star
Alignment, work on lists of frame files in windows like Calibration's and write each result into
an output folder. Cosmetic Correction replaces hot, cold and dead pixels and defective columns by
the median of their neighbours of the same colour: from a master dark, a defect map, a list of
defects (a text file of lines such as `pixel 120 45` or `column 812`) and what it finds in each
frame, keeping stars by looking at the pixels of the other colours around them. Its section Line
Pattern also removes the banding of each frame: an offset of each row and column, measured
against the sky beside it so that stars, bright objects and the gradient stay, and lines that sit
higher or lower from some point on. Line Pattern Removal, beside it in the list, does the same for
an open image and can show the pattern it removes. Debayer makes the
raw frames of a one-shot colour camera into colour images, with RCD (the default: sharp, round
stars, the fewest colour fringes), VNG, bilinear or superpixel; the Bayer pattern comes from the
frame's header or is chosen. Use them on calibrated frames, Cosmetic Correction first. Apply to
Active Image does the same for the active image and opens the result as a new image.
Calibration can do Cosmetic Correction's work within its run (the section Cosmetic Correction, with
a defect list beside its masters), and its Make Master dialogue can model a master bias as a
superbias: the bias pattern without the master's noise.
A master of Calibration, the reference file of Local Normalisation and the reference of Star
Alignment can be an open image instead of a file: Choose... lists the open images (Star Alignment
has Reference: Open image and a box of them). The run takes the image as it is when it starts,
with its layers composed and its header, writes it to a temporary file that it removes when it
ends, and names the image in its report and in the header of its results.

Star Alignment, in the Processes list and Process › Preprocessing after Debayer, aligns
frames onto a reference frame by their stars, whatever their shift, rotation and scale (a meridian
flip too), and writes the aligned frames into a folder: add the frames, tick the ones to use, let
it choose the sharpest frame as the reference, mark one, or align them onto an open image (such
as the stack of an earlier night, which is not written itself), and choose the model; a distortion
model (off by default) follows what the optics distort beyond it, and the ringing limit keeps dark
rings away from bright stars while the stars keep their light (0.3 by default, as in the
Preprocessing plan, the sky mosaic and Sky Grid Reprojection; layer transforms, Crop, Rotate and
Resample have no such limit and hold each value within the range of all the pixels it is made
of); where the reference's stars are
undersampled (median FWHM below 1.6 pixels) it warns and points to Drizzle Integration. Frames
that overlap the reference only partly, such as the panels of a mosaic, are aligned too. For
colour frames, Channels separately aligns red, green and blue
each by itself onto the reference's green, so that the colours the air spreads apart at a low
altitude, and the lateral colour of a lens, leave no coloured fringes on the stars of the stack;
the console gives each channel's shift and scale per frame, and a channel without enough stars
keeps the frame's alignment. Frames can be left out by their number of stars, the width or
elongation of their stars, or the residual of their fit, and the window keeps the transformations
in a registration record ([format](docs/formats/registration-record.md)) beside the aligned frames,
or writes the record alone. The list then shows each frame's stars, shift, rotation and result,
with the reason for a frame left out; the window keeps its options for the next time and can keep
them as an icon.

Local Normalisation, in Process › Preprocessing between Star Alignment and Integration, brings
registered frames to a reference pixel by pixel before they are stacked: the brightness of their
stars and the gradients of their sky that are larger than the scale (1024 pixels by default),
while smaller structures, the noise, a satellite trail or the target itself, stay as they are.
The reference is by default an integration of the best frames by their star signal (at most 20),
or the best frame, or a file or an open image you choose; Best by ranks the frames by their PSF
signal weight or their number of stars instead. Add the frames, choose the output
folder and Normalise:
each frame gets a small data file there, and the list shows its star signal, brightness scale,
stars and offsets. Integration uses these files when its Local Normalisation section names the
folder (or "beside the frames"), for the rejection and the result, each of which can be switched
off.

Integration, after Local Normalisation in the Processes list and Process › Preprocessing,
integrates registered frames into one image in a window of its own: add the frames (files,
folders, or dropped on the window), tick the ones to use, mark the reference, and choose the
combination, the normalisation, the rejection and the weights; options that the choices do not
use are disabled.
Integrate runs it in the background with its progress and Cancel, fills the list with each
frame's weight, noise, scale and rejected share, writes the report to the console and opens the
result, and its two rejection maps if chosen, as new unsaved images. The window keeps its
options for the next time and can keep them as an icon; it works on files, so it has no Preview.
With a GPU chosen in the Device menu (one with 64-bit floating point), the rejection and the
combination run there and on the CPU at once, with the same result, bit for bit, as on the CPU
alone; the console says how many rows the device took.

Drizzle Integration, after Integration in the Processes list and Process › Preprocessing, combines
the frames of a registration record (Star Alignment with Write: Frames and record or Record only)
onto a finer grid without interpolating them: each pixel of a frame is shrunk to a drop and added
to the output pixels it covers, so undersampled stars come out smaller and the noise is not
smeared. Choose the record, tick the frames to use, and choose the scale (1 to 4 times the
reference's pixels), the drop shrink and the drop's shape (square, point, Gaussian or circular),
and the normalisation, rejection and weights as in Integration. Raw frames of a colour camera
are drizzled straight from their colour mosaic into a colour image, without debayering. A record
whose colour channels were aligned each
by itself drizzles each colour with its own alignment. Drizzle writes the result and its weight
map (how much of the frames reached each pixel) as FITS or XISF and opens the result; pixels no
drop reached are empty, and the console says how many. It needs well-dithered frames: the more
frames and the smaller the drops, the finer the detail.

Integration and Drizzle Integration find the area all frames cover: the largest upright rectangle
in which at least the share of the frames set in Frames for the area (0.9 by default, 1 for every
frame) has data at every pixel, so the dither's ragged edges and one frame far off do not decide
the result. The console gives its size and the frames that limit it most, and the result's header
records it; with Crop to the area all frames cover the result (and its maps) comes out cropped,
otherwise Crop's To the Area All Frames Cover takes it later as a step that Undo takes back.

The raw files of cameras (DNG, CR2, CR3, NEF, ARW, RAF, ORF, RW2 and others) open wherever images
and frames are chosen, as what the sensor recorded: an image of one channel with the colour pattern,
exposure, ISO, camera and date in its header, not debayered and not white balanced. Calibrate,
debayer and stack them as the frames of an astronomy camera; the frame tools write FITS or XISF
files, File › Save also TIFF, and the raw files are never written or replaced. The ISO setting
stands in GAIN, so that darks are matched by it. Debayer knows the 2 × 2 Bayer patterns; the 6 × 6
pattern of the X-Trans sensors of Fujifilm opens but is refused there. Registering such lights
without Debayer mixes the colours of their filters, so their stack is grey. Lights of Bayer, X-Trans
and monochrome cameras are stacked apart from each other.

File › Browse Files (Ctrl+Shift+O) opens the File Browser: the FITS, XISF, TIFF and camera raw files
of a folder (or one format, or all files), or of it and its subfolders, with what their headers say
(type, object, filter, exposure, date, temperature, gain and offset, binning, size, and whether they
hold an astrometric solution; more columns from the menu of the column headings). Filter them by
type, filter, exposure and night, group them, and see what a selection adds up to; a frame whose
temperature, gain, offset, binning or size differs from the others of its kind is marked. At the
right, the details of the current file (among them Written, when the file itself says it was
written, above Modified, when the file system says it changed) and a preview, stretched as the
program shows images and read
from every n-th row and column where the format allows; a preview that would read much over a
network waits for a click. Back and Forward (also Alt+Left, Alt+Right and the mouse's side buttons)
go through the folders visited, and your Favourites keep the folders you use, under names you give
them. Open opens the selected files as images and closes the browser, or adds them to the window of
frames chosen under To; the rows can also be dragged onto the workspace or a window of frames, and
the windows of frames have a Browse... button that opens the browser for them. Headers are read in
the background and kept for the session, a folder on a network drive that does not answer never
holds the window, and the browser writes nothing into your folders but the folders you make with New
Folder. Add Files and Add Folder of each window of frames start in the folder it added from last,
and Add Folder takes several folders at once: select them with Ctrl or Shift and a click.

Frame Review looks through many frames quickly before they are stacked, to find those with clouds,
trails, wind or lost guiding (the Processes list finds it under "blink" too). Opened from the
Processes list or Process › Preprocessing, it starts empty with a list of its own: Add Files..., Add
Folder... (with its subfolders), files and folders dropped on it and Review... of the File Browser
(the selected image files, or all shown) add frames after those there, never one twice, and Remove
Selected and Clear take frames out of the review, never off the disk. Review... above the list of
every window of frames (Preprocessing, Calibration, Cosmetic Correction, Debayer, Star Alignment,
Local Normalisation, Integration, Drizzle Integration) shows that window's list instead; it asks
first where the review's own list holds rejected frames, and frames added by hand to a window's list
ask too, since the review then has a list of its own and no longer acts on the window's. The line
above the list says which list it shows. Every frame is shown at the same zoom and place: Left and
Right (or the wheel over the list) go to the previous and next frame, Home and End to the first and
last, Space plays them at the rate set, F fits, 1 shows actual pixels. One stretch for all frames
(from the reference frame) makes a brighter sky or thin cloud stand out; Each frame stretches every
frame by itself. Colour channels are stretched linked or each by itself, and frames of a colour
camera that are not debayered are shown in grey or in a quick colour. The list shows time, exposure
and filter, the PSF signal weight and SNR where calibration or debayering wrote the PSF signal into
the header, and airmass and focuser temperature where the header has them; Measure adds FWHM,
eccentricity, stars, background, noise and weight, several frames at once and those in view first,
and keeps the numbers in the program's cache folder until a file changes (Measure Anew measures
again). Below the frames, up to three plots share one axis, in the order of the list or by time
with the pauses between nights: the median with a band of ± k σ, a histogram at the side, and a
click shows that frame. Rejection rules (FWHM above a value, stars below 0.6 × the median, noise
above the median + 2 σ, the worst 5 % by weight, and so on, per filter if you like) reject frames
as soon as they are measured; the limits are lines in the plots that you drag, and the list says
which rule rejects a frame, with its value and the limit. X rejects the frame shown by hand or keeps
it against the rules (C held shows the reference in its place); marks by hand stay when the rules
change, and Drop Hand Marks forgets them. Leave Out in ... unticks or removes the rejected frames in
the list the review was opened from, which Undo Review there takes back, Add Kept adds the kept
frames to a window of frames, and Move Rejected Files moves the rejected files into a subfolder
beside them ("rejected" unless you name another), after asking, never deleting or writing over a
file; Move Back moves them back while the window is open. Frames are read as reduced copies on
threads of their own, ahead of the frame shown, within half the memory of Edit › Settings for
rendering; the full frame is read when you zoom in beyond the copy. Marks by hand are kept while
the program runs, the rules and plots in the settings.

The File Browser is also the way to the program's own files: choose Process icons, Scripts,
Arrangements and registration records, Curves or Texts and logs as the kind. In the place of the
preview it shows what such a file holds (its process icons, frames, points or first lines), and
Open does with it what the menus do: process icons go onto the workspace, an arrangement into
Preprocessing, a registration record into Drizzle Integration, a curve, once you have said which
kind it is, into the curves of Spectrophotometric Colour Calibration, and a script of the script
folder opens its process. A text, a log or another file the program has no use for goes to the
system's program for it (also from a row's menu: Open with the System's Program); a program is
never started. Scripts › Open Script Folder and Open Log Folder in the program log show
their folders in the File Browser. Scripts › Add Sample Scripts copies the sample scripts that come
with Starbench into the script folder: Finishing, familiar sliders for the last touches on a
stretched image (exposure, tones, contrast, clarity, vibrance and saturation), which is also a
model for writing your own. Like every script, it runs only after you have allowed it.

Wherever the program asks for files, a folder or a program (opening and saving, frames, output
folders, masters, curves, arrangements, process icons, external tools, also from Settings and other
dialogs), it asks with the File Browser, in a dialog of its own: Open, Choose, Choose This Folder or
Save, a name and a format to save, New Folder, and a question in the window before a file is
replaced. Asked for files that are no images, it shows name, size and date and, where it can tell,
what the file holds; asked for a program, it lists the programs and says why another file cannot
be one. Edit › Settings › Appearance › Files chooses the system's file dialog instead; it is the
default where the program runs in a sandbox.

### Assistants (MCP)

An AI assistant on your computer can drive Starbench through its MCP server (Model Context
Protocol, revision 2026-07-28, and 2025-11-25 and 2025-06-18 for clients that start with
`initialize`): it can open, look at, measure, process, undo, save, export (PNG and JPEG) and
close images, make,
change and look at their selections, list, change, flatten and merge their layers, including
adjustment layers, paint on them with the brush, the eraser, the clone stamp, gradients and
fills, move, scale, rotate and flip them, select similar pixels as the magic wand does, plate
solve them, read and edit their header keywords, correct the defective pixels of frame files
and debayer them into a folder, align frame files by their stars into a folder, normalise
registered frames locally, integrate them into a new image, drizzle the frames of a registration
record into a file, run preprocessing from raw frames to stacks
([details](docs/preprocessing.md)), measure their stars and judge tilt, curvature and
elongation, read the
values along a line and across it, make new images with Pixel Math, LRGB Combination, dual-band
separation and Join Fields or combine one-channel images into a colour image, keep the part a
process takes out (such as the stars of a star removal) as a layer or an image, and rename and
duplicate images, which it can name by their names. Every answer that opens images names them by
id and name, and the server answers in English whatever language the program shows. It sees what
runs on a busy image (since when, on which device, who started it) and can stop it with
`cancel_step`, as Cancel in its window does, whoever started it; a step goes on when the
assistant only stops waiting for its answer, and its result lands in the history. A long step
(an external tool on a large image, a large save) can be started in the background: the call
answers at once, the assistant follows the step's progress and fetches the call's full answer
afterwards with `step_result`, which also gives the answer of a call it stopped waiting for.
Use `combine_frames` to make a master from raw bias, dark or flat frames. This and other file
operations such as `integrate_frames` and `preprocessing_run` also accept `background: true`.
They return a `run_id` for `run_result` and `cancel_run`. The server keeps the last 16 completed
file runs until it stops.
The server is
off until you tick "Let assistants drive Starbench" in Edit › Settings, or start
`starbench --mcp` (`--mcp-port <port>` for another port than 7827). The dialog hides the access
key in both fields until you tick "Show access key". Both Copy buttons include the full key.
The client setup gives the assistant's MCP settings for a server of type
`http` at `http://127.0.0.1:7827/mcp` with the header `Authorization: Bearer <key>`.

The server listens only on this computer's loopback addresses. It checks the host and port,
rejects web origins outside loopback and requires an access key. Keep it like a password.
A client with the key can read images, edit them and overwrite files. Undoing edits in the
workspace cannot retract a shared image or restore a file overwritten on disk. The status bar
shows connected assistants. See [Privacy and support](docs/privacy.md) for key renewal and logs.

### External tools

Some processes run a program of another author: GraXpert (background extraction, denoising),
StarNet (star removal), DeepSNR (noise reduction), Siril (denoising, green noise removal, unclipping
stars) and the command line of the RC-Astro tools (star removal, noise reduction, deconvolution).
They are listed under "External Tools" in the tool panel. These programs are not part of Starbench,
and Starbench never downloads or installs them or their models:

1. Install the tool from its authors: [GraXpert](https://graxpert.com) (it downloads its AI models
   itself the first time it needs them), [StarNet](https://starnetastro.com/cli-tools/starnet/)
   (the command-line package, version 2.6 or newer), [DeepSNR](https://starnetastro.com) (by the
   author of StarNet; the command-line package with the program `deepsnr` and its two model files,
   kept together as its README says), [Siril](https://siril.org) (Starbench runs `siril-cli`),
   [RC-Astro](https://rc-astro.com) (the `rc-astro` command line; each product needs its licence).
   Their windows offer the model version among the advanced settings: the newest one your
   licence covers, or an earlier one, listed once Test in Edit › Settings › External Tools has
   asked the program. Deconvolution (BlurXTerminator) has a lunar/planetary mode for images
   without stars, which sharpens details by a PSF diameter you give; Noise Reduction
   (NoiseXTerminator) has intensity/colour and frequency separation with their own strengths.
2. Starbench looks for the program on `PATH` and where the tool's installer puts it. Otherwise set
   its path in Edit › Settings › External Tools, where Test runs the program's version option and
   shows what it reports. The environment variables `STARBENCH_GRAXPERT`, `STARBENCH_STARNET`,
   `STARBENCH_DEEPSNR`, `STARBENCH_SIRIL`, `STARBENCH_RC_ASTRO` and `STARBENCH_SKYSHOT` can also
   hold a path. Skyshot, the blind solver of Plate Solve, is no process of its own; see Plate
   Solve.
3. StarNet and DeepSNR run only after you have read and accepted their licence agreement.
   Check that the file shown belongs to your copy. In Review Agreement you can choose the
   original plain-text file even when Starbench found one. A file in a shared folder is only
   a suggestion and requires explicit selection. Starbench asks again if the terms or their
   path change, or if the program changes after you selected a file manually.
   Apply shows the agreement before the first run, as
   do Choose and Test, and Edit › Settings › External Tools shows whether and when you accepted it,
   with Review Agreement and Withdraw Acceptance. On the command line `starbench-cli tools accept
   starnet` prints the agreement and records your acceptance when you type `accept` (a script
   states it with `--i-accept-the-licence`; `--path-only` prints only where the agreement is), and
   `starbench-cli tools withdraw starnet` withdraws it. In Python, read
   `terms = starbench.external_tool_agreement("starnet")` and show `terms.text`. Only after
   the user agrees, call `starbench.accept_external_tool_licence("starnet", terms.fingerprint)`.
   To select a file, use
   `--agreement <file>` with `tools accept` or pass `agreement_file=path` to both Python calls.
   Starbench stores dated acceptances in `licence-acceptances.json` in its folder for user data,
   which the program, the command line and Python share. An assistant over the MCP server
   cannot accept for you.

DeepSNR is made for stacks whose noise changes from pixel to pixel; correlated noise such as walking
noise gives poor results. It takes colour and mono images of at least 512 x 512 pixels (its older
model 1 colour images only). For a linear image switch on "Linear image" in its window: DeepSNR then
stretches the image for its network and reverses the stretch, so that the result stays linear.

Such a step runs the program on a copy of the image in a temporary folder that is removed
afterwards. Cancel stops the program and everything it started, and so does the time limit (one
hour unless set otherwise in the same tab). The history keeps the result, so undo and redo never run
the program again. Tools that use the graphics card (RC-Astro and GraXpert unless set to the
processor, StarNet, DeepSNR) run one at a time: a second run waits for the first, and its image
says which run it waits for, until it starts or you cancel it. If a tool still runs out of
graphics memory, the message says so and what to try. StarNet, DeepSNR and the RC-Astro tools take
samples from 0 to 1 only, so Starbench limits the image to that range before they see it; where
that changed samples, the step says how many were above 1 (with the highest), below 0 or without a
value, that what lay above 1 is lost to the tool's result, and how to keep those values: scale the
image down with Pixel Math before the step and back up after it.

A star removal keeps the stars it takes away: Stars in its window stands at "As a layer above,
screened", and one run gives the starless image as the layer and the stars as a layer of their own
directly above it, so that both together show the image as it was; "added" keeps them as the
plain difference instead, which fits a linear image, and "Not kept" keeps the starless image
alone. Work on the starless layer, then on the stars, and hide or
fade either. Choose "As a separate image" instead and the stars open as a new image beside the
starless one, in the same two forms, for work that needs them apart. To put such a stars image
back, or one from another program, make the starless image the active one, choose Layer › New
Layer from Another Image › *the stars image*, and set Blend below the layers list to Add for a
linear image or Screen for a stretched one: the new layer starts as Normal and covers the
starless image until then.

Gradient Removal is one window with the choice Method at its top: Polynomial and Flexible
surface fit the background of the image alone, By reference compares the image with a reference
of the same sky (below). Result and Background keep their choice when the method changes; Reset
keeps the method; Keep as Icon keeps the process of the method, and its icon, a step of the
history and "Open with These Settings" open the window with that method. The command line,
Python and the MCP tools keep the two processes, `gradient_removal` and
`reference_gradient_removal`.

With Polynomial or Flexible surface, Background sampling controls what a selection means.
Automatic measures the whole image and applies the correction through the enabled selection.
Choose Inside the selection to mark clear sky, or Outside the selection to protect a nebula
or galaxy from the fit. Both choices require an enabled selection and correct the entire
layer. A pixel with at least half the selection weight counts as inside. At least half the
cell must be in the sampling area. The selection stays available after the step.

Switch on Sampling grid for a channel of the full preview. Green circles show sky cells,
red crosses automatic rejections (strongly reduced weights for Flexible surface), orange
dashes exclusions and grey cells too little data. With Edit cells, click or drag to exclude
cells in every channel. Start on a manually excluded cell to restore automatic sampling.
Clear exclusions leaves the selection alone. Settings keep the exclusions by relative
position. Check the median absolute residual in image units and the warnings about gaps
before applying. If a gradient remains, inspect the background model before trying a more
flexible fit. An adjustment layer can use manual exclusions with Automatic.

Gradient Removal can keep the background it fits, under Background in its window. "As a separate
image" corrects the image as always and opens the fitted background (what Result: Background model
gives) as a new unsaved image beside it. "As a layer that corrects" leaves the layer as it is and
lays a new layer named Background directly above it that holds the correction with the blend mode
Subtract, or Divide for the correction Divide, so that the image shows exactly the corrected
image; fade, mask or hide that layer to judge the correction. It is one step, which undo takes
back at once. This way is for judging and tuning: a process applied next acts on the active layer,
which still holds the uncorrected pixels, and a stretch of it no longer fits the layer made from
the linear data, so merge the layer down (Layer › Merge Down, Ctrl+E) before going on, which gives
exactly the corrected image. Divide is a blend mode of every layer: the composite below divided
by the layer.

Gradient Removal warns when its polynomial may hold light of an object, such as a nebula that
fills much of the frame: the darkest cells of its grid then lie well below the fitted surface.
The warning, below the line of the step in its window, gives how far they lie and how far the
surface spans, in noise widths, and what to try; a gradient that the degree cannot follow gives
the same sign, and Method: By reference is the way to tell the two apart. The image is corrected
all the same.

Gradient Removal by Reference (Method: By reference in Gradient Removal's window) settles what
Gradient Removal cannot: whether a large faint glow is a gradient or a nebula. It compares the image
with a reference image of the same sky, plate-solved like the image: a wide-field frame of a short
lens, a stack from a darker site, or a survey image, in any scale, rotation and resolution. Both are
brought onto one grid through their solutions, the stars are left out, the reference is scaled to
the image by the nebulae and dust both show, and a smooth surface takes up what still differs; only
that surface is subtracted, so neither the reference's noise nor its detail comes into the image.
Choose the reference among the open images, set Gradient scale to the size of the smallest structure
that counts as a gradient, and apply it to the linear image after cropping. The reference's own
gradient comes in too unless the reference is much wider than the image: at least three times, from
which Automatic flattens the reference first. The console gives the share of the image the reference
covers, the ratio of the fields, the scale and level of each channel, the largest correction and how
far the two images differ before and after it. The step keeps the fitted surface, so undo, redo and
process icons need the reference no more; Result shows the corrected image, the background model or
the correction layer, and Background keeps the model as an image or a layer as in Gradient Removal.
On the command line
`starbench-cli apply reference_gradient_removal <input> <output> --reference <file>`, in Python `starbench.remove_gradient_by_reference(image, reference)`, and over MCP
`apply_process` with the reference named among the open images.

Halo Removal (Background group) takes the round glow around bright stars out of a linear
image, after Gradient Removal and before stretching. Give the star's position in image pixels
(Star x, Star y; there is no default, and the step waits for it); the process finds its centre,
leaves its core as it is, measures the glow in rings around it with neighbour stars, spikes and
clipped pixels left out, and subtracts a model that follows the rings near the star and a smooth
power law farther out, down to nothing at the reach (found from the profile unless given). A cap
per ring keeps the model from taking more than the darkest part of each ring allows. Result: Halo
model shows what is subtracted. Reflection disc (off by default) also takes the round,
flat-topped reflection of the pupil about a bright star, with or without a hole, on or off the
star and coloured: it is sought within Disc bound of Disc x and Disc y (or of the star), fitted
with the halo, and subtracted only where its edge stands out all round. The step warns below its
line when no star stands at the position, the reach crosses the frame's edge, the image looks
stretched, many pixels end below the background or no disc stands out.
On the command line `starbench-cli
apply halo_removal <input> <output> --x <x> --y <y>`, in Python `starbench.halo_removal(image,
x=..., y=...)`, and over MCP `apply_process`, whose result holds the measured profile.
In its window, Pick on Image and a click on the star set the position (the process finds the
centre within 16 pixels; Esc stops picking, and other clicks stay the image's). While the window
is open the image shows the position, and once the Preview or Apply has measured, the centre, the
core, the reach, the ring of the background, what was left out and the disc found; below the
settings a plot shows the measured profile per channel, with that channel's own fit, on
logarithmic axes, grey once the settings, the layer or the image differ. With the disc, a second
Pick on Image sets Disc x and Disc y. Several stars are removed in one step, each measured with
the others' halos taken out: Add on Image adds a star with each click, Find Stars proposes the
brightest stars with a halo worth removing, and the list Stars chooses the star the plot shows
and removes one. Wing shape Shared measures one wing shape from all of them, each star with its
own brightness, which is steadier for the fainter stars; a star whose halo differs keeps its own.

For an H-alpha image without a reference image of its own, Reference: H-alpha all-sky map takes
the composite H-alpha map of D. P. Finkbeiner (2003), made from the surveys VTSS, SHASSA and
WHAM, as the reference. It is fetched for the image's field from hips2fits, the cutout service of
the CDS in Strasbourg (alasky.cds.unistra.fr, or its mirror alaskybis.cds.unistra.fr), through the
star catalogue's settings: its cache keeps the cutout, so the same field is asked for once, and
with online queries off only the cache is used. Sent are the centre, size and orientation of the
image's field and the program's name and version, nothing else; the console says so before it
asks. The map resolves 6' where VTSS or SHASSA cover the sky and only about 1 degree where WHAM
alone does, so it serves wide fields: at least 3.2 degrees along the longer side, and 32 degrees
where the map is at 1 degree, which the step tells from the cutout and says. It shows H-alpha
only: a colour, luminance or other narrowband image is refused, and in SHASSA's southern fields
up to a third of its brightness can be [N II]. The image's flux calibration does not apply; the
scale comes from the structures both show. `starbench-cli apply reference_gradient_removal
<input> <output> --reference-source halpha_survey` (with `--cache` and `--offline`), in Python
`starbench.remove_gradient_by_reference(image, "halpha_survey")`, over MCP `apply_process` with
`reference_source` set to `halpha_survey`. Work that uses the result should repeat the
acknowledgements that Help › About Starbench lists under Acknowledgements: the paper of the map,
the three surveys and the CDS's hips2fits and HiPS (doi:10.26093/cds/aladin/3a4t-avb).
See [Sharing a result](docs/licensing.md#sharing-a-result) for a sample notice and the
survey's guidance on displaying its images.

### Protecting individual stars

After stretching, open Faint Stars and turn on **Mark stars** for a single layer. On the full
preview, green circles show lifted stars and dashed yellow circles mark stars at or above the
brightness limit. Click a misidentified galaxy or nebula knot to protect it (red minus), or
click again to restore it. Drag a rectangle or a freehand outline to protect a group.
Shift-click near a missed star to add it (blue plus). It must still have a compact profile,
enough contrast and a peak below the limit.

Right-click a mark to inspect the peak above the sky, the model gain and estimates of width
and eccentricity. Hide the marks to inspect the result. **Clear edits** restores automatic
detection. The process records the edits by pixel position and image dimensions. Only reuse
them where the same objects occupy the same pixels.

### Astronomy tools and image comparison

The **Astronomy** menu brings together tools that inspect images or open results in new
windows. They leave the source pixels alone.

- **Live Comparison** is also in View. Choose two images with matching pixel dimensions.
  To compare against a snapshot, open it as an image first. Move the divider by dragging or
  with the arrow keys. Both sides follow the same pan and zoom. Display Difference compares the
  displayed colours after each window's stretch, without overlays. Black means they look the
  same. For a numerical difference of samples use Pixel Math.
- **Image Quality Monitor** compares noise, median stellar FWHM and clipping against the
  first measurement of the active document. The two columns start out equal. Edit the image
  or run a full preview to see the current values change. Use the button below the figures
  to make the current measurements the reference.
  To compare different images, tick **Lock reference when switching images** and activate
  another image. The reference values remain even if you close the source image. Untick the
  box to resume comparisons within the active image.
  **Difference** shows the current value minus the reference. Lower values appear in green,
  higher ones in red. Compare images at the same pixel scale and stretch when judging noise
  and star width. Clipping differences use percentage points so that images of different
  sizes are comparable. A pixel reaching either limit in several channels counts once at
  that limit.
- **Exposure Analysis** reads the total from TEXPTIME or the exposure of a single frame.
  Enter the total yourself if the header is ambiguous. With independent, equally weighted
  exposures under the same conditions, four times the total time doubles the signal-to-noise
  ratio. The two calculations show the gain for a proposed extra time and the extra time
  needed for a chosen factor. Systematic errors and changes in sky brightness are outside
  this estimate.
- **Light Pollution Simulator** takes a reduced view of the active image and fits a quadratic
  background per channel. Change the horizontal and vertical slopes, curvature and mean sky
  independently. At 100 % the component is unchanged, at 0 % it is removed. Show the model
  alone to check where a nebula or vignetting might have influenced the fit. This is a
  brightness simulation. It cannot identify the cause of the background or predict its noise.
  Measure again to pick up edits or a change of display stretch.
- **Narrowband Studio**, also in File › Channels, compares four preset palettes with a custom
  mix of registered H-alpha, O III and S II images. Click a preset to start from it. Adjust
  hue, saturation and contribution per line. Optional normalisation scales the lines to
  the faintest contributing line's sampled 99th percentile. A separate RGB stars image
  becomes an editable layer. Save and load the mix as a `.sbpalette` file without image paths.
- **HDR Composition** takes registered linear long and short exposures of the same dimensions.
  It fits the long exposure to the short one in each channel using unsaturated levels. Between
  the two thresholds, the brightest channel of the long exposure controls a smooth transition
  to the short exposure for the entire pixel. Check that the short exposure still holds detail
  in the brightest cores.
- **PSF Matching** measures the stars in each plane of an RGB image. It needs at least three
  usable stars per channel. A Gaussian blur broadens the narrower planes towards the widest
  median FWHM. This trades resolution for more consistent star sizes across colours.
- **Split Stack** takes registered lights on the same brightness scale. It averages odd and
  even entries separately and opens both means and their signed difference (odd minus even).
  Check faint detail in both means with Live Comparison. A feature seen in both can still be
  a shared calibration artefact. The RMS difference includes all overlapping finite samples.
- **Comet Stacking** needs at least three lights registered on the stars, in time order at
  equal intervals and on a common brightness scale. Enter the first and last positions of the
  nucleus, counting the top left pixel as (0, 0). The tool subtracts the stationary median,
  aligns the residuals along the linear track and adds their median back at mid-track. It
  opens the stars, comet and combined image. A slow comet can leave signal in the star median.
- **Astro Detective** compares two linear images of one field. It aligns the stars, matches
  brightness and star widths, then searches the signed luminance difference for candidates
  that brightened or faded. Inspect the marked positions and the two inputs. The score ranks
  residuals against estimated scatter. It is not a detection probability. Changes in seeing,
  alignment errors and artefacts can all produce candidates.

### Statistics

Process › Information › Statistics shows exact statistics of the active image's data, a column for
each channel and one for the luminance of a colour image: the samples measured and those left out
(non-finite, or out of range), mean, median, minimum and maximum with the first pixel that has
them and how many pixels have them (1.0 in thousands of pixels is a clipped image), standard
deviation, average deviation, MAD, biweight midvariance, variance and the noise
estimate. They are of the image every process sees, its layers flattened, and of the stored
samples, never of the display stretch. The image box pins another open image; Region measures the
whole image or the selection, and Range leaves out the samples at or below a low limit and at or
above a high one (off by default; 0 and 1 leave out black edges and saturated stars). The Options
menu switches rows on and off, writes the numbers from 0 to 1, on an 8- to 16-bit scale or in
scientific notation, and normalises the MAD, the average deviation and the biweight midvariance to
estimates of the standard deviation (on by default; the labels say by which factor). The values
follow every step and undo, are computed in the background without sampling, and can be copied
as text separated by tabs or saved as CSV. The window changes nothing in the image.

### Star Measurement and Aberration Inspector

Process › Information › Star Measurement measures the stars of the active image (or one pinned in
its image box) with a Moffat or Gaussian profile: how many were found, used and left out (saturated,
faint, crowded, at the edge, poor fits, hot pixels), and the median, mean and spread of FWHM, of the
half flux diameter, of the eccentricity and of the axis ratio. Widths chooses pixels (the default)
or arcseconds, which need a plate solution or the focal length and pixel size in the header; an
image without them keeps its widths in pixels, and the window says so. The Map page shows FWHM or
eccentricity over the field in bands between contour lines at round values, each line labelled, or
says that the field is flat within the scatter of the stars; the Stars page lists every star, shows
the profile of the one picked and centres the image on it, and copies or saves the list as CSV; the
Frames page measures image files one after the other and gives each a weight relative to the best,
to sort out frames with clouds or poor seeing.

Process › Information › Aberration Inspector shows the stars of the corners, the edges and the
centre side by side, 3 × 3 or 5 × 5 crops with the image window's display stretch, each labelled
with its median FWHM and eccentricity, and says what the stars tell: a tilted sensor (which side
is worse, and by how much), field curvature, two worse sides, stars elongated all the same way
(tracking) or along or across the radius (the spacing of a flattener or corrector), or that
nothing is notable. One frame in focus cannot tell on which side of the focus a part of the field
lies. New Image opens the mosaic as an image. Neither window changes the image.

### Field Illumination

Process › Information › Field Illumination measures how evenly the active image (or one pinned) is
illuminated, from the median background of cells of the image as Gradient Removal measures them:
how much darker the corners are than the centre (the falloff, in per cent and magnitudes, called
even below 2 %, slight up to 10 %, marked up to 25 %, strong above), where the falloff is centred
with its uncertainty, a slope across the image, each colour of a raw colour frame or each channel,
3 × 3 tiles, profiles along the radius and the diagonals, and dust shadows. Situation tells what
the image is: a light frame, a flat, a flat-corrected image or a stack, read from the header
(IMAGETYP, the calibration HISTORY, and for a stack NCOMBINE, STACKCNT, NSTACK, SNAPSHOT,
STACKED or the HISTORY of Integration, Drizzle Integration and Join Fields) unless chosen. A
light needs its master bias or dark (Bias or dark), or a header that says one was subtracted, or
the falloff is a lower bound. A stack is measured as it is: its header rarely says whether its
frames were divided by a flat, and the verdict says what it can and cannot tell (rejection and
normalisation change what the noise-based errors mean, dithering and turning blur dust shadows;
a mosaic has no single falloff and is not judged). For a flat-corrected image, or a stack whose
frames were divided by a flat, with its master flat, the window tests whether the flat corrected
too much or too little, and gives the offset that would explain it; this needs the image in the
flat's pixel grid, so test one calibrated frame rather than a cropped or registered stack where
you can. Flat (Look for it) looks for the master flat in the image's folder, the folder above,
and in both their subfolders named masters, master, master_calibration_files, calibration,
calib, flats, flat or process (in any case; nothing deeper, no links, no folder of more than
1000 entries, at most 32 headers): first the file the HISTORY names, else master flats with
"flat" in their names; a candidate must have the image's size and, where both headers say,
binning, camera and filter, and be a flat. A single fit is taken; of several none is, and each
is offered in Flat to choose from. The status line says where the flat came from: named by the
HISTORY, found beside the image or above it, or chosen. When an object covers the centre, or
the flat's shape cannot be told from a slope of the sky, the window says that it cannot judge,
and why. New Background and New Flattened open the smooth background and the image divided by it
as new images. The window changes nothing in the image.

### Plate Solve

Process › Astrometry › Plate Solve finds where on the sky the active image looks, from its stars
and those of the Gaia catalogue. Its window takes the approximate centre and pixel scale from the
image's header, from an earlier solution, or else from the keywords capture programs write: the
centre from RA/DEC (degrees), OBJCTRA/OBJCTDEC (sexagesimal) or CRVAL1/CRVAL2 of celestial
axes; the scale from FOCALLEN with XPIXSZ, PIXSIZE1, YPIXSZ or PIXSIZE2 (with XBINNING tried as
well), or from PIXSCALE or SCALE in arcseconds per pixel. XISF files give the same keywords. A
line under the settings names the keywords the values came from, or says that the header gave
none; change them if they are wrong or missing, and widen the search radius if the centre may be
far off. Run searches around the centre with Cancel. Below the buttons the window says what it
does in words: finding the stars of the image, asking the catalogue (the magnitude limit, sky
tiles k of n, the request under way, the stars received and the bytes of the answer, and which
tiles came from the cache or the local catalogue), matching (trial field k of n) and fitting,
with a bar and the time since Run; the bar only moves where no total is known, such as an answer
of the archive that does not announce its length. The console gets one line per stage. Once a
match is found, the solution is fitted once more to all the stars it brings together, up to
20000 of the image's: for that last fit the catalogue is asked for the field about as deep as the
image has stars, from the downloaded catalogue and the cache alone, never online, so that a
catalogue downloaded down to G = 16 holds the distortion out to the corners with thousands of
stars; without stored stars deeper than the search needed, the search's stars are used. The
result says down to which G the stars of that fit went and where they came from. For wide fields
with a strongly distorting lens, set the order of the distortion to 4 or 5: more stars do not
make up for an order too low. The
solution is written into the header keywords as a step you can undo, and saved with FITS and
XISF files. A solved image shows "plate
solved" in the bar of its window, with the solution as its tooltip, and RA and Dec next to the
pixel coordinates under the pointer. Crop, Rotate and Resample, and moving, flipping, turning or
scaling the image's only layer, take the solution along exactly. Transforming one of several
layers removes it, since
the stars of that layer no longer lie where it says; the console says so, and a new plate solve
finds the new one. Images made from solved images keep the solution wherever their pixels lie
where it says: Combine Channels, Split Channels, Extract Luminance, Duplicate, the stars a star
removal gives as an image of their own, and stacks of registered frames.

**Blind solving.** Starbench's solver needs a centre to search around. For an image whose header
has none, or whose centre is wrong by more than the search radius, Plate Solve can ask
[Skyshot](https://github.com/ashtree74/skyshot-solver), a free blind plate solver (Apache-2.0)
that runs as a separate program, for the rough position from the stars alone; Starbench then
solves and fits the field there itself, against its own catalogue, as for any other hint.
Skyshot is not part of Starbench: build its program `skyshot` (`cargo build --release` in its
source), download its index from [skyshot.app](https://skyshot.app) and set both in
Edit › Settings › External Tools (or the environment variables `STARBENCH_SKYSHOT` and
`STARBENCH_SKYSHOT_INDEX`). Blind solve in the window says when it is asked: When needed (the
default: no centre, or nothing found around it; leave both centre fields empty), Always (first)
or Off. Starbench hands Skyshot the stars it measured, never the image, and nothing leaves the
computer. The result says when Skyshot gave the position. Preprocessing's plate solve step has
the same setting.

### Annotation

Process › Astrometry › Annotation draws into a plate-solved picture what it shows: a marker for
each galaxy, nebula, cluster and bright star, whose shape and colour tell the kind (an ellipse
for a galaxy along its size and angle, a dotted circle for an open cluster, corners for an
emission nebula, and so on, listed in a legend if you wish); a label with the designation and
the common name
beside it, placed where it covers no star and as little bright sky as possible and nearer to its
own marker than to any other, with a short line where it has to stand further away; an object
larger than the picture is named across it in spaced capitals; the coordinate grid of right
ascension and declination with its values at the edges; a compass (east on the correct side also
for a mirrored picture); a scale bar; and a caption in a dark band across the bottom or the top of
the picture, whichever hides less of the main objects, with the field's centre, size and
orientation and a credit line for the catalogues. Its place is an adjustment
layer at the top of the finished, stretched picture (Layer › New Adjustment Layer): the picture
stays as it is, the layer can be switched off or changed, and an export carries the annotation.
Drawn into a linear picture, the display stretch would brighten its lines with the sky; it says
so.

Style chooses the look. Quiet, the default, is the one described here. Poster keeps the picture
nearly clean: small corner brackets (rings for stars and small objects) mark the objects, and
their names stand as callouts in dark margins at the left and right, the common name in a serif
italic and the designation, kind and size in small capitals below it, each joined to its marker
by a line that bends once at the picture's edge; no two lines cross, overlapping objects share one
callout ("NGC 7240 and 7241"), the coordinates are ticks on the frame, and the caption below the
picture sets its data in columns beside the compass and the scale bar. Poster holds at most 8
callouts at Few, 16 at Normal and 24 at Many, the most important first; the message names those
left out, whose markers go too, and says how many of the field's objects are shown. Its margins
lie over the edges of the picture, which keeps its size (so it works as an adjustment layer); the
message says how many pixels they cover, and room added first with Crop (mode Margins), a border
of one plain colour, becomes the margins instead. A picture taller than wide keeps its callouts in
one margin. Chart draws the picture full-bleed with the symbols of a star atlas, one shape and
one colour per kind (an ellipse for a galaxy, a dashed circle for an open cluster, a circle with a
cross for a globular cluster, a circle with spikes for a planetary nebula, corner brackets for a
bright nebula, a dashed outline for a dark nebula, a dotted circle for a supernova remnant), warm
white labels with a small disc of the kind's colour, the grid labelled on the picture, the
constellations' borders, names and figure lines, and a legend of the symbols drawn, all on
unless set otherwise; the caption stands in a strip.

Labels chooses how many objects get one: Few at most eight of the notable ones (Messier,
Caldwell and named objects, named stars), Normal two dozen, Many five dozen with fainter stars and
smaller objects; Messier objects first, then objects with a common name, then the largest and
brightest; an object whose label finds no free place is left out, its marker too, and the
message names it. Nebulae or clusters of about one size whose markers overlap share one marker and
one label ("NGC 1977, 1975, 1973"); where a small marker lies within a larger one, the larger
one's lines stop short of it, so that no two markers run into one closed box. Text size
scales every letter and line, which otherwise follow the picture's size. The folded sections hold
the rest: which objects, the label text, the faintest star, a list of objects to hide, the
markers' size, colours, halo and legend (off unless chosen, and drawn only where the picture
shows more than one kind), the grid and its spacing, the borders and names of the constellations
(off unless chosen; a name gives way to every label and is printed once, in spaced capitals, where
it covers nothing), the constellation lines (the stick figures that join a constellation's
stars, on in Chart and offered in Quiet and Poster; thin solid lines in a calm blue under every
marker and label, stopping short of the stars they join), the compass, the scale bar, and the
caption's place and lines. The caption never says where a picture was taken; the date, optics
and exposure from the header appear only when switched on, and a photographer's name only when
typed in.

The objects come from catalogues that Starbench does not ship: OpenNGC by Mattia Verga (NGC, IC,
Messier, Caldwell and more, with common names; CC BY-SA 4.0), the IAU Catalog of Star Names and
the Bright Star Catalogue (5th Revised Ed.), about 4.5 MB together. The window of Annotation says
whether they are stored; Download... names each file, its server, size and licence before
anything is sent, and fetches them once, each checked against the SHA-256 of the version
Starbench expects. From Files... takes files fetched by other means, recognised by their
checksums. The program, the command line and Python share one copy, next to the cache of the star
catalogue. A layer of Annotation keeps the objects of its picture's field in its settings, so it
draws the same again without the catalogue, after a crop or a rotation, and on another computer.
Before publishing a picture or project, check the
[catalogue credits](docs/licensing.md#sharing-a-result).

Further catalogues are optional, each ticked in the menu Catalogues of the window and fetched once,
after the same question for its own files: Sharpless's H II regions (Sh 2), Lynds's bright and dark
nebulae (LBN, LDN), Barnard's dark nebulae, van den Bergh's reflection nebulae (vdB), Arp's
peculiar galaxies, Hickson's compact groups (HCG), the Uppsala General Catalogue of galaxies (UGC),
Abell's clusters of galaxies and the Strasbourg-ESO catalogue of planetary nebulae, as tables of
VizieR (CDS, Strasbourg) with their ReadMe; none of the ReadMes states a licence, and the window
says so. Their positions, given at B1875, B1950 or in galactic coordinates, are brought to J2000
by Starbench's own precession. An object listed in several catalogues is drawn once, under its
best-known designation (Messier, then NGC and IC, then the others), found by a designation the
catalogues share or by position, kind and size; Other designations adds the rest to its label. The
borders of the constellations need their boundaries (VizieR VI/49, the IAU's of 1930), fetched the
same way, and are drawn along the sky as the IAU drew them, as arcs of the parallels of 1875. The
constellation lines need the figure lines of the constellations, the last entry of the menu
(36 kB): the lines of the IAU's constellation charts, made with Sky & Telescope and published
under Creative Commons Attribution 4.0, from the file of d3-celestial by Olaf Frohn (BSD 3-Clause)
at raw.githubusercontent.com, fetched after the same question. Without them a picture is drawn
without its lines, and the message and the window say what to fetch. A layer keeps the lines of
its field, as it keeps its objects. The credit line names each catalogue a picture uses.
For a caption or accompanying notes, see the
[constellation line credit](docs/licensing.md#sharing-a-result).

### Mosaics

A mosaic joins several plate-solved images of neighbouring parts of the sky, its **fields**, into
one image. Process › Mosaic has the three steps. Solve every field with Plate Solve first, and join
linear images, before any stretch. Try distortion order 3 for the fields and compare the RMS
and the alignment of stars in the overlaps with the results for order 2.

**Reproject to Sky Grid** puts a field onto a sky grid that all fields share: one tangent
projection with one centre, pixel scale and rotation. Tick the fields in its list (the open
images) and leave Grid at Automatic: the grid is centred on them, has the finest pixel scale among
them and north up, or the rotation at which the mosaic takes the smallest area. A line under the
settings names the grid and how many pixels of it the target takes. Each pixel of the grid takes
the value of the field at the same place of the sky, through both solutions with the field's
distortion, interpolated with Lanczos-3. The field keeps only its own box of the grid, so it stays
about as large as it was, and its new solution says where the box lies. Values stay surface
brightness: a field of coarser pixels keeps its sky level and about its noise per pixel, its
pixels become correlated, and a sum over its pixels grows by the ratio of the pixel areas. Apply to
All Fields applies the step to every ticked field at once, each in its own history; the history
and a process icon keep the grid itself, so an icon dropped on the fields one by one does the
same, and a field added afterwards comes onto the grid of those reprojected before. A field
without a solution is refused with what to do; the console warns of a mirrored field, of fields
of different scales, of a field that overlaps none of the others, and of a mosaic wider than
about ten degrees, where the projection stretches the edges. Crop keeps a field on its grid; Rotate
and Resample take it off. The same process aligns images of one target by their solutions alone,
without matching stars.

Where the solutions leave a field a fraction of a pixel off, the stars of an overlap show twice.
Placement: Refined from overlap stars finds the stars every overlap shows in both fields and
gives each field a small correction of where its solution puts it, all fields in one solution, so
that the error does not pile up along a row; each field is then resampled once, with the
correction in it. Correction says what a field's correction may hold: a shift, Affine (also
scale, rotation and shear, the default) or Second degree (also a distortion its solution left).
A slope or bend that the overlaps of a field cannot pin, because they lie on one side of it only,
stays 0, and a field whose overlaps give fewer than 3 star pairs keeps its solution; the console
names both. Keep in place decides what a correction common to all fields does, which no overlap
can tell: the mean correction is none, or the field with the most star pairs is not moved. The
console gives each field's correction with its error, and for every overlap how far apart its
star pairs lie before and after, in pixels of the grid and arcseconds (the figure Match Fields
gives as well), and names an overlap whose stars still disagree. Applying turns the placement
into Recorded, with every field's correction in the step, so that undo, a process icon and a
replay need none of the other fields. A field already on the grid is not resampled again: it
keeps its place, and the other fields are placed against it.

**Match Fields** brings fields on one grid to one brightness and background, so that the join
shows no seams. Each field gets one correction, value × gain + background, and all corrections
come from one solution over every overlap at once, so that an error does not pile up along a
row of fields. With Gains on, the gain of each channel comes from the stars that can be measured
in both fields of an overlap (saturated stars and stars with a neighbour left out, outliers
weighed down); a gain the stars do not pin to 2 % stays 1 and the console says so, as it does
for narrowband fields with few stars. The background comes from the differences of the fields in
small cells of the overlaps, stars left out: a Constant, a Plane (the default) or Curved, a
plane with a gentle bend. A slope needs overlaps on both sides of the field; one that no overlap
shows stays 0, and the console names it. Reference names the field that keeps its values (the
one with the most overlaps by default), or none, when the corrections are 0 on average, or
Catalogue stars: the stars of the star catalogue with a spectrum say how bright each field's
stars should be (through the star gathering and photometry of the Spectrophotometric Colour
Calibration), which measures every gain once more. Gains the overlaps cannot pin are then found,
and fields that no overlap ties share one brightness; the mean gain stays 1 and the backgrounds
are 0 on average. Each field needs at least 10 catalogue stars with a spectrum that it shows
unsaturated. A field taken through a narrowband filter is refused, and so is every field when
the catalogue cannot give its stars (offline, without them stored); the fields are then not
matched another way: choose another reference. The catalogue gives no sky background, so a
gradient all fields share stays. Fields that overlap none of the others are matched as groups of
their own, with a warning. Tick the
fields and press Apply to All Fields: every field gets a step of its own history, and every
step keeps the whole solution, so a process icon from any of them corrects any of the fields
again without the others, and undo takes one field back. A field not among the ticked ones is
refused. The table under the settings lists each field's gain and its error, the stars that
measured it, its offset, the slopes held at 0, its noise after the correction and its misfit;
the console lists the same and, for every overlap, the step between its fields in units of the
noise before and after, and names an overlap or a field that fits none of its neighbours. The
noise in the header is scaled by the gain, so that Join Fields weighs the fields by their noise
after the matching. Join the fields afterwards, then take off a gradient that all fields share,
which the matching cannot see, with Gradient Removal on the mosaic. With a selection on, only
the selected part of a field is corrected: switch it off first.

**Join Fields** joins fields on one grid into a new image (Result: Make a new image). Each pixel
is the mean of the fields that have data there, weighted by a smooth step that rises over Feather
width pixels from the edge of each field's data, and, with Weights by noise, by the inverse of
each field's noise squared. Where only one field has data the mosaic has its value; where none
has, no value (NaN). The line under the settings gives the mosaic's size and the memory the join
takes before it starts, and a mosaic that would not fit is refused with the figures. The console
lists every field's box, noise, weight and share of the mosaic, and for every overlap the step
between its two fields in units of their noise: a step of more than about half the noise shows as
a seam after a stretch. The join does not match fields that differ in brightness: Match Fields
does that before. Seam: Seam lines, off by default, takes each pixel of an overlap from one field
instead of the mean: the line between two fields runs where they agree and through the middle of
the overlap, around every star, so each star comes whole from one field even where the fields'
stars differ in size, and the fields are mixed over a band of 8 pixels on the line, weighted by
their noise there. Corners of four or nine fields are cut the same way, every pixel from a field
that has data there. The price is noise: in an overlap of two fields of equal noise the mean has
1/1.41 of one field's noise, a seam line the noise of one field, 1.41 times as much (2 times at a
corner of four fields); the console gives the noise of the result in every overlap and how much
of it comes from one field alone. The fields must
have the same number of channels; for mono data make one mosaic per filter on one grid and combine
the channels afterwards. Coverage and field maps opens two more images: how many fields cover each
pixel, and which field counts most there.

### Linear Fit

Process › Colour › Linear Fit matches the levels of a linear image to those of another open image of
the same field, registered onto it: the stack of a second night with a brighter sky before the two
are integrated together, or a separate luminance stack before LRGB Combination. Choose the Reference
image in the window's list of open images; each channel is fitted to the same channel of the
reference with a straight line, y = a + b x, which pairs of pixels far from it (a comet that moved
between the sessions, hot pixels) hardly move, and the console shows the line of each channel. Only
pixels between Low limit and High limit in both images count, so black borders and saturated stars
stay out. Fit to can also name a channel of the colour image itself, to which its other channels are
fitted; a grey image is fitted to the luminance of a colour reference. Clip to 0..1 clips the
result. The history keeps the fitted lines, so undo, redo and the steps opened again do not need the
reference; a process icon keeps the reference's name and fits again to the open image of that name.

### Image Header

Process › Information › Image Header shows the header keywords of the active image as a table in
the order of the file, with a second tab of the typed properties Starbench holds (size, the
astrometric solution with its matrices, the ICC profile, the display function). Double-click a
name, value or comment to change it; Add puts a keyword, COMMENT or HISTORY after the chosen
record, Remove and Move Up and Down do what they say, Copy puts the rows on the clipboard as
header lines. Changes are marked in the column Status until Apply makes them one step of the
history, which Undo takes back; the column also says which process reads a keyword. The records
the FITS writer writes itself (SIMPLE, BITPIX, NAXIS...) are shown dimmed and cannot be edited.
One of them is DATE, the time in UTC at which a FITS file is saved: the writer sets it with every
save, and the DATE of a file you open is not part of the image's header, since it says when that
file was written. The row DATE shows what the file of the image says now (of an XISF file its
`XISF:CreationTime`, which records the time of the save there) and changes when you save;
`starbench-cli info` prints it as `written`, and the File Browser shows it in the details of a
file. DATE-OBS and the other times of the exposure are ordinary keywords and stay as they are.
The keywords of an astrometric solution are changed only as a whole: remove all of them, or
solve the image again with Plate Solve. Keep as Icon keeps the edits, not the header, so the icon
applies them to other images. FITS and XISF files keep the header; TIFF files keep none.

### Dual-Band Separation

Process › Channels › Dual-Band Separation separates H-alpha and O III in a linear colour image
taken through a dual-band filter. Every channel of a colour camera sees some of both lines; choose
your camera (its sensor by maker and model, and its protective glass) and the filter's two bands
(or its curve) and the process takes that
crosstalk off, solving each pixel from all three channels weighted by their measured noise, after
each channel's background. Use Curves of Its Calibration takes the camera and factors of the
image's Spectrophotometric Colour Calibration; for an image saved and opened again, the curves its
header remembers, and you give the factors. With Result "Change the target image", Apply puts
H-alpha into red and O III into green and blue; with "Open the lines as new images" it opens them
as new images, `NAME_Ha` and `NAME_OIII`, with the header and plate solution, for Combine
Channels, Pixel Math or Linear Fit. The console says how much noise the separation costs and
warns about curves that hardly tell the lines apart. Without curves the defaults take H-alpha
from red and O III from green and blue, weighted by their noise. Debayer the image with the
bilinear or superpixel method: RCD and VNG mix the noise of the channels, and the console warns
when it finds that. `starbench-cli separate-dual-band` and `starbench.separate_dual_band` do the
same. A step or an adjustment layer keeps the imported curves it uses as they were when it was
made, so importing a curve again or removing it changes nothing of it; the layer's window says
when an imported curve differs now or is gone, and Take Imported Curves takes the imported one.

### Continuum Subtraction

Process › Channels › Continuum Subtraction takes the stars and the rest of the continuum out of a
linear narrowband image (H-alpha, O III, S II), so that only the emission line stays, for example
to add H-alpha to the red of an RGB image. Choose one or more registered broadband images of the
same field among the open images, or a colour image whose channels serve (green and blue for
O III). The weights come from the brightest stars, measured in every image and fitted with stars
of their own line left out; a continuum image that does not help gets 0. Star removal chooses
what is subtracted: the images as they are, starless images you made, or a run of StarNet or
StarXTerminator, if set up, on each image in the same step. Keep stars puts the narrowband
image's own stars back; Without stars gives the starless line. The panel shows the weights, the
stars used and the plot of the fit; the history keeps the weights, so the step applies again
without measuring. `starbench-cli apply continuum_subtraction` and `starbench.subtract_continuum`
do the same.

### Spectrophotometric Colour Calibration

Process › Colour › Spectrophotometric Colour Calibration (search for "SPCC" finds it too) sets
the white balance of a linear colour image from the stars in it. It takes the stars with a Gaia
spectrum (G up to about 15) from the star catalogue, places them with the image's astrometric
solution, measures them, computes the signals their spectra give through the curves of your
filters and sensor, and fits the factors of red, green and blue that make the chosen white
reference neutral. White Balance chooses the white (the average spiral galaxy unless you choose
another, or the typical star of the field for narrowband images) and whether the background is
made neutral afterwards; Camera describes the camera as you know it: not known (ideal bands), a
colour camera by its sensor (maker, then model; one choice for its three channels), or a mono
camera with its sensor and three filters, as curves or narrowband lines by centre and width;
then its protective glass (clear, UV/IR cut, or a built-in filter) and a filter in front of the
whole camera, such as a light pollution filter. Starbench offers 14 collection profiles alongside
its built-in curves and your own imports.

The IMX455 mono profile uses a [QHY600M Pro measurement](data/curves/starbench/README.md).
The IMX411, IMX461, IMX533 and IMX571 mono profiles use that same curve as an approximation.
Saved settings keep their profile names, so recalibrating an image can change its colours.
For the removed IMX174 and IMX462 mono profiles, choose another response or import your own.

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

Each list holds what belongs in it, and
Others offers the rest. `starbench-cli curves --search <text>` lists the curves
with their maker, type, quality and source. Import Curve in the window reads a curve file and
offers it at once. An image without a solution is refused with a pointer
to Plate Solve, unless "Solve first" is on. Calibrate before any stretch: a stretched image
gives colours that do not follow the spectra, and the window warns when the fit suggests it.

If a nebula fills most of the image, turn on Neutralise background and choose Rectangle for
Measured on in the Background section. Enter the left and top pixel coordinates (counting from
zero), width and height of a patch of empty sky. The rectangle limits only the sky measurement.
For a correction across the field, switch off any active selection. With MCP, use
`background_area: "rectangle"`, `area_left`, `area_top`, `area_width` and `area_height`.

The window reads the image's header and says in a line each what it suggests: a colour camera
from the mosaic pattern (BAYERPAT), the sensor of the camera INSTRUME names (from a table of
about 160 astronomy cameras that comes with Starbench, and your own `cameras.tsv` in the folder of
imported curves), the filter in front from FILTER, and for an RGB image combined from mono
channels the filters of its channels, which Combine Channels records as FILTER_R, FILTER_G and
FILTER_B. Take Suggestions sets them; a name that fits several cameras or filters, or none, is
said and never set. Only the colour camera of a mosaic pattern is set by itself, and only in a
window whose settings nobody has changed, loaded or reset. Dual-Band Separation shows the same
lines. `starbench-cli curves --suggest <image>` prints them with the options that take them.

Stars without a spectrum take part too ("Use stars without a spectrum", on by default): their
Gaia colour BP - RP gives a temperature, and they count as black bodies of it, corrected by what
the field's stars with a spectrum show where at least 20 of them allow it. They weigh less than
stars with a spectrum; stars whose BP and RP disagree with G are left out. The result says how
many stars of each kind were used, and a field without any spectrum is still calibrated, with a
warning that the factors are less exact.

The default BP−RP temperature estimate uses [Montalto et al. (2021), equation 4][bp-rp]
with [extensions at the ends](docs/architecture.md). It can give different factors from
earlier versions when a calibration uses colour indices. To reproduce the earlier relation
with your own copy of the Mamajek dwarf sequence (2022.04.16), choose **Edit › Settings ›
Star Catalogue › Stellar Colour Temperature › Import Table…** and select the original TXT
file. This works independently of the Siril SPCC database. There is no network request.

You can also supply two columns (`BP-RP,Teff`, with the heading optional), separated by commas,
semicolons, tabs or spaces. Use decimal points and kelvin. The first pair must be −0.12 and
10700, the last 4.86 and 2570. Colours must strictly increase and temperatures strictly
decrease. Use up to 10,000 rows and 1 MiB. Only use data you are entitled to use.
Starbench saves the validated pairs in the user data folder. Changes apply immediately to
new calibrations and persist across launches. Restart other running clients to refresh their
selection. **Use Formula** removes the saved copy and leaves your original file untouched.

`starbench-cli curves --import-temperature <file>`, `--temperature-status` and
`--reset-temperature` manage the same selection. In Python use
`starbench.import_temperature_table(path)`, `starbench.temperature_table_status()` and
`starbench.reset_temperature_table()`. The conversion functions are
`starbench.temperature_from_bp_rp(colour)` and `starbench.bp_rp_from_temperature(kelvin)`.

[bp-rp]: https://www.aanda.org/articles/aa/pdf/2021/09/aa40717-21.pdf#page=11

It asks the catalogue for no more than it needs: first the stars of the image down to the
magnitude at which the field is expected to hold twice Most stars where the sky is as dense as in
the Milky Way, then fainter step by step only while too few of them have a spectrum, never
fainter than the limit of the settings; then the spectra of the brightest Most stars in the image.
The window says which request runs (sky tiles or spectra, k of n) and down to which magnitude. A
request that gets no answer in time is sent once more; if it fails again, the message names it,
and what the requests before it fetched stays in the cache, so the next Apply asks only for the
rest.

With Catalogue stars: Automatic, a catalogue that ends sooner (offline, with a local catalogue or
cache downloaded to a brighter magnitude) gives the stars it holds: the calibration uses them, and
a warning says down to which G they went and that the catalogue ends there. Too few stars there
are still refused, with the same sentence. Broadband Star Colour and the plate solver do the same
when their depth is automatic; a magnitude limit you give is kept.

There is no live preview, since every run asks the catalogue and fits. Apply runs with progress
and Cancel; afterwards the window shows the factors, the stars used and rejected, the scatter
around the fit, and a plot of the measured colours of the stars against the expected ones. The
history keeps the step with the fitted factors, so undo, redo and a replay give the same result
without the catalogue. A process icon keeps the settings, not the factors, and fits anew on the
image you apply it to. It cannot be an adjustment layer.

### Broadband Star Colour

Process › Colour › Broadband Star Colour gives the stars of a narrowband colour image (such as
H-alpha and O III) the colours they would have through broadband red, green and blue filters,
keeping each star's brightness; the nebula around them stays as it is. Each star takes its colour
from its Gaia spectrum, else from its colour BP - RP (through the relation the field's stars with
a spectrum show, or as a black body), else from its own light in the image's channels, turned
into the colour of the black body that gives that light. The image needs an astrometric solution
for the catalogue (or "Solve first if the image has no solution"); without one, or with
Sources "Measured", the stars' own light alone is used. The channels' curves come from the
image's colour calibration when it was calibrated with Spectrophotometric Colour Calibration,
else from the camera or the narrowband lines in Image Channels; the camera the stars are to look
taken with is described as in the calibration. Saturated stars keep a white core and their
wings take the colour; Strength,
Saturation and Reach set how much, how vivid and how far. The window shows how many stars took
their colour from which source. The history keeps the result, so undo, redo and a replay need
neither the catalogue nor the network. The idea of mapping narrowband star colours through black
bodies follows R. Raupach, Planck Star Color Mapping, https://github.com/DrRaupach/PSCM
(GPL-3.0); no code used.

### Flux Calibration

Process › Colour › Flux Calibration measures how much light one unit of a linear, plate-solved
image stands for, in each channel, and writes it into the header; the samples stay as they are.
It takes the same stars as Spectrophotometric Colour Calibration, measures them, computes what
each star's Gaia spectrum gives through the curves of your camera (described as in that
calibration; a one-channel image has its own filter, a curve or a narrowband line), and fits one
factor per channel: the janskys of a star whose samples sum to 1, as the mean flux density over
the channel's passband above the atmosphere. The header keeps it as an AB zero point with its
error (PHOTZP, or PHOTZP_R, PHOTZP_G and PHOTZP_B; a star's AB magnitude is the zero point minus
2.5 log10 of its summed samples), the pivot wavelength and passband of each channel, the
catalogue, and the pixel scale (FLUXPSCL); PHOTSYS = 'AB' and FLUXCAL = 'ABSOLUTE' say what
they are. Everything between the sky and the samples is in the factor: exposure time, aperture,
optics, the camera's efficiency and gain, the air's extinction that night. No keyword has to be
right, and images of one field from other telescopes, cameras and nights can be compared
through it. Through a narrowband filter the factor holds for light spread over the band (the
stars' continuum); the flux of an emission line needs the band's width as well.

Saturated and blended stars are left out, stars far from the fit (variable stars, wrong matches)
rejected; stars without a spectrum take part through their G magnitude and colour, tied to the
stars with a spectrum. The light outside each star's aperture is measured on the brightest
single stars and added where it is more than the noise. A stretched image is refused (its bright
stars fall behind the faint ones), and a background taken off is said: the factors stay right,
but the sky's brightness cannot be read then. Afterwards the window shows each channel's zero
point and factor, the stars, and the sky's brightness in mag/arcsec²; Statistics shows the
surface brightness of the median of a calibrated image in its row "Median, mag/arcsec²". Samples:
Scale to Jy/arcsec² multiplies each channel by its factor over the area of a pixel, so that the
samples are surface brightness in janskys per square arcsecond (BUNIT); the values become small
and the colour balance becomes that of a flat spectrum in frequency. Calibrate the flux after the
colour, while the image is linear: a later step that changes what a sample unit stands for (a
colour balance or calibration, a stretch, Curves, also as an adjustment layer) would make the
recorded factors wrong, so it removes the keywords from the header, with a warning in the
console; undo brings them back. Steps that move, crop, blur, sharpen or denoise the image, take
out stars or remove a gradient keep them. A resample moves the zero points with the pixel scale
of the solution. The history keeps the measured zero points, so a replay needs no catalogue; a
process icon measures anew. `starbench-cli apply flux_calibration` and
`starbench.calibrate_flux(image)` in Python do the same; `starbench.read_flux_scale(image)` reads
the header.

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

#### Downloading the catalogue

To work without a network, download the stars beforehand: Download... in Edit › Settings › Star
Catalogue opens a window for the whole sky down to a magnitude, or for a region (around the
active image, from its solution or the position in its header, or around coordinates you type)
with the spectra that colour calibration needs if you want them. Before anything is sent, the
window says what the download takes: the stars, the requests, the size and what is stored
already. Starbench first tries the Gaia DR3 bulk files for spectra. A few files cover a
region, and the window estimates their size. If Starbench cannot read them, it can send
individual Gaia source IDs to the Gaia archive and, if needed, to VizieR or its mirrors.
Start begins; a progress bar, the requests answered and, once it can tell, the time
left follow it, and Cancel stops it. The download goes on while you work and while the window is
closed; closing Starbench while it runs asks first. Every answer is stored as it arrives, so a
download that was stopped, failed or was cut short by a restart goes on with Resume, which asks
only for what is missing; tiles stored down to the same magnitude or fainter are not fetched
again. The window shows where the data are and how much space they take, and Remove deletes
them after asking. Under "Ask the first time", Start counts as your permission for that download
(the setting stays); under "Never", nothing is downloaded and the window says so.

The downloaded catalogue is the folder `catalogue` in Starbench's local data folder
(`~/.local/share/Starbench/Starbench/catalogue` on Linux, `~/Library/Application
Support/Starbench/Starbench/catalogue` on macOS, `%LOCALAPPDATA%\Starbench\Starbench\catalogue`
on Windows); the command line and Python use the same folder. The size limit of the cache never
deletes anything from it.

The archive is asked politely: one request at a time, with a pause of a second after each
answer. The archive returns at most 50000 rows to one query of an anonymous user, so each
request asks for as many sky tiles as are expected to hold about 40000 stars, by the number of
stars by magnitude and a rough model of how their density varies over the sky; a request whose
answer still reaches 50000 rows, in a field denser than expected, is split by what it brought
and asked for again, so the number of requests in the plan is the least it takes. A request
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

The Gaia data you download stay on your computer for your own use: their licence, CC BY-NC 3.0
IGO, asks for credit in work that uses them and excludes commercial use, and Starbench never
passes them on or ships them (see Gaia data below).

## Command line

`starbench-cli devices` lists the GPU devices Starbench can use and marks the one it chooses when
none is given, or explains why there is none.

`starbench-cli --version` prints the version. `starbench-cli licences` lists Starbench and the
software and data of other authors in this build, each with the name the command takes, its
version and licence; `starbench-cli licences <name>` prints that entry with its licence texts, and
`starbench-cli licences starbench` the GNU General Public License.

`starbench-cli stats <file>` prints the statistics of every channel (including median and MAD);
`--with variance,average_deviation,biweight_midvariance,noise,extreme_positions,extreme_counts`
(or `all`) adds
columns, `--range <low,high>` leaves out the samples at or outside it, `--region <x,y,width,height>`
measures a rectangle and `--luminance` adds the luminance of a colour image.
`starbench-cli processes` lists the processes, `starbench-cli describe <process>` explains one and
its parameters, and `starbench-cli apply` runs one on an image file. For example, to stretch a
linear stacked image:

```sh
starbench-cli apply midtone_stretch stacked.fits stretched.tif \
    --black-point 0.002 --midtone 0.01 --samples u16
```

Some programs store counts of 0 to 65535 as floating-point numbers. When more than half of the
samples of such a file lie above 1, the program, `starbench-cli convert` and `apply` and Python's
`load_image` divide them all by 65535 to the range 0 to 1 and say so (Edit › Settings › Files,
`--as-stored` and `as_stored=True` keep them as stored); DATAMIN, DATAMAX and a HISTORY keyword
record it. Kept as stored, such an image is refused by the stretches and Curves.

or to let `auto_stretch` choose the black point and midtone from the image's background:

```sh
starbench-cli apply auto_stretch stacked.fits stretched.tif --samples u16
```

`starbench-cli convert <input> <output>` writes an image file in another format. An output ending
in .png, .jpg or .jpeg is an export for sharing, as File › Export writes it: 8 bits per sample
unless `--samples u16` (PNG only), `--quality` for JPEG and `--longest-side` to resample. Integer
samples that limit values outside 0 to 1 give a warning line with their counts. The
samples are written as they are, so a linear image is stretched first:

```sh
starbench-cli convert stretched.tif stretched.jpg --quality 92 --longest-side 2048
```

A process without parameters, such as `invert`, takes the input and the output alone
(`starbench-cli apply invert stretched.fits negative.fits`; in Python `starbench.invert(image)`).
A process that reads another image, such as `linear_fit`, takes its file as an option
(`starbench-cli apply linear_fit oiii.fits oiii_fitted.fits --reference ha.fits`; in Python
`starbench.fit_to_reference(oiii, ha)`, which returns the fitted lines). Statistical Stretch
writes to the error stream how many samples its black points clip to black; in Python
`starbench.statistical_stretch_clipping(image)` says it before the image is stretched. Pixel
Math reads the
files its expression names by their paths; in Python
`starbench.pixel_math_images(starless, expression, {"stars.fits": stars})` takes them as images:

```sh
starbench-cli apply pixel_math starless.fits combined.fits \
    --expression '1 - (1 - v) * (1 - image("stars.fits"))'
```

Processes run on the CPU unless `--device` says otherwise: `--device gpu` uses the device that
`devices` marks, `--device gpu:<index>` a particular one. Processes with a GPU implementation are
marked in the list of `processes`, and `describe` states how far their GPU result may differ from
the CPU result; the others run on the CPU with a note. The processes with a GPU implementation
are `midtone_stretch`, `auto_stretch`, `statistical_stretch` (its luminance mode runs on the
CPU), `star_stretch` (its profile hardness and colour keeping need a device with 64-bit floating
point), `detail_preserving_stretch` (within 2e-5; images with samples that are not
finite run on the CPU), `masked_stretch`, `colour_balance`, `green_cast_removal`
(SCNR, which kept the identifier of its first version), `saturation`, `neutral_background`,
`curves`, `invert`, `linear_fit`, `gaussian_blur` (above radius 100 on the CPU), `unsharp_mask`,
`convolution` (where the CPU sums the kernel directly; large kernels, computed by Fourier
transform, run on the CPU) and `dynamic_range_compression`; all but the first five give
the CPU's result bit for bit, `dynamic_range_compression` within 2e-7 with an overdrive, Lightness
or Preserve hue. `dynamic_range_compression` needs a device with 64-bit floating point (the column
64-bit of `devices`); on others it runs on the CPU and says so, as it does with the median
smoothing, which has no GPU implementation.
`--gpu-accuracy fast` runs the fast variant of a process that has one (`describe` names it and its
tolerance), in 32-bit floating point, as the program's previews do; by default the result is the
one described above. If the device fails, `apply` writes no
output and says so; `--device cpu` runs the process on the CPU. For a single quick step, such as a
stretch, the CPU is usually faster, because the image has to travel to the device and back.

`starbench-cli tools` lists the external tools, whether and where their programs were found, and
the version they report. Processes that run one are marked with `+` in `processes`; `apply` takes
`--external-tool <tool>=<program>` to set a program for the run and `--external-time-limit
<seconds>`:

```sh
starbench-cli apply graxpert_denoising stacked.fits denoised.fits --strength 0.5 \
    --external-tool graxpert=/opt/GraXpert/GraXpert
```

`starbench-cli combine` combines raw frames into a master bias, dark or flat (a mean with pixel
rejection, reading the frames a strip of rows at a time within a memory budget), and
`starbench-cli calibrate` calibrates frames with such masters into a folder of new files:

```sh
starbench-cli combine master_bias.xisf --list bias.txt
starbench-cli combine master_flat.xisf flats/*.fits --normalisation multiplicative \
    --subtract master_bias.xisf
starbench-cli calibrate calibrated lights/*.fits --dark master_dark.xisf \
    --flat master_flat.xisf
```

The dark current is fitted to each light by default (`--dark-scaling optimise`, on its hot
pixels against their neighbours, so that stars and nebulae do not move it, and printed with its
standard error; with a master bias for a dark that contains the bias), or scaled by the exposure
times or subtracted as it is; the results are limited to 0 to 1 unless `--no-clip`, and the
covered areas of a sensor can be subtracted with `--overscan`. Pedestals are given and recorded
in 16-bit data numbers (`--pedestal 100`, or `--pedestal automatic` for the smallest one that
keeps the results above 0), the pedestal a file records is taken off every input, results can be
16-bit integers (`--sample-format uint16`), and the noise of each result is recorded as NOISE00,
NOISE01, ... for stacking. `--cosmetic` (with `--cosmetic-dark`, `--cosmetic-defect-list` and the
other `--cosmetic-...` options) replaces defective pixels within the run, as `cosmetic-correction`
does, before the noise is measured. `starbench-cli superbias master_bias.xisf superbias.xisf`
models a master bias without its noise (its large scale and the means of its columns, with
`--rows` also of its rows), for `--bias`.

`starbench-cli cosmetic-correction` replaces the defective pixels of calibrated frames (from a
master dark, a defect map, a defect list and what it finds in each frame), with `--line-pattern`
also removes the banding of each frame, and `starbench-cli debayer` makes the raw frames of a
colour camera into colour images; both write into a folder:

```sh
starbench-cli cosmetic-correction corrected calibrated/*.fits --dark master_dark.xisf \
    --line-pattern
starbench-cli debayer debayered corrected/*.fits --method rcd
```

`starbench-cli stars` measures the stars of frames (count, FWHM in pixels and arcseconds,
elongation, eccentricity, noise, and a weight relative to the best frame; `--profile moffat`,
`--csv`), and `starbench-cli register` registers calibrated frames onto a reference by their
stars (any shift and rotation; the sharpest frame is the reference unless `--reference` names
one) and resamples them into a folder of new files. `--distortion` adds a distortion model,
`--align-channels` aligns the colour channels of colour frames each by itself (against the
colour fringes of atmospheric dispersion and lateral colour), `--ringing-limit` (0.3 by
default, as in the window) keeps dark rings away from bright stars, `--minimum-stars`,
`--maximum-fwhm-ratio`, `--maximum-elongation` and `--maximum-rms` leave out frames below those
limits, and `--record` keeps the transformations in a registration record (`--transforms-only`
writes only the record):

```sh
starbench-cli stars calibrated/*.fits
starbench-cli register registered calibrated/*.fits
starbench-cli register registered calibrated/*.fits --distortion --maximum-elongation 1.3 \
    --record registration.json
```

`starbench-cli aberration` tells what the stars of one image say about the optics: their figures,
the median FWHM and eccentricity of each zone of a grid, a fit of FWHM over the field (tilt with
its direction, curvature, two worse sides) and of the elongations (tracking, or a pattern along
the radius), and a verdict in words; `--mosaic` writes a mosaic of crops from the corners, edges
and centre:

```sh
starbench-cli aberration light_0001.fits --profile moffat --mosaic corners.fits
```

`starbench-cli illumination` measures how evenly one image is illuminated, as Field Illumination
does: the falloff of each part with its corners, centre and slope, the tiles, the profiles, the
dust shadows, and for a flat-corrected image (or a stack whose frames were divided by a flat)
with `--flat`, or the master flat looked for as in the window, whether the flat corrected too
much or too little; it prints where the flat came from, the folders looked in and each file
that fits or does not, and why; of several that fit it takes none: give one with `--flat`.
`--situation stack` measures an image as a stack; `--bias` or `--dark` subtracts the offset of a
light first:

```sh
starbench-cli illumination calibrated_0001.fits --flat master_flat.fits
```

`starbench-cli integrate` integrates registered frames into one image: each frame normalised to
a reference frame, weighted (by default by its noise, from the keywords `NOISE00`.. or measured)
and, if asked for, its outlying samples rejected (sigma clipping, winsorised sigma clipping,
averaged sigma clipping, linear fit clipping, the generalised extreme studentised deviate test, a
sensor noise model, percentiles, min/max, or the robust methods of `combine`; winsorised sigma
clipping by default). It
prints every frame's statistics and weight and the noise reduction, writes the noise of the result
propagated from the frames' noise (NOISE00..) and measured on it (MNOISE00..), and `--maps` also
writes the share of the frames rejected at each pixel below and above the centre:

```sh
starbench-cli integrate stack.xisf registered/*.fits --maps
starbench-cli integrate stack.xisf --list registered.txt --rejection sigma_clipping \
    --weights exposure_time --reference best --region 1000,800,512,512
```

`--weights psf_signal` weights each frame by its PSF signal: the light of its stars, measured by
fitted profiles, times their light per area, over the noise and the background below the stars, so
that a frame through cloud or with soft stars counts less even where its noise alone looks good;
`psf_snr` weights by the square of the stars' light over the noise. Calibration (mono frames) and
Debayer (colour frames) write the measurement into the keywords `PSFFLX00`.. before registration
resamples the frames; without them Integration measures the registered frames and says so. The
stars are fitted with a Moffat profile of exponent 4, which `PSFSGTYP` names (`Moffat4`); where
the frames name different profiles, Integration measures those of another profile anew. The
normalisation offers none, additive, multiplicative, additive with scaling and multiplicative with
scaling (`k v m0 / m`, `k` the ratio of the scales). `--large-scale low|high|both` rejects, after
the pixel rejection, a frame's samples around the large areas it lost (the faint halo and edges of
a trail or a cloud): each frame's rejection map is smoothed by `--large-scale-layers` starlet
layers (2), where it is at least half rejected the area counts as large, and it grows by
`--large-scale-growth` (2) times `2^(layers - 1)` pixels; an isolated rejected pixel is not grown.
The frames are then read twice and the run stays on the CPU:

```sh
starbench-cli integrate stack.xisf registered/*.fits --weights psf_signal --large-scale high
```

`integrate` and `drizzle` print the area all frames cover (`common area:`, with the frames that
limit it most) and record it in the header (`CAREAX`, `CAREAY`, `CAREAW`, `CAREAH` and the others);
`--common-area-share` sets the share of the frames every pixel of it needs (0.9) and
`--crop-to-common-area` writes the result cropped to it. `apply crop --common-area` crops a stack to
that record later, or an image without one to the largest rectangle whose pixels hold values:

```sh
starbench-cli integrate stack.xisf registered/*.fits --common-area-share 1
starbench-cli apply crop stack.xisf stack_cropped.xisf --common-area
```

`integrate --device gpu` (or `gpu:<index>`) shares the rejection and the combination between a
GPU device and the CPU, with the same result, bit for bit, for every rejection; a device without
64-bit floating point leaves them to the CPU with a note. The device takes as many rows as the
speeds of both, measured during the run, say, and none where it would not make the run faster.
Where the processor can write the device's memory directly (resizable BAR, or memory shared with
an integrated or software device), the samples of the device's next rows go to it while it
combines the ones before. `combine --device gpu` does the same for masters, and so do Make Master
and the Preprocessing window with the device of the Device menu.

`starbench-cli normalise` normalises registered frames locally to a reference (by default an
integration of the frames of the highest star signal) and writes a data file per frame into a
folder ([format](docs/formats/local-normalisation.md)), with `--normalised-frames` also the
normalised frames; `integrate --local-normalisation <folder>` uses them, for the rejection and
the result unless `--no-local-rejection` or `--no-local-output` says otherwise. `--normalisation
local` and `--rejection-normalisation local` choose them for one side; without
`--local-normalisation` the data files are taken from beside the frames:

```sh
starbench-cli normalise normalised registered/*.fits --scale 1024 --write-reference reference.fits
starbench-cli integrate stack.xisf registered/*.fits --local-normalisation normalised
```

`starbench-cli drizzle` drizzles the frames of a registration record (`register --record`) onto a
finer grid, with the normalisation, weights and rejection of `integrate`, and writes the weight map
beside the result with `_weights`:

```sh
starbench-cli register registered calibrated/*.fits --record registration.json --transforms-only
starbench-cli drizzle drizzled.xisf registered/registration.json --scale 2 --drop-shrink 0.8
```

`starbench-cli preprocess` goes the whole way from raw frames to stacks as the Preprocessing
window does, from its arrangement file or from frames and folders, with settings for all and own
settings of a group, target or stack; `--check` and `--plan` run nothing, `--write` keeps the
arrangement ([details](docs/preprocessing.md)):

```sh
starbench-cli preprocess --frames night_1 --output out --plan
starbench-cli preprocess --frames night_1 --output out \
    --set "integration.sigma_high=2.5@stack:m31|L|60"
```

`starbench-cli combine-channels` makes a colour image from registered one-channel images: by
`--red`, `--green` and `--blue`, by a palette (`--preset sho`, each image's filter from its
header or given as `ha=Ha.fits`), by `--weights`, by a colour per image (`--colours "0, 180:0.8"`:
a hue in degrees, 0 red, 120 green, 180 cyan, 240 blue, and a strength), and with `--luminance`
the lightness of another image. Every palette is such a set of colours, and the Combine Channels
window shows each source's colour as a swatch with its hue and strength, the weights on demand.
The colour image keeps the header keywords its sources agree on (not FILTER) and the
astrometric solution of the solved ones when their solutions agree within half a pixel, as those
of registered stacks do; where they differ it has none, and a warning names the sources and by
how much. File › Channels does the same. `starbench-cli split-channels` saves the channels of a
colour image as three images named with `_R`, `_G` and `_B`, and `extract-luminance` its
lightness or luminance. Both channel commands take `--space hsv`, `hsi`, `xyz`, `lab` or `lch`
(`rgb` by default), as Python's `space=` does: split saves the components of that colour space
(`_H`, `_S`, `_V`; `_L`, `_a`, `_b`; and so on), and combine takes three images as those
components in their order:

```sh
starbench-cli split-channels M42.fits parts --space hsv
starbench-cli combine-channels M42_hsv.fits parts/M42_H.fits parts/M42_S.fits parts/M42_V.fits \
    --space hsv
starbench-cli combine-channels SHO.xisf ha=Ha.fits oiii=OIII.fits sii=SII.fits --preset sho
starbench-cli combine-channels HOO.xisf Ha.fits OIII.fits --colours "0, 190:0.9"
starbench-cli apply add_narrowband RGB.fits RGB_Ha.fits --source Ha.fits --hue 0 --strength 2
```

`starbench-cli lrgb` makes a new colour image with LRGB Combination from the files `--red`,
`--green` and `--blue`, with the lightness of `--luminance`; the settings are given as for `apply`
(`starbench-cli describe lrgb_combination`). To change a colour image, apply the process to it:

```sh
starbench-cli lrgb M42_LRGB.fits --red M42_R.fits --green M42_G.fits --blue M42_B.fits \
    --luminance M42_L.fits --saturation 0.4
starbench-cli apply lrgb_combination M42_RGB.fits M42_LRGB.fits --luminance M42_L.fits
```

Mosaics on the command line: put every field onto the grid of all of them with `apply
sky_grid_reprojection`, naming all fields with one `--fields` each time, so that every run plans
the same grid (`--placement refined` refines the placements from the stars of the overlaps);
`starbench-cli match-fields` matches them to each other and saves each corrected field in a
folder under its own file name (`--reference catalogue` ties the gains to the star catalogue,
with `--local`, `--cache` and `--offline` as for the colour calibration); then `starbench-cli
join-fields` joins them, `--seam line` along seam lines, `--maps` also saving the coverage and
field index maps:

```sh
starbench-cli apply sky_grid_reprojection P1.fits P1_grid.fits --fields P1.fits --fields P2.fits --placement refined
starbench-cli apply sky_grid_reprojection P2.fits P2_grid.fits --fields P1.fits --fields P2.fits --placement refined
starbench-cli match-fields matched P1_grid.fits P2_grid.fits --background plane
starbench-cli join-fields Mosaic.fits matched/P1_grid.fits matched/P2_grid.fits --feather 150 --maps
```

`starbench-cli curves` lists the curves over wavelength that the colour calibration from star
spectra uses: filters (or the response of one channel of a colour sensor), sensor quantum
efficiencies and white references. Most built-in ones are computed from formulas: ideal red,
green, blue and luminance bands, narrowband filters of 3 and 7 nm for H-alpha, [O III] and
[S II], a flat quantum efficiency, black bodies of 5000, 5772 (the Sun's temperature) and 6500 K,
and spectra flat in energy, photons and frequency. Five white references are measured spectra:
the Sun (`sun_measured`) and the light of elliptical, S0, Sa and Sb galaxies (`galaxy_sb`, the
average spiral galaxy, is the recommended white for deep-sky images). They come from the
REFERENCE-ATLASES collection of the Mikulski Archive for Space Telescopes (the ReDCaT Team at
STScI, doi:10.17909/t9-khb7-4049): the CALSPEC solar reference spectrum (Bohlin, Dickinson and
Calzetti 2001; Colina, Bohlin and Castelli 1996) and the Kinney-Calzetti galaxy templates
(Kinney et al. 1996), used under CC BY 4.0, averaged to 2 nm and rescaled; `--show` prints each
one's source. Curves of your camera and filters you import from text files; they are kept in the
folder `curves` of Starbench's data folder and listed with the built-in ones:

```sh
starbench-cli curves
starbench-cli curves --import "Red filter.csv" --kind filter --name "Red filter"
starbench-cli curves --import sensor.txt --kind filter --column 3 --identifier my_sensor_green
starbench-cli curves --show red_filter
starbench-cli curves --remove red_filter
```

A curve file has one point per line: the wavelength in the first column and the value in the
second (`--column` takes another, such as the green of a file with a colour sensor's red, green
and blue in columns 2 to 4). Columns are separated by a comma, a semicolon, a tab or spaces;
lines starting with `#` and empty lines are skipped, and the first line may be a header.
Numbers are written with a decimal point; with a semicolon, tab or space between the columns a
decimal comma is read as well (`656,3;0,95`). Wavelengths are in nm, unless the header of the
first column names `A`, `Å`, `angstrom`, `um`, `µm` or `micron`, or, without a unit, all of them
are at most 5 (micrometres) or at least 1500 (ångström). Transmissions and quantum efficiencies
are fractions from 0 to 1, or percent when the header of the value column has `%` or `percent` or
a value is above 1. Wavelengths must not fall (two points at one wavelength make a step) and lie
from 100 to 3000 nm. A file that cannot be read is refused with the line and the reason:

```text
wavelength (nm);transmission (%)
380;0
400;92,5
700;95,1
720;0
```

The kind is `filter`, `sensor` or `white_reference` (a spectrum, F_lambda on any scale, the colour
that is to come out neutral). The identifier is made from the file name unless given.

`starbench-cli catalogue` gives stars of the Gaia catalogue (see Star catalogue above): `query`
lists the stars in a cone, brightest first, `download` fills the downloaded catalogue (the whole
sky with `--whole-sky`, or a region with `--centre` and `--radius`, with `--spectra` if wanted;
`--plan` says what that takes and sends nothing; progress goes to stderr, and the same command
after Ctrl-C or a failure asks only for the rest), `build` fetches a region into a local
catalogue folder of your choice, `coverage` shows what a catalogue folder (or the cache) holds,
and `clear-cache` empties the cache, which the command line shares with the program. Queries use
the local catalogue (`--local`, by default the downloaded catalogue) and the cache first and ask
the Gaia archive (or VizieR, where it does not answer) with the system's `curl`
program only for what is missing (`STARBENCH_CURL` names curl if it is not on `PATH`);
`--offline` sends nothing. `--centre` takes degrees or sexagesimal text with the right ascension
in hours:

```sh
starbench-cli catalogue download --whole-sky --limit 12 --plan
starbench-cli catalogue download --whole-sky --limit 12
starbench-cli catalogue download --centre 83.8,-5.4 --radius 3 --limit 15 --spectra
starbench-cli catalogue query --centre 05:35:17,-05:23:28 --radius 1 --limit 12
starbench-cli catalogue build ~/gaia-orion --centre 83.8,-5.4 --radius 5 --limit 14 --spectra
starbench-cli catalogue query --centre 83.8,-5.4 --radius 1 --spectra --csv \
    --local ~/gaia-orion --offline > stars.csv
```

`starbench-cli solve <file> [<output>]` plate solves an image with the same stars, searching
around the pointing of its header unless `--centre` gives one; `--scale` (arcsec/pixel) or
`--focal-length` (mm) with `--pixel-size` (µm) give the scale, `--radius` the search radius in
degrees (2), `--order` the SIP order (2, 0 for none), `--timeout` the most seconds (120, 0 for no
limit). It prints the solution, the stars matched, down to which G the catalogue's stars of the
last fit went and where they came from, and the residual, and writes the image with the solution
to `<output>` when given. Without a centre, or without a match around it, it asks Skyshot (see
Plate Solve above) for the position: `--blind when_needed|always|off` (when_needed),
`--skyshot-index <folder>` and `--external-tool skyshot=<program>` where they are not set in the
environment:

```sh
starbench-cli solve M42.fits M42-solved.fits --centre 05:35:17,-05:23:28 --scale 1.2 --offline
```

`starbench-cli objects status` shows whether the object catalogue of Annotation is stored,
`starbench-cli objects download` fetches it through curl (the files, servers and licences are in
`starbench-cli objects --help`), and `starbench-cli objects install <file>...` takes files fetched
by other means. `starbench-cli objects sets` lists the further catalogues, and `--set
sharpless,constellations,constellation_lines` fetches or shows those instead; `--catalogues
sharpless` of annotate
draws their objects. `starbench-cli apply annotate` then annotates a solved picture; `--objects`
gives the objects as text instead, one per line, as a layer keeps them:

```sh
starbench-cli objects download
starbench-cli apply annotate M42-solved.fits M42-annotated.png --labels few --caption off
```

`starbench-cli apply spectrophotometric_colour_calibration` calibrates the colour of an image
with the same stars (see Spectrophotometric Colour Calibration above); it takes the catalogue
options `--local`, `--cache` and `--offline` besides its parameters, which `starbench-cli
describe spectrophotometric_colour_calibration` lists with the curves you can choose now. It
prints the factors it fitted, and `--factors given` with `--red-factor`, `--green-factor` and
`--blue-factor` applies factors without the catalogue:

```sh
starbench-cli apply spectrophotometric_colour_calibration M42.fits M42-colour.fits \
    --white-reference galaxy_sb --filters curves --red-filter my_red --local ~/gaia-orion
```

`starbench-cli header <file>` prints the header keywords of an image (`--json` with their
types, which process reads them and which belong to the astrometric solution, `--properties`
with the typed properties).
`starbench-cli header <input> <output> --edit "set FILTER = 'Ha'" --edit "remove AIRMASS"` (or `--edits <file>`, one edit per line) writes the image with the edited header to a
new file, as the process Image Header edits it; an existing output is replaced only with
`--overwrite`.

`starbench-cli info <file>` shows when the file says it was written (`written`: DATE of a FITS
file, in UTC, `XISF:CreationTime` of an XISF file). It
also shows the astrometric solution of an image that has one (centre,
pixel scale, rotation, whether it is mirrored, field radius, SIP order) or why its world
coordinate keywords cannot be used, else the pointing that the header's keywords give (see
Plate Solve above), with the keywords it comes from, and the epoch of DATE-OBS. An XISF file,
and a camera raw file with a series of exposures, can hold several images: `info` lists them, and
`info`, `stats`, `convert` and `apply` take `--image <index or id>` (the first by default). Of a Starbench project, an XISF file with layers
(`docs/formats/project.md`), the tools read the picture.

## Python

The build directory contains the package `starbench`, ready to import: put `<build>/python` on
`PYTHONPATH` (for the `dev` preset, `build/dev/python`). Nothing is installed. The package needs
numpy.

```python
import starbench

image = starbench.load_image("stacked.fits")
for channel in starbench.image_statistics(image):
    print(f"median {channel.median:.5f}, MAD {channel.mad:.5f}")

starbench.auto_stretch(image, background_target=0.2)
samples = image.samples  # numpy float32 array (channels, height, width), no copy
print(samples.shape, samples.mean())

starbench.save_image(image, "stretched.tif", samples="u16")
starbench.save_image(image, "stretched.jpg", quality=92, longest_side=2048)
```

`save_image` to a .png, .jpg or .jpeg file exports the image for sharing, as File › Export writes it
(`samples="u16"` for a 16-bit PNG; `help(starbench.save_image)` says what the file holds). Integer
samples that limit values outside 0 to 1 give a `UserWarning` with their counts.

Every process has a function of its name whose keyword arguments are its parameters, with their
defaults; `help(starbench.auto_stretch)` shows them. `starbench.apply(image, "auto_stretch")` does
the same by name, and `starbench.processes()` lists the declarations of all processes. Processes
change the image in place; `image.copy()` keeps the original. They take the keyword arguments
`device` (a GPU device from `starbench.open_gpu_device()`), `threads` and `progress` (a callable
that receives the fraction done), and `gpu_accuracy="fast"` for the fast variant of a process on a
GPU device (`declaration.fast_gpu_tolerance` gives its tolerance; the reference by default).
A process that fails, or is interrupted with Ctrl-C, leaves the
image as it was. `starbench.Image(array)` makes an image from a numpy array. An image keeps the
header keywords, the ICC profile and, from an XISF file, the display function of its file
(`image.display_function`, a `starbench.DisplayFunction` or `None`); saving as XISF writes it as
it is. `starbench.star_selection(image)` and `starbench.brightness_selection(image)` turn an image into
its weights (one channel, 0 to 1), which you can use with numpy as a mask, for example
`result = original + (processed - original) * weights`; the same holds for `starbench-cli apply`.
`starbench.image_statistics(image)` gives the statistics of each channel and
`starbench.luminance_statistics(image)` those of the luminance of a colour image; keyword
arguments add the statistics computed only on request (`average_deviation`,
`biweight_midvariance`, `noise`, `extreme_positions`) and choose a `region`, a `range` and a `mask`;
`minimum_count` and `maximum_count` tell how many samples equal the minimum and the maximum.
The docstring of the package (`help(starbench)`) gives the rules for views, threads and errors.

A `starbench.Document` does with layers, masks and selections what the program does, with one
history for undo and redo:

```python
import starbench

document = starbench.Document(starbench.load_image("stacked.fits"))
stretch = document.add_adjustment_layer("midtone_stretch", midtone=0.15)
document.set_layer_opacity(stretch, 0.8)

document.select("star_selection")                 # select the stars of the composite
document.grow_selection(2.0)
document.invert_selection()
document.apply("wavelet_noise_reduction", layer=document.layers[0], strength=2.0)

document.select_ellipse(400, 300, 1200, 900, feather=20, combination="intersect")
document.transform_layer(document.layers[0], dx=0.5, rotation=0.25)  # also scale_x, scale_y
print([step.description for step in document.history])
document.undo()

starbench.save_image(document.flattened_image(), "result.tif", samples="u16")
```

Layers are named by identifiers (`document.layer_ids`); `document.layers` gives snapshots with
their name, kind, opacity, blend mode (`starbench.blend_modes()`), mask (and `mask_enabled`, which
`document.set_layer_mask_enabled(layer, False)` switches off without a step) and, for adjustment
layers, process and parameters. `document.add_pixel_layer(stars, name="Stars", blend_mode="add",
source="M42_stars")` puts a separate stars image back onto the starless one as one step
(`"screen"` for stretched data). Layer pixels, masks, the selection and `document.render()` are
read-only numpy arrays without a copy, valid after the document has changed; images given to a
document are copied. `starbench.HistoryStorage` sets how much memory the history may keep and a
directory for the rest.

`starbench.register_frames(paths, folder, ...)` registers frames as `starbench-cli register`
does, with the same choices as keyword arguments, and `starbench.align_image(reference, image)`
aligns one image onto another and returns the result with its transformation.

`starbench.integrate_frames(paths, ...)` integrates registered frames as `starbench-cli
integrate` does, with the same choices as keyword arguments, and returns the image and a report:
every frame's statistics, noise and weight, the samples rejected, the noise of the result and its
reduction, and the two rejection maps as images. With `device=starbench.open_gpu_device()` the
rejection and combination run on the GPU device as well, with the same result, bit for bit:

```python
stack, report = starbench.integrate_frames(registered_paths, rejection="sigma_clipping",
                                           weights="noise", reference="best")
print(report["noise_reduction"], [frame["weight"] for frame in report["frames"]])
starbench.save_image(stack, "stack.xisf")
```

`starbench.drizzle_frames(record, ...)` drizzles the frames of a registration record as
`starbench-cli drizzle` does and returns the image, the weight map and a report:

```python
image, weights, report = starbench.drizzle_frames("registered/registration.json", scale=2)
print(report["empty_share"], [frame["included"] for frame in report["frames"]])
```

Both take `common_area_share` and `crop_to_common_area` and give the area all frames cover as
`report["common_area"]`; `starbench.crop_area(image)` gives the rectangle of a stack's record, or
of its samples without one, with crop's parameters for it:

```python
area = starbench.crop_area(stack)
if area["usable"]:
    starbench.apply(stack, "crop", **area["parameters"])
```

`starbench.Arrangement` and `starbench.preprocess` do the same as `starbench-cli preprocess`
([details](docs/preprocessing.md)):

```python
arrangement = starbench.Arrangement()
arrangement.add("night_1")
arrangement.output_folder = "out"
plan = arrangement.check()
report = starbench.preprocess(arrangement)
```

`starbench.read_header(path)` gives the header keywords of a file without its pixels,
`starbench.image_properties(image)` (or a path) the typed properties Starbench holds, and
`starbench.keyword_uses(name)` which process reads a keyword; `starbench.image_header(image,
edits="set FILTER = 'Ha'\nremove AIRMASS")` edits the header as the process does.
`starbench.file_written(path)` returns FITS `DATE` or XISF `XISF:CreationTime` as text without
time zone conversion, or `None` if absent. The exposure time keyword `DATE-OBS` stays in the header.
`starbench.list_images(path)` lists the images of a file. The functions `load_image`, `read_header`
and `file_written` take `image=` (an index or an id). `starbench.save_project(document, path)` and
`starbench.read_project(path)` write and read a document with its layers as a Starbench project.

`starbench.read_world_coordinates(image)` gives the astrometric solution in an image's header
keywords as a `starbench.WorldCoordinates` (pixel to sky and back, scale, rotation, parity) and
`starbench.write_world_coordinates` puts one there; `starbench.approximate_pointing(image)` reads
the pointing of acquisition keywords. `starbench.query_catalogue(centre, radius, limit=...)` gives
the stars of Gaia DR3 in a cone as the command line does (local catalogue, cache, then the online
services through urllib or a transport you give; `online=False` sends nothing), and
`starbench.plan_catalogue_download`, `download_catalogue`, `build_local_catalogue`,
`catalogue_coverage` and `clear_catalogue` match `download --plan`, `download`, `build`,
`coverage` and `clear-cache` (`starbench.download_catalogue(12, whole_sky=True)`,
`starbench.download_catalogue(15, centre=(83.8, -5.4), radius=3, spectra=True)`):

```python
import starbench

result = starbench.query_catalogue((83.82, -5.39), 1.0, limit=12, spectra=True, epoch=2025.1)
for star in result["stars"][:5]:
    print(star["source_id"], star["ra"], star["dec"], star["g"], star["flux"] is not None)
```

`starbench.solve(image, centre=..., scale=..., radius=2.0, order=2)` plate solves an image as
`starbench-cli solve` does (the centre and scale default to the header's; `blind="when_needed"`
asks Skyshot without a centre, with `starbench.set_skyshot_index(folder)`), writes the solution
into its keywords unless `apply=False`, and returns it with the stars matched, the residual, the
blind solver if it gave the position (`blind_solver`) and
the depth of the catalogue's stars (`catalogue_depth`, `catalogue_source`);
`starbench.PlateSolveError` says why it failed, with its `status`:

```python
image = starbench.load_image("M42.fits")
solved = starbench.solve(image, centre=(83.82, -5.39), scale=1.2, online=False)
print(solved["centre"], solved["pixel_scale"], solved["rotation"], solved["rms_arcsec"])
```

`starbench.calibrate_colour(image, **parameters)` runs Spectrophotometric Colour Calibration
with the catalogue (`local=`, `cache=`, `online=` as for `solve`), applies the fitted factors
unless `apply=False`, and returns them with the stars used and rejected, the scatter, the
warnings and every star's expected and measured colour; `result["parameters"]` applies the same
factors to another image without the catalogue. A refusal (no solution, too few stars with a
spectrum)
raises `starbench.ProcessError` with the reason:

```python
result = starbench.calibrate_colour(image, white_reference="galaxy_sb", local="gaia-orion")
print(result["factors"], result["stars_used"], result["scatter"])
starbench.spectrophotometric_colour_calibration(other, **result["parameters"])
```

`starbench.calibrate_flux(image, **parameters)` runs Flux Calibration the same way: it writes the
zero points into the header unless `apply=False` and returns them per channel with their errors,
the factors in janskys, the pivot wavelengths, the sky's brightness and the stars;
`starbench.read_flux_scale(image)` reads them back from a header, or gives `None`:

```python
result = starbench.calibrate_flux(image, local="gaia-orion")
print(result["zero_points"], result["sky_brightness"], starbench.read_flux_scale(image))
```

`starbench.download_object_catalogue()` fetches the object catalogue of Annotation (see
Annotation above; `object_catalogue_files()` lists the files and whether they are stored,
`install_object_catalogue_files(paths)` takes files fetched by other means), and
`starbench.annotate(image, labels="few")` annotates a solved image. `starbench.field_objects(image)`
gives the objects of its field as the text of the parameter `objects`, which keeps them with a
script; `object_catalogue_sets()` lists the further catalogues, `download_object_catalogue(sets=
["sharpless"])` fetches one, and `field_objects(image, catalogues="sharpless")`,
`field_constellations(image)` and `field_constellation_lines(image)` keep their objects, the
boundaries and the figure lines (`download_object_catalogue(sets=["constellation_lines"])`
fetches those):

```python
starbench.download_object_catalogue()
starbench.annotate(image, objects=starbench.field_objects(image), caption="off")
```

`starbench.external_tools()` lists the external tools, `starbench.external_tool_status("graxpert")`
says whether its program was found, `starbench.probe_external_tool("graxpert")` also asks it for
its version, and `starbench.set_external_tool_path("graxpert", path)` sets its program
(`starbench.set_external_time_limit(seconds)` the time limit).

The colour calibration from star spectra can be tried with arrays: `starbench.spectral_curves()`
lists the curves as dicts with numpy arrays (`import_spectral_curve` imports a file),
`starbench.synthetic_signals(wavelength, fluxes, channels, sensor=...)` gives the photon counts of
spectra in a camera's channels (the integral of F T Q lambda / (h c)),
`starbench.fit_colour(measured, expected, white)` fits the three channel factors robustly from
the measured and expected signals of stars, and `starbench.calibrate_colour_from_spectra` does
all of it on an image, from star positions and their spectra:

```python
import numpy as np
import starbench

wavelength = np.arange(336.0, 1021.0, 2.0)          # nm
fluxes = ...                                         # (n, m) F_lambda of the n stars
positions = ...                                      # (n, 2) x, y in pixels
channels = ["ideal_red", "ideal_green", "ideal_blue"]  # or your imported curves
result = starbench.calibrate_colour_from_spectra(image, positions, wavelength, fluxes, channels,
                                                 sensor="flat_qe", white="galaxy_sb")
if result["refusal"] is None:
    red, green, blue = result["factors"]
    starbench.colour_balance(image, red=red, green=green, blue=blue, keep_brightness=False)
    starbench.neutral_background(image)
else:
    print(result["refusal"])
```

The result also holds the fitted lines, the residual of every star and why stars were left out
(not found, saturated, blended, at the edge, too faint).

## Documentation

- [Architecture](docs/architecture.md): engine, user interface, document model, compute layer
- [User interface principles](docs/developer/ui-principles.md)
- [Preprocessing](docs/preprocessing.md): preprocessing from the command line, from Python and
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
