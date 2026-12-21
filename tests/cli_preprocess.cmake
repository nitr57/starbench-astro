# SPDX-License-Identifier: GPL-3.0-or-later

# The command preprocess from raw frames to stacks, on the synthetic frames of one night
# (make_preprocessing_frames): the check without an output folder, the plan as JSON with the keys
# of its groups and stacks, an arrangement written with a preset, a switch and own settings of a
# group and of a stack and read back, its plan as text, its run with the report as a file, a
# second run that the results of the first keep from starting, and a third that replaces them;
# then lights that say where they point with a local catalogue of their stars: a run that solves
# its stacks offline, the check of the findings alone as JSON, and the run resumed from its output
# folder, which takes what is unchanged from the record of the run and makes again what is gone;
# Review before integrating, which the command does not stop for, the time of a run, and lights
# left out by hand and taken back with --resume.
#
# Usage: cmake -DCLI=<starbench-cli> -DMAKE_FRAMES=<make_preprocessing_frames> -DFOLDER=<folder>
#              [-DEMULATOR=<program and arguments separated by '|'>] -P cli_preprocess.cmake

string(REPLACE "|" ";" emulator "${EMULATOR}")

file(REMOVE_RECURSE "${FOLDER}")
execute_process(COMMAND ${emulator} "${MAKE_FRAMES}" "${FOLDER}/frames" RESULT_VARIABLE made)
if(NOT made EQUAL 0)
    message(FATAL_ERROR "make_preprocessing_frames failed: ${made}")
endif()

# Runs the command with the arguments (a list) and checks its exit code; out and err receive what
# it wrote.
function(preprocess expected out err)
    execute_process(COMMAND ${emulator} "${CLI}" preprocess ${ARGN}
        RESULT_VARIABLE code OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT code STREQUAL "${expected}")
        message(FATAL_ERROR "preprocess ${ARGN}\nExpected exit code ${expected}, got ${code}.\n"
            "stdout:\n${stdout}\nstderr:\n${stderr}")
    endif()
    set(${out} "${stdout}" PARENT_SCOPE)
    set(${err} "${stderr}" PARENT_SCOPE)
endfunction()

function(expect_match text pattern what)
    if(NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${what} does not match '${pattern}':\n${text}")
    endif()
endfunction()

function(expect_equal actual expected what)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "${what}: expected '${expected}', got '${actual}'")
    endif()
endfunction()

# Without an output folder the check finds a problem: exit code 2.
preprocess(2 out err --frames "${FOLDER}/frames" --check)
expect_match("${out}" "Problems \\(1\\)\n  Choose an output folder\\. \\(Run\\)" "the check")
expect_match("${out}" "1 problem keeps the run from starting\\.\n$" "the check")

# The plan as JSON: 4 masters, 2 calibrations, a reference, 2 registrations, 2 reviews, 2 local
# normalisations and 2 integrations, every step waiting; the keys of the group and the stack of L.
preprocess(0 out err --frames "${FOLDER}/frames" --output "${FOLDER}/out" --plan --json)
string(JSON steps LENGTH "${out}" steps)
expect_equal("${steps}" "15" "steps of the plan")
set(group_key "")
set(stack_key "")
math(EXPR last_step "${steps} - 1")
foreach(index RANGE ${last_step})
    string(JSON kind GET "${out}" steps ${index} kind)
    string(JSON title GET "${out}" steps ${index} title)
    string(JSON state GET "${out}" steps ${index} state)
    expect_equal("${state}" "waiting" "the state of ${title}")
    if(kind STREQUAL "calibration" AND title MATCHES "^Calibration: L ")
        string(JSON group_key GET "${out}" steps ${index} group)
    elseif(kind STREQUAL "integration" AND title MATCHES " L$")
        string(JSON stack_key GET "${out}" steps ${index} stack)
    endif()
endforeach()
expect_match("${group_key}" "^light\\|L\\|60\\|" "the group of L")
expect_equal("${stack_key}" "m31|L|60" "the stack of L")

# An arrangement written with the preset Quick, Frame Review off, own settings of the group of
# L and of its stack: nothing runs.
preprocess(0 out err --lights "${FOLDER}/frames/lights" --frames "${FOLDER}/frames"
    --output "${FOLDER}/out" --preset quick --off frame_review
    "--set" "calibration.output_pedestal=100@group:${group_key}"
    "--set" "integration.sigma_high=2.5@stack:${stack_key}"
    --write "${FOLDER}/arrangement.json")
