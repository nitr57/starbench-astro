// SPDX-License-Identifier: GPL-3.0-or-later

// FITS reading and writing.
//
// Implemented from the FITS Standard, version 4.0 (IAU FITS Working Group, 2018 July 22), and no
// other source. Sections of the Standard used:
//
//   3.1, 3.2       file structure: HDUs made of 2880-byte blocks, header characters
//   3.3.1, 3.3.2   primary header and data array: axis order (Fig. 1), big-endian values, zero
//                  fill of the last data block
//   3.4, 3.5       extensions and special records after the last HDU
//   4.1.2          keyword records: name (4.1.2.1), value indicator (4.1.2.2), value and comment
//                  (4.1.2.3), including undefined (blank) values
//   4.2.1.1        single-record strings: quotes, doubled quotes, insignificant trailing spaces
//   4.2.1.2        continued (long) strings with '&' and CONTINUE records, continued comments
//   4.2.2-4.2.4    logical, integer and real values (E or D exponent)
//   4.2.5, 4.2.6   complex values: not interpreted, kept as text
//   4.4.1.1        mandatory primary keywords, data size (Eq. 1), END record
//   4.4.1.2        mandatory extension keywords, data size (Eq. 2)
//   4.4.2.1        DATE, the time the HDU was created, in UTC: written anew with every file and
//                  left out of the keywords on reading, as the time of another file is not that
//                  of this one; the description of a file gives it (ImageFileInfo::written)
//   4.4.2.4        commentary keywords (COMMENT, HISTORY, blank name)
//   4.4.2.5        BSCALE and BZERO (Eq. 3, Table 11), BLANK
//   4.4.2.7        CHECKSUM and DATASUM: dropped on reading, as they no longer match once the
//                  file is rewritten
//   5.2, 5.3       two's-complement integers, unsigned integers through BZERO (5.2.5), IEEE-754
//   6              random groups (Eq. 4): recognised and refused
//   7.1            IMAGE extension
//   10.1.1         tile-compressed images (ZIMAGE in a binary table): recognised and refused
//
// The ROWORDER keyword ('TOP-DOWN' or 'BOTTOM-UP') is not part of the Standard. It is a
// convention documented publicly by Siril and N.I.N.A.
//
// The world coordinates of a file (chapter 8) count the rows as they are stored; a bottom-up file
// is loaded with its rows reversed, so its astrometric solution is reversed with them
// (reverse_world_coordinate_rows). Files are written top-down, so a solution is written as it is.

#include "io/fits_format.h"

#include "io/binary_file.h"
#include "io/format.h"
#include "io/header_text.h"
#include "io/sample_conversion.h"
#include "process/parallel.h"
#include "process/worker_pool.h"

#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

constexpr std::size_t block_size = 2880;
constexpr std::size_t record_size = 80;
constexpr std::size_t records_per_block = block_size / record_size;
constexpr std::size_t name_size = 8;
constexpr std::size_t max_string_in_record = 68; // between quotes in bytes 11 to 80
constexpr std::size_t max_commentary_text = record_size - name_size;
// Headers are read block by block; this bounds the work spent on a damaged or hostile file.
constexpr std::uint64_t max_header_blocks = 10000;
// Samples converted per read or write call.
constexpr std::size_t chunk_samples = std::size_t{1} << 20;

bool is_continued_string(const HeaderValue& value) {
    const auto* text = std::get_if<std::string>(&value);
    return text != nullptr && !text->empty() && text->back() == '&';
}

// --- Header reading ---------------------------------------------------------------------------

struct Header {
    std::vector<HeaderKeyword> keywords;
    std::uint64_t size = 0; // bytes, a multiple of the block size
    std::unordered_map<std::string, std::size_t> first_index;

    [[nodiscard]] const HeaderKeyword* find(const std::string& name) const {
        const auto found = first_index.find(name);
        return found == first_index.end() ? nullptr : &keywords[found->second];
    }
};

class HeaderBuilder {
  public:
    void add_record(std::string_view record) {
        const std::string_view name = trim_right(record.substr(0, name_size));
        const bool has_value_indicator = record.substr(name_size, 2) == "= ";
        const std::string_view after_name = record.substr(name_size);

        if (name == "CONTINUE" && !has_value_indicator) {
            // 4.2.1.2: joins the previous string if that ends with '&'. Orphaned CONTINUE records
            // are dropped.
            if (continuing_) {
                const ParsedValue piece = parse_value_field(record.substr(10));
                if (const auto* text = std::get_if<std::string>(&piece.value)) {
                    auto& keyword = keywords_.back();
                    auto& value = std::get<std::string>(keyword.value);
                    value.pop_back();
                    value += *text;
                    if (!piece.comment.empty()) {
                        keyword.comment += keyword.comment.empty() ? "" : " ";
                        keyword.comment += piece.comment;
                    }
                    continuing_ = is_continued_string(piece.value);
                    return;
                }
            }
            continuing_ = false;
            return;
        }
        continuing_ = false;

        if (is_commentary_name(name)) {
            // 4.4.2.4: no value even if '= ' is present; bytes 9 to 80 are the text.
            const std::string_view text = trim_right(after_name);
            if (name.empty() && text.empty()) {
                return; // blank fill record
            }
            keywords_.push_back({std::string(name), std::monostate{}, std::string(text)});
            return;
        }
        if (!has_value_indicator) {
            // 4.1.2.3: without value indicator bytes 9 to 80 are commentary text. This keeps
            // records of other conventions, such as HIERARCH, as they are.
            keywords_.push_back(
                {std::string(name), std::monostate{}, std::string(trim_right(after_name))});
            return;
        }
        ParsedValue parsed = parse_value_field(record.substr(10));
        continuing_ = is_continued_string(parsed.value);
        keywords_.push_back(
            {std::string(name), std::move(parsed.value), std::move(parsed.comment)});
    }

