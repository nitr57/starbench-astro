// SPDX-License-Identifier: GPL-3.0-or-later

// Implemented from the FITS Standard, version 4.0 (IAU FITS Working Group, 2018 July 22). See
// fits_table.h for the sections used.

#include "catalogue/fits_table.h"

#include "io/header_text.h"

#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <variant>

namespace starbench::detail {

namespace {

constexpr std::size_t block_size = 2880;
constexpr std::size_t record_size = 80;
constexpr std::size_t name_size = 8;
// Headers are read record by record; this bounds the work spent on damaged bytes.
constexpr std::size_t most_header_blocks = 1000;
// HDUs passed over before the table.
constexpr std::size_t most_extensions = 1000;

[[noreturn]] void incomplete(const std::string& message) {
    throw FitsTableError(FitsTableError::Kind::incomplete, message);
}

[[noreturn]] void malformed(const std::string& message) {
    throw FitsTableError(FitsTableError::Kind::malformed, message);
}

/// The keywords of a header with a value (4.1.2.2), the first of each name; and the header's
/// size in bytes, whole blocks.
struct Header {
    std::map<std::string, HeaderValue, std::less<>> values;
    std::string first_name;
    std::uint64_t size = 0;

    [[nodiscard]] const HeaderValue* find(std::string_view name) const {
        const auto found = values.find(name);
        return found == values.end() ? nullptr : &found->second;
    }

    [[nodiscard]] std::optional<std::int64_t> integer(std::string_view name) const {
        const HeaderValue* value = find(name);
        if (value == nullptr) {
            return std::nullopt;
        }
        if (const auto* integer = std::get_if<std::int64_t>(value)) {
            return *integer;
        }
        malformed("the keyword " + std::string(name) + " does not hold an integer");
    }

    [[nodiscard]] std::int64_t required(std::string_view name) const {
        const auto value = integer(name);
        if (!value) {
            malformed("the mandatory keyword " + std::string(name) + " is missing");
        }
        return *value;
    }

    [[nodiscard]] std::uint64_t count(std::string_view name,
                                      std::optional<std::int64_t> otherwise = std::nullopt) const {
        const std::int64_t value = otherwise ? integer(name).value_or(*otherwise) : required(name);
        if (value < 0) {
            malformed("the keyword " + std::string(name) + " is negative");
        }
        return static_cast<std::uint64_t>(value);
    }

    [[nodiscard]] std::optional<double> number(std::string_view name) const {
        const HeaderValue* value = find(name);
        if (value == nullptr) {
            return std::nullopt;
        }
        if (const auto* integer = std::get_if<std::int64_t>(value)) {
            return static_cast<double>(*integer);
        }
        if (const auto* real = std::get_if<double>(value)) {
            return *real;
        }
        malformed("the keyword " + std::string(name) + " does not hold a number");
    }

