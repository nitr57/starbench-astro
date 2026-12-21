// SPDX-License-Identifier: GPL-3.0-or-later

#include "external/sha256.h"

#include "external/sha256_blocks.h"

#include <algorithm>
#include <atomic>
#include <cstring>

#if defined(STARBENCH_SHA256_X86)
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#elif defined(STARBENCH_SHA256_ARM)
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

namespace starbench::detail {

namespace {

constexpr std::uint32_t rotate_right(std::uint32_t value, unsigned count) {
    return (value >> count) | (value << (32U - count));
}

// Keep the check itself in the ordinary instruction set. CPUID works also with compilers
// whose built-in list of processor features does not include SHA.
bool has_sha256() noexcept {
#if defined(STARBENCH_SHA256_X86)
    constexpr unsigned required = (1U << 9) | (1U << 19); // SSSE3 and SSE4.1 in CPUID.1:ECX
    constexpr unsigned sha = 1U << 29;                    // SHA in CPUID.7.0:EBX
#ifdef _MSC_VER
    int registers[4];
    __cpuid(registers, 0);
    if (registers[0] < 7) {
        return false;
    }
    __cpuid(registers, 1);
    const auto features = static_cast<unsigned>(registers[2]);
    __cpuidex(registers, 7, 0);
    return (features & required) == required && (static_cast<unsigned>(registers[1]) & sha) != 0;
#else
    unsigned a, b, c, d;
    return __get_cpuid(1, &a, &b, &c, &d) && (c & required) == required &&
           __get_cpuid_count(7, 0, &a, &b, &c, &d) && (b & sha) != 0;
#endif
#elif defined(STARBENCH_SHA256_ARM) && defined(__linux__)
    return (getauxval(AT_HWCAP) & HWCAP_SHA2) != 0;
#elif defined(STARBENCH_SHA256_ARM) && defined(__APPLE__)
    // Every arm64 processor of Apple has the SHA-2 instructions, and older versions of the
    // system do not list them in sysctl (hw.optional.arm.FEAT_SHA256), so none is asked.
    return true;
#elif defined(STARBENCH_SHA256_ARM) && defined(_WIN32)
    return IsProcessorFeaturePresent(PF_ARM_V8_CRYPTO_INSTRUCTIONS_AVAILABLE) != 0;
#else
    return false;
#endif
}

std::atomic<bool> portable_only{false};

thread_local std::uint64_t hardware_calls = 0;

} // namespace

bool Sha256::hardware_available() noexcept {
    static const bool available = has_sha256();
    return available && !portable_only.load(std::memory_order_relaxed);
}

void Sha256::use_portable_code(bool portable) noexcept {
    portable_only.store(portable, std::memory_order_relaxed);
}

std::uint64_t sha256_hardware_calls() noexcept { return hardware_calls; }

Sha256::Sha256(Mode mode) noexcept
    : state_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
             0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19},
      hardware_(mode == Mode::automatic && hardware_available()) {}

void Sha256::compress(const std::uint8_t* blocks, std::size_t count) noexcept {
#if defined(STARBENCH_SHA256_X86) || defined(STARBENCH_SHA256_ARM)
    if (hardware_) {
        ++hardware_calls;
        sha256_hardware(state_.data(), blocks, count);
        return;
    }
#endif
    for (std::size_t i = 0; i < count; ++i) {
        portable_block(blocks + i * block_.size());
    }
}

void Sha256::portable_block(const std::uint8_t* block) noexcept {
    std::array<std::uint32_t, 64> words{};
    for (std::size_t i = 0; i < 16; ++i) {
        words[i] = (std::uint32_t{block[4 * i]} << 24U) | (std::uint32_t{block[4 * i + 1]} << 16U) |
                   (std::uint32_t{block[4 * i + 2]} << 8U) | std::uint32_t{block[4 * i + 3]};
    }
    for (std::size_t i = 16; i < 64; ++i) {
        const std::uint32_t s0 = rotate_right(words[i - 15], 7) ^ rotate_right(words[i - 15], 18) ^
                                 (words[i - 15] >> 3U);
        const std::uint32_t s1 =
            rotate_right(words[i - 2], 17) ^ rotate_right(words[i - 2], 19) ^ (words[i - 2] >> 10U);
        words[i] = words[i - 16] + s0 + words[i - 7] + s1;
    }
    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];
    std::uint32_t f = state_[5];
    std::uint32_t g = state_[6];
    std::uint32_t h = state_[7];
    for (std::size_t i = 0; i < 64; ++i) {
        const std::uint32_t s1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
        const std::uint32_t choice = (e & f) ^ (~e & g);
        const std::uint32_t first = h + s1 + choice + sha256_constants[i] + words[i];
        const std::uint32_t s0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
        const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t second = s0 + majority;
        h = g;
        g = f;
        f = e;
        e = d + first;
        d = c;
        c = b;
        b = a;
        a = first + second;
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void Sha256::add(std::string_view bytes) noexcept {
    if (bytes.empty()) {
        return;
    }
    message_bytes_ += bytes.size();
    if (block_size_ != 0) {
        const auto take = std::min(bytes.size(), block_.size() - block_size_);
        std::memcpy(block_.data() + block_size_, bytes.data(), take);
        block_size_ += take;
        if (block_size_ < block_.size()) {
            return;
        }
        compress(block_.data(), 1);
        block_size_ = 0;
        bytes.remove_prefix(take);
    }
    const auto count = bytes.size() / block_.size();
    if (count != 0) {
        compress(reinterpret_cast<const std::uint8_t*>(bytes.data()), count);
        bytes.remove_prefix(count * block_.size());
    }
    std::memcpy(block_.data(), bytes.data(), bytes.size());
    block_size_ = bytes.size();
}

std::string Sha256::hex_digest() {
    const std::uint64_t bits = message_bytes_ * 8U;
    // A one bit, zeros up to 56 bytes of the block, and the length in bits, big-endian.
    block_[block_size_++] = 0x80;
    if (block_size_ > 56) {
        while (block_size_ < block_.size()) {
            block_[block_size_++] = 0;
        }
        compress(block_.data(), 1);
        block_size_ = 0;
    }
    while (block_size_ < 56) {
        block_[block_size_++] = 0;
    }
    for (int shift = 56; shift >= 0; shift -= 8) {
        block_[block_size_++] = static_cast<std::uint8_t>(bits >> static_cast<unsigned>(shift));
    }
    compress(block_.data(), 1);
    block_size_ = 0;

    constexpr std::string_view digits = "0123456789abcdef";
    std::string text;
    text.reserve(64);
    for (const std::uint32_t word : state_) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            text.push_back(digits[(word >> static_cast<unsigned>(shift)) & 0xfU]);
        }
    }
    return text;
}

std::string sha256_hex(std::string_view bytes) {
    Sha256 hash;
    hash.add(bytes);
    return hash.hex_digest();
}

} // namespace starbench::detail
