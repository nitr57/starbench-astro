# SPDX-License-Identifier: GPL-3.0-or-later

# Copies Qt and MinGW's run-time libraries into a package for Windows made on Linux with MinGW
# (cmake/toolchains/mingw-w64.cmake), where windeployqt, a Windows program, cannot run. Run at
# install time from an install(CODE) of cmake/StarbenchDeployQt.cmake, which sets:
#
#   STARBENCH_DEPLOY_PROGRAMS     the installed programs, relative to the installation
#   STARBENCH_DEPLOY_QT_PREFIX    Qt for Windows (holds bin/ and plugins/)
#   STARBENCH_DEPLOY_PLUGINS      the Qt plugins to copy, as <type>/<name>.dll
#   STARBENCH_DEPLOY_DLL_DIRS     folders of MinGW's run-time DLLs
#   STARBENCH_DEPLOY_OBJDUMP      MinGW's objdump, which reads the imports of the DLLs
#   STARBENCH_DEPLOY_STRIP        MinGW's strip, for its run-time DLLs, which some distributions
#                                 ship with debug information (libstdc++ ten times its size)
#
# The plugins go to plugins/, the DLLs that the programs and the plugins need, followed from
# one DLL to the next, next to the programs. DLLs that are found in none of the folders are those
# of Windows itself (KERNEL32.dll, msvcrt.dll, ...), which every Windows has; a Qt or MinGW DLL
# among them stops the installation, since the package would not start without it.

# The install script runs separately from the project configuration.
cmake_policy(PUSH)
cmake_policy(VERSION 3.24)

set(_prefix "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}")

set(_plugins "")
foreach(_plugin IN LISTS STARBENCH_DEPLOY_PLUGINS)
    get_filename_component(_type "${_plugin}" DIRECTORY)
    file(INSTALL "${STARBENCH_DEPLOY_QT_PREFIX}/plugins/${_plugin}"
        DESTINATION "${_prefix}/plugins/${_type}")
    list(APPEND _plugins "${_prefix}/plugins/${_plugin}")
endforeach()

# The plugins are found through qt.conf next to the programs, as windeployqt writes it.
file(WRITE "${_prefix}/qt.conf" "[Paths]\nPrefix = .\nPlugins = plugins\n")

set(_programs "")
foreach(_program IN LISTS STARBENCH_DEPLOY_PROGRAMS)
    list(APPEND _programs "${_prefix}/${_program}")
endforeach()

# The DLLs are followed by hand rather than with file(GET_RUNTIME_DEPENDENCIES): on Linux it looks
# for the lower-case names Windows compares (qt6core.dll) and misses Qt6Core.dll. The folders are
# searched in order; MinGW's run-time DLLs come first, since those of the compiler that built the
# programs are at least as new as the copies Qt ships.
foreach(_dir IN LISTS STARBENCH_DEPLOY_DLL_DIRS ITEMS "${STARBENCH_DEPLOY_QT_PREFIX}/bin")
    file(GLOB _dlls "${_dir}/*.dll")
    foreach(_dll IN LISTS _dlls)
        get_filename_component(_name "${_dll}" NAME)
        string(TOLOWER "${_name}" _key)
        if(NOT DEFINED _dll_${_key})
            set(_dll_${_key} "${_dll}")
        endif()
    endforeach()
endforeach()

set(_from_compiler "")
foreach(_dir IN LISTS STARBENCH_DEPLOY_DLL_DIRS)
    file(REAL_PATH "${_dir}" _dir)
    list(APPEND _from_compiler "${_dir}")
endforeach()

set(_queue ${_programs} ${_plugins})
set(_seen "")
set(_copied "")
while(_queue)
    list(POP_FRONT _queue _file)
    execute_process(COMMAND "${STARBENCH_DEPLOY_OBJDUMP}" -p "${_file}"
        OUTPUT_VARIABLE _headers RESULT_VARIABLE _result ERROR_VARIABLE _error)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "objdump could not read ${_file}: ${_error}")
    endif()
    string(REGEX MATCHALL "DLL Name: [^\r\n]+" _imports "${_headers}")
    foreach(_import IN LISTS _imports)
        string(REGEX REPLACE "^DLL Name: " "" _name "${_import}")
        string(STRIP "${_name}" _name)
        string(TOLOWER "${_name}" _key)
        if(_key IN_LIST _seen)
            continue()
        endif()
        list(APPEND _seen "${_key}")
        if(DEFINED _dll_${_key})
            file(INSTALL "${_dll_${_key}}" DESTINATION "${_prefix}")
            get_filename_component(_source_dir "${_dll_${_key}}" DIRECTORY)
            file(REAL_PATH "${_source_dir}" _source_dir)
            if(_source_dir IN_LIST _from_compiler AND STARBENCH_DEPLOY_STRIP)
                get_filename_component(_installed "${_dll_${_key}}" NAME)
                execute_process(COMMAND "${STARBENCH_DEPLOY_STRIP}" --strip-debug
                    "${_prefix}/${_installed}" RESULT_VARIABLE _result)
                if(NOT _result EQUAL 0)
                    message(FATAL_ERROR "strip failed on ${_prefix}/${_installed}")
                endif()
            endif()
            list(APPEND _copied "${_name}")
            list(APPEND _queue "${_dll_${_key}}")
        elseif(_key MATCHES "^(qt6|lib)")
            message(FATAL_ERROR "The package needs ${_name} (imported by ${_file}), which is in "
                "none of ${STARBENCH_DEPLOY_DLL_DIRS} and ${STARBENCH_DEPLOY_QT_PREFIX}/bin.")
        endif()
    endforeach()
endwhile()
list(SORT _copied CASE INSENSITIVE)
list(JOIN _copied ", " _copied)
message(STATUS "Copied into the package: ${_copied}")

cmake_policy(POP)
