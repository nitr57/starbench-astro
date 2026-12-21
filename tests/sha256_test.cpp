// SPDX-License-Identifier: GPL-3.0-or-later

#include "external/sha256.h"
#include "external/sha256_blocks.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// The build tells which hardware code the engine has (STARBENCH_SHA256_BUILT_X86 or _ARM, from
// the compiler probe in engine/CMakeLists.txt); the processor is asked here.
#if defined(STARBENCH_SHA256_BUILT_X86)
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#elif defined(STARBENCH_SHA256_BUILT_ARM)
#if defined(__linux__)
#include <asm/hwcap.h>
#include <sys/auxv.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#endif

namespace {

using starbench::detail::Sha256;
using starbench::detail::sha256_hex;

std::string portable(std::string_view bytes) {
    Sha256 hash(Sha256::Mode::portable);
    hash.add(bytes);
    return hash.hex_digest();
}

void check_pieces(Sha256::Mode mode) {
    std::string storage(2 * 1024 * 1024 + 8, '\0');
    for (std::size_t i = 0; i < storage.size(); ++i) {
        storage[i] = static_cast<char>((i * 13 + i / 257) & 255U);
    }
    // Unaligned input, including zeros and bytes with the high bit set.
    const auto check = [&](std::size_t size) {
        CAPTURE(size);
        const std::string_view message(storage.data() + 1, size);
        const auto expected = portable(message);
        Sha256 whole(mode);
        whole.add(message);
        CHECK(whole.hex_digest() == expected);
        for (std::size_t piece : {3U, 55U, 65U, 193U, 4099U}) {
            CAPTURE(piece);
            Sha256 hash(mode);
            auto left = message;
            while (!left.empty()) {
                hash.add(left.substr(0, piece));
                hash.add({});
                left.remove_prefix(std::min(piece, left.size()));
            }
            CHECK(hash.hex_digest() == expected);
        }
    };
    for (std::size_t size = 0; size <= 300; ++size) {
        check(size);
    }
    check(65535);
    check(1024 * 1024);
    check(storage.size() - 1);
}

// Whether the build has hardware code for SHA-256.
constexpr bool built_with_hardware_code() {
#if defined(STARBENCH_SHA256_BUILT_X86) || defined(STARBENCH_SHA256_BUILT_ARM)
    return true;
#else
    return false;
#endif
}

// Whether the processor has the instructions the build's hardware code needs, asked here rather
// than through the engine's check where the system offers a way.
bool processor_has_sha256() {
#if defined(STARBENCH_SHA256_BUILT_X86)
    constexpr unsigned ssse3_and_sse41 = (1U << 9) | (1U << 19); // CPUID.1:ECX
    constexpr unsigned sha = 1U << 29;                           // CPUID.7.0:EBX
#ifdef _MSC_VER
    int registers[4];
    __cpuid(registers, 0);
    if (registers[0] < 7) {
        return false;
    }
    __cpuid(registers, 1);
    const auto features = static_cast<unsigned>(registers[2]);
    __cpuidex(registers, 7, 0);
    return (features & ssse3_and_sse41) == ssse3_and_sse41 &&
           (static_cast<unsigned>(registers[1]) & sha) != 0;
#else
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (__get_cpuid(1, &a, &b, &c, &d) == 0 || (c & ssse3_and_sse41) != ssse3_and_sse41) {
        return false;
    }
    return __get_cpuid_count(7, 0, &a, &b, &c, &d) != 0 && (b & sha) != 0;
#endif
#elif defined(STARBENCH_SHA256_BUILT_ARM) && defined(__linux__)
    return (getauxval(AT_HWCAP) & HWCAP_SHA2) != 0;
#elif defined(STARBENCH_SHA256_BUILT_ARM) && defined(_WIN32)
    return IsProcessorFeaturePresent(PF_ARM_V8_CRYPTO_INSTRUCTIONS_AVAILABLE) != 0;
#else
    // Apple's arm64 processors, all of which have the instructions: the engine does not ask
    // either, so this is no independent check. Without hardware code the answer is unused.
    return built_with_hardware_code();
#endif
}

} // namespace

TEST_CASE("SHA-256 gives the digests of FIPS 180-4", "[sha256][external][licence]") {
    const auto check = [](std::string_view message, std::string_view expected) {
        CHECK(portable(message) == expected);
        CHECK(sha256_hex(message) == expected);
    };
    check("", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    check("abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    check("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    check(std::string(1000000, 'a'),
          "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("The portable SHA-256 digest is independent of piece size", "[sha256]") {
    check_pieces(Sha256::Mode::portable);
}

TEST_CASE("The hardware SHA-256 digest agrees with the portable one", "[sha256]") {
    // The portable code never runs the hardware code.
    const std::uint64_t before_portable = starbench::detail::sha256_hardware_calls();
    static_cast<void>(portable(std::string(1000, 'a')));
    CHECK(starbench::detail::sha256_hardware_calls() == before_portable);
    if (!built_with_hardware_code()) {
        // A compiler without the instructions, another processor or a universal build for
        // Apple: the portable code alone, which the default must then use.
        WARN("This build has no hardware SHA-256 code; the portable code alone is checked");
        CHECK_FALSE(Sha256::hardware_available());
        check_pieces(Sha256::Mode::automatic);
        CHECK(starbench::detail::sha256_hardware_calls() == before_portable);
        return;
    }
    if (!processor_has_sha256()) {
        WARN("This processor has no SHA-256 instructions; the portable code alone is checked");
        CHECK_FALSE(Sha256::hardware_available());
        check_pieces(Sha256::Mode::automatic);
        CHECK(starbench::detail::sha256_hardware_calls() == before_portable);
        return;
    }
    // A build with the hardware code on a processor with the instructions must use them: a
    // check or a compression that lost them fails here instead of passing on the portable code.
    REQUIRE(Sha256::hardware_available());
    const std::uint64_t before = starbench::detail::sha256_hardware_calls();
    check_pieces(Sha256::Mode::automatic);
    CHECK(starbench::detail::sha256_hardware_calls() > before);
}