expect_match("${out}" "^Wrote the arrangement of 20 frame\\(s\\) to " "the written arrangement")
if(EXISTS "${FOLDER}/out")
    message(FATAL_ERROR "--write ran the arrangement")
endif()
file(READ "${FOLDER}/arrangement.json" arrangement)
string(JSON version GET "${arrangement}" version)
expect_equal("${version}" "2" "the version")
string(JSON preset GET "${arrangement}" run preset)
expect_equal("${preset}" "quick" "the preset")
string(JSON frames LENGTH "${arrangement}" frames)
expect_equal("${frames}" "20" "the frames")
# The lights come first, with their kind; the rest is recognised.
string(JSON kind GET "${arrangement}" frames 0 kind)
expect_equal("${kind}" "light" "the kind of a light")
string(JSON kind ERROR_VARIABLE no_kind GET "${arrangement}" frames 8 kind)
if(NOT no_kind)
    message(FATAL_ERROR "the kind of a bias frame was written: ${kind}")
endif()
string(JSON on GET "${arrangement}" processes frame_review on)
expect_equal("${on}" "OFF" "Frame Review")
string(JSON own GET "${arrangement}" processes calibration own 0 group)
expect_equal("${own}" "${group_key}" "the own setting of the group")
string(JSON value GET "${arrangement}" processes calibration own 0 values output_pedestal)
expect_equal("${value}" "100" "the pedestal of the group")
string(JSON own GET "${arrangement}" processes integration own 0 stack)
expect_equal("${own}" "${stack_key}" "the own setting of the stack")
string(JSON value GET "${arrangement}" processes integration own 0 values sigma_high)
expect_equal("${value}" "2.5" "the high limit of the stack")

# Read back: its plan as text with the keys of the scopes; Frame Review is not among the steps.
preprocess(0 out err "${FOLDER}/arrangement.json" --plan)
expect_match("${out}" "\n  stack:m31\\|L\\|60  \\(M 31 · L\\)\n" "the scopes")
expect_match("${out}" "\nThe arrangement can run: 11 steps\\.\n$" "the plan")
if(out MATCHES "Frame Review")
    message(FATAL_ERROR "Frame Review is off but planned:\n${out}")
endif()

# The run: masters, stacks and logs; the report on the output and as a file.
preprocess(0 out err "${FOLDER}/arrangement.json" --report "${FOLDER}/report.json")
expect_match("${out}" "\n11\\. Integration: M 31 · R: done\n" "the report")
expect_match("${err}" "Integration: M 31 · L: done" "the progress")
foreach(file masters/master_bias.fits masters/master_dark_60s.fits stacks/M_31_L.fits
        stacks/M_31_R.fits registered/M_31/registration.json logs/report.txt logs/report.json
        logs/run.log logs/arrangement.json)
    if(NOT EXISTS "${FOLDER}/out/${file}")
        message(FATAL_ERROR "the run did not write ${file}")
    endif()
endforeach()
if(EXISTS "${FOLDER}/out/calibrated")
    message(FATAL_ERROR "the intermediate files stayed")
endif()
file(READ "${FOLDER}/report.json" report)
string(JSON steps LENGTH "${report}" steps)
expect_equal("${steps}" "11" "steps of the report")
math(EXPR last_step "${steps} - 1")
foreach(index RANGE ${last_step})
    string(JSON state GET "${report}" steps ${index} state)
    expect_equal("${state}" "done" "the state of step ${index}")
endforeach()

# Again into the same folder: the results exist, Existing results is Fail.
preprocess(2 out err "${FOLDER}/arrangement.json" --quiet)
expect_match("${err}" "M_31_L\\.fits exists already" "the refusal")
expect_match("${err}" "problems keep the run from starting\n$" "the refusal")

# With Skip but without the record of the run that made them, the results refuse the run, which
# changes nothing.
file(RENAME "${FOLDER}/out/logs/journal.json" "${FOLDER}/journal.json")
preprocess(2 out err "${FOLDER}/arrangement.json" --existing skip --quiet)
expect_match("${err}" "but no trusted record of the run that made them" "the refusal under Skip")
expect_match("${err}" "Choose Replace for existing results" "the remedy of the refusal")
if(EXISTS "${FOLDER}/out/logs/journal.json")
    message(FATAL_ERROR "the refused run wrote a journal")
endif()
file(RENAME "${FOLDER}/journal.json" "${FOLDER}/out/logs/journal.json")

