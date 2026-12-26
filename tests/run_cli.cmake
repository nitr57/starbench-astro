# SPDX-License-Identifier: GPL-3.0-or-later

# Runs the command-line program and checks its exit code and output.
#
# Usage: cmake -DCLI=<path to starbench-cli> -DARGS=<arguments separated by '|'>
#              -DEXIT_CODE=<expected exit code>
#              [-DSTDOUT_MATCHES=<regex>] [-DSTDOUT_LACKS=<regex>] [-DSTDERR_MATCHES=<regex>]
#              [-DSTDERR_LACKS=<regex>] [-DSTDERR_ONE_LINE=ON] [-DSTDOUT_EMPTY=ON]
#              [-DREMOVE_FIRST=<file>] [-DNEEDS_GPU=ON] [-DINPUT_FILE=<file>]
#              [-DEMULATOR=<program and arguments separated by '|'>]
#              -P run_cli.cmake
#
# EMULATOR runs the program in a cross build (Wine for Windows programs built on Linux).
#
# INPUT_FILE is the standard input of the program (by default it inherits that of the test).
#
# REMOVE_FIRST names an output file that is removed before the program runs, so that a later
# test cannot see the file of an earlier run. With NEEDS_GPU, the command may also fail because
# there is no usable GPU device; the script then prints "GPU test skipped" (which the test's
# SKIP_REGULAR_EXPRESSION turns into a skipped test), unless STARBENCH_REQUIRE_GPU=1 is set in the
# environment.

string(REPLACE "|" ";" arguments "${ARGS}")
string(REPLACE "|" ";" emulator "${EMULATOR}")

if(DEFINED REMOVE_FIRST)
    file(REMOVE "${REMOVE_FIRST}")
endif()

set(input_option)
if(DEFINED INPUT_FILE)
    set(input_option INPUT_FILE "${INPUT_FILE}")
endif()

execute_process(
    COMMAND ${emulator} "${CLI}" ${arguments}
    ${input_option}
    RESULT_VARIABLE exit_code
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
)

set(report "Command: ${CLI} ${arguments}\nExit code: ${exit_code}\n")
string(APPEND report "stdout:\n${stdout}\nstderr:\n${stderr}")

if(NEEDS_GPU AND exit_code STREQUAL "1" AND stderr MATCHES "no GPU device can be used"
   AND NOT "$ENV{STARBENCH_REQUIRE_GPU}" STREQUAL "1")
    message("GPU test skipped: ${stderr}")
    return()
endif()
if(NOT exit_code STREQUAL "${EXIT_CODE}")
    message(FATAL_ERROR "Expected exit code ${EXIT_CODE}.\n${report}")
endif()
if(DEFINED STDOUT_MATCHES AND NOT stdout MATCHES "${STDOUT_MATCHES}")
    message(FATAL_ERROR "stdout does not match '${STDOUT_MATCHES}'.\n${report}")
endif()
if(DEFINED STDOUT_LACKS AND stdout MATCHES "${STDOUT_LACKS}")
    message(FATAL_ERROR "stdout matches '${STDOUT_LACKS}'.\n${report}")
endif()
if(DEFINED STDERR_MATCHES AND NOT stderr MATCHES "${STDERR_MATCHES}")
    message(FATAL_ERROR "stderr does not match '${STDERR_MATCHES}'.\n${report}")
endif()
if(DEFINED STDERR_LACKS AND stderr MATCHES "${STDERR_LACKS}")
    message(FATAL_ERROR "stderr matches '${STDERR_LACKS}'.\n${report}")
endif()
if(STDERR_ONE_LINE AND NOT stderr MATCHES "^[^\n]+\n$")
    message(FATAL_ERROR "Expected exactly one line on stderr.\n${report}")
endif()
if(STDOUT_EMPTY AND NOT stdout STREQUAL "")
    message(FATAL_ERROR "Expected no output on stdout.\n${report}")
endif()