    Header finish(std::uint64_t size) {
        Header header;
        header.keywords = std::move(keywords_);
        header.size = size;
        for (std::size_t i = 0; i < header.keywords.size(); ++i) {
            header.first_index.emplace(header.keywords[i].name, i);
        }
        return header;
    }

  private:
    std::vector<HeaderKeyword> keywords_;
    bool continuing_ = false;
};

Header read_header(InputFile& file, std::uint64_t offset) {
    HeaderBuilder builder;
    std::array<std::byte, block_size> block{};
    for (std::uint64_t index = 0; index < max_header_blocks; ++index) {
        const std::uint64_t block_offset = offset + index * block_size;
        if (block_offset >= file.size()) {
            break;
        }
        // Accept a final block that is cut short, as long as it holds the END record.
        const auto available = static_cast<std::size_t>(
            std::min<std::uint64_t>(block_size, file.size() - block_offset));
        file.read_at(block_offset, std::span<std::byte>(block).first(available));
        const std::string_view text(reinterpret_cast<const char*>(block.data()), available);
        for (std::size_t r = 0; r < records_per_block && (r + 1) * record_size <= available; ++r) {
            const std::string_view record = text.substr(r * record_size, record_size);
            if (trim_right(record.substr(0, name_size)) == "END") {
                return builder.finish((index + 1) * block_size);
            }
            builder.add_record(record);
        }
    }
    throw FormatError(offset == 0
                          ? "the primary header has no END record (truncated or damaged file)"
                          : "an extension header has no END record (truncated or damaged file)");
}

// --- HDU structure (Standard 4.4.1) -----------------------------------------------------------

std::uint64_t checked_multiply(std::uint64_t a, std::uint64_t b) {
    if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a) {
        throw FormatError("the header declares a data size that is too large");
    }
    return a * b;
}

std::uint64_t checked_add(std::uint64_t a, std::uint64_t b) {
    if (b > std::numeric_limits<std::uint64_t>::max() - a) {
        throw FormatError("the header declares a data size that is too large");
    }
    return a + b;
}

std::uint64_t padded_to_blocks(std::uint64_t size) {
    return checked_add(size, (block_size - size % block_size) % block_size);
}

std::optional<std::int64_t> optional_integer(const Header& header, const std::string& name) {
    const auto* keyword = header.find(name);
    if (keyword == nullptr) {
        return std::nullopt;
    }
    if (const auto* value = std::get_if<std::int64_t>(&keyword->value)) {
        return *value;
    }
    throw FormatError("the keyword " + name + " does not hold an integer");
}

std::int64_t required_integer(const Header& header, const std::string& name) {
    const auto value = optional_integer(header, name);
    if (!value) {
        throw FormatError("the mandatory keyword " + name + " is missing");
    }
    return *value;
}

std::uint64_t non_negative(std::int64_t value, const std::string& name) {
    if (value < 0) {
        throw FormatError("invalid value " + std::to_string(value) + " of " + name);
    }
    return static_cast<std::uint64_t>(value);
}

std::optional<double> optional_number(const Header& header, const std::string& name) {
    const auto* keyword = header.find(name);
    if (keyword == nullptr) {
        return std::nullopt;
    }
    if (const auto* integer = std::get_if<std::int64_t>(&keyword->value)) {
        return static_cast<double>(*integer);
    }
    if (const auto* real = std::get_if<double>(&keyword->value)) {
        return *real;
    }
    throw FormatError("the keyword " + name + " does not hold a number");
}

bool logical_is_true(const Header& header, const std::string& name) {
    const auto* keyword = header.find(name);
    const auto* value = keyword == nullptr ? nullptr : std::get_if<bool>(&keyword->value);
    return value != nullptr && *value;
}

struct Hdu {
    Header header;
    bool primary = true;
    std::string extension_type; // XTENSION value; empty for the primary HDU
    int bitpix = 0;
    std::vector<std::uint64_t> axes;
    bool random_groups = false;
    std::uint64_t data_offset = 0;
    std::uint64_t data_size = 0; // bytes without fill
};

