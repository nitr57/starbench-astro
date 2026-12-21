// SPDX-License-Identifier: GPL-3.0-or-later

// The hash functions an XISF data block's checksum may name (XISF 1.0, 10.5, table 9): SHA-1,
// SHA-256 and SHA-512 after FIPS 180-4 (Secure Hash Standard, NIST, 2015), and SHA3-256 and
// SHA3-512 after FIPS 202 (SHA-3 Standard, NIST, 2015). Written from the standards; no library.
// Internal.

#pragma once

#include "external/sha256.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace starbench::detail {

enum class ShaAlgorithm { sha1, sha256, sha512, sha3_256, sha3_512 };

/// The algorithm of a checksum attribute's name: "sha-1" or "sha1", "sha-256" or "sha256",
/// "sha-512" or "sha512", "sha3-256", "sha3-512"; false for any other name.
[[nodiscard]] bool sha_algorithm_named(std::string_view name, ShaAlgorithm& algorithm) noexcept;

/// The length of a digest of the algorithm in bytes.
[[nodiscard]] std::size_t sha_digest_size(ShaAlgorithm algorithm) noexcept;

/// A digest computed from bytes handed over in pieces of any size.
class ShaDigest {
  public:
    explicit ShaDigest(ShaAlgorithm algorithm) noexcept;

    void update(std::span<const std::byte> bytes) noexcept;
    /// The digest in lower-case hexadecimal digits; the object is used up then.
    [[nodiscard]] std::string hex();

  private:
    void compress(const std::byte* block) noexcept;

    ShaAlgorithm algorithm_;
    std::optional<Sha256> sha256_;
    /// Bytes per block: 64 (SHA-1), 128 (SHA-512), or the rate of SHA-3.
    std::size_t block_size_ = 0;
    /// The state: 5 words of 32 bits (SHA-1), 8 of 64 bits (SHA-512), or the 25
    /// lanes of Keccak-f[1600], lane (x, y) at x + 5 y (SHA-3).
    std::array<std::uint32_t, 5> words_{};
    std::array<std::uint64_t, 25> lanes_{};
    std::array<std::byte, 144> pending_{};
    std::size_t pending_size_ = 0;
    /// Bytes handed over.
    std::uint64_t length_ = 0;
};

/// The digest of the bytes in lower-case hexadecimal digits.
[[nodiscard]] std::string sha_hex(ShaAlgorithm algorithm, std::span<const std::byte> bytes);

} // namespace starbench::detail