# With Replace, quiet, the report as JSON.
preprocess(0 out err "${FOLDER}/arrangement.json" --existing replace --quiet --json)
if(NOT err STREQUAL "")
    message(FATAL_ERROR "--quiet wrote to the error stream:\n${err}")
endif()
string(JSON state GET "${out}" steps 10 state)
expect_equal("${state}" "done" "the last step with Replace")

# Lights that say where they point, a local catalogue of their stars and Skip: the stacks are
# plate solved against the catalogue, offline; the report as JSON says the run was not cancelled.
execute_process(COMMAND ${emulator} "${MAKE_FRAMES}" "${FOLDER}/pointing" "L"
    --catalogue "${FOLDER}/catalogue" RESULT_VARIABLE made)
if(NOT made EQUAL 0)
    message(FATAL_ERROR "make_preprocessing_frames --catalogue failed: ${made}")
endif()
set(catalogue_options --local "${FOLDER}/catalogue" --cache "${FOLDER}/cache" --offline)
preprocess(0 out err --frames "${FOLDER}/pointing" --output "${FOLDER}/solved" --on plate_solve
    --existing skip --quiet --json ${catalogue_options})
string(JSON cancelled GET "${out}" cancelled)
expect_equal("${cancelled}" "OFF" "cancelled")
string(JSON runnable GET "${out}" runnable)
expect_equal("${runnable}" "ON" "runnable")
string(JSON log_lines LENGTH "${out}" log)
if(log_lines EQUAL 0)
    message(FATAL_ERROR "the report holds no log")
endif()
string(JSON steps LENGTH "${out}" steps)
math(EXPR last_step "${steps} - 1")
set(solved 0)
foreach(index RANGE ${last_step})
    string(JSON kind GET "${out}" steps ${index} kind)
    string(JSON state GET "${out}" steps ${index} state)
    string(JSON title GET "${out}" steps ${index} title)
    expect_equal("${state}" "done" "the state of ${title}")
    if(kind STREQUAL "plate_solve")
        string(JSON summary GET "${out}" steps ${index} summary)
        expect_match("${summary}" "^Solved M_31_L\\.fits: centre RA 1(49\\.9|50\\.0)"
            "the solution")
        math(EXPR solved "${solved} + 1")
    endif()
endforeach()
expect_equal("${solved}" "1" "the plate solvings")
if(NOT EXISTS "${FOLDER}/solved/logs/journal.json")
    message(FATAL_ERROR "the run wrote no journal")
endif()

# The check of the run to resume, its findings alone as JSON: every step is taken.
preprocess(0 out err --resume "${FOLDER}/solved" --check --json)
string(JSON runnable GET "${out}" runnable)
expect_equal("${runnable}" "ON" "runnable of the check")
string(JSON problems GET "${out}" problems)
expect_equal("${problems}" "0" "the problems of the check")
string(JSON steps ERROR_VARIABLE no_steps GET "${out}" steps)
if(NOT no_steps)
    message(FATAL_ERROR "the findings alone hold the steps")
endif()
expect_match("${out}" "\"form\": \"\\{1\\} of \\{2\\} steps are taken from an earlier run"
    "the note of the steps taken")

# A stack gone: resumed, its integration and plate solving are made again, the rest taken.
file(REMOVE "${FOLDER}/solved/stacks/M_31_L.fits")
preprocess(0 out err --resume "${FOLDER}/solved" --quiet --json ${catalogue_options})
string(JSON steps LENGTH "${out}" steps)
math(EXPR last_step "${steps} - 1")
foreach(index RANGE ${last_step})
    string(JSON kind GET "${out}" steps ${index} kind)
    string(JSON state GET "${out}" steps ${index} state)
    string(JSON earlier GET "${out}" steps ${index} earlier)
    string(JSON title GET "${out}" steps ${index} title)
    expect_equal("${state}" "done" "the state of ${title} resumed")
    if(kind STREQUAL "integration" OR kind STREQUAL "plate_solve")
        expect_equal("${earlier}" "" "the time of the earlier run of ${title}")
    elseif(kind STREQUAL "master")
        expect_match("${earlier}" "^20[0-9][0-9]-[01][0-9]-[0-3][0-9]T"
            "the earlier run of ${title}")
    endif()
endforeach()
if(NOT EXISTS "${FOLDER}/solved/stacks/M_31_L.fits")
    message(FATAL_ERROR "the resumed run did not make the stack again")
