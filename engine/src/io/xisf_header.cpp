// SPDX-License-Identifier: GPL-3.0-or-later

// See xisf_header.h for the sections of the specification and the sources this code follows.

#include "io/xisf_header.h"

#include "io/header_text.h"
#include "process/parallel.h"

#include <starbench/process.h>
#include <starbench/project_file.h>

#include <zlib.h>
#include <zstd.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <new>
#include <span>

namespace starbench::detail {

// --- Small helpers ----------------------------------------------------------------------------

std::vector<std::string_view> split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (true) {
        const auto end = text.find(separator, start);
        if (end == std::string_view::npos) {
            parts.push_back(text.substr(start));
            return parts;
        }
        parts.push_back(text.substr(start, end - start));
        start = end + 1;
    }
}

std::optional<std::uint64_t> parse_unsigned(std::string_view text) {
    if (text.empty() || text.size() > 20) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    for (const char c : text) {
        if (!is_digit(c)) {
            return std::nullopt;
        }
        const auto digit = static_cast<std::uint64_t>(c - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
            return std::nullopt;
        }
        value = value * 10 + digit;
    }
    return value;
}

std::uint64_t checked_multiply(std::uint64_t a, std::uint64_t b) {
    if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a) {
        throw FormatError("the XISF header declares a data size that is too large");
    }
    return a * b;
}

std::uint64_t checked_add(std::uint64_t a, std::uint64_t b) {
    if (b > std::numeric_limits<std::uint64_t>::max() - a) {
        throw FormatError("the XISF header declares a data size that is too large");
    }
    return a + b;
}

std::size_t to_size(std::uint64_t value) {
    if (value > std::numeric_limits<std::size_t>::max()) {
        throw FormatError("the image is too large for this system");
    }
    return static_cast<std::size_t>(value);
}

std::string shown(std::string_view text) {
    constexpr std::size_t max_shown = 40;
    std::string shown = sanitize_text(text.substr(0, max_shown));
    if (text.size() > max_shown) {
        shown += "...";
    }
    return "'" + shown + "'";
}

std::string xml_escaped(std::string_view text) {
    std::string escaped;
    for (const char c : text) {
        switch (c) {
        case '&':
            escaped += "&amp;";
            break;
        case '<':
            escaped += "&lt;";
            break;
        case '>':
            escaped += "&gt;";
            break;
        case '"':
            escaped += "&quot;";
            break;
        case '\'':
            escaped += "&apos;";
            break;
        case '\t':
            escaped += "&#9;";
            break;
        case '\n':
            escaped += "&#10;";
            break;
        case '\r':
            escaped += "&#13;";
            break;
        default:
            // Other control characters are not allowed in XML 1.0, not even as references.
            escaped += static_cast<unsigned char>(c) < 0x20 ? '?' : c;
        }
    }
    return escaped;
}

// --- XML --------------------------------------------------------------------------------------

const std::string* XmlElement::attribute(std::string_view wanted) const {
    for (const auto& [key, value] : attributes) {
        if (key == wanted) {
            return &value;
        }
    }
    return nullptr;
}

namespace {

class XmlParser {
  public:
    explicit XmlParser(std::string_view text) : text_(text) {}

    std::vector<XmlElement> parse() {
        // A UTF-8 byte order mark is allowed.
        if (text_.substr(0, 3) == "\xEF\xBB\xBF") {
            pos_ = 3;
        }
        bool root_seen = false;
        while (pos_ < text_.size()) {
            if (text_[pos_] != '<') {
                if (stack_.empty()) {
                    if (!is_space(text_[pos_])) {
                        fail("text outside the root element");
                    }
                    ++pos_;
                } else {
                    character_data();
                }
            } else if (starts_with("<!--")) {
                skip_past("-->", 4, "unterminated comment");
            } else if (starts_with("<?")) {
                skip_past("?>", 2, "unterminated processing instruction");
            } else if (starts_with("<!")) {
                fail("document type declarations and CDATA sections are not supported");
            } else if (starts_with("</")) {
                end_tag();
            } else {
                if (stack_.empty() && root_seen) {
                    fail("more than one root element");
                }
                root_seen = true;
                start_tag();
            }
        }
        if (!stack_.empty()) {
            fail("the element " + elements_[stack_.back()].name + " is not closed");
        }
        if (!root_seen) {
            fail("no root element");
        }
        return std::move(elements_);
    }

  private:
    [[noreturn]] void fail(const std::string& problem) const {
        throw FormatError("the XISF header is not valid XML: " + problem + " (header byte " +
                          std::to_string(pos_) + ")");
    }