Hdu describe_hdu(Header header, bool primary, std::uint64_t offset) {
    Hdu hdu;
    hdu.primary = primary;

    if (primary) {
        if (header.keywords.empty() || header.keywords.front().name != "SIMPLE") {
            throw FormatError("the primary header does not start with SIMPLE");
        }
        if (header.keywords.front().value != HeaderValue{true}) {
            throw FormatError("the file declares SIMPLE = F: it does not conform to the FITS "
                              "standard");
        }
    } else {
        if (header.keywords.empty()) {
            throw FormatError("an extension header is empty");
        }
        const auto* type = std::get_if<std::string>(&header.keywords.front().value);
        hdu.extension_type = type == nullptr ? std::string{} : std::string(trim(*type));
    }

    const std::int64_t bitpix = required_integer(header, "BITPIX");
    if (bitpix != 8 && bitpix != 16 && bitpix != 32 && bitpix != 64 && bitpix != -32 &&
        bitpix != -64) {
        throw FormatError("invalid BITPIX value " + std::to_string(bitpix));
    }
    hdu.bitpix = static_cast<int>(bitpix);

    const std::int64_t naxis = required_integer(header, "NAXIS");
    if (naxis < 0 || naxis > 999) {
        throw FormatError("invalid NAXIS value " + std::to_string(naxis));
    }
    for (std::int64_t n = 1; n <= naxis; ++n) {
        const std::string name = "NAXIS" + std::to_string(n);
        hdu.axes.push_back(non_negative(required_integer(header, name), name));
    }

    std::uint64_t pcount = 0;
    std::uint64_t gcount = 1;
    hdu.random_groups =
        primary && naxis > 0 && hdu.axes.front() == 0 && logical_is_true(header, "GROUPS");
    if (!primary || hdu.random_groups) {
        pcount = non_negative(optional_integer(header, "PCOUNT").value_or(0), "PCOUNT");
        gcount = non_negative(optional_integer(header, "GCOUNT").value_or(1), "GCOUNT");
    }

    // Eq. 1 (primary), Eq. 2 (extensions) and Eq. 4 (random groups), in bytes.
    std::uint64_t elements = 0;
    if (naxis > 0) {
        elements = 1;
        for (std::size_t i = hdu.random_groups ? 1 : 0; i < hdu.axes.size(); ++i) {
            elements = checked_multiply(elements, hdu.axes[i]);
        }
    }
    const auto bytes_per_value = static_cast<std::uint64_t>(std::abs(hdu.bitpix) / 8);
    if (primary && !hdu.random_groups) {
        hdu.data_size = checked_multiply(bytes_per_value, elements);
    } else {
        hdu.data_size = checked_multiply(checked_multiply(bytes_per_value, gcount),
                                         checked_add(pcount, elements));
    }
    hdu.data_offset = checked_add(offset, header.size);
    hdu.header = std::move(header);
    return hdu;
}

bool starts_with_xtension(InputFile& file, std::uint64_t offset) {
    std::array<std::byte, name_size> name{};
    if (offset >= file.size() || file.size() - offset < name.size()) {
        return false;
    }
    file.read_at(offset, name);
    return std::string_view(reinterpret_cast<const char*>(name.data()), name.size()) == "XTENSION";
}

// Finds the HDU holding the image: the primary array, or if that is empty, the first IMAGE
// extension with data.
Hdu find_image_hdu(InputFile& file) {
    std::uint64_t offset = 0;
    bool primary = true;
    while (true) {
        if (!primary && !starts_with_xtension(file, offset)) {
            // End of file, or special records (3.5) or other bytes after the last HDU.
            throw FormatError("the file contains no image data");
        }
        Hdu hdu = describe_hdu(read_header(file, offset), primary, offset);
        if (hdu.data_size > 0) {
            if (hdu.random_groups) {
                throw FormatError("random-groups data are not supported");
            }
            if (hdu.primary || hdu.extension_type == "IMAGE") {
                if (hdu.data_offset > file.size() ||
                    file.size() - hdu.data_offset < hdu.data_size) {
                    const std::uint64_t present =
                        hdu.data_offset > file.size() ? 0 : file.size() - hdu.data_offset;
                    throw FormatError("the file is truncated: the header declares " +
                                      std::to_string(hdu.data_size) +
                                      " bytes of image data, but only " + std::to_string(present) +
                                      " bytes follow");
                }
                return hdu;
            }
            if (hdu.extension_type == "BINTABLE" && logical_is_true(hdu.header, "ZIMAGE")) {
                throw FormatError("tile-compressed FITS images are not supported");
            }
        }
        offset = checked_add(hdu.data_offset, padded_to_blocks(hdu.data_size));
        primary = false;
    }
}

// What the file holds beside the image HDU: the HDUs with data before and after it. An image is
// an array of two axes or more (a profile or a list stored as an IMAGE extension of one axis is
// none), also one that is tile-compressed. Whatever follows the last HDU that can be read, such as
// special records (3.5) or damage, ends the count, since the image itself can be read all the same.
struct Contents {
    std::size_t images = 1;
    std::size_t tables = 0;
    std::size_t extensions = 0;
    std::size_t primary_keywords = 0;
};

Contents contents_beside(InputFile& file, const Hdu& image) {
    constexpr std::size_t most_hdus = 10000;
    Contents contents;
    // An image in the primary HDU has nothing before it.
    std::uint64_t offset =
        image.primary ? checked_add(image.data_offset, padded_to_blocks(image.data_size)) : 0;
    for (std::size_t index = image.primary ? 1 : 0; index < most_hdus; ++index) {
        const bool primary = index == 0;
        if (!primary && !starts_with_xtension(file, offset)) {
            break;
        }
        try {
            const Hdu hdu = describe_hdu(read_header(file, offset), primary, offset);
            const bool is_table = hdu.extension_type == "TABLE" || hdu.extension_type == "BINTABLE";
            if (hdu.data_offset == image.data_offset) {
                // The image itself.
            } else if (primary) {
                const auto& keywords = hdu.header.keywords;
                contents.primary_keywords = static_cast<std::size_t>(
                    std::count_if(keywords.begin(), keywords.end(), [](const auto& keyword) {
                        return !is_structural_name(keyword.name) &&
                               !(keyword.name.empty() && keyword.comment.empty());
                    }));
            } else if (hdu.data_size > 0) {
                if ((hdu.extension_type == "IMAGE" && hdu.axes.size() > 1) ||
                    (is_table && logical_is_true(hdu.header, "ZIMAGE"))) {
                    ++contents.images;
                } else if (is_table) {
                    ++contents.tables;
                } else {
                    ++contents.extensions;
                }
            }
            offset = checked_add(hdu.data_offset, padded_to_blocks(hdu.data_size));
        } catch (const FormatError&) {
            break;
        }
    }
    return contents;
}

