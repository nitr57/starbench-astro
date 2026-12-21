// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/version.h>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

TEST_CASE("version string is major.minor.patch", "[version]") {
    const std::string expected = std::to_string(starbench::version_major()) + "." +
                                 std::to_string(starbench::version_minor()) + "." +
                                 std::to_string(starbench::version_patch());
    CHECK(starbench::version() == expected);
}

TEST_CASE("version matches the CMake project version", "[version]") {
    CHECK(starbench::version() == std::string_view{STARBENCH_EXPECTED_VERSION});
}