    static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

    static bool is_name_start(char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == ':';
    }

    static bool is_name_char(char c) {
        return is_name_start(c) || is_digit(c) || c == '-' || c == '.';
    }

    [[nodiscard]] bool starts_with(std::string_view prefix) const {
        return text_.substr(pos_, prefix.size()) == prefix;
    }

    void skip_past(std::string_view terminator, std::size_t opening, const char* problem) {
        const auto end = text_.find(terminator, pos_ + opening);
        if (end == std::string_view::npos) {
            fail(problem);
        }
        pos_ = end + terminator.size();
    }

    bool skip_spaces() {
        const std::size_t start = pos_;
        while (pos_ < text_.size() && is_space(text_[pos_])) {
            ++pos_;
        }
        return pos_ != start;
    }

    std::string name() {
        const std::size_t start = pos_;
        if (pos_ >= text_.size() || !is_name_start(text_[pos_])) {
            fail("invalid name");
        }
        while (pos_ < text_.size() && is_name_char(text_[pos_])) {
            ++pos_;
        }
        return std::string(text_.substr(start, pos_ - start));
    }

    // Decodes an entity or character reference starting at '&' and appends it to out.
    void reference(std::string& out) {
        const auto end = text_.find(';', pos_);
        if (end == std::string_view::npos || end - pos_ > 12) {
            fail("invalid entity reference");
        }
        const std::string_view entity = text_.substr(pos_ + 1, end - pos_ - 1);
        pos_ = end + 1;
        if (entity == "lt") {
            out += '<';
        } else if (entity == "gt") {
            out += '>';
        } else if (entity == "amp") {
            out += '&';
        } else if (entity == "apos") {
            out += '\'';
        } else if (entity == "quot") {
            out += '"';
        } else if (entity.size() > 1 && entity[0] == '#') {
            const bool hex = entity[1] == 'x';
            const std::string_view digits = entity.substr(hex ? 2 : 1);
            std::uint32_t code = 0;
            if (digits.empty() || digits.size() > 8) {
                fail("invalid character reference");
            }
            for (const char c : digits) {
                std::uint32_t digit = 0;
                if (is_digit(c)) {
                    digit = static_cast<std::uint32_t>(c - '0');
                } else if (hex && c >= 'a' && c <= 'f') {
                    digit = static_cast<std::uint32_t>(c - 'a' + 10);
                } else if (hex && c >= 'A' && c <= 'F') {
                    digit = static_cast<std::uint32_t>(c - 'A' + 10);
                } else {
                    fail("invalid character reference");
                }
                code = code * (hex ? 16U : 10U) + digit;
            }
            if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
                fail("invalid character reference");
            }
            append_utf8(out, code);
        } else {
            fail("unknown entity");
        }
    }

    static void append_utf8(std::string& out, std::uint32_t code) {
        const auto byte = [&out](std::uint32_t value) { out += static_cast<char>(value & 0xFFU); };
        if (code < 0x80) {
            byte(code);
        } else if (code < 0x800) {
            byte(0xC0U | (code >> 6U));
            byte(0x80U | (code & 0x3FU));
        } else if (code < 0x10000) {
            byte(0xE0U | (code >> 12U));
            byte(0x80U | ((code >> 6U) & 0x3FU));
            byte(0x80U | (code & 0x3FU));
        } else {
            byte(0xF0U | (code >> 18U));
            byte(0x80U | ((code >> 12U) & 0x3FU));
            byte(0x80U | ((code >> 6U) & 0x3FU));
            byte(0x80U | (code & 0x3FU));
        }
    }

