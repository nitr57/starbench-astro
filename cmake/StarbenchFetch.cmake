# SPDX-License-Identifier: GPL-3.0-or-later

# starbench_verify_fetched_commit(<name> <source dir> <commit>)
#
# Stops the configuration if the sources that FetchContent checked out for <name> are not at
# <commit>. Libraries are fetched by release tag, which keeps the download small (a shallow clone
# cannot be made from a commit hash); a tag can be moved upstream, a commit cannot, so this check
# is what pins the sources.
#
# Nothing is checked when the sources were supplied by the user through
# FETCHCONTENT_SOURCE_DIR_<NAME>, or when they are not a git checkout.
function(starbench_verify_fetched_commit name source_dir commit)
    string(TOUPPER "${name}" _upper)
    if(FETCHCONTENT_SOURCE_DIR_${_upper} OR NOT EXISTS "${source_dir}/.git")
        return()
    endif()
    find_package(Git QUIET)
    if(NOT GIT_FOUND)
        message(FATAL_ERROR "${name}: git is needed to verify the fetched sources.")
    endif()
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${source_dir}" rev-parse HEAD
        OUTPUT_VARIABLE _actual
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _result
        ERROR_QUIET
    )
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "${name}: cannot read the commit of the sources in ${source_dir}.")
    endif()
    if(NOT _actual STREQUAL commit)
        message(FATAL_ERROR
            "${name}: the fetched sources are at commit ${_actual}, but ${commit} was expected. "
            "The upstream tag may have been moved. Do not build these sources before checking "
            "why.")
    endif()
endfunction()

# starbench_record_installed(<FetchContent name> <version>)
#
# Records that the build uses the library as it is installed on the build machine, in <version>,
# for the notices (cmake/StarbenchNotices.cmake), which list it with that version. A library built
# from fetched sources needs no record: FetchContent knows it.
function(starbench_record_installed name version)
    set_property(GLOBAL PROPERTY STARBENCH_INSTALLED_${name} "${version}")
endfunction()
