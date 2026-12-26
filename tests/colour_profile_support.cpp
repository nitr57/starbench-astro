// SPDX-License-Identifier: GPL-3.0-or-later

#include "colour_profile_support.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace starbench::test {

namespace {

void add_u8(std::string& bytes, std::uint32_t value) {
    bytes.push_back(static_cast<char>(static_cast<unsigned char>(value & 0xFFU)));
}
void add_u16(std::string& bytes, std::uint32_t value) {
    add_u8(bytes, value >> 8U);
    add_u8(bytes, value);
}
void add_u32(std::string& bytes, std::uint32_t value) {
    add_u16(bytes, value >> 16U);
    add_u16(bytes, value);
}
void add_fixed(std::string& bytes, double value) {
    add_u32(bytes,
            static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(value * 65536.0))));
}
void add_utf16(std::string& bytes, std::u16string_view text) {
    for (const char16_t unit : text) {
        add_u16(bytes, unit);
    }
}

/// A type signature with the four reserved bytes after it.
std::string typed(std::string_view signature) {
    std::string bytes(signature);
    bytes.append(4, '\0');
    return bytes;
}

} // namespace

std::string xyz_tag(double x, double y, double z) {
    std::string bytes = typed("XYZ ");
    add_fixed(bytes, x);
    add_fixed(bytes, y);
    add_fixed(bytes, z);
    return bytes;
}

std::string identity_curve() {
    std::string bytes = typed("curv");
    add_u32(bytes, 0);
    return bytes;
}

std::string gamma_curve(std::uint16_t exponent_times_256) {
    std::string bytes = typed("curv");
    add_u32(bytes, 1);
    add_u16(bytes, exponent_times_256);
    return bytes;
}

std::string table_curve(const std::vector<double>& values) {
    std::string bytes = typed("curv");
    add_u32(bytes, static_cast<std::uint32_t>(values.size()));
    for (const double value : values) {
        add_u16(bytes, static_cast<std::uint32_t>(std::lround(value * 65535.0)));
    }
    return bytes;
}

std::string formula_curve(std::uint16_t type, const std::vector<double>& parameters) {
    std::string bytes = typed("para");
    add_u16(bytes, type);
    add_u16(bytes, 0);
    for (const double parameter : parameters) {
        add_fixed(bytes, parameter);
    }
    return bytes;
}

std::string srgb_formula_curve() {
    return formula_curve(3, {2.4, 1.0 / 1.055, 0.055 / 1.055, 1.0 / 12.92, 0.04045});
}

std::string text_description(std::string_view text, std::u16string_view unicode) {
    std::string bytes = typed("desc");
    add_u32(bytes, static_cast<std::uint32_t>(text.empty() ? 0 : text.size() + 1));
    if (!text.empty()) {
        bytes += text;
        add_u8(bytes, 0);
    }
    add_u32(bytes, 0);
    add_u32(bytes, static_cast<std::uint32_t>(unicode.empty() ? 0 : unicode.size() + 1));
    if (!unicode.empty()) {
        add_utf16(bytes, unicode);
        add_u16(bytes, 0);
    }
    bytes.append(70, '\0');
    return bytes;
}

std::string text_tag(std::string_view text) {
    std::string bytes = typed("text");
    bytes += text;
    add_u8(bytes, 0);
    return bytes;
}

std::string
localised_description(const std::vector<std::pair<std::string, std::u16string>>& texts) {
    std::string bytes = typed("mluc");
    add_u32(bytes, static_cast<std::uint32_t>(texts.size()));
    add_u32(bytes, 12);
    std::string storage;
    const std::size_t start = 16 + 12 * texts.size();
    for (const auto& [place, text] : texts) {
        if (place.size() != 4) {
            throw std::logic_error("language and country are four letters");
        }
        bytes += place;
        add_u32(bytes, static_cast<std::uint32_t>(2 * text.size()));
        add_u32(bytes, static_cast<std::uint32_t>(start + storage.size()));
        add_utf16(storage, text);
    }
    return bytes + storage;
}

