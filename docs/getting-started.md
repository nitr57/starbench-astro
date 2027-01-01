<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Getting started

This page takes you from the download to a first processed image: get the program, start it, open an
image, apply a process and save the result. [Using the program](user/README.md) describes the windows
in detail.

## Downloads

There are no releases yet. A release will be on the repository's Releases page with the packages
of the three systems, `SHA256SUMS` with their checksums, and the sources of the libraries
compiled into the programs and of the Qt modules in the packages
([details](licensing.md#sources)). Between releases, CI makes packages on
every push to `develop`. It publishes `starbench-sources` first.
It contains the exact Starbench source, the sources of the libraries compiled into it,
the Qt archives and their checksums. Packages
are available for up to 30 days and expire before their sources. In Actions, choose a
CI run for a push to `develop`, or for macOS a run of the macOS workflow, and download the
files under Artifacts (sign-in required). A system has a package only if its own build and tests passed,
even when the run failed on another system. Pull requests get no packages.

Use **Help › Check for Updates** for a one-time check. In **Edit › Settings › Updates**,
choose **Stable** (the default, published GitHub releases) or **Nightly** (the latest
available package for your system from a push to `develop`, made by CI or, for macOS, by the macOS
workflow). There is no fixed nightly schedule.
Two builds can share a version number, so Nightly packages also compare CI run numbers.
Other builds use the build date when checking for Nightlies.

On first start, choose the channel (**Stable** is preselected) and whether to
[check on startup](privacy.md#update-checks). **Only Manually** or closing the
dialog saves the channel and leaves automatic checks off. When enabled, Starbench checks
once per normal desktop start and shows each new update once.
The popup opens the release or CI run in your browser on request. Download and install
the package yourself using the instructions below.

## Installing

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

## Package contents and requirements

A package holds the programs, the Qt libraries they use, the licence (`LICENSE.txt`) and
`THIRD-PARTY-NOTICES.txt`, which names every piece of software of other authors in the package
with its licence and where its source is, the licence texts in `licenses/` (those of the code of
other authors inside Qt in `licenses/qt/`), and the measured spectra the colour calibration uses
(CC BY 4.0, attribution in `licenses/reference-spectra.txt`). External tools and their models
are never part of a package. `starbench --self-test` checks an unpacked package: it starts the
graphical system, creates the main window and says whether that worked, without reading or
changing your settings.

The packages are not signed by an identified developer, so the system warns before the first start:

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

## Building from source

You can also build Starbench yourself. You need CMake 3.24 or newer, a C and a C++20 compiler, for
the graphical program Qt 6.4 or newer, and for the Python package Python 3.10 or newer with its
development files (`-DSTARBENCH_WITH_PYTHON=OFF` leaves the package out). The `release` preset also
needs Ninja:

```sh
cmake --preset release
cmake --build --preset release
```

The graphical program is then in `build/release/app` and `starbench-cli` in `build/release/cli`. The
Python package is not in the downloads: it comes from such a build, see [Python](python.md#import).
[Building](developer/building.md) says which libraries and packages are needed and describes the
options.

## First start

Start the program as described under [Installing](#installing). On the command line you can name files
to open them at once: `starbench <file>...`.

- A start picture shows while the program loads. You can switch it off in
  [Settings](user/settings.md#appearance).
- The first start asks whether Starbench should check for updates, as described under
  [Downloads](#downloads).
- The workspace is where image windows open. While no image is open, it says how to open one and
  offers **Start with a tutorial**.
- The **Device** menu chooses whether the computer's processor (CPU) or a graphics card (GPU)
  computes. See [Settings](user/settings.md#device).

## Open an image

Choose **File › Open...** (Ctrl+O), double-click the empty workspace or drop a file on the window.
**File › Open Recent** lists images opened before, and **File › Browse Files...** shows the files of
a folder with what their headers say. Starbench reads FITS, XISF and TIFF images and the raw files of
cameras. See [Opening and saving](user/opening-and-saving.md) and
[Image files](formats/image-files.md).

A stacked image is linear: its values are proportional to the light, and it looks almost black.
**View › Display Stretch** (Ctrl+A), or a click on the display stretch cell in the image window's bar,
brightens what you see and changes no sample of the image. See
[Display stretch](procedures/display_stretch.md).

## Apply a first process

[Auto Stretch](processes/auto_stretch.md) makes a linear image visible in the image itself:

1. Click the image window you want to change.
2. Choose **Process › Stretch › Auto Stretch**. A window with the settings opens. The **?** button
   explains them.
3. The image shows a preview of the result. **Preview** switches it off and on.
4. Press **Apply**.

**Edit › Undo** takes the step back and **Edit › Redo** makes it again. Most other processes work
the same way; see [Process windows](user/process-windows.md) and the [list of
processes](processes/README.md). To make a stack from your own frames, see
[Preprocessing](user/preprocessing.md).

## Save and export

- **File › Save** (Ctrl+S) or **File › Save As...** writes a FITS, XISF or TIFF file, or a Starbench
  project that keeps your layers.
- **File › Export...** writes a PNG or JPEG copy for sharing. The image keeps its own file.

See [Opening and saving](user/opening-and-saving.md).

## Tutorials

To try Starbench without an image of your own, choose **Help › Tutorials**, or **Start with a
tutorial** on the empty workspace. The window lists eight tutorials on simulated images and ticks
those you have completed on this computer. Your own images stay open.

| Tutorial | What you do |
|---|---|
| 1. Navigating the image | Zoom in on a pair of stars, pan across the nebula and return to the whole image |
| 2. Buttons on the image edge | Try the four view buttons, then use the name tab to duplicate and rename an image |
| 3. Discover the nebula | Reveal a faint nebula, apply the display stretch and try Undo and Redo |
| 4. Your first process preview | Adjust the midtone, compare the preview with the original and apply the result |
| 5. Working with layers | Duplicate a layer and control its effect with blending, opacity and visibility |
| 6. Understanding masks | Turn a selection into a mask, stretch the top layer and see how the mask keeps the sky dark |
| 7. Reading the histogram | See how the black point clips shadows and how midtones reveal faint detail |
| 8. Preprocessing and stacking | Look at lights, darks, bias frames and flats, make masters, calibrate the lights and stack five aligned exposures |

The **Learn** panel gives the steps. It pauses when you switch to another image, and **Close** hides
it and leaves your images open. **Continue** returns to the current exercise while its practice image
is still open. The marks for completed tutorials are kept; practice images and the current step are
not.

The last tutorial opens a practice window of Preprocessing with its own temporary folder. It leaves
your saved arrangement alone, and closing it removes the temporary files. Save the new image if you
want to keep the stack.

## See also

- [Using the program](user/README.md)
- [Command line](cli.md) and [Python](python.md)
- [Privacy and support](privacy.md)

[vc-runtime]: https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist
