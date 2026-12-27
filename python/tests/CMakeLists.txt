# SPDX-License-Identifier: GPL-3.0-or-later

# Tests of the Python interface: pytest files, one ctest test per file, named python.<file>.
#
# They need numpy and pytest in the Python the module is built for. Without them the tests are
# reported as skipped, with the reason; with the environment variable
# STARBENCH_REQUIRE_PYTHON_TESTS=1 (set in continuous integration) that is a failure instead, at
# configure time and at test time (run_pytest.cmake). GPU tests follow STARBENCH_REQUIRE_GPU and
# STARBENCH_REQUIRE_VALIDATION like the C++ tests (see tests/test_support.h).

execute_process(
    COMMAND "${Python_EXECUTABLE}" -c "import numpy, pytest"
    RESULT_VARIABLE _modules_result
    OUTPUT_QUIET ERROR_QUIET)
if(NOT _modules_result EQUAL 0)
    string(CONCAT _problem "the Python tests need numpy and pytest, which ${Python_EXECUTABLE} "
        "cannot import (install them, for example with 'pip install numpy pytest')")
    if("$ENV{STARBENCH_REQUIRE_PYTHON_TESTS}" STREQUAL "1")
        message(FATAL_ERROR "STARBENCH_REQUIRE_PYTHON_TESTS=1, but ${_problem}.")
    endif()
    message(WARNING "${_problem}. They are reported as skipped.")
endif()

set(_test_files
    test_annotation.py
    test_catalogue.py
    test_channels.py
    test_continuum_subtraction.py
    test_dual_band.py
    test_colour_calibration.py
    test_colour_profile.py
    test_document.py
    test_execution.py
    test_external.py
    test_file_contents.py
    test_flux_calibration.py
    test_frames.py
    test_header.py
    test_gpu.py
    test_illumination.py
    test_image.py
    test_integration.py
    test_local_normalisation.py
    test_mosaic.py
    test_io.py
    test_linear_fit.py
    test_line_profile.py
    test_plate_solver.py
    test_preprocess.py
    test_preprocessing.py
    test_processes.py
    test_reference_gradient.py
    test_registration.py
    test_spectra.py
    test_star_field.py
    test_statistics.py
    test_threads.py
)

# What the build contains, for the tests to check against: the file formats it reads and writes,
# and whether it has GPU support.
set(_formats fits)
foreach(_format IN ITEMS xisf tiff)
    string(TOUPPER "${_format}" _upper)
    if(STARBENCH_WITH_${_upper})
        list(APPEND _formats ${_format})
    endif()
endforeach()
list(JOIN _formats "," _formats)
if(STARBENCH_WITH_VULKAN)
    set(_gpu_support 1)
else()
    set(_gpu_support 0)
endif()

set(_environment
    # No __pycache__ directories in the source tree.
    PYTHONDONTWRITEBYTECODE=1
    # A Python traceback if the process crashes.
    PYTHONFAULTHANDLER=1
    STARBENCH_TEST_FORMATS=${_formats}
    STARBENCH_TEST_GPU_SUPPORT=${_gpu_support}
    STARBENCH_TEST_CLI=$<TARGET_FILE:starbench-cli>
    STARBENCH_TEST_CHECK_LINE_PROFILE=$<TARGET_FILE:check_cli_line_profile>
    STARBENCH_TEST_FAKE_TOOL=$<TARGET_FILE:fake_external_tool>
    STARBENCH_TEST_FAKE_CURL=$<TARGET_FILE:fake_curl>
    STARBENCH_TEST_MAKE_PLATE_FIELD=$<TARGET_FILE:make_plate_field>
    STARBENCH_TEST_MAKE_COLOUR_FIELD=$<TARGET_FILE:make_colour_field>
    STARBENCH_TEST_MAKE_PREPROCESSING_FRAMES=$<TARGET_FILE:make_preprocessing_frames>
    # No test finds a real external tool by itself.
    STARBENCH_EXTERNAL_TOOL_DISCOVERY=0
)

foreach(_file IN LISTS _test_files)
    get_filename_component(_name "${_file}" NAME_WE)
    string(REGEX REPLACE "^test_" "" _name "${_name}")
    add_test(NAME python.${_name}
        COMMAND "${CMAKE_COMMAND}"
            "-DPYTHON=${Python_EXECUTABLE}"
            "-DTEST_FILE=${CMAKE_CURRENT_SOURCE_DIR}/${_file}"
            "-DBASE_TEMP=${CMAKE_CURRENT_BINARY_DIR}/output/${_name}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/run_pytest.cmake")
    set_tests_properties(python.${_name} PROPERTIES
        # The package in the build directory comes first, before any installed starbench.
        ENVIRONMENT_MODIFICATION "PYTHONPATH=path_list_prepend:${STARBENCH_PYTHON_PATH}"
        ENVIRONMENT "${_environment};STARBENCH_SYNTHETIC_CURVES=1"
        SKIP_REGULAR_EXPRESSION "Python tests skipped")
endforeach()
