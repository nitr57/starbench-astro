# SPDX-License-Identifier: GPL-3.0-or-later

# The Debian package for Ubuntu 26.04 or newer (STARBENCH_DEB): the ordinary installation under
# /usr (cmake/StarbenchInstallDirs.cmake), linked against Qt and the libraries of the
# distribution, made by CPack as starbench_<version>-<release>_<architecture>.deb. Included from
# cmake/StarbenchPackaging.cmake. Build it on the oldest release it is for, since the programs
# need the C library of the build machine or a newer one:
#
#     cmake -S . -B build/deb -G Ninja -DCMAKE_BUILD_TYPE=Release -DSTARBENCH_DEB=ON
#         -DSTARBENCH_BUILD_TESTS=OFF -DSTARBENCH_WITH_PYTHON=OFF
#         "-DSTARBENCH_DEB_MAINTAINER=<name> <<e-mail address>>"
#     cmake --build build/deb
#     cpack --config build/deb/CPackConfig.cmake -B build/deb/out
#
# The libraries the build machine has installed are used (on Ubuntu: qt6-base-dev,
# qt6-tools-dev, libtiff-dev, libraw-dev, libpng-dev, libjpeg-turbo8-dev, libzstd-dev,
# zlib1g-dev, libxisf-dev, libvulkan-dev, glslang-dev); one that is missing is built from source and
# linked into the programs, and the notices name it. The dependencies of the package on the
# libraries are found by dpkg-shlibdeps from the programs. Two are not visible to it and are named
# here: the Vulkan loader, which volk opens when the program runs, and a Vulkan driver, recommended.
#
# /usr/share/doc/starbench/copyright lists the software of other authors with its licence; the
# notices of the build (cmake/StarbenchNotices.cmake) with the licence texts are installed beside
# it as THIRD-PARTY-NOTICES.txt.

include_guard(GLOBAL)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "STARBENCH_DEB: a Debian package is made on Linux only.")
endif()
if(STARBENCH_PACKAGE)
    message(FATAL_ERROR "STARBENCH_DEB and STARBENCH_PACKAGE exclude each other: the Debian "
        "package uses the Qt of the distribution, the package for users carries its own.")
endif()
if(NOT CMAKE_INSTALL_PREFIX STREQUAL "/usr")
    message(FATAL_ERROR "STARBENCH_DEB: the package installs under /usr, and the programs look "
        "for their files under the prefix they were configured with; configure with "
        "-DCMAKE_INSTALL_PREFIX=/usr (the default with STARBENCH_DEB), not "
        "${CMAKE_INSTALL_PREFIX}.")
endif()

set(STARBENCH_DEB_MAINTAINER "" CACHE STRING
    "Maintainer of the Debian package, as \"Name <e-mail address>\"")
set(STARBENCH_DEB_RELEASE 1 CACHE STRING
    "Debian revision of the package, raised for a new package of the same version")
if(NOT STARBENCH_DEB_MAINTAINER MATCHES "^[^<>]+ <[^<>@ ]+@[^<>@ ]+>$")
    message(FATAL_ERROR "STARBENCH_DEB: give the maintainer of the package as "
        "-DSTARBENCH_DEB_MAINTAINER=\"Name <e-mail address>\".")
endif()

# --- The files Debian expects in /usr/share/doc/starbench -------------------------------------

set(_starbench_deb_dir "${PROJECT_BINARY_DIR}/deb")
file(MAKE_DIRECTORY "${_starbench_deb_dir}")

# copyright names the software of other authors with its licence and refers to the notices of the
# build for the rest; the notices hold the full licence texts, which Debian keeps out of copyright.
set(_starbench_deb_entries "")
foreach(_id IN LISTS STARBENCH_NOTICE_IDS)
    set(_entry "${STARBENCH_NOTICE_${_id}_NAME}")
    if(STARBENCH_NOTICE_${_id}_VERSION)
        string(APPEND _entry " ${STARBENCH_NOTICE_${_id}_VERSION}")
    endif()
    string(APPEND _starbench_deb_entries "  ${_entry}: ${STARBENCH_NOTICE_${_id}_LICENCE}\n")
endforeach()
string(CONCAT _starbench_copyright
    "Starbench ${PROJECT_VERSION}\n"
    "${STARBENCH_COPYRIGHT}\n"
    "Source: ${STARBENCH_REPOSITORY_URL}\n"
    "Licence: GPL-3.0-or-later, in LICENSE.txt beside this file and on Debian and Ubuntu in\n"
    "/usr/share/common-licenses/GPL-3.\n\n"
    "The programs contain or use the following software and data of other authors, each under\n"
    "its own licence. Where each comes from, its copyright and its licence text are in\n"
    "THIRD-PARTY-NOTICES.txt beside this file.\n\n"
    "${_starbench_deb_entries}")