    void start_tag() {
        if (stack_.size() >= max_xml_depth) {
            fail("elements nested too deeply");
        }
        ++pos_; // '<'
        XmlElement element;
        element.name = name();
        element.parent = stack_.empty() ? no_parent : stack_.back();
        while (true) {
            const bool space = skip_spaces();
            if (pos_ >= text_.size()) {
                fail("unterminated start tag");
            }
            if (starts_with("/>")) {
                pos_ += 2;
                add(std::move(element), false);
                return;
            }
            if (text_[pos_] == '>') {
                ++pos_;
                add(std::move(element), true);
                return;
            }
            if (!space) {
                fail("missing white space before an attribute");
            }
            std::string attribute = name();
            skip_spaces();
            if (pos_ >= text_.size() || text_[pos_] != '=') {
                fail("missing '=' after an attribute name");
            }
            ++pos_;
            skip_spaces();
            if (pos_ >= text_.size() || (text_[pos_] != '"' && text_[pos_] != '\'')) {
                fail("attribute value without quotes");
            }
            const char quote = text_[pos_++];
            std::string value;
            while (pos_ < text_.size() && text_[pos_] != quote) {
                const char c = text_[pos_];
                if (c == '<') {
                    fail("'<' in an attribute value");
                }
                if (c == '&') {
                    reference(value);
                } else if (c == '\r') {
                    value += ' ';
                    ++pos_;
                    if (pos_ < text_.size() && text_[pos_] == '\n') {
                        ++pos_;
                    }
                } else {
                    value += c == '\t' || c == '\n' ? ' ' : c;
                    ++pos_;
                }
            }
            if (pos_ >= text_.size()) {
                fail("unterminated attribute value");
            }
            ++pos_; // closing quote
            if (element.attribute(attribute) != nullptr) {
                fail("duplicate attribute " + attribute);
            }
            element.attributes.emplace_back(std::move(attribute), std::move(value));
        }
    }

    void add(XmlElement element, bool open) {
        const std::size_t index = elements_.size();
        if (element.parent != no_parent) {
            elements_[element.parent].children.push_back(index);
        }
        elements_.push_back(std::move(element));
        if (open) {
            stack_.push_back(index);
        }
    }

    void end_tag() {
        pos_ += 2; // "</"
        if (stack_.empty()) {
            fail("end tag without start tag");
        }
        const std::string closed = name();
        skip_spaces();
        if (pos_ >= text_.size() || text_[pos_] != '>') {
            fail("unterminated end tag");
        }
        ++pos_;
        if (closed != elements_[stack_.back()].name) {
            fail("end tag " + closed + " does not match " + elements_[stack_.back()].name);
        }
        stack_.pop_back();
    }

    void character_data() {
        std::string segment;
        bool blank = true;
        while (pos_ < text_.size() && text_[pos_] != '<') {
            const char c = text_[pos_];
            if (c == '&') {
                reference(segment);
                blank = false;
            } else if (c == '\r') {
                segment += '\n';
                ++pos_;
                if (pos_ < text_.size() && text_[pos_] == '\n') {
                    ++pos_;
                }
            } else {
                blank = blank && is_space(c);
                segment += c;
                ++pos_;
            }
        }
        auto& element = elements_[stack_.back()];
        if (!blank && !element.text) {
            element.text = std::move(segment);
        }
    }

    std::string_view text_;
    std::size_t pos_ = 0;
    std::vector<XmlElement> elements_;
    std::vector<std::size_t> stack_;
};

} // namespace

std::vector<XmlElement> parse_xml(std::string_view text) { return XmlParser(text).parse(); }

std::string describe(const XmlElement& element) {
    if (const auto* id = element.attribute("id")) {
        return element.name + " " + shown(*id);
    }
    return element.name;
}

// --- Monolithic files -------------------------------------------------------------------------

XisfHeader read_xisf_header(InputFile& file) {
    if (file.size() < xisf_preamble_size) {
        throw FormatError("the file is too short to be an XISF file");
    }
    std::array<std::byte, xisf_preamble_size> preamble{};
    file.read_at(0, preamble);
    if (std::memcmp(preamble.data(), xisf_signature.data(), xisf_signature.size()) != 0) {
        throw FormatError("the file does not start with the XISF 1.0 signature");
    }
    std::uint64_t header_size = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        header_size |= static_cast<std::uint64_t>(preamble[8 + i]) << (8U * i);
    }
    if (header_size == 0 || header_size > file.size() - xisf_preamble_size) {
        throw FormatError("the XISF header length (" + std::to_string(header_size) +
                          " bytes) does not fit the file size (truncated or damaged file)");
    }
    std::string text(to_size(header_size), '\0');
    file.read_at(xisf_preamble_size, std::as_writable_bytes(std::span<char>(text)));
    // A null character ends the XML text; what follows is padding.
    const auto null = text.find('\0');
    XisfHeader header;
    header.elements = parse_xml(std::string_view(text).substr(0, null));
    const XmlElement& root = header.elements.front();
    const std::string* version = root.attribute("version");
    if (root.name != "xisf" || version == nullptr || *version != "1.0") {
        throw FormatError("the header is not an XISF 1.0 header");
    }
    header.file_size = file.size();
    header.attachments_start = xisf_preamble_size + header_size;
    return header;
}

