// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogue/gaia_bulk.h"

#include "catalogue/gaia_archive.h"
#include "catalogue/gaia_release.h"
#include "catalogue/healpix.h"
#include "catalogue/service_chain.h"
#include "frames/acquisition.h"
#include "text/number_text.h"

#include <zlib.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>
#include <system_error>
#include <utility>

namespace starbench::detail {

namespace {

/// The pixels of order bulk_file_order in a tile of the catalogue.
constexpr std::int64_t pixels_per_tile = std::int64_t{1}
                                         << (2 * (bulk_file_order - catalogue_tile_order));

std::string_view file_prefix(BulkTable table) {
    return table == BulkTable::sources ? "GaiaSource_" : "XpSampledMeanSpectrum_";
}

std::string_view trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    return text;
}

/// A value of the YAML header without the quotes around it.
std::string unquoted(std::string_view text) {
    text = trim(text);
    if (text.size() >= 2 && (text.front() == '\'' || text.front() == '"') &&
        text.back() == text.front()) {
        text = text.substr(1, text.size() - 2);
    }
    return std::string(text);
}

bool is_null(std::string_view text) { return text.empty() || text == "null"; }

std::string megabytes(std::uint64_t bytes) {
    return number_text(std::round(static_cast<double>(bytes) / 1e5) / 10.0) + " MB";
}

/// The pixels of order bulk_file_order of the tile.
std::pair<std::int64_t, std::int64_t> tile_pixels(std::int64_t tile) {
    return {tile * pixels_per_tile, (tile + 1) * pixels_per_tile - 1};
}

/// The first file whose range ends at or after the pixel.
std::size_t file_at(const std::vector<BulkFile>& files, std::int64_t pixel) {
    const auto found = std::lower_bound(
        files.begin(), files.end(), pixel,
        [](const BulkFile& file, std::int64_t value) { return file.last_pixel < value; });
    if (found == files.end() || found->first_pixel > pixel) {
        throw CatalogueError("the list of Gaia's files has no file for the HEALPix pixel " +
                             integer_text(pixel));
    }
    return static_cast<std::size_t>(found - files.begin());
}

// --- MD5 (RFC 1321) --------------------------------------------------------------------------

constexpr std::array<std::uint32_t, 64> md5_sines{
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};

constexpr std::array<int, 16> md5_shifts{7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};

/// An error of the gzip decoder, which read_bulk_file names the file in.
class GzipError : public CatalogueError {
  public:
    using CatalogueError::CatalogueError;
};

std::uint32_t rotate_left(std::uint32_t value, int bits) {
    return (value << bits) | (value >> (32 - bits));
}

} // namespace

std::string bulk_folder_url(BulkTable table) {
    return std::string(table == BulkTable::sources ? gaia_sources.bulk_folder
                                                   : gaia_spectra.bulk_folder);
}

std::string bulk_index_url(BulkTable table) { return bulk_folder_url(table) + "_MD5SUM.txt"; }

std::vector<BulkFile> parse_bulk_index(std::string_view text, BulkTable table) {
    const std::string_view prefix = file_prefix(table);
    constexpr std::string_view suffix = ".csv.gz";
    const auto refuse = [](const std::string& why) {
        throw CatalogueError("the list of Gaia's files (_MD5SUM.txt) is not in the expected "
                             "form: " +
                             why);
    };
    std::vector<BulkFile> files;
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        const std::string_view line = trim(text.substr(start, end - start));
        start = end + 1;
        if (line.empty()) {
            continue;
        }
        const std::size_t space = line.find(' ');
        if (space != 32 || !std::all_of(line.begin(), line.begin() + 32, [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            })) {
            refuse("the line '" + std::string(line) + "' does not start with a checksum");
        }
        const std::string_view name = trim(line.substr(space));
        if (name == "_MD5SUM.txt") {
            continue;
        }
        if (!name.starts_with(prefix) || !name.ends_with(suffix)) {
            refuse("the file '" + std::string(name) + "' is not one of the table");
        }
        const std::string_view range =
            name.substr(prefix.size(), name.size() - prefix.size() - suffix.size());
        const std::size_t dash = range.find('-');
        const auto first = parse_integer(range.substr(0, std::min(dash, range.size())));
        const auto last =
            dash == std::string_view::npos ? std::nullopt : parse_integer(range.substr(dash + 1));
        if (!first || !last || *first > *last) {
            refuse("the file '" + std::string(name) + "' names no range of pixels");
        }
        BulkFile file;
        file.first_pixel = *first;
        file.last_pixel = *last;
        file.name = std::string(name);
        file.md5 = std::string(line.substr(0, 32));
        std::transform(file.md5.begin(), file.md5.end(), file.md5.begin(),
                       [](char c) { return c >= 'A' && c <= 'F' ? static_cast<char>(c + 32) : c; });
        files.push_back(std::move(file));
    }
    std::sort(files.begin(), files.end(),
              [](const BulkFile& a, const BulkFile& b) { return a.first_pixel < b.first_pixel; });
    std::int64_t next = 0;
    for (const BulkFile& file : files) {
        if (file.first_pixel != next) {
            refuse("the files do not cover the pixels from " + integer_text(next) + " on");
        }
        next = file.last_pixel + 1;
    }
    if (next != bulk_file_pixels) {
        refuse("the files end at the pixel " + integer_text(next - 1) + ", not at " +
               integer_text(bulk_file_pixels - 1));
    }
    return files;
}