ProfileParts& ProfileParts::set(const std::string& signature, std::string data) {
    const auto found = std::find_if(tags.begin(), tags.end(),
                                    [&](const auto& tag) { return tag.first == signature; });
    if (found == tags.end()) {
        tags.emplace_back(signature, std::move(data));
    } else {
        found->second = std::move(data);
    }
    return *this;
}

ProfileParts& ProfileParts::remove(const std::string& signature) {
    std::erase_if(tags, [&](const auto& tag) { return tag.first == signature; });
    return *this;
}

ProfileParts matrix_profile(std::string_view name, const Colorants& colorants,
                            const std::string& curve) {
    ProfileParts parts;
    parts.set("desc", text_description(name));
    parts.set("cprt", text_tag("Made for a test, no copyright"));
    parts.set("wtpt", xyz_tag(0.9642, 1.0, 0.8249));
    constexpr std::array<const char*, 3> colorant_tags{"rXYZ", "gXYZ", "bXYZ"};
    constexpr std::array<const char*, 3> curve_tags{"rTRC", "gTRC", "bTRC"};
    for (std::size_t c = 0; c < 3; ++c) {
        parts.set(colorant_tags[c], xyz_tag(colorants[0][c], colorants[1][c], colorants[2][c]));
    }
    for (const char* tag : curve_tags) {
        parts.set(tag, curve);
    }
    return parts;
}

std::vector<std::byte> profile_bytes(const ProfileParts& parts) {
    std::string table;
    std::string data;
    add_u32(table, static_cast<std::uint32_t>(parts.tags.size()));
    const std::size_t start = 128 + 4 + 12 * parts.tags.size();
    const std::string* previous = nullptr;
    std::size_t offset = 0;
    for (const auto& [signature, bytes] : parts.tags) {
        if (previous == nullptr || *previous != bytes) {
            offset = start + data.size();
            data += bytes;
            data.append((4 - data.size() % 4) % 4, '\0');
        }
        previous = &bytes;
        table += signature;
        add_u32(table, static_cast<std::uint32_t>(offset));
        add_u32(table, static_cast<std::uint32_t>(bytes.size()));
    }
    std::string file;
    add_u32(file, static_cast<std::uint32_t>(start + data.size()));
    file.append(4, '\0');
    add_u8(file, parts.version);
    file.append(3, '\0');
    file += "mntr" + parts.colour_space + parts.connection_space;
    for (const std::uint32_t part : {2026U, 12U, 26U, 0U, 0U, 0U}) {
        add_u16(file, part);
    }
    file += "acsp";
    file.append(28, '\0');
    add_fixed(file, 0.9642);
    add_fixed(file, 1.0);
    add_fixed(file, 0.8249);
    file.append(48, '\0');
    if (file.size() != 128) {
        throw std::logic_error("the header of a profile has 128 bytes");
    }
    file += table + data;
    std::vector<std::byte> result;
    result.reserve(file.size());
    for (const char c : file) {
        result.push_back(static_cast<std::byte>(static_cast<unsigned char>(c)));
    }
    return result;
}

ProfileParts adobe_rgb() {
    return matrix_profile("Adobe RGB (1998)", adobe_rgb_colorants, gamma_curve(563));
}

ProfileParts display_p3() {
    ProfileParts parts = matrix_profile("", display_p3_colorants, srgb_formula_curve());
    parts.version = 4;
    parts.set("desc", localised_description({{"deDE", u"Anzeige P3"}, {"enUS", u"Display P3"}}));
    parts.set("cprt", localised_description({{"enUS", u"Made for a test, no copyright"}}));
    return parts;
}

ProfileParts prophoto_rgb() {
    return matrix_profile("ProPhoto RGB", prophoto_colorants, gamma_curve(461));
}

} // namespace starbench::test
