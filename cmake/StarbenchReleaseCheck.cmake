# SPDX-License-Identifier: GPL-3.0-or-later

# Checks a version tag before a release is made from it (.github/workflows/release.yml) and
# writes the release's text: the tag must be v<version> for the version of CMakeLists.txt, and
# CHANGELOG.md must have the section of that version, which becomes the text of the release.
#
#   cmake -DTAG=<tag> [-DNOTES=<file>] [-DSOURCE_DIR=<repository>]
#         -P cmake/StarbenchReleaseCheck.cmake
#
# SOURCE_DIR defaults to the folder above this script's. NOTES receives the body of the section,
# without its heading. Runs anywhere CMake does, so the same check can be run before tagging.

if(NOT TAG)
    message(FATAL_ERROR "StarbenchReleaseCheck.cmake needs -DTAG=<tag>, such as v1.2.3.")
endif()
if(NOT SOURCE_DIR)
    get_filename_component(SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}" DIRECTORY)
endif()

if(NOT TAG MATCHES "^v([0-9]+\\.[0-9]+\\.[0-9]+)$")
    message(FATAL_ERROR "The tag '${TAG}' is not a version tag v<major>.<minor>.<patch>.")
endif()
set(_version "${CMAKE_MATCH_1}")

file(STRINGS "${SOURCE_DIR}/CMakeLists.txt" _project
    REGEX "^project\\(starbench VERSION [0-9]+\\.[0-9]+\\.[0-9]+")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" _project_version "${_project}")
if(NOT _project_version STREQUAL _version)
    message(FATAL_ERROR "The tag ${TAG} is not the version of CMakeLists.txt "
        "(${_project_version}); tag the commit that raised the version to ${_version}.")
endif()

# The section of the version: from its heading "## [<version>] - <date>" to the next heading of
# that level.
file(READ "${SOURCE_DIR}/CHANGELOG.md" _changelog)
string(REPLACE "\r\n" "\n" _changelog "${_changelog}")
string(REPLACE "." "\\." _escaped "${_version}")
string(REGEX MATCH "\n## \\[${_escaped}\\] - [0-9]+-[0-9]+-[0-9]+\n" _heading "${_changelog}")
if(NOT _heading)
    message(FATAL_ERROR "CHANGELOG.md has no section '## [${_version}] - <date>'; the release "
        "of ${_version} takes its text from it.")
endif()
string(FIND "${_changelog}" "${_heading}" _start)
string(LENGTH "${_heading}" _length)
math(EXPR _start "${_start} + ${_length}")
string(SUBSTRING "${_changelog}" ${_start} -1 _section)
string(FIND "${_section}" "\n## " _end)
if(NOT _end EQUAL -1)
    string(SUBSTRING "${_section}" 0 ${_end} _section)
endif()
string(STRIP "${_section}" _section)
if(NOT _section MATCHES "\n- |^- ")
    message(FATAL_ERROR "The section of ${_version} in CHANGELOG.md has no entries.")
endif()

if(NOTES)
    file(WRITE "${NOTES}" "${_section}\n")
endif()
string(STRIP "${_heading}" _heading)
message(STATUS "${TAG}: version ${_version} of CMakeLists.txt, ${_heading} in CHANGELOG.md")
