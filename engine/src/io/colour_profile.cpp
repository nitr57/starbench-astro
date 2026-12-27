// SPDX-License-Identifier: GPL-3.0-or-later

// Reading ICC colour profiles; see starbench/colour_profile.h and io/matrix_profile.h.
//
// Sources:
// - International Color Consortium, ICC.1:2001-04, File Format for Color Profiles (version
//   2.4.0): the header (section 6.1), the tag table (6.2) and the types curveType (6.5.3),
//   textDescriptionType (6.5.17) and XYZType (6.5.26).
// - International Color Consortium, ICC.1:2022, Image technology colour management (version
//   4.4.0.0): the types curveType (10.6), multiLocalizedUnicodeType (10.15),
//   parametricCurveType (10.18, with the corrected table 68) and XYZType (10.31), and the
//   conversion of matrix profiles (annex F.3).

#include "starbench/colour_profile.h"

#include "channels/lightness.h"
#include "io/icc_profile.h"
#include "io/matrix_profile.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <utility>

namespace starbench {

namespace detail {

namespace {

constexpr std::size_t header_size = 128;
constexpr std::size_t tag_entry_size = 12;

/// How far a formula may fall where its line meets its power, and lie below 0 before the power:
/// what the rounding of the parameters to 1 / 65536 and to few decimals leaves.
constexpr double join_rounding = 0.001;

/// The smallest volume that the colorants must span; that of sRGB is 0.16.
constexpr double least_determinant = 1e-4;

// --- Bytes --------------------------------------------------------------------------------------

/// A part of a profile. Every read is asked for with has first; offsets and sizes are 64 bits
/// wide, so that no sum of two 32-bit numbers of the file overflows.
class Part {
  public:
    Part() = default;
    explicit Part(std::span<const std::byte> bytes) : bytes_(bytes) {}

    [[nodiscard]] std::uint64_t size() const noexcept { return bytes_.size(); }

    [[nodiscard]] bool has(std::uint64_t offset, std::uint64_t count) const noexcept {
        return offset <= size() && count <= size() - offset;
    }
    [[nodiscard]] Part part(std::uint64_t offset, std::uint64_t count) const {
        return Part(
            bytes_.subspan(static_cast<std::size_t>(offset), static_cast<std::size_t>(count)));
    }
    [[nodiscard]] std::uint32_t u8(std::uint64_t offset) const {
        return std::to_integer<std::uint32_t>(bytes_[static_cast<std::size_t>(offset)]);
    }
    [[nodiscard]] std::uint32_t u16(std::uint64_t offset) const {
        return (u8(offset) << 8U) | u8(offset + 1);
    }
    [[nodiscard]] std::uint32_t u32(std::uint64_t offset) const {
        return (u16(offset) << 16U) | u16(offset + 2);
    }
    /// s15Fixed16Number.
    [[nodiscard]] double fixed(std::uint64_t offset) const {
        return static_cast<double>(static_cast<std::int32_t>(u32(offset))) / 65536.0;
    }