std::vector<std::size_t> bulk_files_of_tiles(const std::vector<BulkFile>& files,
                                             const std::vector<std::int64_t>& tiles) {
    std::set<std::size_t> found;
    for (const std::int64_t tile : tiles) {
        const auto [first, last] = tile_pixels(tile);
        for (std::size_t i = file_at(files, first); i < files.size(); ++i) {
            if (files[i].first_pixel > last) {
                break;
            }
            found.insert(i);
        }
    }
    return {found.begin(), found.end()};
}

std::size_t bulk_file_of_source(const std::vector<BulkFile>& files, std::int64_t source_id) {
    return file_at(files, pixel_of_source_id(bulk_file_order, source_id));
}

std::vector<std::int64_t> bulk_file_tiles(const BulkFile& file) {
    std::vector<std::int64_t> tiles;
    for (std::int64_t tile = file.first_pixel / pixels_per_tile;
         tile <= file.last_pixel / pixels_per_tile; ++tile) {
        tiles.push_back(tile);
    }
    return tiles;
}

bool bulk_tile_within(const std::vector<BulkFile>& files, const std::set<std::size_t>& read,
                      std::int64_t tile) {
    const auto [first, last] = tile_pixels(tile);
    for (std::size_t i = file_at(files, first); i < files.size() && files[i].first_pixel <= last;
         ++i) {
        if (!read.contains(i)) {
            return false;
        }
    }
    return true;
}

// --- MD5 -------------------------------------------------------------------------------------

Md5::Md5() : state_{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476} {}

void Md5::compress(const unsigned char* block) {
    std::array<std::uint32_t, 16> words{};
    for (std::size_t i = 0; i < 16; ++i) {
        words[i] = static_cast<std::uint32_t>(block[4 * i]) |
                   (static_cast<std::uint32_t>(block[4 * i + 1]) << 8) |
                   (static_cast<std::uint32_t>(block[4 * i + 2]) << 16) |
                   (static_cast<std::uint32_t>(block[4 * i + 3]) << 24);
    }
    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    for (std::size_t i = 0; i < 64; ++i) {
        std::uint32_t f = 0;
        std::size_t g = 0;
        const std::size_t round = i / 16;
        if (round == 0) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (round == 1) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) % 16;
        } else if (round == 2) {
            f = b ^ c ^ d;
            g = (3 * i + 5) % 16;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) % 16;
        }
        const std::uint32_t next = d;
        d = c;
        c = b;
        b = b + rotate_left(a + f + md5_sines[i] + words[g], md5_shifts[round * 4 + i % 4]);
        a = next;
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
}

void Md5::add(std::string_view bytes) {
    message_bytes_ += bytes.size();
    const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
    std::size_t size = bytes.size();
    if (block_size_ > 0) {
        const std::size_t take = std::min(size, block_.size() - block_size_);
        std::memcpy(block_.data() + block_size_, data, take);
        block_size_ += take;
        data += take;
        size -= take;
        if (block_size_ < block_.size()) {
            return;
        }
        compress(block_.data());
        block_size_ = 0;
    }
    while (size >= block_.size()) {
        compress(data);
        data += block_.size();
        size -= block_.size();
    }
    std::memcpy(block_.data(), data, size);
    block_size_ = size;
}

