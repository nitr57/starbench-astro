// SPDX-License-Identifier: GPL-3.0-or-later

// SHA-1, SHA-256 and SHA-512 follow FIPS 180-4 (sections 4, 5 and 6: functions, constants,
// padding, initial hash values and the computations); SHA3-256 and SHA3-512 follow FIPS 202
// (Keccak-p[1600, 24] in section 3, its round constants by the linear feedback shift register of
// algorithm 5, the sponge of section 4 and the padding with the suffix 01 of section 6.1). The
// round constants and offsets of SHA-3 are computed here as the standard defines them.
// SHA-512 uses the table of section 4.2.3. SHA-256 shares the file digest implementation.

#include "io/sha_digest.h"

#include <algorithm>
#include <bit>
#include <cstring>

namespace starbench::detail {

namespace {

constexpr std::array<std::uint64_t, 80> sha512_constants{
    0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc,
    0x3956c25bf348b538, 0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118,
    0xd807aa98a3030242, 0x12835b0145706fbe, 0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2,
    0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235, 0xc19bf174cf692694,
    0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
    0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5,
    0x983e5152ee66dfab, 0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4,
    0xc6e00bf33da88fc2, 0xd5a79147930aa725, 0x06ca6351e003826f, 0x142929670a0e6e70,
    0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed, 0x53380d139d95b3df,
    0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
    0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30,
    0xd192e819d6ef5218, 0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8,
    0x19a4c116b8d2d0c8, 0x1e376c085141ab53, 0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8,
    0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373, 0x682e6ff3d6b2b8a3,
    0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
    0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b,
    0xca273eceea26619c, 0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178,
    0x06f067aa72176fba, 0x0a637dc5a2c898a6, 0x113f9804bef90dae, 0x1b710b35131c471b,
    0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc, 0x431d67c49c100d4c,
    0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817,
};

// Section 5.3.5.
constexpr std::array<std::uint64_t, 8> sha512_initial{
    0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
    0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179,
};

constexpr std::array<std::uint32_t, 5> sha1_initial{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476,
                                                    0xc3d2e1f0};

std::uint32_t big_endian_32(const std::byte* bytes) noexcept {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        value = (value << 8U) | std::to_integer<std::uint32_t>(bytes[i]);
    }
    return value;
}

std::uint64_t big_endian_64(const std::byte* bytes) noexcept {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        value = (value << 8U) | std::to_integer<std::uint64_t>(bytes[i]);
    }
    return value;
}

std::uint64_t little_endian_64(const std::byte* bytes) noexcept {
    std::uint64_t value = 0;
    for (std::size_t i = 8; i-- > 0;) {
        value = (value << 8U) | std::to_integer<std::uint64_t>(bytes[i]);
    }
    return value;
}

// --- Keccak-p[1600, 24] (FIPS 202, section 3) ----------------------------------------------------

struct KeccakTables {
    /// The offsets of rho (algorithm 2) per lane x + 5 y.
    std::array<unsigned, 25> rho{};
    /// The round constants of iota (algorithm 6) for rounds 0 to 23.
    std::array<std::uint64_t, 24> round{};
};

// rc(t) of algorithm 5.
bool round_bit(unsigned t) noexcept {
    if (t % 255 == 0) {
        return true;
    }
    // R[0] is bit 0.
    unsigned r = 1;
    for (unsigned i = 1; i <= t % 255; ++i) {
        r <<= 1U;
        const unsigned r8 = (r >> 8U) & 1U;
        r ^= r8 | (r8 << 4U) | (r8 << 5U) | (r8 << 6U);
        r &= 0xFFU;
    }
    return (r & 1U) != 0;
}