  private:
    std::span<const std::byte> bytes_;
};

constexpr std::uint32_t signature(std::string_view four) {
    std::uint32_t value = 0;
    for (const char c : four) {
        value = (value << 8U) | static_cast<unsigned char>(c);
    }
    return value;
}

// --- The name -----------------------------------------------------------------------------------

/// What is read of a name before control characters are taken out and it is cut.
constexpr std::uint64_t longest_text_read = 1024;

/// Whether a character has no place in a line of plain text: control characters, characters
/// without a width and those that change the direction of the text around them, tags, halves of
/// surrogate pairs and numbers that are no characters.
bool left_out(char32_t c) {
    const auto within = [c](char32_t first, char32_t last) { return c >= first && c <= last; };
    return c < 0x20 || within(0x7F, 0x9F) || c == 0xAD || c == 0x61C || within(0x200B, 0x200F) ||
           within(0x2028, 0x202E) || within(0x2060, 0x206F) || within(0xD800, 0xDFFF) ||
           c == 0xFEFF || within(0xFFF0, 0xFFFB) || within(0xE0000, 0xE0FFF) ||
           (c & 0xFFFEU) == 0xFFFEU || c > 0x10FFFF;
}

/// Whether a character is drawn as nothing but space: the space separators of Unicode, the
/// fillers of Hangul and the empty braille cell.
bool is_blank(char32_t c) {
    return c == U' ' || c == 0xA0 || c == 0x115F || c == 0x1160 || c == 0x1680 || c == 0x180E ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x2800 ||
           c == 0x3000 || c == 0x3164 || c == 0xFFA0;
}

void append_utf8(std::string& text, char32_t c) {
    const auto add = [&text](char32_t byte) {
        text.push_back(static_cast<char>(static_cast<unsigned char>(byte)));
    };
    if (c < 0x80) {
        add(c);
    } else if (c < 0x800) {
        add(0xC0U | (c >> 6U));
        add(0x80U | (c & 0x3FU));
    } else if (c < 0x10000) {
        add(0xE0U | (c >> 12U));
        add(0x80U | ((c >> 6U) & 0x3FU));
        add(0x80U | (c & 0x3FU));
    } else {
        add(0xF0U | (c >> 18U));
        add(0x80U | ((c >> 12U) & 0x3FU));
        add(0x80U | ((c >> 6U) & 0x3FU));
        add(0x80U | (c & 0x3FU));
    }
}

/// The characters as a name: without those left out, without blanks at the ends, cut.
std::string name_of(std::u32string characters) {
    std::erase_if(characters, left_out);
    characters.erase(characters.begin(),
                     std::find_if_not(characters.begin(), characters.end(), is_blank));
    if (characters.size() > longest_profile_name) {
        characters.resize(longest_profile_name);
    }
    while (!characters.empty() && is_blank(characters.back())) {
        characters.pop_back();
    }
    std::string name;
    for (const char32_t c : characters) {
        append_utf8(name, c);
    }
    return name;
}

/// UTF-16, big-endian, up to a null; an incomplete pair is left out by name_of.
std::u32string utf16_text(const Part& text) {
    std::u32string characters;
    const std::uint64_t end = std::min(text.size(), longest_text_read) / 2 * 2;
    for (std::uint64_t i = 0; i < end; i += 2) {
        const std::uint32_t unit = text.u16(i);
        if (unit == 0) {
            break;
        }
        if (unit >= 0xD800 && unit <= 0xDBFF && i + 4 <= end) {
            const std::uint32_t low = text.u16(i + 2);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                characters.push_back(0x10000 + ((unit - 0xD800) << 10U) + (low - 0xDC00));
                i += 2;
                continue;
            }
        }
        characters.push_back(unit);
    }
    return characters;
}

/// The text up to a null as UTF-8; nothing where it is none.
std::optional<std::u32string> utf8_text(std::span<const std::uint32_t> text) {
    std::u32string characters;
    for (std::size_t i = 0; i < text.size();) {
        const std::uint32_t lead = text[i];
        std::size_t more = 0;
        char32_t c = lead;
        char32_t least = 0;
        if (lead >= 0xF0 && lead < 0xF8) {
            more = 3;
            c = lead & 0x07U;
            least = 0x10000;
        } else if (lead >= 0xE0 && lead < 0xF0) {
            more = 2;
            c = lead & 0x0FU;
            least = 0x800;
        } else if (lead >= 0xC0 && lead < 0xE0) {
            more = 1;
            c = lead & 0x1FU;
            least = 0x80;
        } else if (lead >= 0x80) {
            return std::nullopt;
        }
        if (more >= text.size() - i) {
            return std::nullopt;
        }
        for (std::size_t k = 1; k <= more; ++k) {
            if ((text[i + k] & 0xC0U) != 0x80U) {
                return std::nullopt;
            }
            c = (c << 6U) | (text[i + k] & 0x3FU);
        }
        if (c < least) {
            return std::nullopt;
        }
        characters.push_back(c);
        i += more + 1;
    }
    return characters;
}

/// The ASCII description of a profile, up to a null. Bytes above 127, which the specification
/// does not allow, are read as UTF-8 where they are that, otherwise as Latin-1.
std::u32string byte_text(const Part& text) {
    std::vector<std::uint32_t> bytes;
    for (std::uint64_t i = 0; i < std::min(text.size(), longest_text_read); ++i) {
        const std::uint32_t byte = text.u8(i);
        if (byte == 0) {
            break;
        }
        bytes.push_back(byte);
    }
    if (bytes.size() == longest_text_read) {
        // The limit may lie inside a character of UTF-8, and the text would no longer be read
        // as that.
        for (int more = 0; more < 3 && (bytes.back() & 0xC0U) == 0x80U; ++more) {
            bytes.pop_back();
        }
        if (bytes.back() >= 0xC0) {
            bytes.pop_back();
        }
    }
    if (std::optional<std::u32string> characters = utf8_text(bytes)) {
        return std::move(*characters);
    }
    return {bytes.begin(), bytes.end()};
}

/// The part of text that starts at offset and is count long, as far as it is there.
Part as_far_as_there(const Part& text, std::uint64_t offset, std::uint64_t count) {
    return offset < text.size() ? text.part(offset, std::min(count, text.size() - offset)) : Part();
}

/// The name in the tag desc: textDescriptionType of version 2, multiLocalizedUnicodeType of
/// version 4, told apart by their signatures. Empty where there is none.
std::string description(const Part& tag) {
    if (!tag.has(0, 12)) {
        return {};
    }
    const std::uint32_t type = tag.u32(0);
    if (type == signature("desc")) {
        const std::uint64_t count = tag.u32(8);
        std::string name = name_of(byte_text(as_far_as_there(tag, 12, count)));
        // Without the text in ASCII, the one in Unicode that may follow it.
        if (name.empty() && tag.has(12 + count, 8)) {
            const std::uint64_t units = tag.u32(16 + count);
            name = name_of(utf16_text(as_far_as_there(tag, 20 + count, 2 * units)));
        }
        return name;
    }
    if (type != signature("mluc") || !tag.has(0, 16)) {
        return {};
    }
    // English of any country, or else the first text.
    const std::uint64_t records = std::min<std::uint64_t>(tag.u32(8), most_profile_tags);
    const std::uint64_t record_size = tag.u32(12);
    constexpr std::uint32_t english = 0x656E; // "en"
    std::string first;
    for (std::uint64_t i = 0; i < records; ++i) {
        const std::uint64_t record = 16 + i * record_size;
        if (record_size < tag_entry_size || !tag.has(record, tag_entry_size)) {
            break;
        }
        const bool in_english = tag.u16(record) == english;
        if (i > 0 && !in_english) {
            continue;
        }
        std::string name =
            name_of(utf16_text(as_far_as_there(tag, tag.u32(record + 8), tag.u32(record + 4))));
        if (in_english && !name.empty()) {
            return name;
        }
        if (i == 0) {
            first = std::move(name);
        }
    }
    return first;
}

// --- Colorants and curves -----------------------------------------------------------------------

std::optional<ColourVector> xyz_number(const Part& tag) {
    if (!tag.has(0, 20) || tag.u32(0) != signature("XYZ ")) {
        return std::nullopt;
    }
    return ColourVector{tag.fixed(8), tag.fixed(12), tag.fixed(16)};
}

/// The tone curve of a tag. damaged is set where the tag is shorter than it says.
std::optional<ToneCurve> tone_curve(const Part& tag, bool& damaged) {
    if (!tag.has(0, 12)) {
        damaged = true;
        return std::nullopt;
    }
    if (tag.u32(0) == signature("curv")) {
        const std::uint64_t count = tag.u32(8);
        if (!tag.has(12, 2 * count)) {
            damaged = true;
            return std::nullopt;
        }
        if (count == 0) {
            return ToneCurve::from_formula({});
        }
        if (count == 1) {
            return ToneCurve::from_formula({.g = static_cast<double>(tag.u16(12)) / 256.0});
        }
        if (count > most_curve_entries) {
            return std::nullopt;
        }
        std::vector<double> table(static_cast<std::size_t>(count));
        for (std::size_t i = 0; i < table.size(); ++i) {
            table[i] =
                static_cast<double>(tag.u16(12 + 2 * static_cast<std::uint64_t>(i))) / 65535.0;
        }
        return ToneCurve::from_table(std::move(table));
    }
    if (tag.u32(0) != signature("para")) {
        return std::nullopt;
    }
    constexpr std::array<std::uint64_t, 5> parameter_counts{1, 3, 4, 5, 7};
    const std::uint32_t type = tag.u16(8);
    if (type >= parameter_counts.size()) {
        return std::nullopt;
    }
    if (!tag.has(12, 4 * parameter_counts[type])) {
        damaged = true;
        return std::nullopt;
    }
    const auto parameter = [&tag](std::uint64_t index) { return tag.fixed(12 + 4 * index); };
    ToneCurve::Formula formula{.g = parameter(0)};
    if (type >= 1) {
        formula.a = parameter(1);
        formula.b = parameter(2);
    }
    if (type == 2) {
        formula.e = parameter(3);
    }
    if (type >= 3) {
        formula.c = parameter(3);
        formula.d = parameter(4);
        formula.line = true;
    }
    if (type == 4) {
        formula.e = parameter(5);
        formula.f = parameter(6);
    }
    return ToneCurve::from_formula(formula);
}

// --- The profile --------------------------------------------------------------------------------

std::string colour_space_reason(std::uint32_t space) {
    struct Named {
        std::string_view signature;
        std::string_view name;
    };
    constexpr std::array<Named, 6> named{{{"CMYK", "CMYK"},
                                          {"CMY ", "CMY"},
                                          {"GRAY", "grey"},
                                          {"Lab ", "CIE L*a*b*"},
                                          {"XYZ ", "CIE XYZ"},
                                          {"YCbr", "YCbCr"}}};
    for (const Named& entry : named) {
        if (space == signature(entry.signature)) {
            return "The profile describes " + std::string(entry.name) + " colours, not RGB.";
        }
    }
    return "The profile describes other colours than RGB.";
}

/// A tag of the table, where its data lies within the profile.
struct Tag {
    std::uint32_t name = 0;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
};

bool converts_with_table(std::uint32_t name) {
    const std::uint32_t kind = name >> 8U;
    return kind == signature("A2B") || kind == signature("D2B");
}

bool is_srgb(const MatrixProfile& matrix) {
    const ColourMatrix srgb = srgb_colorants_d50();
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            if (!(std::abs(matrix.colorants[r][c] - srgb[r][c]) <= srgb_colorant_limit)) {
                return false;
            }
        }
    }
    return std::all_of(matrix.curves.begin(), matrix.curves.end(), [](const ToneCurve& curve) {
        return curve.difference_from_srgb() <= srgb_curve_limit;
    });
}

} // namespace