    [[nodiscard]] std::optional<std::string> text(std::string_view name) const {
        const HeaderValue* value = find(name);
        if (value == nullptr) {
            return std::nullopt;
        }
        if (const auto* text = std::get_if<std::string>(value)) {
            return *text;
        }
        malformed("the keyword " + std::string(name) + " does not hold a string");
    }
};

Header read_header(std::string_view bytes, std::uint64_t offset) {
    Header header;
    for (std::uint64_t at = offset;; at += record_size) {
        if (at - offset >= most_header_blocks * block_size) {
            malformed("a header has no END record");
        }
        if (bytes.size() < record_size || at > bytes.size() - record_size) {
            incomplete("the bytes end inside a header");
        }
        const std::string_view record = bytes.substr(static_cast<std::size_t>(at), record_size);
        const std::string_view name = trim_right(record.substr(0, name_size));
        if (at == offset) {
            header.first_name = std::string(name);
        }
        if (name == "END") {
            header.size = (at - offset) / block_size * block_size + block_size;
            return header;
        }
        if (record.substr(name_size, 2) == "= " && !name.empty()) {
            header.values.emplace(std::string(name), parse_value_field(record.substr(10)).value);
        }
    }
}

std::uint64_t multiplied(std::uint64_t a, std::uint64_t b) {
    if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a) {
        malformed("a header declares more data than can be");
    }
    return a * b;
}

std::uint64_t added(std::uint64_t a, std::uint64_t b) {
    if (b > std::numeric_limits<std::uint64_t>::max() - a) {
        malformed("a header declares more data than can be");
    }
    return a + b;
}

/// The bytes of an HDU's data without fill: Eq. 1 for the primary HDU (Eq. 4 for random groups,
/// 6), Eq. 2 for an extension.
std::uint64_t data_bytes(const Header& header, bool primary) {
    const std::int64_t bitpix = header.required("BITPIX");
    if (bitpix != 8 && bitpix != 16 && bitpix != 32 && bitpix != 64 && bitpix != -32 &&
        bitpix != -64) {
        malformed("BITPIX is " + std::to_string(bitpix));
    }
    const std::uint64_t axes = header.count("NAXIS");
    if (axes > 999) {
        malformed("NAXIS is " + std::to_string(axes));
    }
    std::vector<std::uint64_t> lengths;
    for (std::uint64_t n = 1; n <= axes; ++n) {
        lengths.push_back(header.count("NAXIS" + std::to_string(n)));
    }
    const auto value_bytes = static_cast<std::uint64_t>(bitpix < 0 ? -bitpix : bitpix) / 8;
    const HeaderValue* groups_value = header.find("GROUPS");
    const bool groups = primary && axes > 0 && lengths.front() == 0 && groups_value != nullptr &&
                        *groups_value == HeaderValue{true};
    std::uint64_t elements = axes == 0 ? 0 : 1;
    for (std::size_t i = groups ? 1 : 0; i < lengths.size(); ++i) {
        elements = multiplied(elements, lengths[i]);
    }
    if (primary && !groups) {
        return multiplied(value_bytes, elements);
    }
    const std::uint64_t pcount = header.count("PCOUNT", 0);
    const std::uint64_t gcount = header.count("GCOUNT", 1);
    return multiplied(multiplied(value_bytes, gcount), added(pcount, elements));
}

std::uint64_t whole_blocks(std::uint64_t bytes) {
    return added(bytes, (block_size - bytes % block_size) % block_size);
}

/// The bytes of one value of a TFORMn type letter (7.3.3.1); 0 for X, whose width counts bits.
std::uint64_t type_bytes(char type) {
    switch (type) {
    case 'L':
    case 'B':
    case 'A':
        return 1;
    case 'I':
        return 2;
    case 'J':
    case 'E':
        return 4;
    case 'K':
    case 'D':
    case 'C':
    case 'P':
        return 8;
    case 'M':
    case 'Q':
        return 16;
    case 'X':
        return 0;
    default:
        malformed(std::string("the field type '") + type + "' is not one of the Standard");
    }
}

std::uint64_t big_endian(const unsigned char* bytes, std::size_t count) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < count; ++i) {
        value = (value << 8U) | bytes[i];
    }
    return value;
}

std::string lower_case(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return result;
}

} // namespace

bool is_fits_file(std::string_view bytes) {
    if (bytes.size() < record_size || bytes.substr(0, 10) != "SIMPLE  = ") {
        return false;
    }
    return parse_value_field(bytes.substr(10, record_size - 10)).value == HeaderValue{true};
}

FitsTable::FitsTable(std::string_view bytes) {
    if (!is_fits_file(bytes)) {
        malformed("the bytes do not start with SIMPLE = T, as a FITS file does");
    }
    std::uint64_t offset = 0;
    for (std::size_t hdu = 0;; ++hdu) {
        if (hdu > most_extensions) {
            malformed("no binary table among the first HDUs");
        }
        if (hdu > 0 && offset >= bytes.size()) {
            incomplete("the bytes end before a binary table");
        }
        const Header header = read_header(bytes, offset);
        const bool primary = hdu == 0;
        if (!primary && header.first_name != "XTENSION") {
            malformed("an extension header does not start with XTENSION");
        }
        const std::uint64_t data_offset = added(offset, header.size);
        const std::uint64_t data_size = data_bytes(header, primary);
        const auto extension = primary ? std::nullopt : header.text("XTENSION");
        if (!extension || trim(*extension) != "BINTABLE") {
            offset = added(data_offset, whole_blocks(data_size));
            continue;
        }
        // 7.3.1: the mandatory keywords of a binary table.
        if (header.required("BITPIX") != 8 || header.required("NAXIS") != 2 ||
            header.count("GCOUNT", 1) != 1) {
            malformed("the binary table does not have BITPIX = 8, NAXIS = 2 and GCOUNT = 1");
        }
        const std::uint64_t width = header.count("NAXIS1");
        const std::uint64_t rows = header.count("NAXIS2");
        const std::uint64_t fields = header.count("TFIELDS");
        if (fields > 999) {
            malformed("TFIELDS is " + std::to_string(fields));
        }
        std::uint64_t used = 0;
        for (std::uint64_t n = 1; n <= fields; ++n) {
            const std::string number = std::to_string(n);
            const auto form = header.text("TFORM" + number);
            if (!form) {
                malformed("the mandatory keyword TFORM" + number + " is missing");
            }
            // rTa: a repeat count (1 if none), the type letter, and characters of its own.
            const std::string_view text = trim(*form);
            std::size_t letter = 0;
            while (letter < text.size() && text[letter] >= '0' && text[letter] <= '9') {
                ++letter;
            }
            if (letter == text.size()) {
                malformed("TFORM" + number + " '" + std::string(text) + "' has no type");
            }
            Column column;
            column.type = text[letter];
            if (letter > 0) {
                const auto repeat = parse_integer(text.substr(0, letter));
                if (!repeat || *repeat < 0) {
                    malformed("the repeat count of TFORM" + number + " is not valid");
                }
                column.repeat = static_cast<std::uint64_t>(*repeat);
            }
            const std::uint64_t field_bytes =
                column.type == 'X' ? (column.repeat + 7) / 8
                                   : multiplied(column.repeat, type_bytes(column.type));
            column.offset = static_cast<std::size_t>(used);
            used = added(used, field_bytes);
            column.name = std::string(trim_right(header.text("TTYPE" + number).value_or("")));
            column.null = header.integer("TNULL" + number);
            column.scaled = header.number("TSCAL" + number).value_or(1.0) != 1.0 ||
                            header.number("TZERO" + number).value_or(0.0) != 0.0;
            columns_.push_back(std::move(column));
        }
        if (used > width) {
            malformed("the fields of a row take " + std::to_string(used) +
                      " bytes, more than NAXIS1 = " + std::to_string(width));
        }
        // The rows must all be there; the heap after them and the fill are not read.
        const std::uint64_t table_bytes = multiplied(width, rows);
        const std::uint64_t available = data_offset > bytes.size() ? 0 : bytes.size() - data_offset;
        if (available < table_bytes) {
            incomplete("the table ends after " + std::to_string(available) + " of the " +
                       std::to_string(table_bytes) + " bytes of its " + std::to_string(rows) +
                       " rows");
        }
        data_ = bytes.substr(static_cast<std::size_t>(data_offset),
                             static_cast<std::size_t>(table_bytes));
        rows_ = static_cast<std::size_t>(rows);
        row_bytes_ = static_cast<std::size_t>(width);
        return;
    }
}