// --- Image description ------------------------------------------------------------------------

struct ImageLayout {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    int bitpix = 0;
    double bscale = 1.0;
    double bzero = 0.0;
    std::optional<std::int64_t> blank;
    SampleFormat sample_format = SampleFormat::float32;
    RowOrder row_order = RowOrder::top_down;
    bool row_order_known = false;
};

std::size_t to_size(std::uint64_t value) {
    if (value > std::numeric_limits<std::size_t>::max()) {
        throw FormatError("the image is too large for this system");
    }
    return static_cast<std::size_t>(value);
}

SampleFormat stored_sample_format(int bitpix, double bscale, double bzero) {
    const bool unit_scale = bscale == 1.0;
    switch (bitpix) {
    case 8:
        return unit_scale && bzero == -128.0 ? SampleFormat::int8 : SampleFormat::uint8;
    case 16:
        return unit_scale && bzero == 32768.0 ? SampleFormat::uint16 : SampleFormat::int16;
    case 32:
        return unit_scale && bzero == 2147483648.0 ? SampleFormat::uint32 : SampleFormat::int32;
    case 64:
        return unit_scale && bzero == 9223372036854775808.0 ? SampleFormat::uint64
                                                            : SampleFormat::int64;
    case -64:
        return SampleFormat::float64;
    default:
        return SampleFormat::float32;
    }
}

ImageLayout describe_image(const Hdu& hdu) {
    std::vector<std::uint64_t> axes = hdu.axes;
    // Degenerate trailing axes beyond the third are ignored.
    while (axes.size() > 3 && axes.back() == 1) {
        axes.pop_back();
    }
    if (axes.size() < 2) {
        throw FormatError("one-dimensional data are not supported (NAXIS = 1)");
    }
    if (axes.size() > 3) {
        throw FormatError("data with " + std::to_string(axes.size()) +
                          " axes are not supported (only 2 or 3)");
    }
    ImageLayout layout;
    layout.width = to_size(axes[0]);
    layout.height = to_size(axes[1]);
    layout.channels = axes.size() == 3 ? to_size(axes[2]) : 1;
    layout.bitpix = hdu.bitpix;
    layout.bscale = optional_number(hdu.header, "BSCALE").value_or(1.0);
    layout.bzero = optional_number(hdu.header, "BZERO").value_or(0.0);
    if (!std::isfinite(layout.bscale) || !std::isfinite(layout.bzero)) {
        throw FormatError("invalid BSCALE or BZERO value");
    }
    if (hdu.bitpix > 0) {
        layout.blank = optional_integer(hdu.header, "BLANK");
    }
    layout.sample_format = stored_sample_format(hdu.bitpix, layout.bscale, layout.bzero);

    if (const auto* keyword = hdu.header.find("ROWORDER")) {
        if (const auto* value = std::get_if<std::string>(&keyword->value)) {
            const std::string order = to_upper_ascii(trim(*value));
            if (order == "TOP-DOWN") {
                layout.row_order = RowOrder::top_down;
                layout.row_order_known = true;
            } else if (order == "BOTTOM-UP") {
                layout.row_order = RowOrder::bottom_up;
                layout.row_order_known = true;
            }
        }
    }
    return layout;
}

std::vector<HeaderKeyword> metadata_keywords(const Header& header) {
    std::vector<HeaderKeyword> result;
    result.reserve(header.keywords.size());
    for (const auto& keyword : header.keywords) {
        if (!is_structural_name(keyword.name)) {
            result.push_back(keyword);
        }
    }
    return result;
}

// --- Sample conversion ------------------------------------------------------------------------

template <typename Unsigned> Unsigned load_big_endian(const std::byte* bytes) noexcept {
    Unsigned value = 0;
    for (std::size_t i = 0; i < sizeof(Unsigned); ++i) {
        value = static_cast<Unsigned>((value << 8U) | static_cast<Unsigned>(bytes[i]));
    }
    return value;
}

template <typename Unsigned> void store_big_endian(std::byte* bytes, Unsigned value) noexcept {
    for (std::size_t i = 0; i < sizeof(Unsigned); ++i) {
        const auto shift = 8U * static_cast<unsigned>(sizeof(Unsigned) - 1 - i);
        bytes[i] = static_cast<std::byte>(static_cast<unsigned>(value >> shift) & 0xFFU);
    }
}

struct Scaling {
    double bscale = 1.0;
    double bzero = 0.0;
    double divisor = 1.0; // full range of the stored integer type, or 1 for floating point
    bool has_blank = false;
    std::int64_t blank = 0;
};

// Integer data: physical value (Eq. 3) divided by the full range of the stored type.
template <typename Unsigned, typename Signed>
void convert_integers(const std::byte* source, std::span<float> target, const Scaling& scaling) {
    constexpr float undefined = std::numeric_limits<float>::quiet_NaN();
    for (std::size_t i = 0; i < target.size(); ++i) {
        const auto raw =
            static_cast<Signed>(load_big_endian<Unsigned>(source + i * sizeof(Signed)));
        if (scaling.has_blank && static_cast<std::int64_t>(raw) == scaling.blank) {
            target[i] = undefined;
        } else {
            target[i] = static_cast<float>(
                (scaling.bzero + scaling.bscale * static_cast<double>(raw)) / scaling.divisor);
        }
    }
}

