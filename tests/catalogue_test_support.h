// SPDX-License-Identifier: GPL-3.0-or-later

// A stand-in for the online services in the tests of the star catalogue: a transport that answers
// the requests of src/catalogue/gaia_archive.h from a made-up sky, in the form of the archive's
// answers (sources as a FITS binary table laid out as the archive's, or as CSV with the column
// names in the header line, nulls as empty values, booleans as true and false; spectra as lists
// in parentheses), and those of src/catalogue/vizier.h in the form of VizieR's. No network is
// involved. The sources are invented; their source_id encodes
// their position as Gaia's does (the HEALPix index at order 12 times 2^35, plus a serial number).
// The FITS tables are written by FitsTableWriter below, the tests' own writer, so that the
// engine's reader is checked against the FITS Standard and not against itself.

#pragma once

#include <starbench/star_catalogue.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::test {

/// A source at a position with a magnitude; its source_id is made from the position and serial.
CatalogueSource make_source(const SkyPosition& position, float g, std::int64_t serial,
                            bool has_spectrum = false, float pm_ra = 0.0F, float pm_dec = 0.0F);

/// The spectrum the fake archive gives a source: smooth, different for each source.
SampledSpectrum fake_spectrum(std::int64_t source_id);

/// The temperature of a black-body test star, from 3200 K to 12000 K, fixed by its source_id.
double test_star_temperature(std::int64_t source_id);

/// The spectrum of a black body of the temperature sampled on Gaia's grid (F_lambda), as bright
/// as a real star of the G magnitude about is (1e-15 W m^-2 nm^-1 at 550 nm for G = 10), with
/// flux errors of 1 %. Its colour is known exactly, which the tests of the colour calibration
/// need.
SampledSpectrum black_body_spectrum(double temperature, double g);

/// A deterministic sky: count sources spread over the sphere, G from 6 to 16, every third one
/// with a spectrum when it is brighter than 15, every fifth one with a proper motion.
std::vector<CatalogueSource> random_sky(std::size_t count, unsigned seed);

/// Sources spread over a cone (uniformly in area), as random_sky.
std::vector<CatalogueSource> random_cone(const SkyPosition& centre, double radius,
                                         std::size_t count, unsigned seed,
                                         std::int64_t first_serial);

/// The sky of the fake curl program (fake_curl.cpp): a few thousand sources around Orion's belt
/// (RA 83.8, Dec -5.4, within 3 degrees) and some spread over the whole sphere.
std::vector<CatalogueSource> fake_curl_sky();

/// Writes a FITS file of one binary table as the FITS Standard 4.0 describes it (sections 4.4.1
/// and 7.3) and as the Gaia archive's answers are laid out: a primary header without data, then
/// the table's header and its rows, big-endian, each part filled to whole blocks of 2880 bytes.
class FitsTableWriter {
  public:
    /// Adds a column with its TTYPEn (none when empty) and TFORMn, and further keywords of it as
    /// pairs of the name without its number ("TNULL") and the value as the header writes it
    /// ("-1", "'text'").
    void add_column(std::string name, std::string form,
                    std::vector<std::pair<std::string, std::string>> keywords = {});
    /// Adds a keyword to the table's header, after those of the columns.
    void add_keyword(std::string name, std::string value);

    /// Appends a field to the row being written: an integer of 1, 2, 4 or 8 bytes, a double, a
    /// float, or bytes as they are.
    FitsTableWriter& integer(std::int64_t value, std::size_t size);
    FitsTableWriter& real(double value);
    FitsTableWriter& single(float value);
    FitsTableWriter& bytes(const std::string& value);
    /// Ends the row; its fields must take the width of the columns.
    void end_row();

    /// The sum of the widths of the columns.
    [[nodiscard]] std::size_t row_width() const;
    [[nodiscard]] std::size_t rows() const noexcept { return rows_; }
    /// The file, with row_padding bytes of zeros after the fields of each row (counted in
    /// NAXIS1). NAXIS2 is the number of rows unless given.
    [[nodiscard]] std::string file(std::size_t row_padding = 0,
                                   std::optional<std::size_t> naxis2 = std::nullopt) const;

    /// A keyword record of 80 characters: the name, "= " and the value, which ends in column 30
    /// when it is short (the fixed format of 4.2).
    [[nodiscard]] static std::string record(std::string_view name, std::string_view value);

  private:
    struct Column {
        std::string name;
        std::string form;
        std::vector<std::pair<std::string, std::string>> keywords;
    };
    std::vector<Column> columns_;
    std::vector<std::pair<std::string, std::string>> keywords_;
    std::string data_;
    std::size_t row_start_ = 0;
    std::size_t rows_ = 0;
};