std::string Md5::hex_digest() {
    const std::uint64_t bits = message_bytes_ * 8;
    const std::string_view one("\x80", 1);
    add(one);
    const std::array<char, 64> zeros{};
    const std::size_t pad = block_size_ <= 56 ? 56 - block_size_ : 120 - block_size_;
    add(std::string_view(zeros.data(), pad));
    std::array<char, 8> length{};
    for (std::size_t i = 0; i < 8; ++i) {
        length[i] = static_cast<char>((bits >> (8 * i)) & 0xff);
    }
    add(std::string_view(length.data(), length.size()));
    static constexpr char hex[] = "0123456789abcdef";
    std::string digest;
    for (const std::uint32_t word : state_) {
        for (int i = 0; i < 4; ++i) {
            const auto byte = static_cast<unsigned>((word >> (8 * i)) & 0xff);
            digest.push_back(hex[byte >> 4]);
            digest.push_back(hex[byte & 15]);
        }
    }
    return digest;
}

std::string md5_hex(std::string_view bytes) {
    Md5 md5;
    md5.add(bytes);
    return md5.hex_digest();
}

// --- gzip ------------------------------------------------------------------------------------

struct GzipDecoder::State {
    z_stream stream{};
    bool member_ended = false;
    /// Whether any byte came.
    bool started = false;
};

GzipDecoder::GzipDecoder() : state_(std::make_unique<State>()) {
    // 16 + the largest window: gzip only, with its header and its check of CRC-32 and length.
    if (inflateInit2(&state_->stream, 16 + MAX_WBITS) != Z_OK) {
        throw GzipError("the gzip decoder cannot start");
    }
}

GzipDecoder::~GzipDecoder() { inflateEnd(&state_->stream); }

void GzipDecoder::add(std::string_view bytes, const std::function<void(std::string_view)>& out) {
    constexpr std::size_t output_size = 256 * 1024;
    std::vector<unsigned char> output(output_size);
    z_stream& stream = state_->stream;
    // zlib takes its input through a pointer to non-const, which it does not write to.
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(bytes.data()));
    stream.avail_in = static_cast<uInt>(bytes.size());
    if (!bytes.empty()) {
        state_->started = true;
    }
    for (;;) {
        if (state_->member_ended) {
            if (stream.avail_in == 0) {
                break;
            }
            // Another member follows.
            if (inflateReset(&stream) != Z_OK) {
                throw GzipError("the gzip decoder cannot go on");
            }
            state_->member_ended = false;
        }
        stream.next_out = output.data();
        stream.avail_out = static_cast<uInt>(output.size());
        const int result = inflate(&stream, Z_NO_FLUSH);
        const std::size_t produced = output.size() - stream.avail_out;
        if (result != Z_OK && result != Z_STREAM_END && result != Z_BUF_ERROR) {
            throw GzipError(
                std::string("it is not intact gzip (") +
                (stream.msg != nullptr ? stream.msg : "zlib error " + std::to_string(result)) +
                ")");
        }
        if (produced > 0) {
            out(std::string_view(reinterpret_cast<const char*>(output.data()), produced));
        }
        if (result == Z_STREAM_END) {
            state_->member_ended = true;
            continue;
        }
        // Room left in the output: zlib took all the input it could and gave all it had.
        if (stream.avail_out != 0) {
            break;
        }
    }
}

bool GzipDecoder::finished() const noexcept { return state_->started && state_->member_ended; }

// --- The table -------------------------------------------------------------------------------

std::optional<double> bulk_real(std::string_view text) {
    if (is_null(text) || text == "NaN") {
        return std::numeric_limits<double>::quiet_NaN();
    }
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
    // std::from_chars reads the nearest double as parse_real does, without a stream; a leading
    // '+' and the exponent letter D, which it does not take, go to parse_real.
    if (text.front() != '+') {
        double value = 0.0;
        const char* const end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, value);
        if (result.ec == std::errc{} && result.ptr == end) {
            return std::isfinite(value) ? std::optional(value) : std::nullopt;
        }
    }
#endif
    return parse_real(text);
}

BulkTableReader::BulkTableReader(BulkTable table, std::string name, std::int64_t first_pixel,
                                 std::int64_t last_pixel)
    : table_(table), name_(std::move(name)), first_pixel_(first_pixel), last_pixel_(last_pixel) {}

void BulkTableReader::malformed(const std::string& why) const {
    throw CatalogueError("the file " + name_ + " is not in the expected form: " + why + " (line " +
                         std::to_string(line_number_) + ")");
}