file(WRITE "${_starbench_deb_dir}/copyright.new" "${_starbench_copyright}")
configure_file("${_starbench_deb_dir}/copyright.new" "${_starbench_deb_dir}/copyright" COPYONLY)
file(REMOVE "${_starbench_deb_dir}/copyright.new")
install(FILES "${STARBENCH_NOTICES_DIR}/THIRD-PARTY-NOTICES.txt"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(FILES "${_starbench_deb_dir}/copyright" DESTINATION "${CMAKE_INSTALL_DOCDIR}")

# The upstream changelog and the Debian one, compressed without a name or time in the header so
# that the same sources give the same files. The date of the Debian entry is that of the last
# commit, or SOURCE_DATE_EPOCH where it is set.
find_program(STARBENCH_GZIP gzip REQUIRED)
find_package(Git QUIET)
set(_starbench_deb_epoch "$ENV{SOURCE_DATE_EPOCH}")
if(NOT _starbench_deb_epoch AND GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${PROJECT_SOURCE_DIR}" log -1 --format=%ct
        OUTPUT_VARIABLE _starbench_deb_epoch
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
endif()
set(_starbench_saved_epoch "$ENV{SOURCE_DATE_EPOCH}")
if(_starbench_deb_epoch)
    set(ENV{SOURCE_DATE_EPOCH} "${_starbench_deb_epoch}")
endif()
string(TIMESTAMP _starbench_deb_date "%a, %d %b %Y %H:%M:%S +0000" UTC)
set(ENV{SOURCE_DATE_EPOCH} "${_starbench_saved_epoch}")
string(CONCAT _starbench_deb_changelog
    "starbench (${PROJECT_VERSION}-${STARBENCH_DEB_RELEASE}) unstable; urgency=medium\n\n"
    "  * Starbench ${PROJECT_VERSION}; the changes are in\n"
    "    /usr/share/doc/starbench/changelog.gz.\n\n"
    " -- ${STARBENCH_DEB_MAINTAINER}  ${_starbench_deb_date}\n")
file(WRITE "${_starbench_deb_dir}/changelog.Debian" "${_starbench_deb_changelog}")
configure_file("${PROJECT_SOURCE_DIR}/CHANGELOG.md" "${_starbench_deb_dir}/changelog" COPYONLY)
foreach(_name IN ITEMS changelog changelog.Debian)
    execute_process(
        COMMAND "${STARBENCH_GZIP}" -9 -n -f -k "${_starbench_deb_dir}/${_name}"
        RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "STARBENCH_DEB: gzip could not compress ${_name}.")
    endif()
    install(FILES "${_starbench_deb_dir}/${_name}.gz" DESTINATION "${CMAKE_INSTALL_DOCDIR}")
endforeach()

# --- CPack -------------------------------------------------------------------------------------

set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME starbench)
set(CPACK_PACKAGE_VENDOR "Starbench Astro")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "Astrophotography image processing for deep-sky images")
string(CONCAT CPACK_PACKAGE_DESCRIPTION
    "Starbench processes deep-sky images from the calibration and stacking of the\n"
    "frames to the finished picture: background extraction, colour calibration\n"
    "against star catalogues, noise reduction, stretching, curves and more, in a\n"
    "graphical program with layers and on the command line (starbench-cli). It\n"
    "reads and writes FITS, XISF and TIFF, reads the raw files of cameras, and\n"
    "computes on the graphics card through Vulkan where one is present.")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_VERBATIM_VARIABLES ON)
set(CPACK_STRIP_FILES ON)
set(CPACK_SOURCE_GENERATOR "")

set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_RELEASE "${STARBENCH_DEB_RELEASE}")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "${STARBENCH_DEB_MAINTAINER}")
set(CPACK_DEBIAN_PACKAGE_SECTION science)
set(CPACK_DEBIAN_PACKAGE_PRIORITY optional)
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "${STARBENCH_REPOSITORY_URL}")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_GENERATE_SHLIBS OFF)
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION ON)
set(CPACK_DEBIAN_COMPRESSION_TYPE xz)
set(_starbench_deb_depends "")
set(_starbench_deb_recommends "")
if(STARBENCH_WITH_VULKAN)
    list(APPEND _starbench_deb_depends libvulkan1)
    list(APPEND _starbench_deb_recommends "mesa-vulkan-drivers | vulkan-icd")
endif()
if(STARBENCH_WITH_APP)
    # The X11 platform plugin comes with libqt6gui6, which dpkg-shlibdeps finds; Wayland's
    # does not.
    list(APPEND _starbench_deb_recommends qt6-wayland)
    if(STARBENCH_WITH_TRANSLATIONS)
        # Qt's own German texts, for the standard buttons of the German program.
        list(APPEND _starbench_deb_recommends qt6-translations-l10n)
    endif()
    # Scripts of the user run in the Python of the system with numpy (docs/scripts.md).
    set(CPACK_DEBIAN_PACKAGE_SUGGESTS "python3, python3-numpy")
endif()
list(JOIN _starbench_deb_depends ", " CPACK_DEBIAN_PACKAGE_DEPENDS)
list(JOIN _starbench_deb_recommends ", " CPACK_DEBIAN_PACKAGE_RECOMMENDS)

include(CPack)

unset(_starbench_deb_dir)
unset(_starbench_deb_entries)
unset(_entry)
unset(_starbench_copyright)
unset(_starbench_deb_epoch)
unset(_starbench_saved_epoch)
unset(_starbench_deb_date)
unset(_starbench_deb_changelog)
unset(_starbench_deb_depends)
unset(_starbench_deb_recommends)