template <typename Unsigned, typename Float>
void convert_floats(const std::byte* source, std::span<float> target, const Scaling& scaling) {
    static_assert(sizeof(Unsigned) == sizeof(Float));
    const bool identity = scaling.bscale == 1.0 && scaling.bzero == 0.0;
    for (std::size_t i = 0; i < target.size(); ++i) {
        const Unsigned bits = load_big_endian<Unsigned>(source + i * sizeof(Unsigned));
        Float value{};
        std::memcpy(&value, &bits, sizeof(value));
        target[i] =
            identity
                ? static_cast<float>(value)
                : static_cast<float>(scaling.bzero + scaling.bscale * static_cast<double>(value));
    }
}

void convert_samples(int bitpix, const std::byte* source, std::span<float> target,
                     const Scaling& scaling) {
    switch (bitpix) {
    case 8:
        convert_integers<std::uint8_t, std::uint8_t>(source, target, scaling);
        break;
    case 16:
        convert_integers<std::uint16_t, std::int16_t>(source, target, scaling);
        break;
    case 32:
        convert_integers<std::uint32_t, std::int32_t>(source, target, scaling);
        break;
    case 64:
        convert_integers<std::uint64_t, std::int64_t>(source, target, scaling);
        break;
    case -32:
        convert_floats<std::uint32_t, float>(source, target, scaling);
        break;
    default:
        convert_floats<std::uint64_t, double>(source, target, scaling);
        break;
    }
}

Scaling scaling_of(const ImageLayout& layout) {
    Scaling scaling;
    scaling.bscale = layout.bscale;
    scaling.bzero = layout.bzero;
    if (layout.bitpix > 0) {
        scaling.divisor = std::ldexp(1.0, layout.bitpix) - 1.0;
        scaling.has_blank = layout.blank.has_value();
        scaling.blank = layout.blank.value_or(0);
    }
    return scaling;
}

/// The buffer of FitsRows::read.
constexpr ScratchSite row_buffer_site{"FITS rows"};

// Row access (RowAccess): the data array of an image HDU is stored plane after plane, each plane
// row after row (Standard 3.3.2, Fig. 1), so the rows of one plane in a range are contiguous in
// the file.
class FitsRows final : public RowAccess {
  public:
    FitsRows(std::filesystem::path path, const Hdu& hdu, const ImageLayout& layout, RowOrder order)
        : path_(std::move(path)), layout_(layout), scaling_(scaling_of(layout)),
          data_offset_(hdu.data_offset), file_size_(hdu.data_offset + hdu.data_size),
          bottom_up_(order == RowOrder::bottom_up) {}

    void read(std::size_t first_row, std::size_t row_count, std::span<float> out) const override {
        InputFile file(path_);
        if (file.size() < file_size_) {
            throw FormatError("the file is shorter than when it was opened");
        }
        const std::size_t width = layout_.width;
        const std::size_t height = layout_.height;
        const auto bytes_per_sample = static_cast<std::size_t>(std::abs(layout_.bitpix) / 8);
        const std::size_t row_bytes = width * bytes_per_sample;
        const std::size_t rows_per_chunk = std::max<std::size_t>(1, chunk_samples / width);
        // Reads are many and short: the buffer of a worker of the pool is its own and kept.
        const ScratchBuffer buffer(row_buffer_site,
                                   std::min(row_count, rows_per_chunk) * row_bytes);
        for (std::size_t channel = 0; channel < layout_.channels; ++channel) {
            const auto plane = out.subspan(channel * row_count * width, row_count * width);
            for (std::size_t done = 0; done < row_count;) {
                const std::size_t count = std::min(rows_per_chunk, row_count - done);
                // Rows first_row + done ... of the image as loaded; bottom-up files store them in
                // the opposite order, from the end of the plane.
                const std::size_t top = first_row + done;
                const std::size_t file_row = bottom_up_ ? height - top - count : top;
                const std::uint64_t offset =
                    data_offset_ + (static_cast<std::uint64_t>(channel) * height + file_row) *
                                       static_cast<std::uint64_t>(row_bytes);
                const auto bytes = std::span<std::byte>(buffer.data(), count * row_bytes);
                file.read_at(offset, bytes);
                for (std::size_t r = 0; r < count; ++r) {
                    const std::size_t target = bottom_up_ ? done + count - 1 - r : done + r;
                    convert_samples(layout_.bitpix, bytes.data() + r * row_bytes,
                                    plane.subspan(target * width, width), scaling_);
                }
                done += count;
            }
        }
    }

  private:
    std::filesystem::path path_;
    ImageLayout layout_;
    Scaling scaling_;
    std::uint64_t data_offset_;
    std::uint64_t file_size_;
    bool bottom_up_;
};

/// Turns the rows upside down, the pairs of rows by several threads.
void flip_rows(Image& image, const ExecutionContext& context) {
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    constexpr std::size_t pairs_per_block = 64;
    for (std::size_t channel = 0; channel < image.channels(); ++channel) {
        const auto plane = image.plane(channel);
        parallel_for(height / 2, pairs_per_block, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t y = begin; y < end; ++y) {
                const auto top = plane.subspan(y * width, width);
                const auto bottom = plane.subspan((height - 1 - y) * width, width);
                std::swap_ranges(top.begin(), top.end(), bottom.begin());
            }
        });
    }
}

// --- Header writing ---------------------------------------------------------------------------

std::string padded_name(std::string_view name) {
    std::string result(name);
    result.resize(name_size, ' ');
    return result;
}

void append_record(std::string& header, std::string record) {
    record.resize(record_size, ' ');
    header += record;
}

void append_comment(std::string& record, std::string_view comment) {
    if (comment.empty() || record.size() + 3 >= record_size) {
        return;
    }
    const std::string text = sanitize_text(comment);
    record += " / ";
    record += text.substr(0, record_size - record.size());
}