void BulkTableReader::add(std::string_view text) {
    if (!pending_.empty()) {
        const std::size_t end = text.find('\n');
        if (end == std::string_view::npos) {
            pending_.append(text);
            return;
        }
        pending_.append(text.substr(0, end));
        line(pending_);
        pending_.clear();
        text.remove_prefix(end + 1);
    }
    for (;;) {
        const std::size_t end = text.find('\n');
        if (end == std::string_view::npos) {
            pending_.assign(text);
            return;
        }
        line(text.substr(0, end));
        text.remove_prefix(end + 1);
    }
}

void BulkTableReader::finish() {
    if (!pending_.empty()) {
        const std::string last = std::move(pending_);
        pending_.clear();
        line(last);
    }
    if (part_ != Part::rows) {
        ++line_number_;
        malformed("it ends before its column names");
    }
}

void BulkTableReader::line(std::string_view text) {
    ++line_number_;
    if (!text.empty() && text.back() == '\r') {
        text.remove_suffix(1);
    }
    switch (part_) {
    case Part::start:
        if (!text.starts_with("# %ECSV ")) {
            malformed("it does not start as ECSV does ('# %ECSV')");
        }
        part_ = Part::header;
        return;
    case Part::header:
        if (text.starts_with("#")) {
            header_line(text);
        } else {
            names_line(text);
        }
        return;
    case Part::names:
    case Part::rows:
        if (!text.empty()) {
            row(text);
        }
        return;
    }
}

void BulkTableReader::header_line(std::string_view text) {
    // "# " and then YAML: top-level keys at the left, the column entries as a list under
    // "datatype:", each "- " with its keys indented below it.
    text.remove_prefix(1);
    if (!text.empty() && text.front() == ' ') {
        text.remove_prefix(1);
    }
    if (trim(text).empty()) {
        return;
    }
    const bool top = text.front() != ' ' && text.front() != '-';
    if (top) {
        in_datatypes_ = trim(text) == "datatype:";
        if (text.starts_with("delimiter:")) {
            const std::string delimiter = unquoted(text.substr(10));
            comma_ = delimiter == "," || delimiter == "comma";
        }
        return;
    }
    if (!in_datatypes_) {
        return;
    }
    // "- " starts a column (its first key may follow on the line); its keys are indented by two,
    // those of its meta block further.
    const std::size_t indent = text.find_first_not_of(' ');
    std::string_view entry = trim(text);
    if (entry.starts_with("-")) {
        columns_.emplace_back();
        entry = trim(entry.substr(1));
        if (entry.empty()) {
            return;
        }
    } else if (indent > 2) {
        return;
    }
    if (columns_.empty()) {
        malformed("a column of its header has no entry");
    }
    const std::size_t colon = entry.find(':');
    if (colon == std::string_view::npos) {
        return;
    }
    const std::string_view key = trim(entry.substr(0, colon));
    const std::string value = unquoted(entry.substr(colon + 1));
    Column& column = columns_.back();
    if (key == "name") {
        column.name = value;
    } else if (key == "datatype") {
        column.datatype = value;
    } else if (key == "unit") {
        column.unit = value;
    } else if (key == "subtype") {
        column.subtype = value;
    }
}

std::size_t BulkTableReader::column(std::string_view name, std::string_view datatype,
                                    std::string_view unit) const {
    for (std::size_t i = 0; i < columns_.size(); ++i) {
        const Column& found = columns_[i];
        if (found.name != name) {
            continue;
        }
        if (!datatype.empty() && found.datatype != datatype) {
            malformed("the column " + std::string(name) + " is of the type " + found.datatype +
                      ", not " + std::string(datatype));
        }
        if (found.unit != unit) {
            malformed("the column " + std::string(name) + " is in '" + found.unit + "', not '" +
                      std::string(unit) + "'");
        }
        return i;
    }
    malformed("it has no column " + std::string(name));
}

