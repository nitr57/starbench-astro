# SPDX-License-Identifier: GPL-3.0-or-later

# The Python interface: the package starbench, made of the Python files in starbench/ and the
# extension module starbench._engine, which is compiled from src/ and contains the engine.
#
# The build directory holds an importable package: <build>/python/starbench/ gets copies of the
# Python files (renewed by every build when a file changed) and the extension module, for every
# configuration of a multi-config generator alike. So
#
#     PYTHONPATH=<build>/python python3 -c "import starbench"
#
# uses what was built last. Nothing is installed.

include(StarbenchPybind11)

# The directory to put on PYTHONPATH, and the package directory in it.
set(STARBENCH_PYTHON_PATH "${CMAKE_CURRENT_BINARY_DIR}")
set(STARBENCH_PYTHON_PACKAGE_DIR "${STARBENCH_PYTHON_PATH}/starbench")

# The Python files of the package, copied into the package directory of the build.
set(_python_files
    __init__.py
    _annotation.py
    _catalogue.py
    _preprocessing.py
    _processes.py
)
set(_copied_files "")
foreach(_file IN LISTS _python_files)
    set(_source "${CMAKE_CURRENT_SOURCE_DIR}/starbench/${_file}")
    set(_copy "${STARBENCH_PYTHON_PACKAGE_DIR}/${_file}")
    add_custom_command(OUTPUT "${_copy}"
        COMMAND "${CMAKE_COMMAND}" -E copy "${_source}" "${_copy}"
        DEPENDS "${_source}"
        COMMENT "Copying starbench/${_file} into the build directory"
        VERBATIM)
    list(APPEND _copied_files "${_copy}")
endforeach()
add_custom_target(starbench_python_files ALL DEPENDS ${_copied_files})

pybind11_add_module(starbench_python MODULE NO_EXTRAS
    src/binding.h
    src/catalogue.cpp
    src/channels.cpp
    src/declarations.cpp
    src/document.cpp
    src/execution.cpp
    src/external.cpp
    src/frames.cpp
    src/gpu.cpp
    src/history.cpp
    src/illumination.cpp
    src/image.cpp
    src/integration.cpp
    src/line_profile.cpp
    src/local_normalisation.cpp
    src/module.cpp
    src/mosaic.cpp
    src/preprocessing.cpp
    src/registration.cpp
    src/spectra.cpp
    src/star_field.cpp
)
# A generator expression in the output directory keeps multi-config generators from adding a
# directory per configuration, so the module lies next to the Python files in every
# configuration.
set_target_properties(starbench_python PROPERTIES
    OUTPUT_NAME _engine
    LIBRARY_OUTPUT_DIRECTORY "$<1:${STARBENCH_PYTHON_PACKAGE_DIR}>")
target_link_libraries(starbench_python PRIVATE starbench::engine)
# On Apple Silicon libc++ treats hidden and default-visible RTTI for the same type as
# unequal. Match the static engine so std::any_cast can read its process findings, and
# restrict exports at link time instead.
if(APPLE AND NOT DEFINED CMAKE_CXX_VISIBILITY_PRESET)
    set_target_properties(starbench_python PROPERTIES CXX_VISIBILITY_PRESET default)
    target_link_options(starbench_python PRIVATE "LINKER:-exported_symbol,_PyInit__engine")
endif()
add_dependencies(starbench_python starbench_python_files)
starbench_target_warnings(starbench_python)
starbench_target_exact_arithmetic(starbench_python)

# The libraries linked statically into the module keep their symbols to themselves. Without
# this, the module would export them (the engine and the libraries built from source are not
# compiled with hidden visibility), and its own calls to, say, zlib could be bound to another zlib
# that the process has loaded already. Only for ELF linkers; Windows DLLs export nothing by default
# and macOS binds symbols to their library (two-level namespace).
if(NOT WIN32 AND NOT APPLE)
    include(CheckLinkerFlag)
    check_linker_flag(CXX "-Wl,--exclude-libs,ALL" STARBENCH_LINKER_HAS_EXCLUDE_LIBS)
    if(STARBENCH_LINKER_HAS_EXCLUDE_LIBS)
        target_link_options(starbench_python PRIVATE "-Wl,--exclude-libs,ALL")
    endif()
endif()

# On Windows, Python looks for the DLLs an extension module needs in the module's directory, not
# on PATH. Installed libraries that come as DLLs are copied there. The module itself is listed as
# well, which copies nothing (it is already there) but keeps the command valid when there is no
# DLL to copy.
if(WIN32)
    add_custom_command(TARGET starbench_python POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            $<TARGET_RUNTIME_DLLS:starbench_python> $<TARGET_FILE:starbench_python>
            $<TARGET_FILE_DIR:starbench_python>
        COMMAND_EXPAND_LISTS)
endif()

if(STARBENCH_BUILD_TESTS)
    add_subdirectory(tests)
endif()
