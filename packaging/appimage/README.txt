Starbench Astro for Linux
=========================

Run with --cli to use starbench-cli. Without FUSE use --appimage-extract-and-run,
or use --appimage-extract in an empty directory and start squashfs-root/AppRun.
In the extracted copy you can replace the Qt libraries under lib/ and the
plugins under plugins/ with compatible builds. See THIRD-PARTY-NOTICES.txt
for the application, Qt and their sources.

The separate Type 2 AppImage launcher uses the MIT-licensed AppImage runtime,
squashfuse (BSD) and a static copy of libfuse (GNU LGPL 2.1). The runtime
uses the system glibc and zlib. It does not include musl or zstd. The AppImage
mount helper patch is applied to libfuse. See licenses/appimage/ for the
copyright notices, the LGPL and the licence terms.

To modify and relink the launcher offline, start in the extracted directory.
Use Linux x86_64 with GCC, Meson, Ninja, GNU Make, pkg-config, Autoconf,
Automake, Libtool, patch, zlib development headers and squashfs-tools.
The three original source archives and the recipe are in runtime-sources/.
To edit a library, add your changes in build-runtime.sh after unpacking.
Use a fresh build path without spaces outside the extracted tree.

  bash runtime-sources/build-runtime.sh ../runtime-build
  mksquashfs . ../payload.sqfs -noappend -all-root -comp gzip
  cat ../runtime-build/runtime ../payload.sqfs > ../Starbench.AppImage
  chmod +x ../Starbench.AppImage

The Starbench scripts AppRun and build-runtime.sh are under GPL-3.0-or-later.
See LICENSE.txt and the project source identified in THIRD-PARTY-NOTICES.txt.