std::optional<std::size_t> FitsTable::find(std::string_view name) const {
    const std::string wanted = lower_case(trim(name));
    if (wanted.empty()) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < columns_.size(); ++i) {
        if (lower_case(columns_[i].name) == wanted) {
            return i;
        }
    }
    return std::nullopt;
}

std::size_t FitsTable::column(std::string_view name, std::string_view types) const {
    const auto index = find(name);
    if (!index) {
        malformed("the column " + std::string(name) + " is missing");
    }
    const Column& found = columns_[*index];
    if (types.find(found.type) == std::string_view::npos ||
        std::string_view("LBIJKED").find(found.type) == std::string_view::npos) {
        malformed("the column " + std::string(name) + " has the type " + found.type +
                  ", not one of " + std::string(types));
    }
    if (found.repeat != 1) {
        malformed("the column " + std::string(name) + " holds " + std::to_string(found.repeat) +
                  " values a row, not one");
    }
    if (found.scaled) {
        malformed("the column " + std::string(name) + " is scaled (TSCALn, TZEROn)");
    }
    return *index;
}

const unsigned char* FitsTable::field(std::size_t row, std::size_t column) const {
    return reinterpret_cast<const unsigned char*>(data_.data()) + row * row_bytes_ +
           columns_[column].offset;
}

double FitsTable::real(std::size_t row, std::size_t column) const {
    const unsigned char* bytes = field(row, column);
    double value = 0.0;
    if (columns_[column].type == 'E') {
        value = static_cast<double>(std::bit_cast<float>(
            static_cast<std::uint32_t>(big_endian(bytes, sizeof(std::uint32_t)))));
    } else {
        value = std::bit_cast<double>(big_endian(bytes, sizeof(std::uint64_t)));
    }
    // Every NaN is the same undefined value (5.3).
    return std::isnan(value) ? std::numeric_limits<double>::quiet_NaN() : value;
}

std::optional<std::int64_t> FitsTable::integer(std::size_t row, std::size_t column) const {
    const unsigned char* bytes = field(row, column);
    std::int64_t value = 0;
    switch (columns_[column].type) {
    case 'B':
        value = bytes[0];
        break;
    case 'I':
        value = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(big_endian(bytes, 2)));
        break;
    case 'J':
        value = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(big_endian(bytes, 4)));
        break;
    default:
        value = std::bit_cast<std::int64_t>(big_endian(bytes, 8));
        break;
    }
    if (columns_[column].null && value == *columns_[column].null) {
        return std::nullopt;
    }
    return value;
}

std::optional<bool> FitsTable::logical(std::size_t row, std::size_t column) const {
    const unsigned char byte = *field(row, column);
    if (byte == 'T') {
        return true;
    }
    if (byte == 'F') {
        return false;
    }
    if (byte == 0) {
        return std::nullopt;
    }
    malformed("the logical value of row " + std::to_string(row + 1) + " of the column " +
              columns_[column].name + " is neither T, F nor 0");
}

} // namespace starbench::detail
