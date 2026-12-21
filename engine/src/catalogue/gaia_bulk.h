// SPDX-License-Identifier: GPL-3.0-or-later

// The files of Gaia DR3 for bulk download, which ESA publishes as static files on a content
// delivery network (https://cdn.gea.esac.esa.int/Gaia/gdr3/), and the reading of them as they
// arrive. The Gaia DR3 documentation describes the tables (chapter "Datamodel description":
// gaia_source, with the HEALPix index in source_id, and xp_sampled_mean_spectrum) but not the
// files; their layout below is that of the files themselves and of their header, which follows
// ECSV 1.0 (astropy APE 6):
//
// - Each table is cut into files by ranges of the nested HEALPix index at order 8 of the
//   sources (source_id / 2^43, see healpix.h), so that a file holds the sources of a region of
//   the sky: "GaiaSource_000000-003111.csv.gz" holds those of the pixels 0 to 3111. The ranges
//   follow each other without gaps from 0 to 786431, about 534000 sources a file: wide regions far
//   from the Milky Way (3112 pixels, 163 square degrees), small ones in its plane (9 pixels). The
//   table of the sampled spectra, xp_sampled_mean_spectrum, is cut into the same ranges. A list
//   of the files with the MD5 checksum of each, "_MD5SUM.txt" in the folder of the table, has a
//   line "<32 hexadecimal digits><two spaces><name>" per file (and one for itself); the folders
//   themselves answer with a page that a script fills, so the names come from that list.
// - A file is gzip (RFC 1952) of text in the Enhanced Character-Separated Values format, ECSV
//   1.0: header lines that start with "# " hold YAML with the delimiter (',', which ECSV also
//   calls comma) and, under
//   "datatype:", one entry per column with its name, datatype (int64, float64, float32, bool,
//   string), unit and, for arrays held as strings, a subtype such as 'float32[null]'; then a line
//   of the column names, then one line per source, sorted by source_id. Values follow CSV: a
//   string or an array in double quotes ("Gaia DR3 4295806720", "[2.7225272E-17,1.8763725E-17,
//   ...]"), booleans as "True" and "False", a null as null (also within an array; ECSV's own
//   empty value is read as a null too). Reals are the
//   shortest decimals that read back as the table's float64 or float32, so that a value read
//   through a double and stored as the catalogue stores it is the archive's to the bit.
// - gaia_source has 152 columns, of which the catalogue reads source_id, ref_epoch (2016.0), ra,
//   dec, parallax, pmra, pmdec, phot_g_mean_mag, phot_bp_mean_mag, phot_rp_mean_mag and
//   has_xp_sampled; a file takes about 210 to 235 MB. xp_sampled_mean_spectrum has source_id,
//   solution_id, ra, dec, flux and flux_error, the last two of 343 values from 336 to 1020 nm in
//   W m^-2 nm^-1; a file takes 13 to 77 MB.
//
// The CDN answers ranges of bytes (Accept-Ranges: bytes), so a file is read in parts of
// bulk_part_bytes: each part is passed through the MD5 and the gzip decoder and the text through
// the reader at once, and nothing of the compressed file is kept. A part that gets no answer in
// time is asked for again from where it was, since the state of the decoder is still there; a
// file whose reading stops otherwise (the program closed, a cancellation) is read again from its
// start the next time, which costs at most that file.

#pragma once

#include <starbench/star_catalogue.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

inline constexpr std::string_view gaia_bulk_host = "cdn.gea.esac.esa.int";

/// The HEALPix order by whose nested indices the files are cut, and its number of pixels.
inline constexpr int bulk_file_order = 8;
inline constexpr std::int64_t bulk_file_pixels = 786432;

/// The bytes of one request for a part of a file.
inline constexpr std::uint64_t bulk_part_bytes = std::uint64_t{8} << 20;

/// The tables published as files.
enum class BulkTable {
    /// gaia_source.
    sources,
    /// xp_sampled_mean_spectrum.
    spectra,
};

/// The URL of the folder of a table's files, with a slash at its end.
[[nodiscard]] std::string bulk_folder_url(BulkTable table);
/// The URL of the list of the table's files with their MD5 checksums.
[[nodiscard]] std::string bulk_index_url(BulkTable table);