std::optional<ProjectElement> find_project_element(const XisfHeader& header) {
    const XmlElement& root = header.elements.front();
    for (const std::size_t child : root.children) {
        const XmlElement& element = header.elements[child];
        const auto colon = element.name.find(':');
        if (colon == std::string::npos || element.name.substr(colon + 1) != "Project") {
            continue;
        }
        const std::string prefix = element.name.substr(0, colon);
        const std::string declaration = "xmlns:" + prefix;
        const std::string* uri = element.attribute(declaration);
        if (uri == nullptr) {
            uri = root.attribute(declaration);
        }
        if (uri != nullptr && *uri == project_namespace) {
            return ProjectElement{child, prefix + ":"};
        }
    }
    return std::nullopt;
}

// --- Data blocks ------------------------------------------------------------------------------

std::string_view codec_name(Codec codec) noexcept {
    switch (codec) {
    case Codec::zlib:
        return "zlib";
    case Codec::lz4:
        return "lz4";
    case Codec::lz4hc:
        return "lz4hc";
    case Codec::zstd:
        return "zstd";
    }
    return "zlib";
}

std::uint64_t base64_decoded_size(std::string_view text) {
    std::uint64_t count = 0;
    for (const char c : text) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || is_digit(c) || c == '+' ||
            c == '/') {
            ++count;
        }
    }
    const std::uint64_t rest = count % 4;
    return count / 4 * 3 + (rest > 1 ? 1 : 0) + (rest > 2 ? 1 : 0);
}

namespace {

// Largest byte-shuffling item size accepted (the largest sample is 16 bytes, Complex64).
constexpr std::uint64_t max_shuffle_item_size = 16;

// Upper bound of uncompressed bytes per compressed byte: deflate 1032 (258-byte matches in two
// bits), the LZ4 block format 255 (one length byte per 255 match bytes), zstd 32768 (a 128 KiB
// RLE block in four bytes). Rounded up.
std::uint64_t max_expansion(Codec codec) {
    switch (codec) {
    case Codec::zlib:
        return 1040;
    case Codec::lz4:
    case Codec::lz4hc:
        return 256;
    case Codec::zstd:
        return 32768;
    }
    return 1;
}

// Checks the compression attributes of the element that carries the data (10.6). stored is the
// size of the data as stored (after decoding base64). Nothing without compression.
std::optional<BlockCompression> check_compression(const XmlElement& element,
                                                  const XmlElement& owner, std::uint64_t stored,
                                                  std::uint64_t& uncompressed_size) {
    const std::string* compression = element.attribute("compression");
    const std::string* subblocks = element.attribute("subblocks");
    if (compression == nullptr) {
        if (subblocks != nullptr) {
            throw FormatError("the data block of " + describe(owner) +
                              " has subblocks but no compression");
        }
        uncompressed_size = stored;
        return std::nullopt;
    }
    const auto invalid = [&] {
        return FormatError("invalid compression attribute " + shown(*compression) + " of " +
                           describe(owner));
    };
    const auto parts = split(*compression, ':');
    std::string_view name = parts[0];
    const bool shuffled = name.size() > 3 && name.substr(name.size() - 3) == "+sh";
    if (shuffled) {
        name.remove_suffix(3);
    }
    BlockCompression result;
    if (name == "zlib") {
        result.codec = Codec::zlib;
    } else if (name == "lz4") {
        result.codec = Codec::lz4;
    } else if (name == "lz4hc") {
        result.codec = Codec::lz4hc;
    } else if (name == "zstd") {
        result.codec = Codec::zstd;
    } else {
        throw UnsupportedBlock("unknown compression codec " + shown(name) + " in " +
                               describe(owner));
    }
    if (parts.size() != (shuffled ? 3U : 2U)) {
        throw invalid();
    }
    const auto uncompressed = parse_unsigned(parts[1]);
    if (!uncompressed) {
        throw invalid();
    }
    if (shuffled) {
        const auto item_size = parse_unsigned(parts[2]);
        if (!item_size || *item_size == 0 || *item_size > max_shuffle_item_size) {
            throw invalid();
        }
        result.shuffle_item_size = *item_size;
    }

    if (subblocks != nullptr) {
        for (const auto block : split(*subblocks, ':')) {
            const auto sizes = split(block, ',');
            const auto compressed_size =
                sizes.size() == 2 ? parse_unsigned(sizes[0]) : std::nullopt;
            const auto decompressed_size =
                sizes.size() == 2 ? parse_unsigned(sizes[1]) : std::nullopt;
            if (!compressed_size || !decompressed_size) {
                throw FormatError("invalid subblocks attribute of " + describe(owner));
            }
            result.subblocks.emplace_back(*compressed_size, *decompressed_size);
        }
    } else {
        result.subblocks.emplace_back(stored, *uncompressed);
    }
    std::uint64_t compressed_total = 0;
    std::uint64_t uncompressed_total = 0;
    for (const auto& [compressed_size, decompressed_size] : result.subblocks) {
        compressed_total = checked_add(compressed_total, compressed_size);
        uncompressed_total = checked_add(uncompressed_total, decompressed_size);
        if (decompressed_size != compressed_size &&
            decompressed_size / max_expansion(result.codec) > compressed_size) {
            throw FormatError("the data block of " + describe(owner) + " declares " +
                              std::to_string(decompressed_size) + " bytes from " +
                              std::to_string(compressed_size) +
                              " compressed bytes, more than the codec can produce");
        }
    }
    if (compressed_total != stored || uncompressed_total != *uncompressed) {
        throw FormatError("the compressed sizes of the data block of " + describe(owner) +
                          " do not add up");
    }
    uncompressed_size = *uncompressed;
    return result;
}

// The block of the element for messages: the element, and the element it belongs to where it
// has no id of its own.
std::string block_name(const XisfHeader& header, std::size_t index) {
    const XmlElement& element = header.elements[index];
    std::string name = describe(element);
    if (element.attribute("id") == nullptr && element.parent != no_parent && element.parent != 0) {
        name += " of " + describe(header.elements[element.parent]);
    }
    return name;
}

// The checksum attribute of the element that carries the data (10.5); nothing without one. The
// digest is taken in lower case, as encoders write it.
std::optional<BlockChecksum> check_checksum(const XmlElement& element, const std::string& name) {
    const std::string* text = element.attribute("checksum");
    if (text == nullptr) {
        return std::nullopt;
    }
    const auto colon = text->find(':');
    BlockChecksum checksum;
    if (colon != std::string::npos &&
        !sha_algorithm_named(std::string_view(*text).substr(0, colon), checksum.algorithm)) {
        throw UnsupportedBlock("the data block of " + name +
                               " has a checksum of the unknown algorithm " +
                               shown(std::string_view(*text).substr(0, colon)));
    }
    bool valid = colon != std::string::npos &&
                 text->size() - colon - 1 == 2 * sha_digest_size(checksum.algorithm);
    for (std::size_t i = colon + 1; valid && i < text->size(); ++i) {
        const char c = (*text)[i];
        if (is_digit(c) || (c >= 'a' && c <= 'f')) {
            checksum.digest += c;
        } else if (c >= 'A' && c <= 'F') {
            checksum.digest += static_cast<char>(c - 'A' + 'a');
        } else {
            valid = false;
        }
    }
    if (!valid) {
        throw FormatError("invalid checksum attribute " + shown(*text) + " of the data block of " +
                          name);
    }
    return checksum;
}

} // namespace

