# SPDX-License-Identifier: GPL-3.0-or-later

# Makes the archive of the sources of the libraries compiled into the programs of a package,
# exactly as the build fetched them, so that whoever passes the package on can give the source of
# every library in it (GPL-3.0 section 6): the target starbench_third_party_sources of
# cmake/StarbenchPackaging.cmake runs this script, and the release workflow attaches the archive
# to the release beside the packages.
#
#   cmake -DLIST=<file> -DNAME=<top folder> -DOUTPUT=<archive .tar.xz>
#         [-DSTARBENCH_VERSION=<version>] [-DSTARBENCH_SOURCE_DIR=<dir>] [-DGIT_EXECUTABLE=<git>]
#         -P cmake/StarbenchThirdPartySources.cmake
#
# LIST has one line per library: "<folder>|<source dir>|<commit>|<name>|<version>|<upstream>".
# The archive holds <NAME>/README.txt, which lists them, and <NAME>/<folder>/ with every file of
# the library's sources except git's own (.git) and those git ignores (made there by the build);
# a source folder that is a git checkout of a <commit> must be at it and otherwise unchanged, or
# the archive is not made.
#
# The archive is reproducible: the same sources give the same bytes wherever and whenever it is
# made. Members are sorted by name, owned by 0:0 without user and group names, with the modes
# 644 and 755 only, and dated at SOURCE_DATE_EPOCH if it is set, otherwise at the time of the
# commit of Starbench's sources, otherwise at 2000-01-01; xz compresses in one thread. CMake's own
# archives record the user's name and the modes of the build machine, so GNU tar (tar or gtar)
# and xz do the work; both are needed.

# Script mode starts without the project's policies for empty list fields and IN_LIST.
cmake_minimum_required(VERSION 3.24)

foreach(_variable IN ITEMS LIST NAME OUTPUT)
    if(NOT ${_variable})
        message(FATAL_ERROR "StarbenchThirdPartySources.cmake needs -D${_variable}=...")
    endif()
endforeach()

find_program(_tar NAMES gtar tar)
find_program(_xz NAMES xz)
set(_gnu_tar FALSE)
if(_tar)
    execute_process(COMMAND "${_tar}" --version OUTPUT_VARIABLE _tar_version ERROR_QUIET)
    if(_tar_version MATCHES "GNU tar")
        set(_gnu_tar TRUE)
    endif()
endif()
if(NOT _gnu_tar OR NOT _xz)
    message(FATAL_ERROR "The archive of the third-party sources needs GNU tar (as tar or gtar) "
        "and xz, so that it is the same wherever it is made; found: tar '${_tar}' "
        "(GNU tar: ${_gnu_tar}), xz '${_xz}'.")
endif()

# The time of every member.
set(_mtime 946684800)
if(DEFINED ENV{SOURCE_DATE_EPOCH})
    set(_mtime "$ENV{SOURCE_DATE_EPOCH}")
elseif(GIT_EXECUTABLE AND EXISTS "${STARBENCH_SOURCE_DIR}/.git")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${STARBENCH_SOURCE_DIR}" log -1 --format=%ct
        OUTPUT_VARIABLE _commit_time OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(_commit_time MATCHES "^[0-9]+$")
        set(_mtime "${_commit_time}")
    endif()
endif()

file(STRINGS "${LIST}" _lines)
list(SORT _lines)
get_filename_component(_output_dir "${OUTPUT}" DIRECTORY)
set(_work "${_output_dir}/work")
file(REMOVE_RECURSE "${_work}")
file(MAKE_DIRECTORY "${_work}/${NAME}")

string(CONCAT _readme
    "The sources of the libraries compiled into the programs of Starbench ${STARBENCH_VERSION}\n"
    "\n"
    "Each folder holds the source of one library exactly as the build of the packages fetched\n"
    "it, without git's own files; THIRD-PARTY-NOTICES.txt of a package names the folder of each\n"
    "library compiled into it, its licence, and the licence texts.\n"
    "\n")