/// The decoded value of a form field of a request body; empty if it is not there.
std::string form_value(const std::string& body, std::string_view name);

/// The text compressed as one gzip member (RFC 1952), with zlib.
std::string gzip(std::string_view text);

/// The services of the chain that a transport which cannot fetch files asks: all but the files of
/// Gaia DR3 for bulk download.
std::size_t services_without_files();

/// The pixels of order 8 per file of the fake files of Gaia DR3 for bulk download: not a multiple
/// of the 16 of a sky tile, so that some tiles lie in two files.
inline constexpr std::int64_t fake_bulk_file_pixels = 9999;

/// The fake services: the Gaia archive and VizieR (at every host of the chain) in one. VizieR's
/// answers are written as its ASU interface writes them (vizier.h): tab-separated, after lines of
/// description, with the decimals of the columns of I/355 (so that values come back rounded as
/// VizieR's do), the cone and the constraints of the request applied, and no column lines for a
/// table without rows. Making one forgets the failures of services that the running program
/// remembers (service_chain.h), so that each test starts afresh.
class FakeArchive : public HttpTransport {
  public:
    enum class Mode {
        normal,
        /// HTTP 400 with a VOTable error, as the archive answers a query it cannot run.
        refuse,
        /// HTTP 500 with an HTML page.
        server_error,
        /// HTTP 500 with the page the archive's services send when their database cannot be
        /// reached ("Unable to create connection to database").
        database_error,
        /// A 200 answer that is not a table.
        malformed,
        /// No answer at all (the transport fails).
        unreachable,
        /// Waits until the query is cancelled.
        hang,
        /// No answer within the request's limits: throws CatalogueTimeout as a transport does
        /// when the silence limit passes, without waiting.
        silent,
        /// HTTP 404 with the page the CDS shows while its services are unavailable.
        unavailable,
    };

    explicit FakeArchive(std::vector<CatalogueSource> sky);

    HttpResponse post(const HttpRequest& request, const std::atomic<bool>* cancel) override;

    /// The most rows of an answer, as the archive's: gaia_archive_row_limit unless set (a small
    /// one lets a test reach it with few sources). An answer stops there whatever the query asks
    /// for, and says nothing about it, as the archive's FITS and CSV answers.
    [[nodiscard]] std::size_t row_limit() const override { return row_limit_; }
    void set_row_limit(std::size_t rows) { row_limit_ = rows; }

    void set_mode(Mode mode) { mode_ = mode; }
    /// The requests with the number first on (counted from 1 since the last reset_counts) are
    /// answered in the mode; those before normally.
    void set_mode_from(std::size_t first, Mode mode);
    /// Requests for spectra to the archive (its DataLink service) are answered in the mode; those
    /// for sources as set_mode says.
    void set_spectrum_mode(Mode mode);
    /// Requests to the host are answered in the mode, whatever set_mode and set_mode_from say.
    void set_host_mode(const std::string& host, Mode mode);
    /// Requests to the host for spectra are answered in the mode, whatever else is set.
    void set_host_spectrum_mode(const std::string& host, Mode mode);
    /// From the request with the number first on (counted from 1 since the last reset_counts), the
    /// next count requests get no answer in time: they throw CatalogueTimeout, as a transport does
    /// at its time limit. Counted among the requests.
    void time_out(std::size_t first, std::size_t count);
    /// Requests for sources in FITS are answered as the archive answers a format it does not
    /// know: with HTTP status 200 and a VOTable whose QUERY_STATUS is OK.
    void refuse_fits(bool refuse);
    /// The next count answers in FITS end in the middle of their rows, as an answer that was cut
    /// off on the way.
    void truncate_tables(std::size_t count);
    /// Sets the flag when the first request arrives, as if the user cancelled while it ran.
    void cancel_on_request(std::atomic<bool>* flag) { cancel_on_request_ = flag; }

