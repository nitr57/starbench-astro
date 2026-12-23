# SPDX-License-Identifier: GPL-3.0-or-later

# What the notices of a package say about where its sources are (cmake/StarbenchPackaging.cmake).
# Continuous integration and the release workflow tell the build where they publish the sources;
# a package made elsewhere says only what the build knows, and says what it does not know.
include_guard(GLOBAL)

# starbench_package_source_text(<out> <given> <commit> <changes> <version> <repository>)
#
# The place of Starbench's own source in <out>: <given> (STARBENCH_PACKAGE_SOURCE) as it is;
# without it the commit the build was made from (<commit>, empty when the sources are no git
# checkout; <changes> true when they differ from it) in <repository>, saying that where it is
# published was not given and was not checked.
function(starbench_package_source_text out given commit changes version repository)
    string(CONCAT _not_given "the build was not told where the source of this package is "
        "published (STARBENCH_PACKAGE_SOURCE)")
    if(given)
        set(_text "${given}")
    elseif(commit AND changes)
        string(CONCAT _text "Starbench ${version}, commit ${commit} of ${repository}, with "
            "changes that were not committed, so the commit is not the whole source of this "
            "package; ${_not_given}.")
    elseif(commit)
        string(CONCAT _text "Starbench ${version}, commit ${commit} of ${repository}; "
            "${_not_given}, and it was not checked that this commit is published there.")
    else()
        string(CONCAT _text "Starbench ${version}, built from sources without their git "
            "history, so the commit is not known; the project's repository is ${repository}, "
            "and ${_not_given}.")
    endif()
    set(${out} "${_text}" PARENT_SCOPE)
endfunction()

# starbench_third_party_sources_place(<out> <given>)
#
# Where the archive of the sources of the libraries compiled into the programs is, in <out>, as
# it follows the archive's name in the notices: at <given> (STARBENCH_PACKAGE_THIRD_PARTY_SOURCE)
# if that is an address, <given> as it is if it is other text; without it, which build target
# writes the archive, and that whether it was made and where it is offered was not given.
function(starbench_third_party_sources_place out given)
    if(given MATCHES "^[a-z]+://")
        set(_text "at ${given}")
    elseif(given)
        set(_text "${given}")
    else()
        string(CONCAT _text "which the build target starbench_third_party_sources of the build "
            "that made this package writes from the sources it used; the build was not told "
            "whether that archive was made or where it is offered "
            "(STARBENCH_PACKAGE_THIRD_PARTY_SOURCE)")
    endif()
    set(${out} "${_text}" PARENT_SCOPE)
endfunction()

# starbench_qt_source_text(<out> <modules> <version> <release> <copies>)
#
# Where the sources of the Qt modules of a package are, in <out>: the source archives of
# <modules> (a list, such as qtbase;qtsvg) of Qt <version>, in the folder <release> of Qt's
# download server and of its archive, and, where <copies> (STARBENCH_PACKAGE_QT_SOURCE) is
# given, where copies of them are, as it is.
function(starbench_qt_source_text out modules version release copies)
    set(_archives "")
    foreach(_module IN LISTS modules)
        list(APPEND _archives "${_module}-everywhere-src-${version}.tar.xz")
    endforeach()
    list(LENGTH _archives _count)
    if(_count GREATER 1)
        list(POP_BACK _archives _last)
        list(JOIN _archives ", " _archives)
        set(_archives "${_archives} and ${_last}")
    endif()
    string(CONCAT _text "${_archives}, the source of the Qt modules in this package, at "
        "https://download.qt.io/official_releases/${release} or, once the release is no longer "
        "current, at https://download.qt.io/archive/${release}")
    if(copies)
        string(APPEND _text "; copies of these archives: ${copies}")
    endif()
    set(${out} "${_text}" PARENT_SCOPE)
endfunction()