// --- ToneCurve ----------------------------------------------------------------------------------

std::optional<ToneCurve> ToneCurve::from_formula(const Formula& formula) {
    ToneCurve curve;
    curve.formula_ = formula;
    Formula& f = curve.formula_;
    // A line that ends at or below 0 has no part of 0..1.
    f.line = f.line && f.d > 0.0;
    if (!(f.g > 0.0) || !(f.a > 0.0)) {
        return std::nullopt;
    }
    if (f.line) {
        const double base = f.a * f.d + f.b;
        const double line_end = f.c * f.d + f.f;
        const double power_start = std::pow(std::max(base, 0.0), f.g) + f.e;
        if (!(f.c >= 0.0) || !(base >= -join_rounding) ||
            !(line_end <= power_start + join_rounding)) {
            return std::nullopt;
        }
    }
    const double first = curve.formula_value(0.0);
    const double last = curve.formula_value(1.0);
    if (!std::isfinite(first) || !std::isfinite(last)) {
        return std::nullopt;
    }
    curve.set_ends();
    if (!(curve.at_one_ > curve.at_zero_)) {
        return std::nullopt;
    }
    return curve;
}

std::optional<ToneCurve> ToneCurve::from_table(std::vector<double> table) {
    if (table.size() < 2 || !std::is_sorted(table.begin(), table.end()) ||
        !(table.back() > table.front())) {
        return std::nullopt;
    }
    ToneCurve curve;
    curve.table_ = std::move(table);
    curve.set_ends();
    return curve;
}