set(_members "")
set(_transforms "")
set(_excludes "")
set(_ignored "")
set(_names "")
foreach(_line IN LISTS _lines)
    string(REPLACE "|" ";" _fields "${_line}")
    list(LENGTH _fields _count)
    if(NOT _count EQUAL 6)
        message(FATAL_ERROR "${LIST}: not a line of six fields: ${_line}")
    endif()
    list(GET _fields 0 _folder)
    list(GET _fields 1 _dir)
    list(GET _fields 2 _commit)
    list(GET _fields 3 _title)
    list(GET _fields 4 _version)
    list(GET _fields 5 _upstream)
    if(NOT IS_DIRECTORY "${_dir}")
        message(FATAL_ERROR "The sources of ${_title} are missing: ${_dir}")
    endif()
    # A source fetched as a git checkout, whose commit the build recorded.
    if(_commit AND EXISTS "${_dir}/.git")
        if(NOT GIT_EXECUTABLE)
            message(FATAL_ERROR "git is needed to check the sources of ${_title} in ${_dir}.")
        endif()
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${_dir}" rev-parse HEAD
            OUTPUT_VARIABLE _actual OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(NOT _actual STREQUAL _commit)
            message(FATAL_ERROR "The sources of ${_title} in ${_dir} are at commit "
                "'${_actual}', but the build used ${_commit}; configure the build again.")
        endif()
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" --no-optional-locks -C "${_dir}" status
                --porcelain --ignored --untracked-files=all
            RESULT_VARIABLE _result OUTPUT_VARIABLE _status ERROR_QUIET)
        if(NOT _result STREQUAL "0")
            message(FATAL_ERROR "Could not check the sources of ${_title}.")
        endif()
        string(REGEX REPLACE "\n$" "" _status "${_status}")
        string(REPLACE "\n" ";" _status "${_status}")
        set(_changes "")
        set(_ignored "")
        foreach(_entry IN LISTS _status)
            # Files that git ignores were made in the sources by the build (such as Python's
            # caches), not fetched: they are left out. Anything else is a change.
            if(_entry MATCHES "^!! (.*[^/])/?$")
                list(APPEND _ignored "${CMAKE_MATCH_1}")
            elseif(_entry)
                string(APPEND _changes "${_entry}\n")
            endif()
        endforeach()
        if(_changes)
            message(FATAL_ERROR "The sources of ${_title} in ${_dir} differ from what was "
                "fetched:\n${_changes}They are not archived as the source of the package.")
        endif()
    endif()
    get_filename_component(_parent "${_dir}" DIRECTORY)
    get_filename_component(_base "${_dir}" NAME)
    foreach(_path IN LISTS _ignored)
        list(APPEND _excludes "--exclude=${_base}/${_path}")
    endforeach()
    set(_ignored "")
    if(_base IN_LIST _names OR _base STREQUAL NAME)
        message(FATAL_ERROR "Two sources share the folder name ${_base}; give them sources in "
            "folders of different names.")
    endif()
    list(APPEND _names "${_base}")
    string(REGEX REPLACE "([][.*^$\\\\])" "\\\\\\1" _pattern "${_base}")
    list(APPEND _members -C "${_parent}" "${_base}")
    list(APPEND _transforms "--transform=s,^${_pattern},${NAME}/${_folder},rSh")
    string(APPEND _readme "${_folder}/\n"
        "    ${_title} ${_version}\n"
        "    from ${_upstream}\n")
    string(FIND "${_version}" "${_commit}" _named)
    if(_commit AND _named EQUAL -1)
        string(APPEND _readme "    commit ${_commit}\n")
    endif()
endforeach()
file(WRITE "${_work}/${NAME}/README.txt" "${_readme}")

set(_partial "${OUTPUT}.partial")
execute_process(
    COMMAND "${_tar}" --create --file=- --format=gnu --sort=name --owner=0 --group=0
        --numeric-owner "--mtime=@${_mtime}" --mode=u=rwX,go=rX --exclude=.git
        ${_excludes} ${_transforms} -C "${_work}" "${NAME}" ${_members}
    COMMAND "${_xz}" --threads=1 -9 --check=crc64 --stdout
    OUTPUT_FILE "${_partial}"
    RESULTS_VARIABLE _results
    ERROR_VARIABLE _errors)
foreach(_result IN LISTS _results)
    if(NOT _result EQUAL 0)
        file(REMOVE "${_partial}")
        message(FATAL_ERROR "The archive of the third-party sources could not be made "
            "(${_results}):\n${_errors}")
    endif()
endforeach()
file(RENAME "${_partial}" "${OUTPUT}")
file(REMOVE_RECURSE "${_work}")
file(SIZE "${OUTPUT}" _size)
file(SHA256 "${OUTPUT}" _sha256)
math(EXPR _kib "${_size} / 1024")
message(STATUS "${OUTPUT}: ${_kib} KiB, SHA-256 ${_sha256}")