/// One file of a table.
struct BulkFile {
    /// The first and the last nested index at bulk_file_order of its sources.
    std::int64_t first_pixel = 0;
    std::int64_t last_pixel = 0;
    std::string name;
    /// The MD5 checksum of the compressed file, in lower-case hexadecimal.
    std::string md5;
};

/// Reads the list of a table's files (_MD5SUM.txt); the files ascending. Throws CatalogueError
/// for a list in another form, or whose ranges do not cover the pixels from 0 to
/// bulk_file_pixels - 1 one after another.
[[nodiscard]] std::vector<BulkFile> parse_bulk_index(std::string_view text, BulkTable table);

/// The files (indices into the list, ascending) that hold sources of the sky tiles of the
/// catalogue (catalogue_tile_order): a tile is 16 pixels of order 8 and may lie in two or more
/// files.
[[nodiscard]] std::vector<std::size_t> bulk_files_of_tiles(const std::vector<BulkFile>& files,
                                                           const std::vector<std::int64_t>& tiles);

/// The file (an index into the list) that holds a source.
[[nodiscard]] std::size_t bulk_file_of_source(const std::vector<BulkFile>& files,
                                              std::int64_t source_id);

/// The sky tiles of the catalogue that reach into a file, ascending.
[[nodiscard]] std::vector<std::int64_t> bulk_file_tiles(const BulkFile& file);

/// Whether every pixel of a sky tile lies in the files (indices into the list) given.
[[nodiscard]] bool bulk_tile_within(const std::vector<BulkFile>& files,
                                    const std::set<std::size_t>& read, std::int64_t tile);

/// MD5 (RFC 1321), for the checksums of the files.
class Md5 {
  public:
    Md5();

    /// Adds bytes to the message.
    void add(std::string_view bytes);
    /// The digest in lower-case hexadecimal; the object must not be used afterwards.
    [[nodiscard]] std::string hex_digest();

  private:
    void compress(const unsigned char* block);

    std::array<std::uint32_t, 4> state_;
    std::array<unsigned char, 64> block_{};
    std::size_t block_size_ = 0;
    std::uint64_t message_bytes_ = 0;
};

/// The MD5 of bytes in lower-case hexadecimal.
[[nodiscard]] std::string md5_hex(std::string_view bytes);

/// Undoes gzip (RFC 1952) as the bytes arrive, with zlib; members that follow each other are
/// read one after the other, as gzip does.
class GzipDecoder {
  public:
    GzipDecoder();
    ~GzipDecoder();
    GzipDecoder(const GzipDecoder&) = delete;
    GzipDecoder& operator=(const GzipDecoder&) = delete;
    GzipDecoder(GzipDecoder&&) = delete;
    GzipDecoder& operator=(GzipDecoder&&) = delete;

    /// Decodes compressed bytes and hands the text to out, in pieces. Throws CatalogueError for
    /// bytes that are no gzip or are damaged (zlib checks each member's CRC-32 and length).
    void add(std::string_view bytes, const std::function<void(std::string_view)>& out);
    /// Whether the bytes so far end with the end of a member: a whole file.
    [[nodiscard]] bool finished() const noexcept;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

/// Reads the text of a file of a table line by line and hands on each row in the engine's form.
/// The header must be ECSV with the delimiter ',' and the columns the catalogue reads, with
/// their units, and the line of column names must name the columns of the header; each row must
/// have a value per column, values as the file writes them. Throws CatalogueError (naming the
/// file and the line) for anything else.
class BulkTableReader {
  public:
    /// Reads the file of the name (for the messages); its sources must lie in the pixels of order
    /// bulk_file_order from first_pixel to last_pixel.
    BulkTableReader(BulkTable table, std::string name, std::int64_t first_pixel,
                    std::int64_t last_pixel);

    /// For gaia_source: whether a source of the G is wanted, asked before the rest of its row is
    /// read (a source without G is never handed on, as the archive's query asks for none); empty
    /// for all.
    std::function<bool(float g)> wanted;
    /// Receives each wanted source.
    std::function<void(const CatalogueSource& source)> on_source;
    /// For xp_sampled_mean_spectrum: receives each spectrum.
    std::function<void(std::int64_t source_id, const SampledSpectrum& spectrum)> on_spectrum;