void BulkTableReader::names_line(std::string_view text) {
    if (!comma_) {
        malformed("its header does not give the comma as the delimiter");
    }
    std::vector<std::string_view> names;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find(',', start), text.size());
        names.push_back(trim(text.substr(start, end - start)));
        start = end + 1;
    }
    if (names.size() != columns_.size()) {
        malformed("its line of column names has " + std::to_string(names.size()) +
                  " names, its header " + std::to_string(columns_.size()) + " columns");
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (names[i] != columns_[i].name) {
            malformed("the column names do not follow its header ('" + std::string(names[i]) +
                      "' where the header has '" + columns_[i].name + "')");
        }
    }
    if (table_ == BulkTable::sources) {
        constexpr std::string_view per_year = "mas.yr**-1";
        index_ = {column("source_id", "int64", ""),
                  column("ra", "", "deg"),
                  column("dec", "", "deg"),
                  column("parallax", "", "mas"),
                  column("pmra", "", per_year),
                  column("pmdec", "", per_year),
                  column("phot_g_mean_mag", "", "mag"),
                  column("phot_bp_mean_mag", "", "mag"),
                  column("phot_rp_mean_mag", "", "mag"),
                  column(gaia_sources.spectrum_column, "bool", ""),
                  column("ref_epoch", "", "yr")};
    } else {
        constexpr std::string_view flux_unit = "W.m**-2.nm**-1";
        index_ = {column("source_id", "int64", ""), column("flux", "string", flux_unit),
                  column("flux_error", "string", flux_unit)};
    }
    part_ = Part::rows;
}

void BulkTableReader::row(std::string_view text) {
    // The values, as CSV: a value in double quotes may hold commas, and two double quotes stand
    // for one. The views leave out the quotes around a value.
    fields_.clear();
    std::size_t i = 0;
    const std::size_t size = text.size();
    for (;;) {
        if (i < size && text[i] == '"') {
            const std::size_t start = i + 1;
            std::size_t end = start;
            for (;;) {
                end = text.find('"', end);
                if (end == std::string_view::npos) {
                    malformed("a quoted value does not end");
                }
                if (end + 1 < size && text[end + 1] == '"') {
                    end += 2;
                    continue;
                }
                break;
            }
            fields_.push_back(text.substr(start, end - start));
            i = end + 1;
            if (i < size && text[i] != ',') {
                malformed("a quoted value is followed by more than a comma");
            }
        } else {
            const std::size_t end = std::min(text.find(',', i), size);
            const std::string_view value = text.substr(i, end - i);
            if (value.find('"') != std::string_view::npos) {
                malformed("a double quote stands inside a value");
            }
            fields_.push_back(value);
            i = end;
        }
        if (i >= size) {
            break;
        }
        ++i; // the comma
    }
    if (fields_.size() != columns_.size()) {
        malformed("a row has " + std::to_string(fields_.size()) + " values instead of " +
                  std::to_string(columns_.size()));
    }
    ++rows_;
    if (table_ == BulkTable::sources) {
        source_row();
    } else {
        spectrum_row();
    }
}

void BulkTableReader::source_row() {
    const auto id = parse_integer(fields_[index_[0]]);
    if (!id || *id < 0) {
        malformed("the source_id '" + std::string(fields_[index_[0]]) + "' is not valid");
    }
    const std::int64_t pixel = pixel_of_source_id(bulk_file_order, *id);
    if (pixel < first_pixel_ || pixel > last_pixel_) {
        malformed("the source " + integer_text(*id) + " lies outside the pixels of the file");
    }
    const auto real = [&](std::size_t field, std::string_view name) {
        const auto value = bulk_real(fields_[index_[field]]);
        if (!value) {
            malformed("the value '" + std::string(fields_[index_[field]]) + "' of " +
                      std::string(name) + " is not a number");
        }
        return *value;
    };
    // Reals go to the stored precision as the archive's answers do: through a double.
    const auto g = static_cast<float>(real(6, "phot_g_mean_mag"));
    if (!std::isfinite(g) || (wanted && !wanted(g))) {
        return;
    }
    CatalogueSource source;
    source.source_id = *id;
    const double ra = real(1, "ra");
    const double dec = real(2, "dec");
    if (!(ra >= 0.0 && ra <= 360.0) || !(dec >= -90.0 && dec <= 90.0)) {
        malformed("the position of source " + integer_text(*id) + " is not valid");
    }
    if (real(10, "ref_epoch") != gaia_sources.epoch) {
        malformed("the reference epoch of source " + integer_text(*id) + " is not " +
                  std::string(gaia_sources.epoch_text));
    }
    source.position = {ra >= 360.0 ? 0.0 : ra, dec};
    source.parallax = static_cast<float>(real(3, "parallax"));
    source.pm_ra = static_cast<float>(real(4, "pmra"));
    source.pm_dec = static_cast<float>(real(5, "pmdec"));
    source.g = g;
    source.bp = static_cast<float>(real(7, "phot_bp_mean_mag"));
    source.rp = static_cast<float>(real(8, "phot_rp_mean_mag"));
    const std::string_view flag = fields_[index_[9]];
    if (flag == "True" || flag == "true") {
        source.has_spectrum = true;
    } else if (!(flag == "False" || flag == "false" || is_null(flag))) {
        malformed("the value '" + std::string(flag) + "' of " +
                  std::string(gaia_sources.spectrum_column) + " is not True or False");
    }
    if (on_source) {
        on_source(source);
    }
}

