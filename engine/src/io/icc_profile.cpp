// SPDX-License-Identifier: GPL-3.0-or-later

#include "io/icc_profile.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace starbench::detail {

namespace {

using Matrix = std::array<std::array<double, 3>, 3>;
using Vector = std::array<double, 3>;

// The XYZ of a chromaticity x, y with Y = 1.
Vector xyz_of(double x, double y) { return {x / y, 1.0, (1.0 - x - y) / y}; }

Vector multiply(const Matrix& m, const Vector& v) {
    Vector result{};
    for (std::size_t r = 0; r < 3; ++r) {
        result[r] = m[r][0] * v[0] + m[r][1] * v[1] + m[r][2] * v[2];
    }
    return result;
}

Matrix multiply(const Matrix& a, const Matrix& b) {
    Matrix result{};
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            result[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
        }
    }
    return result;
}

Matrix inverse(const Matrix& m) {
    const double determinant = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
                               m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                               m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    Matrix result{};
    result[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) / determinant;
    result[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / determinant;
    result[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / determinant;
    result[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) / determinant;
    result[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / determinant;
    result[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / determinant;
    result[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) / determinant;
    result[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / determinant;
    result[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / determinant;
    return result;
}

// The white of the profile connection space, D50 (ICC.1:2001-04, 6.1.13 and annex A.1).
constexpr Vector pcs_white{0.9642, 1.0, 0.8249};

// --- Writing big-endian values ------------------------------------------------------------------

class Writer {
  public:
    void u8(std::uint8_t value) { bytes_.push_back(static_cast<std::byte>(value)); }
    void u16(std::uint16_t value) {
        u8(static_cast<std::uint8_t>(value >> 8U));
        u8(static_cast<std::uint8_t>(value & 0xFFU));
    }
    void u32(std::uint32_t value) {
        u16(static_cast<std::uint16_t>(value >> 16U));
        u16(static_cast<std::uint16_t>(value & 0xFFFFU));
    }
    // s15Fixed16Number: rounded to the nearest 1 / 65536.
    void s15_fixed16(double value) {
        u32(static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(value * 65536.0))));
    }
    void signature(std::string_view four) {
        for (const char c : four) {
            u8(static_cast<std::uint8_t>(c));
        }
    }
    void zeros(std::size_t count) { bytes_.insert(bytes_.end(), count, std::byte{0}); }
    void align() { zeros((4 - bytes_.size() % 4) % 4); }
    void text(std::string_view value) {
        for (const char c : value) {
            u8(static_cast<std::uint8_t>(c));
        }
    }
    [[nodiscard]] std::size_t size() const noexcept { return bytes_.size(); }
    [[nodiscard]] std::vector<std::byte>& bytes() noexcept { return bytes_; }

  private:
    std::vector<std::byte> bytes_;
};

// --- Tag types (ICC.1:2001-04, 6.5) ------------------------------------------------------------

std::vector<std::byte> xyz_type(const Vector& xyz) {
    Writer w;
    w.signature("XYZ ");
    w.zeros(4);
    for (const double value : xyz) {
        w.s15_fixed16(value);
    }
    return std::move(w.bytes());
}

std::vector<std::byte> curve_type() {
    Writer w;
    w.signature("curv");
    w.zeros(4);
    w.u32(static_cast<std::uint32_t>(icc_curve_points));
    for (std::size_t i = 0; i < icc_curve_points; ++i) {
        const double encoded = static_cast<double>(i) / static_cast<double>(icc_curve_points - 1);
        const double linear = std::clamp(srgb_to_linear(encoded), 0.0, 1.0);
        w.u16(static_cast<std::uint16_t>(std::lround(linear * 65535.0)));
    }
    return std::move(w.bytes());
}

// textDescriptionType with the ASCII description only: no Unicode and no ScriptCode text, whose
// counts are 0 (the ScriptCode field keeps its fixed 67 bytes).
std::vector<std::byte> description_type(std::string_view text) {
    Writer w;
    w.signature("desc");
    w.zeros(4);
    w.u32(static_cast<std::uint32_t>(text.size() + 1));
    w.text(text);
    w.u8(0);
    w.u32(0); // Unicode language code
    w.u32(0); // Unicode count
    w.u16(0); // ScriptCode code
    w.u8(0);  // ScriptCode count
    w.zeros(67);
    return std::move(w.bytes());
}

std::vector<std::byte> text_type(std::string_view text) {
    Writer w;
    w.signature("text");
    w.zeros(4);
    w.text(text);
    w.u8(0);
    return std::move(w.bytes());
}

struct Tag {
    std::string_view signature;
    // Index into the data blocks; tags with the same block share it.
    std::size_t block = 0;
};

} // namespace

double srgb_to_linear(double v) noexcept {
    if (v <= 0.04045) {
        return v / 12.92;
    }
    return std::pow((v + 0.055) / 1.055, 2.4);
}

std::array<std::array<double, 3>, 3> srgb_colorants_d50() {
    // The primaries of IEC 61966-2-1 as columns, scaled so that their sum is the white D65.
    const Vector red = xyz_of(0.64, 0.33);
    const Vector green = xyz_of(0.30, 0.60);
    const Vector blue = xyz_of(0.15, 0.06);
    const Vector d65 = xyz_of(0.3127, 0.3290);
    const Matrix primaries{
        {{red[0], green[0], blue[0]}, {red[1], green[1], blue[1]}, {red[2], green[2], blue[2]}}};
    const Vector scale = multiply(inverse(primaries), d65);
    Matrix to_xyz{};
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            to_xyz[r][c] = primaries[r][c] * scale[c];
        }
    }
    // Linear Bradford adaptation from D65 to the D50 of the profile connection space
    // (ICC.1:2001-04, annex E.1.2, equations E.6 and E.7).
    const Matrix bradford{
        {{0.8951, 0.2664, -0.1614}, {-0.7502, 1.7135, 0.0367}, {0.0389, -0.0685, 1.0296}}};
    const Vector source = multiply(bradford, d65);
    const Vector target = multiply(bradford, pcs_white);
    Matrix ratio{};
    for (std::size_t i = 0; i < 3; ++i) {
        ratio[i][i] = target[i] / source[i];
    }
    const Matrix adapt = multiply(inverse(bradford), multiply(ratio, bradford));
    return multiply(adapt, to_xyz);
}

std::vector<std::byte> icc_profile(IccProfileKind kind) {
    const bool grey = kind == IccProfileKind::grey;
    // The data blocks, each tag pointing at one of them.
    std::vector<std::vector<std::byte>> blocks;
    std::vector<Tag> tags;
    const auto add = [&](std::string_view signature, std::vector<std::byte> block) {
        blocks.push_back(std::move(block));
        tags.push_back(Tag{signature, blocks.size() - 1});
    };
    add("desc", description_type(grey ? "Grey with the sRGB tone curve (IEC 61966-2-1)"
                                      : "sRGB (IEC 61966-2-1)"));
    add("cprt", text_type("No copyright. Made by Starbench from the numbers of IEC 61966-2-1."));
    add("wtpt", xyz_type(pcs_white));
    if (grey) {
        add("kTRC", curve_type());
    } else {
        const auto colorants = srgb_colorants_d50();
        add("rXYZ", xyz_type({colorants[0][0], colorants[1][0], colorants[2][0]}));
        add("gXYZ", xyz_type({colorants[0][1], colorants[1][1], colorants[2][1]}));
        add("bXYZ", xyz_type({colorants[0][2], colorants[1][2], colorants[2][2]}));
        add("rTRC", curve_type());
        const std::size_t curve = blocks.size() - 1;
        tags.push_back(Tag{"gTRC", curve});
        tags.push_back(Tag{"bTRC", curve});
    }

    // Where each block lies: after the header (128 bytes) and the tag table (4 bytes and 12 per
    // tag), each starting on a multiple of 4 bytes.
    constexpr std::size_t header_size = 128;
    std::vector<std::size_t> offsets;
    std::size_t end = header_size + 4 + 12 * tags.size();
    for (const auto& block : blocks) {
        end += (4 - end % 4) % 4;
        offsets.push_back(end);
        end += block.size();
    }
    end += (4 - end % 4) % 4;

    Writer w;
    // Header (ICC.1:2001-04, 6.1).
    w.u32(static_cast<std::uint32_t>(end)); // profile size
    w.zeros(4);                             // preferred CMM: none
    w.u32(0x02400000U);                     // version 2.4.0
    w.signature("mntr");                    // display device profile
    w.signature(grey ? "GRAY" : "RGB ");    // data colour space
    w.signature("XYZ ");                    // profile connection space
    // The date: when these numbers were put together, so that every export writes the same.
    constexpr std::array<std::uint16_t, 6> date{2026, 12, 11, 0, 0, 0};
    for (const std::uint16_t part : date) {
        w.u16(part);
    }
    w.signature("acsp");
    w.zeros(4); // primary platform: none
    w.zeros(4); // flags: not embedded only, may be used independently
    w.zeros(4); // device manufacturer
    w.zeros(4); // device model
    w.zeros(8); // device attributes
    w.u32(0);   // rendering intent: perceptual
    for (const double value : pcs_white) {
        w.s15_fixed16(value);
    }
    w.zeros(4);  // creator
    w.zeros(44); // reserved
    // Tag table (6.2).
    w.u32(static_cast<std::uint32_t>(tags.size()));
    for (const Tag& tag : tags) {
        w.signature(tag.signature);
        w.u32(static_cast<std::uint32_t>(offsets[tag.block]));
        w.u32(static_cast<std::uint32_t>(blocks[tag.block].size()));
    }
    for (const auto& block : blocks) {
        w.align();
        w.bytes().insert(w.bytes().end(), block.begin(), block.end());
    }
    w.align();
    return std::move(w.bytes());
}

} // namespace starbench::detail