void ToneCurve::set_ends() noexcept {
    if (table_.empty()) {
        raw_at_one_ = formula_value(1.0);
        at_zero_ = std::clamp(formula_value(0.0), 0.0, 1.0);
        at_one_ = std::clamp(raw_at_one_, 0.0, 1.0);
        return;
    }
    at_zero_ = table_.front();
    at_one_ = table_.back();
    const std::size_t segments = table_.size() - 1;
    const std::size_t last = std::max<std::size_t>(segments / 32, 1);
    slope_above_one_ = (table_.back() - table_[segments - last]) * static_cast<double>(segments) /
                       static_cast<double>(last);
}

double ToneCurve::formula_value(double v) const noexcept {
    const Formula& f = formula_;
    if (f.line && v < f.d) {
        return f.c * v + f.f;
    }
    return std::pow(std::max(f.a * v + f.b, 0.0), f.g) + f.e;
}

double ToneCurve::inside(double v) const noexcept {
    if (v >= 1.0) {
        return at_one_;
    }
    if (table_.empty()) {
        return std::clamp(formula_value(v), 0.0, 1.0);
    }
    const double place = v * static_cast<double>(table_.size() - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(place), table_.size() - 2);
    return table_[i] + (place - static_cast<double>(i)) * (table_[i + 1] - table_[i]);
}