endif()

# Review before integrating stops only the run of the Preprocessing window: the check notes it,
# the command runs to its end, and the report says the time of the run.
preprocess(0 out err --frames "${FOLDER}/pointing" --output "${FOLDER}/reviewed"
    --set frame_review.review=true --existing skip --check)
expect_match("${out}" "Review before integrating is on for 1 stack\\(s\\)" "the note of the review")
preprocess(0 out err --frames "${FOLDER}/pointing" --output "${FOLDER}/reviewed"
    --set frame_review.review=true --existing skip --quiet --json)
string(JSON waiting LENGTH "${out}" waiting)
expect_equal("${waiting}" "0" "the stacks waiting for the review")
string(JSON seconds GET "${out}" seconds)
expect_match("${seconds}" "^[0-9]" "the time of the run")
file(READ "${FOLDER}/reviewed/logs/report.txt" report)
expect_match("${report}" "\nTime of this run: [0-9]" "the time in report.txt")

# Lights left out by hand go with --resume: the integration is made again without them, the
# masters are taken; a light that is no frame is refused; --take-back gives it back.
file(GLOB lights "${FOLDER}/pointing/lights/*.fits")
list(SORT lights)
list(GET lights 0 light)
list(LENGTH lights light_count)
function(expect_integrated count what)
    string(JSON steps LENGTH "${out}" steps)
    math(EXPR last_step "${steps} - 1")
    foreach(index RANGE ${last_step})
        string(JSON kind GET "${out}" steps ${index} kind)
        string(JSON state GET "${out}" steps ${index} state)
        string(JSON earlier GET "${out}" steps ${index} earlier)
        string(JSON title GET "${out}" steps ${index} title)
        expect_equal("${state}" "done" "the state of ${title} ${what}")
        if(kind STREQUAL "integration")
            string(JSON done GET "${out}" steps ${index} frames_done)
            expect_equal("${done}" "${count}" "the lights integrated ${what}")
            expect_equal("${earlier}" "" "the earlier run of ${title} ${what}")
        elseif(kind STREQUAL "master")
            expect_match("${earlier}" "^20" "the earlier run of ${title} ${what}")
        endif()
    endforeach()
endfunction()
preprocess(0 out err --resume "${FOLDER}/reviewed" --leave-out "${light}" --quiet --json)
math(EXPR fewer "${light_count} - 1")
expect_integrated("${fewer}" "with a light left out")
file(READ "${FOLDER}/reviewed/logs/arrangement.json" written)
expect_match("${written}" "\"left_out\": \\[" "the lights left out in the arrangement")
preprocess(2 out err --resume "${FOLDER}/reviewed" --leave-out "${FOLDER}/nowhere.fits")
expect_match("${err}" "--leave-out: '[^']*nowhere\\.fits' is no frame of the arrangement"
    "the refusal of a light that is no frame")
preprocess(0 out err --resume "${FOLDER}/reviewed" --take-back "${light}" --quiet --json)
expect_integrated("${light_count}" "with the light taken back")

# --resume runs the arrangement of the run: no arrangement and no options that change it; a
# folder without a run is no run to resume.
preprocess(2 out err --resume "${FOLDER}/solved" --frames "${FOLDER}/pointing")
expect_match("${err}" "--resume runs the arrangement of the last run again; it takes no --frames"
    "the refusal of --frames")
preprocess(2 out err --resume "${FOLDER}/solved" --compare-content)
expect_match("${err}"
    "--resume runs the arrangement of the last run again; it takes no --compare-content"
    "the refusal of --compare-content")
preprocess(1 out err --resume "${FOLDER}/pointing" --check)
expect_match("${err}" "holds no record or arrangement of a run"
    "the refusal of a folder without a run")

# Compare frames by content: kept in the arrangement, named by the note of the steps taken.
preprocess(0 out err --resume "${FOLDER}/solved" --check --json)
expect_match("${out}" "their frames by path, size and time of change"
    "the note of the steps taken by path, size and time")
preprocess(0 out err --frames "${FOLDER}/pointing" --output "${FOLDER}/solved/./" --on plate_solve
    --existing skip --compare-content --write "${FOLDER}/content.json")
file(READ "${FOLDER}/content.json" written)
expect_match("${written}" "\"compare_content\": true" "compare_content in the arrangement")
expect_match("${written}" "\"output_folder\": \"[^\"]*/solved\"" "the output folder made normal")