DataBlock check_data_block(const XisfHeader& header, std::size_t index) {
    const XmlElement& element = header.elements[index];
    const std::string* located = element.attribute("location");
    if (located == nullptr) {
        throw FormatError(describe(element) + " has no data block location");
    }
    const std::string& location = *located;
    const auto parts = split(location, ':');
    DataBlock block;
    block.element = index;
    block.name = block_name(header, index);
    if (parts[0] == "attachment" && parts.size() == 3) {
        const auto position = parse_unsigned(parts[1]);
        const auto size = parse_unsigned(parts[2]);
        if (!position || !size) {
            throw FormatError("invalid location " + shown(location) + " of " + describe(element));
        }
        if (*position < header.attachments_start || *position > header.file_size ||
            *size > header.file_size - *position) {
            throw FormatError("the data block of " + describe(element) +
                              " lies outside the file (truncated or damaged file)");
        }
        block.place = BlockPlace::attachment;
        block.position = *position;
        block.stored_size = *size;
        block.compression = check_compression(element, element, *size, block.size);
        block.checksum = check_checksum(element, block.name);
        return block;
    }
    if (parts[0] == "inline" && parts.size() == 2) {
        if (parts[1] != "base64") {
            throw UnsupportedBlock("inline data blocks with encoding " + shown(parts[1]) +
                                   " are not supported");
        }
        block.place = BlockPlace::inline_base64;
        block.text_element = index;
        block.stored_size = base64_decoded_size(element.text.value_or(std::string{}));
        block.compression = check_compression(element, element, block.stored_size, block.size);
        block.checksum = check_checksum(element, block.name);
        return block;
    }
    if (location == "embedded") {
        if (element.attribute("compression") != nullptr ||
            element.attribute("subblocks") != nullptr) {
            throw FormatError("the compression of the embedded data block of " + describe(element) +
                              " must be given on its Data element");
        }
        for (const std::size_t child : element.children) {
            const XmlElement& data = header.elements[child];
            if (data.name != "Data") {
                continue;
            }
            const std::string* encoding = data.attribute("encoding");
            if (encoding == nullptr || *encoding != "base64") {
                throw UnsupportedBlock("embedded data blocks with encoding " +
                                       shown(encoding == nullptr ? "" : *encoding) +
                                       " are not supported");
            }
            block.place = BlockPlace::embedded_base64;
            block.text_element = child;
            block.stored_size = base64_decoded_size(data.text.value_or(std::string{}));
            block.compression = check_compression(data, element, block.stored_size, block.size);
            block.checksum =
                check_checksum(data.attribute("checksum") != nullptr ? data : element, block.name);
            return block;
        }
        throw FormatError("the embedded data block of " + describe(element) +
                          " has no Data element");
    }
    throw UnsupportedBlock("unsupported data block location " + shown(location) + " of " +
                           describe(element) + " (only monolithic XISF files are supported)");
}