double ToneCurve::operator()(double v) const noexcept {
    if (std::isnan(v)) {
        return v;
    }
    const double magnitude = std::abs(v);
    double value = 0.0;
    if (magnitude <= 1.0) {
        value = inside(magnitude);
    } else if (table_.empty()) {
        value = at_one_ + (formula_value(magnitude) - raw_at_one_);
    } else {
        value = at_one_ + slope_above_one_ * (magnitude - 1.0);
    }
    return v < 0.0 ? 2.0 * at_zero_ - value : value;
}

double ToneCurve::difference_from_srgb() const noexcept {
    constexpr std::size_t least_places = 4096;
    constexpr std::size_t least_between = 4;
    const std::size_t segments = table_.empty() ? 1 : table_.size() - 1;
    const std::size_t places =
        segments * std::max(least_between, (least_places + segments - 1) / segments);
    double largest = 0.0;
    for (std::size_t i = 0; i <= places; ++i) {
        const double v = static_cast<double>(i) / static_cast<double>(places);
        largest = std::max(largest, std::abs(srgb_encode(inside(v)) - v));
    }
    return largest;
}

// --- Reading ------------------------------------------------------------------------------------

ProfileReading read_matrix_profile(std::span<const std::byte> bytes) {
    ProfileReading reading;
    const auto refuse = [&reading](ColourProfileProblem problem, std::string reason) {
        reading.profile.problem = problem;
        reading.profile.reason = std::move(reason);
        return reading;
    };
    const auto damaged = [&refuse] {
        return refuse(ColourProfileProblem::damaged,
                      "The profile is damaged: a part of it is missing or cannot be read.");
    };
    const Part file(bytes);
    if (!file.has(0, header_size + 4) || file.u32(36) != signature("acsp")) {
        return damaged();
    }
    // The size the profile gives itself. Bytes after it are not its own; a profile that is
    // longer than its bytes was cut, but its name may still be there.
    const std::uint64_t own_size = file.u32(0);
    const bool cut = own_size > file.size() || own_size < header_size + 4;
    const Part profile = cut ? file : file.part(0, own_size);
    const std::uint32_t count = profile.u32(header_size);
    if (count > most_profile_tags) {
        return damaged();
    }
    std::vector<Tag> tags;
    bool table_cut = false;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint64_t entry = header_size + 4 + tag_entry_size * std::uint64_t{i};
        if (!profile.has(entry, tag_entry_size)) {
            table_cut = true;
            break;
        }
        tags.push_back({profile.u32(entry), profile.u32(entry + 4), profile.u32(entry + 8)});
    }
    const auto find = [&tags](std::string_view name) {
        return std::find_if(tags.begin(), tags.end(), [wanted = signature(name)](const Tag& tag) {
            return tag.name == wanted;
        });
    };
    if (const auto tag = find("desc"); tag != tags.end() && profile.has(tag->offset, tag->size)) {
        reading.profile.name = description(profile.part(tag->offset, tag->size));
    }
    if (cut || table_cut) {
        return damaged();
    }

    if (const std::uint32_t version = profile.u8(8); version != 2 && version != 4) {
        return refuse(ColourProfileProblem::version,
                      "The profile has version " + std::to_string(version) +
                          " of the format; Starbench reads versions 2 and 4.");
    }
    if (const std::uint32_t space = profile.u32(16); space != signature("RGB ")) {
        return refuse(ColourProfileProblem::colour_space, colour_space_reason(space));
    }
    if (std::any_of(tags.begin(), tags.end(),
                    [](const Tag& tag) { return converts_with_table(tag.name); })) {
        return refuse(ColourProfileProblem::tables,
                      "The profile converts with tables, which Starbench does not read.");
    }
    if (profile.u32(20) != signature("XYZ ")) {
        return refuse(ColourProfileProblem::connection_space,
                      "The profile does not convert to CIE XYZ, which Starbench needs.");
    }

    MatrixProfile matrix;
    constexpr std::array<std::string_view, 3> colorant_tags{"rXYZ", "gXYZ", "bXYZ"};
    constexpr std::array<std::string_view, 3> curve_tags{"rTRC", "gTRC", "bTRC"};
    for (std::size_t c = 0; c < 3; ++c) {
        const auto colorant = find(colorant_tags[c]);
        const auto curve = find(curve_tags[c]);
        if (colorant == tags.end() || curve == tags.end()) {
            return refuse(ColourProfileProblem::incomplete,
                          "The profile lacks a colorant or a tone curve.");
        }
        if (!profile.has(colorant->offset, colorant->size) ||
            !profile.has(curve->offset, curve->size)) {
            return damaged();
        }
        const auto xyz = xyz_number(profile.part(colorant->offset, colorant->size));
        if (!xyz) {
            return damaged();
        }
        for (std::size_t r = 0; r < 3; ++r) {
            matrix.colorants[r][c] = (*xyz)[r];
        }
        bool curve_damaged = false;
        std::optional<ToneCurve> read =
            tone_curve(profile.part(curve->offset, curve->size), curve_damaged);
        if (curve_damaged) {
            return damaged();
        }
        if (!read) {
            return refuse(ColourProfileProblem::curve,
                          "A tone curve of the profile falls somewhere or is of a kind that "
                          "Starbench does not read.");
        }
        matrix.curves[c] = std::move(*read);
    }
    if (!(std::abs(determinant(matrix.colorants)) >= least_determinant)) {
        return refuse(ColourProfileProblem::colorants,
                      "The colorants of the profile do not span a colour space.");
    }
    reading.profile.kind =
        is_srgb(matrix) ? ColourProfileKind::srgb : ColourProfileKind::convertible;
    reading.matrix = std::move(matrix);
    return reading;
}