// Fixed format (4.2.2-4.2.4): right-justified in bytes 11 to 30; longer values follow free format.
void append_fixed_value(std::string& header, std::string_view name, std::string_view value,
                        std::string_view comment) {
    std::string record = padded_name(name) + "= ";
    if (value.size() < 20) {
        record.append(20 - value.size(), ' ');
    }
    record += value;
    append_comment(record, comment);
    append_record(header, std::move(record));
}

// String keywords reserved by the Standard (4.4.2), which must not be continued (4.2.1.2).
bool may_be_continued(std::string_view name) {
    static constexpr std::array<std::string_view, 11> reserved{
        "DATE",   "ORIGIN", "DATE-OBS", "TELESCOP", "INSTRUME", "OBSERVER",
        "OBJECT", "AUTHOR", "REFERENC", "BUNIT",    "EXTNAME"};
    return std::find(reserved.begin(), reserved.end(), name) == reserved.end();
}

// Splits a string value into escaped pieces of at most max_size characters, never separating the
// two quotes that stand for one (4.2.1.1, 4.2.1.2).
std::vector<std::string> escaped_pieces(std::string_view value, std::size_t max_size) {
    std::vector<std::string> pieces(1);
    for (const char c : sanitize_text(value)) {
        const std::string_view unit = c == '\'' ? std::string_view("''") : std::string_view(&c, 1);
        if (pieces.back().size() + unit.size() > max_size) {
            pieces.emplace_back();
        }
        pieces.back() += unit;
    }
    return pieces;
}

// Splits a comment into pieces of at most max_size characters, at spaces where possible. The
// reader joins the pieces with one space.
std::vector<std::string> comment_pieces(std::string_view comment, std::size_t max_size) {
    std::vector<std::string> pieces;
    std::string_view rest = trim(comment);
    while (!rest.empty()) {
        if (rest.size() <= max_size) {
            pieces.emplace_back(rest);
            break;
        }
        const auto space = rest.substr(0, max_size + 1).rfind(' ');
        const std::size_t cut = space == std::string_view::npos || space == 0 ? max_size : space;
        pieces.emplace_back(trim_right(rest.substr(0, cut)));
        rest = trim(rest.substr(cut));
    }
    return pieces;
}

void append_string_value(std::string& header, std::string_view name, std::string_view value,
                         std::string_view comment) {
    const std::string clean_comment = sanitize_text(trim(comment));
    const bool continuable = may_be_continued(name);
    std::vector<std::string> pieces = escaped_pieces(value, max_string_in_record - 1);

    std::string joined;
    for (const auto& piece : pieces) {
        joined += piece;
    }
    // Pad short strings to eight characters, as older readers expect (4.2.1.1).
    std::string single = joined;
    if (single.size() < 8) {
        single.resize(8, ' ');
    }
    single = padded_name(name) + "= '" + single + "'";
    const bool value_fits = joined.size() <= max_string_in_record;
    const bool comment_fits =
        clean_comment.empty() || single.size() + 3 + clean_comment.size() <= record_size;
    if (!continuable && !value_fits) {
        // Reserved keyword: keep what fits into one record.
        single = padded_name(name) + "= '" + escaped_pieces(value, max_string_in_record)[0] + "'";
    }
    if (!continuable || (value_fits && comment_fits)) {
        append_comment(single, clean_comment);
        append_record(header, std::move(single));
        return;
    }

    // Continued string (4.2.1.2): every piece but the last ends with '&'. A comment that does not
    // fit after the last piece is continued with null strings.
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        std::string record = i == 0 ? padded_name(name) + "= '" : padded_name("CONTINUE") + "  '";
        record += pieces[i];
        const bool last = i + 1 == pieces.size();
        if (last &&
            (clean_comment.empty() || record.size() + 4 + clean_comment.size() <= record_size)) {
            record += "'";
            append_comment(record, clean_comment);
            append_record(header, std::move(record));
            return;
        }
        record += "&'";
        append_record(header, std::move(record));
    }
    constexpr std::size_t max_comment_piece = record_size - 16; // after "CONTINUE  '&' / "
    const auto comments = comment_pieces(clean_comment, max_comment_piece);
    for (std::size_t i = 0; i < comments.size(); ++i) {
        const bool last = i + 1 == comments.size();
        append_record(header,
                      padded_name("CONTINUE") + (last ? "  '' / " : "  '&' / ") + comments[i]);
    }
}

void append_commentary(std::string& header, std::string_view name, std::string_view text) {
    const std::string clean = sanitize_text(text);
    if (clean.empty()) {
        if (!name.empty()) {
            append_record(header, padded_name(name));
        }
        return;
    }
    for (std::size_t start = 0; start < clean.size(); start += max_commentary_text) {
        append_record(header, padded_name(name) + clean.substr(start, max_commentary_text));
    }
}

