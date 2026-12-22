// SPDX-License-Identifier: GPL-3.0-or-later

// The parts of the XISF format that the image reader (xisf_format.cpp) and the project file
// (project_xisf.cpp) share: the header of a monolithic file, its XML, and its data blocks,
// decoded by this code alone. Internal.
//
// Format rules are taken from the XISF Version 1.0 Specification, revision 2 (version 1.02,
// October 2026). Sections used:
//
//   7        a decoder treats an object it does not support (a data block location, a codec) as
//            unavailable, and the rest of the unit stays readable
//   9.2      monolithic file: signature "XISF0100", 32-bit little-endian header length, four
//            reserved bytes, XML header from byte 16, attached blocks after the header
//   10.3     data block location: attachment:<position>:<size>, inline:<encoding>, embedded with
//            a Data child element, url(...) and path(...) (not supported here)
//   10.5     checksum attribute <algorithm>:<digest> with the algorithms of table 9, verified
//            before a block is used (io/sha_digest.h); of compressed data as stored (10.6.2)
//   10.6     compression attribute <codec>:<size>[:<item size>] with the codecs zlib, lz4, lz4hc
//            and zstd; byte shuffling (10.6.3); the subblocks attribute, and uncompressed
//            subblocks (10.6.1): equal sizes mean data stored as they are; for files of encoders
//            before revision 2 the section lets a decoder first try to decode such a subblock,
//            which the image reader does and the project reader does not (EqualSubblocks)
//
// The codecs: zlib streams (RFC 1950) are decoded by zlib, zstd frames by zstd, and LZ4 blocks
// by this code, after the "LZ4 Block Format Description" of the LZ4 project (Yann Collet,
// BSD-2-Clause, https://github.com/lz4/lz4/blob/dev/doc/lz4_Block_format.md); lz4hc writes the
// same block format.

#pragma once

#include "io/binary_file.h"
#include "io/format.h"
#include "io/sha_digest.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::detail {

// --- Small helpers ----------------------------------------------------------------------------

[[nodiscard]] std::vector<std::string_view> split(std::string_view text, char separator);

/// A plain unsigned decimal number: digits only, no sign, no spaces, no overflow.
[[nodiscard]] std::optional<std::uint64_t> parse_unsigned(std::string_view text);

/// Sum and product that throw FormatError ("declares a data size that is too large") on
/// overflow.
[[nodiscard]] std::uint64_t checked_multiply(std::uint64_t a, std::uint64_t b);
[[nodiscard]] std::uint64_t checked_add(std::uint64_t a, std::uint64_t b);

/// The value as std::size_t; FormatError ("too large for this system") if it does not fit.
[[nodiscard]] std::size_t to_size(std::uint64_t value);

/// A text of the file for a message: at most 40 characters, sanitised, in quotes.
[[nodiscard]] std::string shown(std::string_view text);

/// Text for an XML attribute value or character data: the five markup characters and tab and
/// line ends as references; other control characters, which XML 1.0 does not allow, as '?'.
[[nodiscard]] std::string xml_escaped(std::string_view text);

// --- XML --------------------------------------------------------------------------------------

/// An element of the header as XmlElement lists it: its name, attributes, the first character
/// data directly inside it that is not only white space, and its place in the tree.
struct XmlElement {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::optional<std::string> text;
    std::size_t parent = 0;
    std::vector<std::size_t> children;

    [[nodiscard]] const std::string* attribute(std::string_view wanted) const;
};

/// The parent of the root element.
inline constexpr std::size_t no_parent = std::numeric_limits<std::size_t>::max();

/// The deepest nesting of elements parse_xml reads: the root is at depth 1.
inline constexpr std::size_t max_xml_depth = 64;

/// Parses the XML subset that XISF headers use into a flat list of elements, the root first:
/// elements, attributes, character data, the five predefined entities and character
/// references, comments and processing instructions (including the XML declaration), which are
/// skipped. Document type declarations, CDATA sections, unknown entities, duplicate attributes
/// and anything malformed are refused with FormatError. White space in attribute values and line
/// ends in character data are normalised as XML 1.0 prescribes. Parsing is iterative, and
/// nesting is limited to max_xml_depth levels.
[[nodiscard]] std::vector<XmlElement> parse_xml(std::string_view text);

/// "Image 'id'" for an element with an id attribute, otherwise its name.
[[nodiscard]] std::string describe(const XmlElement& element);

// --- Monolithic files -------------------------------------------------------------------------

inline constexpr std::string_view xisf_signature = "XISF0100";
/// Signature, header length and reserved bytes (9.2).
inline constexpr std::uint64_t xisf_preamble_size = 16;

/// The header of a monolithic XISF file, parsed.
struct XisfHeader {
    std::uint64_t file_size = 0;
    /// The first byte after the XML header; no attachment starts before it.
    std::uint64_t attachments_start = 0;
    std::vector<XmlElement> elements;
};

/// Reads and parses the header of a monolithic XISF 1.0 file: the signature, the header length,
/// the XML up to its first null character, and a root element xisf of version 1.0. Throws
/// FormatError.
[[nodiscard]] XisfHeader read_xisf_header(InputFile& file);

/// The element of a Starbench project in a header (starbench/project_file.h): a child of the
/// root named <prefix>:Project whose prefix the element or the root declares as
/// project_namespace.
struct ProjectElement {
    std::size_t index = 0;
    /// The prefix with its colon, such as "sb:".
    std::string prefix;
};