    /// Serves the files of Gaia DR3 for bulk download (gaia_bulk.h) at their host, as the CDN:
    /// the sky cut into files of fake_bulk_file_pixels pixels of order 8, with the columns the
    /// catalogue reads and a string column besides, the spectra of the sources with one in the
    /// files of the spectra, and the lists of the files with their MD5 checksums; parts of a file
    /// as HTTP 206 with Content-Range. Off by default, as for a transport that cannot fetch
    /// files. The modes of set_host_mode apply to the host of the files too.
    void serve_files(bool serve);
    [[nodiscard]] bool fetches_files() const override;
    HttpPartResponse
    get_part(const HttpPartRequest& request, const std::atomic<bool>* cancel,
             const std::function<void(const TransferProgress&)>& received) override;
    /// The files served differ from their checksums in one byte.
    void damage_files(bool damage);
    /// Ranges are ignored: every answer is the whole file with HTTP 200.
    void ignore_ranges(bool ignore);
    /// Cancels through the flag once a part of a file has been sent.
    void cancel_on_part(std::atomic<bool>* flag) { cancel_on_part_ = flag; }
    /// The requests for parts of files, in order (not counted among requests()).
    [[nodiscard]] std::vector<HttpPartRequest> part_requests() const;
    /// The parts asked for of files whose name starts with the prefix ("GaiaSource_",
    /// "XpSampledMeanSpectrum_").
    [[nodiscard]] std::size_t part_requests_for(std::string_view prefix) const;
    /// A served file (compressed) by its URL; empty for none.
    [[nodiscard]] std::string served_file(const std::string& url) const;

    [[nodiscard]] std::size_t requests() const;
    /// The requests to the archive for sources and for spectra.
    [[nodiscard]] std::size_t tile_requests() const;
    [[nodiscard]] std::size_t spectrum_requests() const;
    /// The requests to a host.
    [[nodiscard]] std::size_t requests_to(std::string_view host) const;
    /// The requests to VizieR (any host) for sources and for spectra.
    [[nodiscard]] std::size_t vizier_tile_requests() const;
    [[nodiscard]] std::size_t vizier_spectrum_requests() const;
    /// The requests for sources that asked for FITS and for CSV.
    [[nodiscard]] std::size_t fits_requests() const;
    [[nodiscard]] std::size_t csv_requests() const;
    /// The source_id ranges asked for, in order (a request for several ranges adds them all).
    [[nodiscard]] std::vector<std::pair<std::int64_t, std::int64_t>> ranges() const;
    /// The sky tiles of order 6 that the requests for sources asked for, in order.
    [[nodiscard]] std::vector<std::int64_t> requested_tiles() const;
    [[nodiscard]] std::vector<HttpRequest> received() const;
    void reset_counts();

    [[nodiscard]] const std::vector<CatalogueSource>& sky() const noexcept { return sky_; }

    /// The spectrum given for a source with one; fake_spectrum unless set before the first
    /// request.
    std::function<SampledSpectrum(std::int64_t source_id)> spectrum_of = fake_spectrum;

    /// The answer to a request for sources, as the archive's CSV.
    [[nodiscard]] std::string tile_answer(const std::string& query) const;
    /// The answer to a request for sources, as the archive's FITS table.
    [[nodiscard]] std::string tile_table(const std::string& query) const;
    /// The answer to a request for spectra.
    [[nodiscard]] std::string spectrum_answer(const std::string& ids) const;
    /// VizieR's answer to a request (its form body) to its ASU interface.
    [[nodiscard]] std::string vizier_answer(const std::string& body) const;

  private:
    /// The sources of the answer to the query, in the archive's order.
    [[nodiscard]] std::vector<const CatalogueSource*>
    answer_sources(const std::string& query) const;
    [[nodiscard]] std::size_t requests_with_format(std::string_view format) const;
    /// Adds the source_id ranges of the query to those asked for.
    void keep_ranges(const std::string& query) const;
    /// Makes the files and their lists once (with mutex_ held).
    void make_files() const;

    std::vector<CatalogueSource> sky_;
    bool refuse_fits_ = false;
    std::size_t truncate_tables_ = 0;
    std::size_t row_limit_ = gaia_archive_row_limit;
    Mode mode_ = Mode::normal;
    std::size_t mode_from_ = 0;
    Mode later_mode_ = Mode::normal;
    Mode spectrum_mode_ = Mode::normal;
    std::map<std::string, Mode, std::less<>> host_modes_;
    std::map<std::string, Mode, std::less<>> host_spectrum_modes_;
    std::atomic<bool>* cancel_on_request_ = nullptr;
    std::size_t time_out_first_ = 0;
    std::size_t time_out_count_ = 0;
    mutable std::mutex mutex_;
    std::vector<HttpRequest> received_;
    std::vector<std::pair<std::int64_t, std::int64_t>> ranges_;
    bool files_ = false;
    bool damage_ = false;
    bool ignore_ranges_ = false;
    std::atomic<bool>* cancel_on_part_ = nullptr;
    mutable std::map<std::string, std::string, std::less<>> file_bodies_;
    std::vector<HttpPartRequest> parts_;
};

/// The sources of the sky in the cone at the epoch with G up to the limit, brightest first (equal
/// G by source_id): the answer a query must give, found by going through every source.
std::vector<std::int64_t> expected_ids(const std::vector<CatalogueSource>& sky,
                                       const ConeQuery& query);

} // namespace starbench::test
