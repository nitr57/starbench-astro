# SPDX-License-Identifier: GPL-3.0-or-later

# starbench_qt_credits(<out> <file>)
#
# The acknowledgements that the licences of two components of Qt ask the documentation of a
# binary package to carry, for the Qt release that <file> (packaging/licenses/qt/
# THIRD-PARTY-CODE-IN-QT.txt) is written for, as one text in <out>:
#
# - libjpeg-turbo, in the JPEG image plugin: condition (2) of the IJG licence
#   (qtbase/src/3rdparty/libjpeg/ijg-license.txt) asks for the sentence that the software is
#   based in part on the work of the Independent JPEG Group.
# - FreeType, in Qt GUI: the FreeType License (qtbase/src/3rdparty/freetype/LICENSE.txt, FTL.TXT)
#   asks for a credit in the documentation and gives the form below for it, with the year of the
#   FreeType version used; the year is the last one of the copyright of FreeType's authors (from
#   1996) that Qt records for that version.
#
# Stops with an error if the file does not list both components or the year cannot be read, so
# that a file written for another Qt release is looked at again.
include_guard(GLOBAL)

function(starbench_qt_credits out file)
    file(READ "${file}" _text)
    if(NOT _text MATCHES "\nLibJPEG-turbo [0-9][^\n]*\n  In: ")
        message(FATAL_ERROR "${file} lists no LibJPEG-turbo; the acknowledgement of the "
            "Independent JPEG Group (cmake/StarbenchQtCredits.cmake) needs looking at.")
    endif()
    string(FIND "${_text}" "\nFreetype 2 2." _at)
    if(_at EQUAL -1)
        message(FATAL_ERROR "${file} lists no FreeType 2; the credit of the FreeType Project "
            "(cmake/StarbenchQtCredits.cmake) needs looking at.")
    endif()
    string(SUBSTRING "${_text}" ${_at} -1 _entry)
    string(FIND "${_entry}" "\n-----" _end)
    if(_end GREATER -1)
        string(SUBSTRING "${_entry}" 0 ${_end} _entry)
    endif()
    if(NOT _entry MATCHES "Copyright \\(c\\) 1996-([0-9][0-9][0-9][0-9]) David Turner, ")
        message(FATAL_ERROR "${file}: the copyright of FreeType's authors has no year; the "
            "credit of the FreeType Project (cmake/StarbenchQtCredits.cmake) needs looking at.")
    endif()
    set(${out}
        "This software is based in part on the work of the Independent JPEG Group. Portions of \
this software are copyright © ${CMAKE_MATCH_1} The FreeType Project (www.freetype.org). All \
rights reserved."
        PARENT_SCOPE)
endfunction()