/// The project element of the header, if it has one.
[[nodiscard]] std::optional<ProjectElement> find_project_element(const XisfHeader& header);

// --- Data blocks ------------------------------------------------------------------------------

enum class Codec { zlib, lz4, lz4hc, zstd };

/// The name of a codec in the compression attribute, such as "zstd".
[[nodiscard]] std::string_view codec_name(Codec codec) noexcept;

/// The compression of a data block (10.6).
struct BlockCompression {
    Codec codec = Codec::zlib;
    /// The item size of byte shuffling, 0 without it.
    std::uint64_t shuffle_item_size = 0;
    /// Compressed and uncompressed sizes of the subblocks; one entry for a block without the
    /// subblocks attribute.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> subblocks;
};

/// Where the bytes of a data block lie.
enum class BlockPlace { attachment, inline_base64, embedded_base64 };

/// The checksum of a data block (10.5): the algorithm and the digest in lower-case hexadecimal
/// digits, of the data as stored (compressed data as compressed, 10.6.2; inline and embedded
/// data after decoding their text).
struct BlockChecksum {
    ShaAlgorithm algorithm = ShaAlgorithm::sha1;
    std::string digest;
};

/// A data block that check_data_block found readable.
struct DataBlock {
    /// The element whose block it is.
    std::size_t element = 0;
    /// The block for messages: the element, and the element it belongs to where it has no id
    /// ("sb:Pixels of sb:Layer '3'").
    std::string name;
    BlockPlace place = BlockPlace::attachment;
    /// Position in the file of an attachment.
    std::uint64_t position = 0;
    /// Size as stored: of the attachment, or of the base64 text after decoding.
    std::uint64_t stored_size = 0;
    /// The element whose character data holds an inline or embedded block (the element itself,
    /// or its Data child).
    std::size_t text_element = 0;
    std::optional<BlockCompression> compression;
    std::optional<BlockChecksum> checksum;
    /// Size after decompression.
    std::uint64_t size = 0;
};

/// A data block of a kind this code does not read (a location such as url(...) or path(...),
/// an encoding other than base64, an unknown codec): the object it belongs to is unavailable,
/// and the rest of the unit stays readable (section 7). The message says what is not supported.
class UnsupportedBlock : public FormatError {
  public:
    using FormatError::FormatError;
};

/// Checks the data block of the element (FormatError if it has no location attribute): an
/// attachment lies inside the file after the header, the compression attribute and subblocks are
/// well formed and add up, no subblock declares more bytes than its codec can make of its
/// compressed bytes, and a checksum attribute holds a digest of its algorithm's length (an
/// algorithm table 9 does not name makes the block unsupported). Throws UnsupportedBlock for what
/// is not supported and FormatError for what is malformed.
[[nodiscard]] DataBlock check_data_block(const XisfHeader& header, std::size_t element);

/// How read_data_block takes a subblock whose compressed size equals the uncompressed one
/// (10.6.1).
enum class EqualSubblocks {
    /// As the specification allows for files of encoders before its revision 2: decoded if it
    /// decodes to exactly its size, taken as stored otherwise.
    tried,
    /// Taken as stored, never decoded: the rule of a writer that stores every such subblock as
    /// it is (project files, docs/formats/project.md).
    stored,
};

/// The bytes of a checked data block, decompressed (subblocks in parallel) and with byte
/// shuffling undone; byte order is left as stored. A block with a checksum is verified first, on
/// the bytes as stored (10.5, 10.6.2). Throws FormatError, naming the block, if the checksum does
/// not match or a subblock does not decode to its declared size, and if the file cannot be read.
/// Reports the share of the block read and decoded through the context's progress.
[[nodiscard]] std::vector<std::byte> read_data_block(InputFile& file, const XisfHeader& header,
                                                     const DataBlock& block,
                                                     EqualSubblocks equal = EqualSubblocks::tried,
                                                     const ExecutionContext& progress = {});

/// As read_data_block, undoing the shuffle directly into a buffer of block.size bytes.
/// For a compressed block, keep the exact checked input in encoded if requested.
void read_data_block_into(InputFile& file, const XisfHeader& header, const DataBlock& block,
                          EqualSubblocks equal, const ExecutionContext& progress,
                          std::span<std::byte> destination, std::vector<std::byte>* encoded);

/// The checksum attribute (10.5) of a data block this program writes, with a space before it: the
/// SHA-256 digest, in hexadecimal, of the block's bytes as stored, compressed if they are.
[[nodiscard]] std::string checksum_attribute(std::string_view digest);

/// Stands in for a digest that is not known yet; as long as one.
inline constexpr std::string_view unknown_digest =
    "0000000000000000000000000000000000000000000000000000000000000000";

/// Verifies the checksum of a checked data block attached to the file, reading it in pieces;
/// nothing for a block without one. Throws FormatError naming the block if it does not match.
/// Reports the share of the block read through the context's progress.
void verify_attached_block(InputFile& file, const DataBlock& block,
                           const ExecutionContext& progress = {});

/// The size of base64 text after decoding: characters outside the base64 alphabet, white space
/// and padding included, are skipped.
[[nodiscard]] std::uint64_t base64_decoded_size(std::string_view text);

} // namespace starbench::detail