ColourMatrix linear_to_srgb(const MatrixProfile& profile) {
    ColourMatrix result = multiply(inverse(srgb_colorants_d50()), profile.colorants);
    const ColourMatrix& colorants = profile.colorants;
    // White is (1, 1, 1) through the curves, then the matrix: both have to end where they should.
    bool adds_up_to_white =
        std::all_of(profile.curves.begin(), profile.curves.end(), [](const ToneCurve& curve) {
            return std::abs(curve(1.0) - 1.0) <= curve_end_rounding;
        });
    for (std::size_t r = 0; r < 3; ++r) {
        const double sum = colorants[r][0] + colorants[r][1] + colorants[r][2];
        adds_up_to_white = adds_up_to_white && std::abs(sum - profile_white[r]) <= white_rounding;
    }
    if (adds_up_to_white) {
        for (auto& row : result) {
            const double sum = row[0] + row[1] + row[2];
            for (double& value : row) {
                value /= sum;
            }
        }
    }
    return result;
}

} // namespace detail

ColourProfile read_colour_profile(std::span<const std::byte> bytes) {
    return detail::read_matrix_profile(bytes).profile;
}

std::optional<ColourProfile> image_colour_profile(const ImageMetadata& metadata,
                                                  std::size_t channels) {
    if (channels < 3 || metadata.icc_profile.empty()) {
        return std::nullopt;
    }
    return read_colour_profile(metadata.icc_profile);
}

std::optional<ColourProfile> image_colour_profile(const Image& image) {
    return image_colour_profile(image.metadata(), image.channels());
}

std::string colour_profile_text(const ColourProfile& profile) {
    return profile.name.empty() ? "a colour profile without a name"
                                : "the colour profile \"" + profile.name + "\"";
}

} // namespace starbench