void BulkTableReader::spectrum_row() {
    const auto id = parse_integer(fields_[index_[0]]);
    if (!id || *id < 0) {
        malformed("the source_id '" + std::string(fields_[index_[0]]) + "' is not valid");
    }
    const std::int64_t pixel = pixel_of_source_id(bulk_file_order, *id);
    if (pixel < first_pixel_ || pixel > last_pixel_) {
        malformed("the source " + integer_text(*id) + " lies outside the pixels of the file");
    }
    SampledSpectrum spectrum;
    const auto read_list = [&](std::string_view text,
                               std::array<float, SampledSpectrum::samples>& out,
                               std::string_view name) {
        text = trim(text);
        if (text.size() < 2 || text.front() != '[' || text.back() != ']') {
            malformed("the " + std::string(name) + " of source " + integer_text(*id) +
                      " is not a list in brackets");
        }
        text = text.substr(1, text.size() - 2);
        std::size_t count = 0;
        std::size_t start = 0;
        while (start <= text.size()) {
            const std::size_t end = std::min(text.find(',', start), text.size());
            if (count == SampledSpectrum::samples) {
                malformed("the " + std::string(name) + " of source " + integer_text(*id) +
                          " has more than 343 values");
            }
            const std::string_view value = trim(text.substr(start, end - start));
            const auto number = bulk_real(value);
            if (!number) {
                malformed("the value '" + std::string(value) + "' of the " + std::string(name) +
                          " of source " + integer_text(*id) + " is not a number");
            }
            out[count++] = static_cast<float>(*number);
            start = end + 1;
        }
        if (count != SampledSpectrum::samples) {
            malformed("the " + std::string(name) + " of source " + integer_text(*id) + " has " +
                      std::to_string(count) + " values instead of 343");
        }
    };
    read_list(fields_[index_[1]], spectrum.flux, "flux");
    read_list(fields_[index_[2]], spectrum.flux_error, "flux_error");
    if (on_spectrum) {
        on_spectrum(*id, spectrum);
    }
}

// --- Reading files ---------------------------------------------------------------------------

void set_part_limits(HttpPartRequest& request) {
    request.connect_limit = service_connect_limit;
    request.silence_limit = std::chrono::seconds(20);
    request.time_limit = std::chrono::milliseconds(
        30'000 + static_cast<std::int64_t>(request.length / 50'000) * 1000);
}

HttpPartResponse get_checked_part(const PartSender& send, const HttpPartRequest& request,
                                  std::string_view name) {
    constexpr int attempts = 3;
    HttpPartResponse response;
    for (int attempt = 1;; ++attempt) {
        try {
            response = send(request);
            break;
        } catch (const CatalogueCancelled&) {
            throw;
        } catch (const CatalogueTimeout&) {
            // The decoder keeps its state: the same part again, from where it was.
            if (attempt == attempts) {
                throw;
            }
        }
    }
    const std::string what =
        "the file " + std::string(name) + " from " + std::string(gaia_bulk_host);
    const int status = response.status;
    if (status == 408 || status == 429 || status >= 500) {
        throw CatalogueServiceError(what + " could not be read: HTTP status " +
                                    std::to_string(status));
    }
    if (status == 404) {
        throw CatalogueError(what + " is not there (HTTP status 404)");
    }
    if (status == 200) {
        // The whole file: only as the answer to a part from its start that holds it all.
        if (request.first != 0 || response.body.size() > request.length) {
            throw CatalogueError(what + " came whole where a part of it was asked for");
        }
        response.file_size = response.body.size();
        return response;
    }
    if (status != 206) {
        throw CatalogueError(what + " could not be read: HTTP status " + std::to_string(status));
    }
    if (!response.file_size) {
        throw CatalogueError(what + " came without the length of the whole file");
    }
    const std::uint64_t expected =
        request.first >= *response.file_size
            ? 0
            : std::min(request.length, *response.file_size - request.first);
    if (response.body.size() < expected) {
        throw IncompleteAnswer(what + " was cut off: " + std::to_string(response.body.size()) +
                               " of " + std::to_string(expected) + " bytes of a part arrived");
    }
    if (response.body.size() > expected) {
        throw CatalogueError(what + " came with more bytes than the part asked for");
    }
    return response;
}

