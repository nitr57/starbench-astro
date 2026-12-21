<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Getting started

This page holds text moved from the former documentation and is not rewritten yet.

## Downloads

<!-- MOVED FROM README.md 83-104 -->

There are no releases yet. A release will be on the repository's Releases page with the packages
of the three systems, `SHA256SUMS` with their checksums, and the sources of the libraries
compiled into the programs and of the Qt modules in the packages
([details](licensing.md#sources)). Until then, and between releases, continuous integration
publishes the `starbench-sources` artifact first. It contains the exact Starbench source,
the sources of the libraries compiled into it, the Qt archives and their checksums. Packages
are available for up to 30 days and expire before their sources. In Actions, choose a
successful CI run for a push to `develop` in this repository and download the files under
Artifacts (sign-in required). Avoid builds from unreviewed pull requests.

Use **Help › Check for Updates** for a one-time check. In **Edit › Settings › Updates**,
choose **Stable** (the default, published GitHub releases) or **Nightly** (the latest
successful CI push to `develop`). Nightlies follow pushes, with no fixed nightly schedule.
Two builds can share a version number, so Nightly packages also compare CI run numbers.
Other builds use the build date when checking for Nightlies.

On first start, choose the channel (**Stable** is preselected) and whether to
[check on startup](privacy.md#update-checks). **Only Manually** or closing the
dialog saves the channel and leaves automatic checks off. When enabled, Starbench checks
once per normal desktop start and shows each new update once.
The popup opens the release or CI run in your browser on request. Download and install
the package yourself using the instructions below.

## Installing

<!-- MOVED FROM README.md 106-129 -->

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

<!-- MOVED FROM README.md 131-167 -->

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

## Tutorials

<!-- MOVED FROM README.md 298-340 -->

### Graphical program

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

## First start

<!-- MOVED FROM README.md 342-368 segment 1 -->

`starbench [file...]` opens the files; the build puts the program into `<build>/app`.

<!-- LINK DEFINITIONS FROM README.md 169 -->

[vc-runtime]: https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist
