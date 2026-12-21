# SPDX-License-Identifier: GPL-3.0-or-later

# Runs one file of the Python tests with pytest.
#
# Usage: cmake -DPYTHON=<interpreter> -DTEST_FILE=<test file> -DBASE_TEMP=<directory>
#              -P run_pytest.cmake
#
# If the interpreter cannot import numpy or pytest, the script prints "Python tests skipped" with
# the reason (which the test's SKIP_REGULAR_EXPRESSION turns into a skipped test), unless
# STARBENCH_REQUIRE_PYTHON_TESTS=1 is set in the environment; then it fails. BASE_TEMP is the
# directory for the files the tests write; pytest empties it first. pytest writes no cache (the
# option is in pytest.ini).

foreach(_module IN ITEMS numpy pytest)
    execute_process(
        COMMAND "${PYTHON}" -c "import ${_module}"
        RESULT_VARIABLE _result
        OUTPUT_QUIET ERROR_QUIET)
    if(NOT _result EQUAL 0)
        set(_problem "${PYTHON} cannot import ${_module}")
        if("$ENV{STARBENCH_REQUIRE_PYTHON_TESTS}" STREQUAL "1")
            message(FATAL_ERROR "STARBENCH_REQUIRE_PYTHON_TESTS=1, but ${_problem}.")
        endif()
        message("Python tests skipped: ${_problem}.")
        return()
    endif()
endforeach()

# pytest creates BASE_TEMP itself, but not its parent.
get_filename_component(_parent "${BASE_TEMP}" DIRECTORY)
file(MAKE_DIRECTORY "${_parent}")

execute_process(
    COMMAND "${PYTHON}" -m pytest "--basetemp=${BASE_TEMP}" "${TEST_FILE}"
    RESULT_VARIABLE _result)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "pytest failed (exit code ${_result}): ${TEST_FILE}")
endif()