namespace {

std::vector<std::byte> decode_base64(std::string_view text, std::uint64_t size) {
    std::vector<std::byte> bytes;
    bytes.reserve(to_size(size));
    std::uint32_t buffer = 0;
    int bits = 0;
    for (const char c : text) {
        std::uint32_t value = 0;
        if (c >= 'A' && c <= 'Z') {
            value = static_cast<std::uint32_t>(c - 'A');
        } else if (c >= 'a' && c <= 'z') {
            value = static_cast<std::uint32_t>(c - 'a' + 26);
        } else if (is_digit(c)) {
            value = static_cast<std::uint32_t>(c - '0' + 52);
        } else if (c == '+') {
            value = 62;
        } else if (c == '/') {
            value = 63;
        } else {
            continue;
        }
        buffer = (buffer << 6U) | value;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes.push_back(
                static_cast<std::byte>((buffer >> static_cast<unsigned>(bits)) & 0xFFU));
        }
    }
    return bytes;
}

// A zlib stream (RFC 1950) into out, which it must fill exactly. Fed in pieces, so that sizes
// beyond what zlib's counters hold work too.
bool inflate_zlib(std::span<const std::byte> in, std::span<std::byte> out) {
    z_stream stream{};
    if (inflateInit(&stream) != Z_OK) {
        throw std::bad_alloc();
    }
    constexpr std::size_t piece = std::size_t{1} << 30U;
    std::size_t in_done = 0;
    std::size_t out_done = 0;
    // One byte of room past the end: data that fill it are more than the declared size.
    Bytef beyond = 0;
    bool past_end = false;
    int status = Z_OK;
    while (status == Z_OK) {
        if (stream.avail_in == 0 && in_done < in.size()) {
            const std::size_t count = std::min(piece, in.size() - in_done);
            // zlib takes a pointer to non-const input; it does not write to it.
            stream.next_in =
                const_cast<Bytef*>(reinterpret_cast<const Bytef*>(in.data()) + in_done);
            stream.avail_in = static_cast<uInt>(count);
            in_done += count;
        }
        if (stream.avail_out == 0) {
            if (past_end) {
                break;
            }
            if (out_done == out.size()) {
                stream.next_out = &beyond;
                stream.avail_out = 1;
                past_end = true;
            } else {
                const std::size_t count = std::min(piece, out.size() - out_done);
                stream.next_out = reinterpret_cast<Bytef*>(out.data()) + out_done;
                stream.avail_out = static_cast<uInt>(count);
                out_done += count;
            }
        }
        status = inflate(&stream, Z_NO_FLUSH);
    }
    const bool ended = status == Z_STREAM_END;
    const bool exact = past_end ? stream.avail_out == 1 : stream.avail_out == 0;
    inflateEnd(&stream);
    return ended && exact && out_done == out.size();
}

