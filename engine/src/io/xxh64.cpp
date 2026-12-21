// SPDX-License-Identifier: GPL-3.0-or-later

#include "io/xxh64.h"

#include <bit>
#include <cstring>

namespace starbench::detail {

namespace {

constexpr std::uint64_t prime1 = 0x9E3779B185EBCA87ULL;
constexpr std::uint64_t prime2 = 0xC2B2AE3D27D4EB4FULL;
constexpr std::uint64_t prime3 = 0x165667B19E3779F9ULL;
constexpr std::uint64_t prime4 = 0x85EBCA77C2B2AE63ULL;
constexpr std::uint64_t prime5 = 0x27D4EB2F165667C5ULL;

std::uint64_t read64(const unsigned char* bytes) noexcept {
    std::uint64_t value = 0;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

std::uint32_t read32(const unsigned char* bytes) noexcept {
    std::uint32_t value = 0;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

std::uint64_t xxh64_round(std::uint64_t accumulator, std::uint64_t lane) noexcept {
    accumulator += lane * prime2;
    return std::rotl(accumulator, 31) * prime1;
}

std::uint64_t xxh64_merge(std::uint64_t accumulator, std::uint64_t lane) noexcept {
    accumulator ^= xxh64_round(0, lane);
    return accumulator * prime1 + prime4;
}

} // namespace

std::uint64_t xxh64(std::span<const std::byte> data) noexcept {
    const auto* bytes = reinterpret_cast<const unsigned char*>(data.data());
    const std::size_t length = data.size();
    std::size_t at = 0;
    std::uint64_t hash = 0;
    if (length >= 32) {
        std::uint64_t lanes[4] = {prime1 + prime2, prime2, 0, 0 - prime1};
        for (; at + 32 <= length; at += 32) {
            for (int lane = 0; lane < 4; ++lane) {
                lanes[lane] = xxh64_round(lanes[lane], read64(bytes + at + 8 * lane));
            }
        }
        hash = std::rotl(lanes[0], 1) + std::rotl(lanes[1], 7) + std::rotl(lanes[2], 12) +
               std::rotl(lanes[3], 18);
        for (const std::uint64_t lane : lanes) {
            hash = xxh64_merge(hash, lane);
        }
    } else {
        hash = prime5;
    }
    hash += length;
    for (; at + 8 <= length; at += 8) {
        hash ^= xxh64_round(0, read64(bytes + at));
        hash = std::rotl(hash, 27) * prime1 + prime4;
    }
    if (at + 4 <= length) {
        hash ^= static_cast<std::uint64_t>(read32(bytes + at)) * prime1;
        hash = std::rotl(hash, 23) * prime2 + prime3;
        at += 4;
    }
    for (; at < length; ++at) {
        hash ^= bytes[at] * prime5;
        hash = std::rotl(hash, 11) * prime1;
    }
    hash ^= hash >> 33U;
    hash *= prime2;
    hash ^= hash >> 29U;
    hash *= prime3;
    hash ^= hash >> 32U;
    return hash;
}

} // namespace starbench::detail