std::uint64_t bulk_file_size(const PartSender& send, const std::string& url,
                             std::string_view name) {
    HttpPartRequest request;
    request.url = url;
    request.first = 0;
    request.length = 1;
    set_part_limits(request);
    const HttpPartResponse response = get_checked_part(send, request, name);
    return response.file_size.value_or(response.body.size());
}

std::string fetch_bulk_text(const PartSender& send, const std::string& url, std::string_view name) {
    std::string text;
    std::optional<std::uint64_t> size;
    while (!size || text.size() < *size) {
        HttpPartRequest request;
        request.url = url;
        request.first = text.size();
        request.length = bulk_part_bytes;
        set_part_limits(request);
        HttpPartResponse response = get_checked_part(send, request, name);
        size = response.file_size;
        if (response.body.empty()) {
            break;
        }
        text += response.body;
    }
    return text;
}

void read_bulk_file(const PartSender& send, const std::string& url, const BulkFile& file,
                    std::uint64_t size, const std::function<void(std::uint64_t)>& arrived,
                    const std::function<void(std::string_view)>& text) {
    Md5 md5;
    GzipDecoder decoder;
    std::uint64_t offset = 0;
    while (offset < size) {
        HttpPartRequest request;
        request.url = url;
        request.first = offset;
        request.length = std::min(bulk_part_bytes, size - offset);
        set_part_limits(request);
        const HttpPartResponse response = get_checked_part(send, request, file.name);
        if (response.file_size && *response.file_size != size) {
            throw CatalogueError("the file " + file.name + " changed its length while it was read");
        }
        if (response.body.empty()) {
            break;
        }
        md5.add(response.body);
        try {
            decoder.add(response.body, text);
        } catch (const GzipError& error) {
            throw CatalogueError("the file " + file.name + " arrived damaged: " + error.what());
        }
        offset += response.body.size();
        if (arrived) {
            arrived(offset);
        }
    }
    if (!decoder.finished()) {
        throw CatalogueError("the file " + file.name +
                             " arrived damaged: its compressed data "
                             "end before their end (" +
                             megabytes(offset) + " of " + megabytes(size) + ")");
    }
    const std::string digest = md5.hex_digest();
    if (digest != file.md5) {
        throw CatalogueError("the file " + file.name + " arrived damaged: its MD5 checksum is " +
                             digest + ", the list of files gives " + file.md5);
    }
}

// --- What the running program learnt ----------------------------------------------------------

namespace {

struct BulkMemory {
    std::mutex mutex;
    std::map<BulkTable, std::vector<BulkFile>> indexes;
    std::map<std::string, std::uint64_t, std::less<>> sizes;
};

BulkMemory& bulk_memory() {
    static BulkMemory instance;
    return instance;
}

} // namespace

std::optional<std::vector<BulkFile>> remembered_bulk_index(BulkTable table) {
    BulkMemory& memory = bulk_memory();
    const std::lock_guard lock(memory.mutex);
    const auto found = memory.indexes.find(table);
    return found == memory.indexes.end() ? std::nullopt : std::optional(found->second);
}

void remember_bulk_index(BulkTable table, std::vector<BulkFile> files) {
    BulkMemory& memory = bulk_memory();
    const std::lock_guard lock(memory.mutex);
    memory.indexes[table] = std::move(files);
}

std::optional<std::uint64_t> remembered_bulk_size(const std::string& url) {
    BulkMemory& memory = bulk_memory();
    const std::lock_guard lock(memory.mutex);
    const auto found = memory.sizes.find(url);
    return found == memory.sizes.end() ? std::nullopt : std::optional(found->second);
}

void remember_bulk_size(const std::string& url, std::uint64_t size) {
    BulkMemory& memory = bulk_memory();
    const std::lock_guard lock(memory.mutex);
    memory.sizes[url] = size;
}

void forget_bulk_files() {
    BulkMemory& memory = bulk_memory();
    const std::lock_guard lock(memory.mutex);
    memory.indexes.clear();
    memory.sizes.clear();
}

} // namespace starbench::detail