// An LZ4 block (LZ4 Block Format Description) into out, which it must fill exactly. Every
// length and offset is checked against the bytes there are, so damaged data never read or write
// outside the buffers.
bool decode_lz4(std::span<const std::byte> in, std::span<std::byte> out) {
    std::size_t ip = 0;
    std::size_t op = 0;
    const auto byte_at = [&](std::size_t at) { return std::to_integer<std::uint32_t>(in[at]); };
    // A length of 15 goes on in further bytes, each added, until one is not 255.
    const auto length = [&](std::size_t start, std::size_t& value) {
        value = start;
        if (start != 15) {
            return true;
        }
        while (true) {
            if (ip >= in.size()) {
                return false;
            }
            const std::uint32_t more = byte_at(ip++);
            value += more;
            if (value > out.size()) {
                return false;
            }
            if (more != 255) {
                return true;
            }
        }
    };
    while (ip < in.size()) {
        const std::uint32_t token = byte_at(ip++);
        std::size_t literals = 0;
        if (!length(token >> 4U, literals) || literals > in.size() - ip ||
            literals > out.size() - op) {
            return false;
        }
        std::memcpy(out.data() + op, in.data() + ip, literals);
        ip += literals;
        op += literals;
        if (ip == in.size()) {
            // The last sequence holds literals only.
            break;
        }
        if (in.size() - ip < 2) {
            return false;
        }
        const std::size_t offset = byte_at(ip) | (byte_at(ip + 1) << 8U);
        ip += 2;
        if (offset == 0 || offset > op) {
            return false;
        }
        std::size_t match = 0;
        if (!length(token & 15U, match)) {
            return false;
        }
        match += 4;
        if (match > out.size() - op) {
            return false;
        }
        // The match may overlap what it writes: byte by byte, or in pieces of the offset.
        std::size_t done = 0;
        while (done < match) {
            const std::size_t count = std::min(offset, match - done);
            std::memcpy(out.data() + op + done, out.data() + op + done - offset, count);
            done += count;
        }
        op += match;
    }
    return op == out.size();
}

bool decode_subblock(Codec codec, std::span<const std::byte> in, std::span<std::byte> out) {
    switch (codec) {
    case Codec::zlib:
        return inflate_zlib(in, out);
    case Codec::lz4:
    case Codec::lz4hc:
        return decode_lz4(in, out);
    case Codec::zstd: {
        const std::size_t made = ZSTD_decompress(out.data(), out.size(), in.data(), in.size());
        return ZSTD_isError(made) == 0 && made == out.size();
    }
    }
    return false;
}

// Undoes byte shuffling (10.6.3): the shuffled data hold the first byte of every item, then the
// second byte of every item, and so on; bytes after the last whole item are left as they are.
void unshuffle(std::span<const std::byte> data, std::size_t item_size, std::span<std::byte> out) {
    const std::size_t items = data.size() / item_size;
    // Float32 project blocks: write each cache line once, in sample order.
    if (item_size == 4 && data.size() % 4 == 0) {
        for (std::size_t i = 0; i < items; ++i) {
            out[4 * i] = data[i];
            out[4 * i + 1] = data[items + i];
            out[4 * i + 2] = data[2 * items + i];
            out[4 * i + 3] = data[3 * items + i];
        }
        return;
    }
    for (std::size_t byte = 0; byte < item_size; ++byte) {
        const std::byte* source = data.data() + byte * items;
        for (std::size_t item = 0; item < items; ++item) {
            out[item * item_size + byte] = source[item];
        }
    }
    std::copy(data.begin() + static_cast<std::ptrdiff_t>(items * item_size), data.end(),
              out.begin() + static_cast<std::ptrdiff_t>(items * item_size));
}

[[noreturn]] void checksum_mismatch(const DataBlock& block) {
    throw FormatError("the data block of " + block.name +
                      " does not match its checksum (damaged file)");
}

} // namespace

std::string checksum_attribute(std::string_view digest) {
    return " checksum=\"sha-256:" + std::string(digest) + '"';
}

void verify_attached_block(InputFile& file, const DataBlock& block,
                           const ExecutionContext& progress) {
    if (!block.checksum || block.place != BlockPlace::attachment) {
        return;
    }
    constexpr std::uint64_t piece = std::uint64_t{4} << 20U;
    std::vector<std::byte> bytes(to_size(std::min(piece, block.stored_size)));
    ShaDigest digest(block.checksum->algorithm);
    for (std::uint64_t done = 0; done < block.stored_size;) {
        const std::uint64_t count = std::min(piece, block.stored_size - done);
        const auto part = std::span<std::byte>(bytes).first(to_size(count));
        if (progress.cancel_requested()) {
            throw ProcessCancelled();
        }
        file.read_at(block.position + done, part);
        digest.update(part);
        done += count;
        progress.report_progress(static_cast<double>(done) /
                                 static_cast<double>(block.stored_size));
    }
    if (digest.hex() != block.checksum->digest) {
        checksum_mismatch(block);
    }
}

