// SPDX-License-Identifier: GPL-3.0-or-later

// SHA-256 (FIPS 180-4), shared by file digests, XISF checksums and fingerprints.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace starbench::detail {

class Sha256 {
  public:
    enum class Mode { automatic, portable };

    explicit Sha256(Mode mode = Mode::automatic) noexcept;
    /// Whether the default uses the processor's SHA-256 instructions.
    [[nodiscard]] static bool hardware_available() noexcept;
    /// Makes the default the portable code from now on, as on a processor without the
    /// instructions, for measurements and tests of that path (engine_benchmark save); with
    /// false, the processor's instructions again where it has them.
    static void use_portable_code(bool portable = true) noexcept;

    /// Adds bytes to the message.
    void add(std::string_view bytes) noexcept;
    /// The digest in lower-case hexadecimal; the object must not be used afterwards.
    [[nodiscard]] std::string hex_digest();

  private:
    void compress(const std::uint8_t* blocks, std::size_t count) noexcept;
    void portable_block(const std::uint8_t* block) noexcept;

    std::array<std::uint32_t, 8> state_;
    std::array<std::uint8_t, 64> block_{};
    std::size_t block_size_ = 0;
    std::uint64_t message_bytes_ = 0;
    bool hardware_;
};

/// The SHA-256 of bytes in lower-case hexadecimal.
[[nodiscard]] std::string sha256_hex(std::string_view bytes);

} // namespace starbench::detail