KeccakTables make_keccak_tables() noexcept {
    KeccakTables tables;
    unsigned x = 1;
    unsigned y = 0;
    for (unsigned t = 0; t < 24; ++t) {
        tables.rho[x + 5 * y] = ((t + 1) * (t + 2) / 2) % 64;
        const unsigned next_y = (2 * x + 3 * y) % 5;
        x = y;
        y = next_y;
    }
    for (unsigned round = 0; round < 24; ++round) {
        std::uint64_t constant = 0;
        for (unsigned j = 0; j <= 6; ++j) {
            if (round_bit(j + 7 * round)) {
                constant |= std::uint64_t{1} << ((1U << j) - 1U);
            }
        }
        tables.round[round] = constant;
    }
    return tables;
}

void keccak(std::array<std::uint64_t, 25>& a) noexcept {
    static const KeccakTables tables = make_keccak_tables();
    std::array<std::uint64_t, 25> b{};
    for (unsigned round = 0; round < 24; ++round) {
        // theta
        std::array<std::uint64_t, 5> c{};
        for (unsigned x = 0; x < 5; ++x) {
            c[x] = a[x] ^ a[x + 5] ^ a[x + 10] ^ a[x + 15] ^ a[x + 20];
        }
        for (unsigned x = 0; x < 5; ++x) {
            const std::uint64_t d = c[(x + 4) % 5] ^ std::rotl(c[(x + 1) % 5], 1);
            for (unsigned y = 0; y < 5; ++y) {
                a[x + 5 * y] ^= d;
            }
        }
        // rho and pi: A'[x, y] = A[(x + 3 y) mod 5, x], rotated by the offset of that lane.
        for (unsigned x = 0; x < 5; ++x) {
            for (unsigned y = 0; y < 5; ++y) {
                const unsigned from = (x + 3 * y) % 5 + 5 * x;
                b[x + 5 * y] = std::rotl(a[from], static_cast<int>(tables.rho[from]));
            }
        }
        // chi
        for (unsigned y = 0; y < 5; ++y) {
            for (unsigned x = 0; x < 5; ++x) {
                a[x + 5 * y] = b[x + 5 * y] ^ (~b[(x + 1) % 5 + 5 * y] & b[(x + 2) % 5 + 5 * y]);
            }
        }
        // iota
        a[0] ^= tables.round[round];
    }
}

bool is_sha3(ShaAlgorithm algorithm) noexcept {
    return algorithm == ShaAlgorithm::sha3_256 || algorithm == ShaAlgorithm::sha3_512;
}

} // namespace

bool sha_algorithm_named(std::string_view name, ShaAlgorithm& algorithm) noexcept {
    if (name == "sha-1" || name == "sha1") {
        algorithm = ShaAlgorithm::sha1;
    } else if (name == "sha-256" || name == "sha256") {
        algorithm = ShaAlgorithm::sha256;
    } else if (name == "sha-512" || name == "sha512") {
        algorithm = ShaAlgorithm::sha512;
    } else if (name == "sha3-256") {
        algorithm = ShaAlgorithm::sha3_256;
    } else if (name == "sha3-512") {
        algorithm = ShaAlgorithm::sha3_512;
    } else {
        return false;
    }
    return true;
}

std::size_t sha_digest_size(ShaAlgorithm algorithm) noexcept {
    switch (algorithm) {
    case ShaAlgorithm::sha1:
        return 20;
    case ShaAlgorithm::sha256:
    case ShaAlgorithm::sha3_256:
        return 32;
    case ShaAlgorithm::sha512:
    case ShaAlgorithm::sha3_512:
        return 64;
    }
    return 0;
}

ShaDigest::ShaDigest(ShaAlgorithm algorithm) noexcept : algorithm_(algorithm) {
    switch (algorithm) {
    case ShaAlgorithm::sha1:
        block_size_ = 64;
        std::copy(sha1_initial.begin(), sha1_initial.end(), words_.begin());
        break;
    case ShaAlgorithm::sha256:
        sha256_.emplace();
        break;
    case ShaAlgorithm::sha512:
        block_size_ = 128;
        std::copy(sha512_initial.begin(), sha512_initial.end(), lanes_.begin());
        break;
    case ShaAlgorithm::sha3_256:
    case ShaAlgorithm::sha3_512:
        // The rate: 1600 bits less twice the digest's length.
        block_size_ = 200 - 2 * sha_digest_size(algorithm);
        break;
    }
}

