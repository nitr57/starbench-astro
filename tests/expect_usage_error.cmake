# SPDX-License-Identifier: GPL-3.0-or-later

# Runs the command-line program given in CLI with an unknown argument and checks that it exits
# with code 2 and reports the argument on stderr.
#
# Usage: cmake -DCLI=<path to starbench-cli> [-DEMULATOR=<program and arguments separated by '|'>]
#              -P expect_usage_error.cmake
#
# EMULATOR runs the program in a cross build (Wine for Windows programs built on Linux).

string(REPLACE "|" ";" emulator "${EMULATOR}")

execute_process(
    COMMAND ${emulator} "${CLI}" --no-such-option
    RESULT_VARIABLE exit_code
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
)

if(NOT exit_code STREQUAL "2")
    message(FATAL_ERROR "Expected exit code 2, got '${exit_code}'.\nstderr:\n${stderr}")
endif()
if(NOT stderr MATCHES "unknown argument '--no-such-option'")
    message(FATAL_ERROR "stderr does not name the unknown argument:\n${stderr}")
endif()
if(NOT stdout STREQUAL "")
    message(FATAL_ERROR "Expected no output on stdout, got:\n${stdout}")
endif()
