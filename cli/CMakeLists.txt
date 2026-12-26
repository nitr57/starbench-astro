# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(starbench-cli main.cpp cli_support.h preprocess.cpp preprocess.h
    profile_csv.cpp profile_csv.h profile_request.h)
target_link_libraries(starbench-cli PRIVATE starbench::engine)
starbench_target_warnings(starbench-cli)
starbench_target_exact_arithmetic(starbench-cli)
# Its entry point is wmain, which MinGW uses only with -municode (MSVC finds it by itself).
if(MINGW)
    target_link_options(starbench-cli PRIVATE -municode)
endif()

# See cmake/StarbenchInstallDirs.cmake: inside the bundle on macOS when the program is built.
install(TARGETS starbench-cli RUNTIME DESTINATION "${STARBENCH_INSTALL_CLI_DIR}")