void ShaDigest::update(std::span<const std::byte> bytes) noexcept {
    if (bytes.empty()) {
        return;
    }
    if (sha256_) {
        sha256_->add({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
        return;
    }
    length_ += bytes.size();
    if (pending_size_ > 0) {
        const std::size_t count = std::min(bytes.size(), block_size_ - pending_size_);
        std::memcpy(pending_.data() + pending_size_, bytes.data(), count);
        pending_size_ += count;
        bytes = bytes.subspan(count);
        if (pending_size_ < block_size_) {
            return;
        }
        compress(pending_.data());
        pending_size_ = 0;
    }
    while (bytes.size() >= block_size_) {
        compress(bytes.data());
        bytes = bytes.subspan(block_size_);
    }
    std::memcpy(pending_.data(), bytes.data(), bytes.size());
    pending_size_ = bytes.size();
}

void ShaDigest::compress(const std::byte* block) noexcept {
    if (is_sha3(algorithm_)) {
        // The block into the first lanes, each little-endian.
        for (std::size_t i = 0; i < block_size_ / 8; ++i) {
            lanes_[i] ^= little_endian_64(block + 8 * i);
        }
        keccak(lanes_);
        return;
    }
    if (algorithm_ == ShaAlgorithm::sha1) {
        std::array<std::uint32_t, 80> w{};
        for (std::size_t t = 0; t < 16; ++t) {
            w[t] = big_endian_32(block + 4 * t);
        }
        for (std::size_t t = 16; t < 80; ++t) {
            w[t] = std::rotl(w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16], 1);
        }
        std::uint32_t a = words_[0];
        std::uint32_t b = words_[1];
        std::uint32_t c = words_[2];
        std::uint32_t d = words_[3];
        std::uint32_t e = words_[4];
        for (std::size_t t = 0; t < 80; ++t) {
            std::uint32_t f = 0;
            std::uint32_t k = 0;
            if (t < 20) {
                f = (b & c) ^ (~b & d);
                k = 0x5a827999;
            } else if (t < 40) {
                f = b ^ c ^ d;
                k = 0x6ed9eba1;
            } else if (t < 60) {
                f = (b & c) ^ (b & d) ^ (c & d);
                k = 0x8f1bbcdc;
            } else {
                f = b ^ c ^ d;
                k = 0xca62c1d6;
            }
            const std::uint32_t temporary = std::rotl(a, 5) + f + e + k + w[t];
            e = d;
            d = c;
            c = std::rotl(b, 30);
            b = a;
            a = temporary;
        }
        words_[0] += a;
        words_[1] += b;
        words_[2] += c;
        words_[3] += d;
        words_[4] += e;
        return;
    }
    // SHA-512
    std::array<std::uint64_t, 80> w{};
    for (std::size_t t = 0; t < 16; ++t) {
        w[t] = big_endian_64(block + 8 * t);
    }
    for (std::size_t t = 16; t < 80; ++t) {
        const std::uint64_t s0 =
            std::rotr(w[t - 15], 1) ^ std::rotr(w[t - 15], 8) ^ (w[t - 15] >> 7U);
        const std::uint64_t s1 =
            std::rotr(w[t - 2], 19) ^ std::rotr(w[t - 2], 61) ^ (w[t - 2] >> 6U);
        w[t] = s1 + w[t - 7] + s0 + w[t - 16];
    }
    std::array<std::uint64_t, 8> v{};
    std::copy(lanes_.begin(), lanes_.begin() + 8, v.begin());
    for (std::size_t t = 0; t < 80; ++t) {
        const std::uint64_t big1 = std::rotr(v[4], 14) ^ std::rotr(v[4], 18) ^ std::rotr(v[4], 41);
        const std::uint64_t choice = (v[4] & v[5]) ^ (~v[4] & v[6]);
        const std::uint64_t t1 = v[7] + big1 + choice + sha512_constants[t] + w[t];
        const std::uint64_t big0 = std::rotr(v[0], 28) ^ std::rotr(v[0], 34) ^ std::rotr(v[0], 39);
        const std::uint64_t majority = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
        const std::uint64_t t2 = big0 + majority;
        v = {t1 + t2, v[0], v[1], v[2], v[3] + t1, v[4], v[5], v[6]};
    }
    for (std::size_t i = 0; i < 8; ++i) {
        lanes_[i] += v[i];
    }
}

std::string ShaDigest::hex() {
    if (sha256_) {
        return sha256_->hex_digest();
    }
    std::array<std::byte, 64> digest{};
    const std::size_t size = sha_digest_size(algorithm_);
    if (is_sha3(algorithm_)) {
        // pad10*1 after the suffix 01 (section 6.1, B.2): 0x06 ... 0x80 in one byte if need be.
        std::fill(pending_.begin() + static_cast<std::ptrdiff_t>(pending_size_),
                  pending_.begin() + static_cast<std::ptrdiff_t>(block_size_), std::byte{0});
        pending_[pending_size_] ^= std::byte{0x06};
        pending_[block_size_ - 1] ^= std::byte{0x80};
        compress(pending_.data());
        // The digest is shorter than the rate: the first lanes, little-endian.
        for (std::size_t i = 0; i < size; ++i) {
            digest[i] = static_cast<std::byte>((lanes_[i / 8] >> (8U * (i % 8))) & 0xFFU);
        }
    } else {
        // A 1 bit, zeros, and the length in bits in the last 8 (or 16) bytes, big-endian.
        const std::size_t length_bytes = algorithm_ == ShaAlgorithm::sha512 ? 16 : 8;
        const std::uint64_t bits = length_ << 3U;
        const std::uint64_t high_bits = length_ >> 61U;
        pending_[pending_size_++] = std::byte{0x80};
        if (pending_size_ > block_size_ - length_bytes) {
            std::fill(pending_.begin() + static_cast<std::ptrdiff_t>(pending_size_),
                      pending_.begin() + static_cast<std::ptrdiff_t>(block_size_), std::byte{0});
            compress(pending_.data());
            pending_size_ = 0;
        }
        std::fill(pending_.begin() + static_cast<std::ptrdiff_t>(pending_size_),
                  pending_.begin() + static_cast<std::ptrdiff_t>(block_size_), std::byte{0});
        for (std::size_t i = 0; i < 8; ++i) {
            pending_[block_size_ - 1 - i] = static_cast<std::byte>((bits >> (8U * i)) & 0xFFU);
        }
        if (length_bytes == 16) {
            for (std::size_t i = 0; i < 8; ++i) {
                pending_[block_size_ - 9 - i] =
                    static_cast<std::byte>((high_bits >> (8U * i)) & 0xFFU);
            }
        }
        compress(pending_.data());
        for (std::size_t i = 0; i < size; ++i) {
            if (algorithm_ == ShaAlgorithm::sha512) {
                digest[i] = static_cast<std::byte>((lanes_[i / 8] >> (8U * (7 - i % 8))) & 0xFFU);
            } else {
                digest[i] = static_cast<std::byte>((words_[i / 4] >> (8U * (3 - i % 4))) & 0xFFU);
            }
        }
    }
    std::string text;
    text.reserve(2 * size);
    for (std::size_t i = 0; i < size; ++i) {
        const auto value = std::to_integer<unsigned>(digest[i]);
        text += "0123456789abcdef"[value >> 4U];
        text += "0123456789abcdef"[value & 15U];
    }
    return text;
}

std::string sha_hex(ShaAlgorithm algorithm, std::span<const std::byte> bytes) {
    ShaDigest digest(algorithm);
    digest.update(bytes);
    return digest.hex();
}

} // namespace starbench::detail