void append_keyword(std::string& header, const HeaderKeyword& keyword) {
    if (trim(keyword.name).empty()) {
        append_commentary(header, "", keyword.comment);
        return;
    }
    const auto name = valid_name(keyword.name);
    if (!name || is_structural_name(*name)) {
        return; // invalid or reserved for the writer: skipped
    }
    if (is_commentary_name(*name)) {
        const auto* text = std::get_if<std::string>(&keyword.value);
        append_commentary(header, *name,
                          keyword.comment.empty() && text != nullptr ? *text : keyword.comment);
        return;
    }
    if (*name == "HIERARCH" && std::holds_alternative<std::monostate>(keyword.value)) {
        // A record of that convention, kept as text when it was read.
        const std::string text = sanitize_text(keyword.comment);
        if (!text.empty() && text.size() <= max_commentary_text) {
            append_record(header, padded_name(*name) + text);
        }
        return;
    }
    std::visit(
        [&](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                append_fixed_value(header, *name, "", keyword.comment);
            } else if constexpr (std::is_same_v<T, bool>) {
                append_fixed_value(header, *name, value ? "T" : "F", keyword.comment);
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                append_fixed_value(header, *name, std::to_string(value), keyword.comment);
            } else if constexpr (std::is_same_v<T, double>) {
                // Infinity and NaN have no representation in a header: undefined value.
                append_fixed_value(header, *name, std::isfinite(value) ? format_real(value) : "",
                                   keyword.comment);
            } else {
                append_string_value(header, *name, value, keyword.comment);
            }
        },
        keyword.value);
}

int bitpix_for(SampleFormat format) {
    switch (format) {
    case SampleFormat::uint8:
        return 8;
    case SampleFormat::uint16:
        return 16;
    case SampleFormat::uint32:
        return 32;
    case SampleFormat::float32:
        return -32;
    default:
        throw FormatError("FITS files cannot be written with samples as " +
                          std::string(sample_format_name(format)));
    }
}

// The time in UTC as the value of DATE (4.4.2.1), to the second: YYYY-MM-DDThh:mm:ss.
std::string date_text(std::chrono::system_clock::time_point time) {
    const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
    std::tm parts{};
#ifdef _WIN32
    gmtime_s(&parts, &seconds);
#else
    gmtime_r(&seconds, &parts);
#endif
    std::array<char, 32> text{};
    const std::size_t length = std::strftime(text.data(), text.size(), "%Y-%m-%dT%H:%M:%S", &parts);
    return std::string(text.data(), length);
}

std::string build_header(const Image& image, int bitpix, std::string_view written) {
    std::string header;
    append_fixed_value(header, "SIMPLE", "T", "conforms to the FITS standard");
    append_fixed_value(header, "BITPIX", std::to_string(bitpix), "bits per data value");
    const bool colour = image.channels() > 1;
    append_fixed_value(header, "NAXIS", colour ? "3" : "2", "number of axes");
    append_fixed_value(header, "NAXIS1", std::to_string(image.width()), "width");
    append_fixed_value(header, "NAXIS2", std::to_string(image.height()), "height");
    if (colour) {
        append_fixed_value(header, "NAXIS3", std::to_string(image.channels()), "channels");
    }
    if (bitpix == 16 || bitpix == 32) {
        append_fixed_value(header, "BZERO", bitpix == 16 ? "32768" : "2147483648",
                           "unsigned integers");
        append_fixed_value(header, "BSCALE", "1", "");
    }
    append_string_value(header, "ROWORDER", "TOP-DOWN", "first row is the top of the image");
    append_string_value(header, "DATE", written, "UTC time this file was written");
    for (const auto& keyword : image.metadata().keywords) {
        append_keyword(header, keyword);
    }
    append_record(header, "END");
    header.resize(static_cast<std::size_t>(padded_to_blocks(header.size())), ' ');
    return header;
}

// --- Data writing -----------------------------------------------------------------------------

/// Converts the samples for the file, counting in limited those an integer format limits.
void encode_samples(int bitpix, std::span<const float> source, std::byte* target,
                    SampleRangeCount& limited) {
    switch (bitpix) {
    case 8:
        for (std::size_t i = 0; i < source.size(); ++i) {
            target[i] = static_cast<std::byte>(quantize_counted<std::uint8_t>(source[i], limited));
        }
        break;
    case 16:
        // Unsigned values are stored with BZERO = 32768 (5.2.5): flipping the sign bit subtracts
        // the offset.
        for (std::size_t i = 0; i < source.size(); ++i) {
            const auto value = static_cast<std::uint16_t>(
                quantize_counted<std::uint16_t>(source[i], limited) ^ 0x8000U);
            store_big_endian(target + i * 2, value);
        }
        break;
    case 32:
        for (std::size_t i = 0; i < source.size(); ++i) {
            const std::uint32_t value =
                quantize_counted<std::uint32_t>(source[i], limited) ^ 0x80000000U;
            store_big_endian(target + i * 4, value);
        }
        break;
    default:
        for (std::size_t i = 0; i < source.size(); ++i) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &source[i], sizeof(bits));
            store_big_endian(target + i * 4, bits);
        }
        break;
    }
}

} // namespace

// --- Format functions -------------------------------------------------------------------------

bool is_fits_signature(std::span<const std::byte> head) {
    constexpr std::string_view signature = "SIMPLE  = ";
    if (head.size() < signature.size()) {
        return false;
    }
    return std::string_view(reinterpret_cast<const char*>(head.data()), signature.size()) ==
           signature;
}

// The value of DATE, the time the HDU was written (4.4.2.1), as the header gives it; empty
// without a DATE that holds text.
std::string written_time(const Header& header) {
    if (const HeaderKeyword* date = header.find("DATE")) {
        if (const auto* text = std::get_if<std::string>(&date->value)) {
            return std::string(trim(*text));
        }
    }
    return {};
}