namespace {

std::vector<std::byte> read_block_bytes(InputFile& file, const XisfHeader& header,
                                        const DataBlock& block, EqualSubblocks equal,
                                        const ExecutionContext& progress,
                                        std::vector<std::byte>* encoded) {
    // Reading the stored bytes takes about as long as decoding them; a block stored as it is
    // is all reading.
    const ExecutionContext reading = progress.part(0.0, block.compression ? 0.4 : 1.0);
    std::vector<std::byte> stored;
    if (block.place == BlockPlace::attachment) {
        stored.resize(to_size(block.stored_size));
        // In pieces, so that the progress moves on and a cancellation is heard.
        constexpr std::size_t piece = std::size_t{64} << 20U;
        for (std::size_t done = 0; done < stored.size();) {
            if (reading.cancel_requested()) {
                throw ProcessCancelled();
            }
            const std::size_t count = std::min(piece, stored.size() - done);
            file.read_at(block.position + done, std::span<std::byte>(stored).subspan(done, count));
            done += count;
            reading.report_progress(static_cast<double>(done) / static_cast<double>(stored.size()));
        }
    } else {
        stored = decode_base64(header.elements[block.text_element].text.value_or(std::string{}),
                               block.stored_size);
    }
    if (progress.cancel_requested()) {
        throw ProcessCancelled();
    }
    if (stored.size() != block.stored_size) {
        throw FormatError("the data block holds another number of bytes than the header says");
    }
    // Before anything is decoded (10.5): what fails the check is never decompressed.
    if (block.checksum && sha_hex(block.checksum->algorithm, stored) != block.checksum->digest) {
        checksum_mismatch(block);
    }
    if (!block.compression) {
        return stored;
    }
    const BlockCompression& compression = *block.compression;
    std::vector<std::byte> data(to_size(block.size));
    // Where each subblock starts in the stored and in the decoded data.
    std::vector<std::pair<std::size_t, std::size_t>> starts;
    std::size_t in = 0;
    std::size_t out = 0;
    for (const auto& [compressed, decompressed] : compression.subblocks) {
        starts.emplace_back(in, out);
        in += to_size(compressed);
        out += to_size(decompressed);
    }
    ExecutionContext context = progress.part(0.4, compression.shuffle_item_size > 1 ? 0.95 : 1.0);
    context.thread_limit = reading_threads();
    parallel_for(compression.subblocks.size(), 1, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            const auto [compressed, decompressed] = compression.subblocks[i];
            const auto source =
                std::span<const std::byte>(stored).subspan(starts[i].first, to_size(compressed));
            const auto target =
                std::span<std::byte>(data).subspan(starts[i].second, to_size(decompressed));
            if (compressed == decompressed && equal == EqualSubblocks::stored) {
                // Stored as it is (10.6.1), never decoded.
                std::copy(source.begin(), source.end(), target.begin());
                continue;
            }
            if (decode_subblock(compression.codec, source, target)) {
                continue;
            }
            if (compressed != decompressed) {
                throw FormatError("the " + std::string(codec_name(compression.codec)) +
                                  " data of subblock " + std::to_string(i + 1) + " of " +
                                  std::to_string(compression.subblocks.size()) +
                                  " do not decode to their declared size (damaged file)");
            }
            // An uncompressed subblock (10.6.1).
            std::copy(source.begin(), source.end(), target.begin());
        }
    });
    if (progress.cancel_requested()) {
        throw ProcessCancelled();
    }
    if (encoded)
        *encoded = std::move(stored);
    return data;
}

} // namespace

std::vector<std::byte> read_data_block(InputFile& file, const XisfHeader& header,
                                       const DataBlock& block, EqualSubblocks equal,
                                       const ExecutionContext& progress) {
    auto data = read_block_bytes(file, header, block, equal, progress, nullptr);
    if (block.compression && block.compression->shuffle_item_size > 1) {
        std::vector<std::byte> out(data.size());
        unshuffle(data, to_size(block.compression->shuffle_item_size), out);
        return out;
    }
    return data;
}

void read_data_block_into(InputFile& file, const XisfHeader& header, const DataBlock& block,
                          EqualSubblocks equal, const ExecutionContext& progress,
                          std::span<std::byte> destination, std::vector<std::byte>* encoded) {
    if (destination.size() != block.size)
        throw FormatError("the destination does not match the data block size");
    const auto data = read_block_bytes(file, header, block, equal, progress, encoded);
    if (block.compression && block.compression->shuffle_item_size > 1)
        unshuffle(data, to_size(block.compression->shuffle_item_size), destination);
    else
        std::copy(data.begin(), data.end(), destination.begin());
}

} // namespace starbench::detail