    /// Text of the file as it arrives.
    void add(std::string_view text);
    /// The end of the file: its last line, and a check that it had a header and its column names.
    void finish();

    /// The rows read.
    [[nodiscard]] std::uint64_t rows() const noexcept { return rows_; }

  private:
    struct Column {
        std::string name;
        std::string datatype;
        std::string unit;
        std::string subtype;
    };
    enum class Part { start, header, names, rows };

    void line(std::string_view text);
    void header_line(std::string_view text);
    void names_line(std::string_view text);
    void row(std::string_view text);
    void source_row();
    void spectrum_row();
    [[noreturn]] void malformed(const std::string& why) const;
    [[nodiscard]] std::size_t column(std::string_view name, std::string_view datatype,
                                     std::string_view unit) const;

    BulkTable table_;
    std::string name_;
    std::int64_t first_pixel_;
    std::int64_t last_pixel_;
    Part part_ = Part::start;
    bool in_datatypes_ = false;
    bool comma_ = false;
    std::vector<Column> columns_;
    /// The positions of the columns read, in the order of the engine's fields.
    std::vector<std::size_t> index_;
    std::string pending_;
    std::vector<std::string_view> fields_;
    std::uint64_t line_number_ = 0;
    std::uint64_t rows_ = 0;
};

/// Reads a real as parse_real does (text/number_text.h), the same double, more quickly where the
/// standard library can; "null" and "NaN" give NaN. Nothing for text that is no number.
[[nodiscard]] std::optional<double> bulk_real(std::string_view text);

/// Sets the time limits of a request for a part of a file of the bytes: the connection
/// service_connect_limit, silence 20 seconds, the whole request 30 seconds plus a second per
/// 50 kB (40 kB a second at least).
void set_part_limits(HttpPartRequest& request);

/// Sends a request for a part of a file (the caller's sender adds the lock, the figures and the
/// cancellation) and checks the answer: the bytes asked for, the length of the file. A part
/// without an answer in time is asked for twice more before the CatalogueTimeout is passed on.
/// Throws CatalogueServiceError for a fault of the server (HTTP 408, 429, 500 and above),
/// IncompleteAnswer (gaia_archive.h) for an answer cut short, CatalogueError otherwise.
using PartSender = std::function<HttpPartResponse(const HttpPartRequest& request)>;
[[nodiscard]] HttpPartResponse
get_checked_part(const PartSender& send, const HttpPartRequest& request, std::string_view name);

/// The length of a file, from the answer to a request for its first byte.
[[nodiscard]] std::uint64_t bulk_file_size(const PartSender& send, const std::string& url,
                                           std::string_view name);

/// A small file whole (the list of files), read in parts of bulk_part_bytes.
[[nodiscard]] std::string fetch_bulk_text(const PartSender& send, const std::string& url,
                                          std::string_view name);

/// Reads a file of the size part by part through the gzip decoder into text, and checks its MD5
/// checksum at its end. arrived is told after each part how many bytes of the file have arrived.
/// Throws as get_checked_part, and CatalogueError for a damaged file (no gzip, a wrong checksum,
/// an end before the end of the compressed data); what text throws is passed on.
void read_bulk_file(const PartSender& send, const std::string& url, const BulkFile& file,
                    std::uint64_t size, const std::function<void(std::uint64_t)>& arrived,
                    const std::function<void(std::string_view)>& text);

/// The list of a table's files and the lengths of files, as the running program learnt them, so
/// that they are asked for once: nothing until remembered.
[[nodiscard]] std::optional<std::vector<BulkFile>> remembered_bulk_index(BulkTable table);
void remember_bulk_index(BulkTable table, std::vector<BulkFile> files);
[[nodiscard]] std::optional<std::uint64_t> remembered_bulk_size(const std::string& url);
void remember_bulk_size(const std::string& url, std::uint64_t size);
/// Forgets the lists and lengths (a fresh start, as for a test).
void forget_bulk_files();

} // namespace starbench::detail