ImageFileInfo inspect_fits(const std::filesystem::path& path) {
    InputFile file(path);
    const Hdu hdu = find_image_hdu(file);
    const ImageLayout layout = describe_image(hdu);
    ImageFileInfo info;
    info.format = FileFormat::fits;
    info.written = written_time(hdu.header);
    info.width = layout.width;
    info.height = layout.height;
    info.channels = layout.channels;
    info.sample_format = layout.sample_format;
    info.metadata.keywords = metadata_keywords(hdu.header);
    if (layout.row_order_known) {
        info.row_order = layout.row_order;
    }
    // Without load options only a file that says so is bottom-up, as in read_fits.
    bool solution_lost = false;
    if (layout.row_order_known && layout.row_order == RowOrder::bottom_up) {
        const WorldCoordinatesReading reading = read_world_coordinates(info.metadata);
        solution_lost = !reading.problem.empty();
        info.solution_note = reading.note;
        reverse_world_coordinate_rows(info.metadata, layout.height);
    }
    const Contents beside = contents_beside(file, hdu);
    info.image_count = beside.images;
    const auto left_out = [&info](LeftOutKind kind, std::size_t count) {
        if (count > 0) {
            info.left_out.push_back({kind, count});
        }
    };
    left_out(LeftOutKind::images, beside.images - 1);
    left_out(LeftOutKind::tables, beside.tables);
    left_out(LeftOutKind::extensions, beside.extensions);
    left_out(LeftOutKind::primary_keywords, beside.primary_keywords);
    left_out(LeftOutKind::solution, solution_lost ? 1 : 0);
    return info;
}

Image read_fits(const std::filesystem::path& path, const LoadOptions& options,
                const ExecutionContext& given) {
    InputFile file(path);
    const Hdu hdu = find_image_hdu(file);
    const ImageLayout layout = describe_image(hdu);

    // The data size has been checked against the file size, so this allocation is bounded by
    // the file.
    Image image = Image::uninitialized(layout.width, layout.height, layout.channels);
    const Scaling scaling = scaling_of(layout);

    // The samples are read and converted in chunks by several threads at once, each through a
    // file of its own, so that a large file opens in the time the memory takes to be filled.
    const auto bytes_per_sample = static_cast<std::size_t>(std::abs(layout.bitpix) / 8);
    const auto samples = image.samples();
    const std::uint64_t file_size = file.size();
    ExecutionContext context;
    context.thread_limit = reading_threads();
    ExecutionContext reading = context;
    reading.progress = given.progress;
    reading.cancel = given.cancel;
    parallel_for(samples.size(), chunk_samples, reading, [&](std::size_t begin, std::size_t end) {
        InputFile chunk_file(path);
        if (chunk_file.size() != file_size) {
            throw FormatError("the file changed while it was being read");
        }
        std::vector<std::byte> buffer((end - begin) * bytes_per_sample);
        chunk_file.read_at(hdu.data_offset + static_cast<std::uint64_t>(begin) * bytes_per_sample,
                           buffer);
        convert_samples(layout.bitpix, buffer.data(), samples.subspan(begin, end - begin), scaling);
    });

    const RowOrder order = layout.row_order_known ? layout.row_order : options.default_row_order;
    image.metadata().keywords = metadata_keywords(hdu.header);
    if (order == RowOrder::bottom_up) {
        flip_rows(image, context);
        // The keywords count the rows as the file stores them; the solution follows the rows.
        reverse_world_coordinate_rows(image.metadata(), layout.height);
    }
    return image;
}

std::unique_ptr<RowAccess> open_fits_rows(const std::filesystem::path& path,
                                          const LoadOptions& options) {
    InputFile file(path);
    const Hdu hdu = find_image_hdu(file);
    const ImageLayout layout = describe_image(hdu);
    const RowOrder order = layout.row_order_known ? layout.row_order : options.default_row_order;
    return std::make_unique<FitsRows>(path, hdu, layout, order);
}

std::string fits_keyword_records(const HeaderKeyword& keyword) {
    std::string records;
    append_keyword(records, keyword);
    return records;
}

std::vector<HeaderKeyword> read_fits_keyword_records(std::string_view records) {
    HeaderBuilder builder;
    for (std::size_t start = 0; start + record_size <= records.size(); start += record_size) {
        builder.add_record(records.substr(start, record_size));
    }
    std::vector<HeaderKeyword> keywords = builder.finish(0).keywords;
    std::erase_if(keywords,
                  [](const HeaderKeyword& keyword) { return is_structural_name(keyword.name); });
    return keywords;
}

SampleRangeCount write_fits(const Image& image, const std::filesystem::path& path,
                            const SaveOptions& options, const ExecutionContext& context) {
    const int bitpix = bitpix_for(options.sample_format);
    const std::string header =
        build_header(image, bitpix, date_text(std::chrono::system_clock::now()));

    OutputFile file(path);
    file.write(std::as_bytes(std::span<const char>(header)));

    const auto bytes_per_sample = static_cast<std::size_t>(std::abs(bitpix) / 8);
    const auto samples = image.samples();
    std::vector<std::byte> buffer(std::min(samples.size(), chunk_samples) * bytes_per_sample);
    SampleRangeCount limited;
    for (std::size_t done = 0; done < samples.size();) {
        const std::size_t count = std::min(chunk_samples, samples.size() - done);
        encode_samples(bitpix, samples.subspan(done, count), buffer.data(), limited);
        file.write(std::span<const std::byte>(buffer).first(count * bytes_per_sample));
        done += count;
        context.report_progress(static_cast<double>(done) / static_cast<double>(samples.size()));
    }

    // Zero fill to the end of the last block (3.3.2).
    const std::uint64_t data_size = static_cast<std::uint64_t>(samples.size()) * bytes_per_sample;
    const auto fill = static_cast<std::size_t>(padded_to_blocks(data_size) - data_size);
    const std::vector<std::byte> zeros(fill, std::byte{0});
    file.write(zeros);
    file.close();
    return limited;
}

} // namespace starbench::detail
