// SPDX-License-Identifier: GPL-3.0-or-later

// Stars from the Gaia DR3 catalogue: the sources in a cone on the sky, brightest first, with
// positions, proper motions, G, BP and RP magnitudes and, on request, the sampled mean BP/RP
// spectrum. The plate solver and the spectrophotometric colour calibration take their stars
// from here.
//
// Two implementations stand behind one interface (StarCatalogue):
// - a local catalogue: a folder of sky tiles that the user fetched once on purpose
//   (download_catalogue for the whole sky or a region, 'starbench-cli catalogue download';
//   build_local_catalogue) and uses offline afterwards; nothing in it is ever deleted to make
//   room;
// - the public services that serve Gaia DR3 over HTTPS, asked in a fixed order (a chain): the
//   Gaia archive of ESA first (TAP with ADQL for the sources, DataLink for the spectra), then the
//   files of the whole release that ESA publishes for bulk download (cdn.gea.esac.esa.int, read
//   as they arrive and kept only in the form the catalogue stores), then VizieR at the CDS in
//   Strasbourg and its mirrors (the ASU interface, tables I/355/gaiadr3 and I/355/xpsample), each
//   with short time limits; what they return is kept in a cache folder of the same format, so
//   that a field is fetched once. The first service that answers wins; one that could not answer
//   is left out for the rest of the query or download and, in the running program, for
//   catalogue_service_rest afterwards. Every service gives the same stars in the same form; the
//   values of VizieR, written with fewer digits, can differ in the last ones
//   (docs/developer/star-catalogue-services.md).
// open_star_catalogue combines them: tiles of the local catalogue that reach the magnitude limit
// win, then the cache, then the services; when neither can give a tile the error says what to
// do, and when every service fails it names each with its reason.
//
// The engine does not speak HTTPS itself. A transport (HttpTransport) sends the requests: the
// graphical program gives one made with Qt Network, the command line uses the curl program of
// the system (curl_transport), Python one made with its own urllib. Tests give recorded
// responses. Requests carry a user agent that names Starbench and its version, nothing else; they
// are sent one at a time.
//
// Data: Gaia Collaboration, Vallenari et al., "Gaia Data Release 3. Summary of the content and
// survey properties", A&A 674, A1 (2023); the spectra: De Angeli et al., "Gaia Data Release 3.
// Processing and validation of BP/RP low-resolution spectral data", A&A 674, A2 (2023), and
// Montegriffo et al., "Gaia Data Release 3. External calibration of BP/RP low-resolution
// spectroscopic data", A&A 674, A3 (2023). The data are ESA/Gaia/DPAC's, under CC BY-NC 3.0 IGO
// (see README.md for the acknowledgement, and for that of VizieR, which serves them too).
//
// The same catalogue also fetches the cutouts of all-sky surveys that a process compares an image
// with (survey_cutout, starbench/sky_survey.h): through the same transport, into a folder of the
// same cache, under the same switch for online queries and the same question before the first
// request.

#pragma once

#include <starbench/world_coordinates.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The epoch of Gaia DR3 positions, a Julian year (TCB).
inline constexpr double gaia_dr3_epoch = 2016.0;

/// One source of the catalogue as Gaia DR3 gives it. Values that the catalogue does not have are
/// NaN.
struct CatalogueSource {
    /// The Gaia DR3 source_id.
    std::int64_t source_id = 0;
    /// Barycentric ICRS position at gaia_dr3_epoch, degrees.
    SkyPosition position;
    /// Parallax in milliarcseconds.
    float parallax = std::numeric_limits<float>::quiet_NaN();
    /// Proper motion in milliarcseconds per year: in right ascension times the cosine of the
    /// declination (pmra), and in declination (pmdec). NaN for sources with a two-parameter
    /// solution, which have none.
    float pm_ra = std::numeric_limits<float>::quiet_NaN();
    float pm_dec = std::numeric_limits<float>::quiet_NaN();
    /// Mean magnitudes in G, BP and RP (Vega system).
    float g = std::numeric_limits<float>::quiet_NaN();
    float bp = std::numeric_limits<float>::quiet_NaN();
    float rp = std::numeric_limits<float>::quiet_NaN();
    /// Whether Gaia DR3 publishes a sampled mean BP/RP spectrum for the source (has_xp_sampled).
    bool has_spectrum = false;
};

/// The position of a source at another epoch (a Julian year), moved along its proper motion on
/// the sphere: the unit vector plus the proper-motion vector times the time, normalised. Parallax
/// and radial motion are left out; over decades they move no star by more than a few
/// milliarcseconds, except the very nearest. A source without proper motion stays where it is.
[[nodiscard]] SkyPosition position_at_epoch(const CatalogueSource& source, double epoch);

/// The externally calibrated sampled mean BP/RP spectrum of Gaia DR3: flux on a fixed grid of
/// 343 wavelengths from 336 to 1020 nm in steps of 2 nm, in W m^-2 nm^-1. The archive publishes
/// it for sources brighter than G = 15 that have a mean BP/RP spectrum (has_xp_sampled).
struct SampledSpectrum {
    static constexpr std::size_t samples = 343;
    static constexpr double first_wavelength = 336.0;
    static constexpr double wavelength_step = 2.0;

    /// The wavelength of a sample in nm.
    [[nodiscard]] static constexpr double wavelength(std::size_t index) noexcept {
        return first_wavelength + wavelength_step * static_cast<double>(index);
    }

    std::array<float, samples> flux{};
    std::array<float, samples> flux_error{};

    friend bool operator==(const SampledSpectrum&, const SampledSpectrum&) = default;
};

struct CatalogueStar;

/// What to ask the catalogue for.
struct ConeQuery {
    /// The centre of the cone (ICRS, degrees).
    SkyPosition centre;
    /// The radius of the cone in degrees, above 0 and at most 90.
    double radius = 0.0;
    /// Sources with G up to this magnitude.
    double magnitude_limit = 0.0;
    /// At most this many, the brightest; 0 for all.
    std::size_t max_sources = 0;
    /// The epoch (Julian year) to which positions are moved before they are tested against the
    /// cone and returned, such as observation_epoch() of an image; none keeps gaia_dr3_epoch.
    std::optional<double> epoch;
    /// Whether the sampled spectra of the sources that have one are wanted.
    bool spectra = false;
    /// Which sources of the cone the answer may hold; empty for all. Sources it turns down are
    /// left out before max_sources counts, and no spectrum is asked for them, so that a caller
    /// that needs only some (those inside an image, with a spectrum) gets the brightest of these.
    /// It sees each source with its position at the epoch, and must not depend on anything else.
    std::function<bool(const CatalogueStar& star)> accept;
    /// Answer from what is stored (the local catalogue and the cache) and send nothing: where the
    /// stored sky tiles do not reach the magnitude limit, the answer goes as deep as all of them
    /// do instead of asking the archive or failing, and complete_through says how deep that is
    /// (minus infinity, without stars, when a tile of the cone is not stored at all). Spectra are
    /// those stored. A catalogue that holds everything it answers (one in memory) answers as
    /// always.
    bool stored_only = false;
};

/// A source in the answer to a query.
struct CatalogueStar {
    CatalogueSource source;
    /// The position at the epoch of the query.
    SkyPosition position;
    /// The angular distance from the centre of the cone, degrees.
    double distance = 0.0;
    /// The sampled spectrum, when the query asked for spectra and the source has one.
    std::shared_ptr<const SampledSpectrum> spectrum;
};

/// The answer to a query.
struct ConeResult {
    /// The sources in the cone with G up to complete_through, brightest first (equal G by
    /// source_id), at most max_sources.
    std::vector<CatalogueStar> stars;
    /// Every source of the cone with G up to this magnitude is among stars or fainter than the
    /// last of them. It is the magnitude limit of the query unless the answer was determined by
    /// brighter stars in a dense field, whose tiles are then stored less far, or 1/4096 of a sky
    /// tile alone holds more sources than the archive returns rows
    /// (docs/procedures/star_catalogue.md), or a query of ConeQuery::stored_only finds the stored
    /// tiles shallower.
    double complete_through = 0.0;
    /// Tiles taken from the local catalogue, from the cache, and fetched online.
    std::size_t local_tiles = 0;
    std::size_t cached_tiles = 0;
    std::size_t fetched_tiles = 0;
    /// Requests answered by the online services.
    std::size_t requests = 0;
};

/// A query that cannot be answered, with a message for the user that says why and what to do.
class CatalogueError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// A request that got no complete answer within the time limits, or one that ended before its
/// end (a table with fewer bytes than its rows take). The catalogue sends such a request to the
/// next service of the chain.
class CatalogueTimeout : public CatalogueError {
  public:
    using CatalogueError::CatalogueError;
};

/// A service answered with a fault of its own (an HTTP status of 500 or above), or no service of
/// the chain could answer for such reasons (no answer in time, no connection): nothing is wrong
/// with the request, and the same request may be answered later.
class CatalogueServiceError : public CatalogueError {
  public:
    using CatalogueError::CatalogueError;
};

/// The query was cancelled.
class CatalogueCancelled : public CatalogueError {
  public:
    CatalogueCancelled() : CatalogueError("the catalogue query was cancelled") {}
};

/// An HTTP request: a POST of a form (application/x-www-form-urlencoded), as the TAP and
/// DataLink services of the archive and the ASU interface of VizieR take their parameters. Parts
/// of files are fetched with HttpPartRequest.
struct HttpRequest {
    std::string url;
    std::string body;
    std::string content_type = "application/x-www-form-urlencoded";
    /// The longest the connection to the host may take; 0 for the transport's own limit.
    std::chrono::milliseconds connect_limit{0};
    /// The longest the answer may keep silent: from the request to its first byte, and between
    /// bytes; 0 for the transport's own limit. A service that hangs fails after this.
    std::chrono::milliseconds silence_limit{0};
    /// The longest the whole request may take; 0 for the transport's own limit.
    std::chrono::milliseconds time_limit{0};
};

/// A request for a part of a file: GET of the URL with the header "Range: bytes=first-last",
/// last = first + length - 1 (RFC 9110, 14.1.2), as the bulk files of Gaia DR3 are read.
struct HttpPartRequest {
    std::string url;
    std::uint64_t first = 0;
    /// The bytes asked for, at least 1.
    std::uint64_t length = 1;
    /// The limits, as those of HttpRequest.
    std::chrono::milliseconds connect_limit{0};
    std::chrono::milliseconds silence_limit{0};
    std::chrono::milliseconds time_limit{0};
};

/// The response to a request: its status and body. A response with a status other than 200 is
/// still a response (the archive explains errors in the body).
struct HttpResponse {
    int status = 0;
    std::string content_type;
    std::string body;
};

/// The response to a request for a part of a file: as HttpResponse, and for HTTP 206 the length
/// of the whole file, as the header Content-Range says it ("bytes 0-99/1234" gives 1234); none
/// otherwise.
struct HttpPartResponse {
    int status = 0;
    std::string content_type;
    std::string body;
    std::optional<std::uint64_t> file_size;
};

/// How much of an answer has arrived: the bytes of its body received so far, and its length when
/// the server said it (it need not: an answer that is produced while it is sent has none).
struct TransferProgress {
    std::uint64_t received = 0;
    std::optional<std::uint64_t> total;
};

/// The most rows the Gaia archive returns to one synchronous query of an anonymous user: 50000,
/// as the archive's own description of its limits for anonymous use states, and as its answers
/// show, which end after that many rows. Neither a FITS nor a CSV answer says that it was cut
/// there (a VOTable answer does, with QUERY_STATUS OVERFLOW), so a request for sources asks for
/// at most this many rows and takes an answer of this many as cut.
inline constexpr std::size_t gaia_archive_row_limit = 50000;

/// Sends requests. Implementations must send the user agent catalogue_user_agent() and nothing
/// that identifies the user or the computer, must follow no redirection to another host, and
/// must give up after a time limit of their own, or after the limits of the request where it
/// sets them (HttpRequest::connect_limit, silence_limit and time_limit). A transport that hands
/// the request to a function of the user, as Python's does, can do less: the function gets the
/// longer of connect_limit and silence_limit as one limit, or no limits if it takes none, and
/// cancel is seen once it has returned or raised.
class HttpTransport {
  public:
    virtual ~HttpTransport() = default;

    /// The most rows the archive returns to one query sent through this transport.
    [[nodiscard]] virtual std::size_t row_limit() const { return gaia_archive_row_limit; }

    /// Sends the request and waits for the response. Throws CatalogueTimeout when no complete
    /// answer arrives within the time limits, CatalogueError when none arrives for another reason
    /// (no network, the host not found), with a message that says so and names the host, and
    /// CatalogueCancelled soon after cancel is set while it waits.
    [[nodiscard]] virtual HttpResponse post(const HttpRequest& request,
                                            const std::atomic<bool>* cancel) = 0;

    /// As post, and tells received how much of the answer has arrived while it arrives (from the
    /// thread that sends the request). This one does so once, when the whole answer is there;
    /// a transport that sees the answer arrive does so as it arrives.
    [[nodiscard]] virtual HttpResponse
    post_reporting(const HttpRequest& request, const std::atomic<bool>* cancel,
                   const std::function<void(const TransferProgress&)>& received) {
        HttpResponse response = post(request, cancel);
        if (received) {
            received({response.body.size(), response.body.size()});
        }
        return response;
    }

    /// Whether get_part works with this transport. The bulk files of Gaia DR3 are read with it,
    /// and only through a transport that can.
    [[nodiscard]] virtual bool fetches_files() const { return false; }

    /// Fetches a part of a file, telling received how much of it has arrived as post_reporting
    /// does. The answer is HTTP 206 with the bytes asked for (fewer at the end of the file) and
    /// file_size set, or HTTP 200 with the whole file where a server sends that; a transport
    /// stops an answer longer than the part (a server that ignored the range) and throws
    /// CatalogueError. Throws as post. This one throws CatalogueError: it cannot.
    [[nodiscard]] virtual HttpPartResponse
    get_part(const HttpPartRequest& request, const std::atomic<bool>* cancel,
             const std::function<void(const TransferProgress&)>& received);

    /// Sends a GET of the request's URL (its body and content type are not used) and waits for
    /// the response, as the cutout service of the CDS takes its parameters
    /// (starbench/sky_survey.h). Throws as post. This one throws CatalogueError: it cannot.
    [[nodiscard]] virtual HttpResponse get(const HttpRequest& request,
                                           const std::atomic<bool>* cancel);
};

/// "Starbench/<version>": the user agent of every request.
[[nodiscard]] std::string catalogue_user_agent();

/// The curl program that curl_transport uses: the one the environment variable STARBENCH_CURL
/// names, else "curl" on PATH (Windows 10 and later, macOS and most Linux systems have it).
/// Nothing when there is none.
[[nodiscard]] std::optional<std::filesystem::path> find_curl_program();

/// A transport that runs the curl program (an absolute path; empty for find_curl_program) for
/// each request: the transport of the command-line program. Throws CatalogueError when there is
/// no curl program.
[[nodiscard]] std::shared_ptr<HttpTransport> curl_transport(std::filesystem::path program = {});

/// What is about to be sent to the online services, for the question whether that may happen.
struct OnlineQueryNotice {
    /// The cone of the query (the only thing the requests reveal, as the sky tiles around it).
    SkyPosition centre;
    double radius = 0.0;
    /// The tiles that are missing locally.
    std::size_t tiles = 0;
    /// The host the requests go to first: that of the Gaia archive of ESA.
    std::string host;
    /// Every host the requests may go to, in the order of the chain: the Gaia archive, the files
    /// of Gaia DR3 for bulk download, then VizieR at the CDS and its mirrors, each asked only when
    /// those before it cannot answer.
    std::vector<std::string> hosts;
    /// The host of the files of Gaia DR3 for bulk download among them (empty when the transport
    /// cannot read files): a first request there for a new region of the sky can download
    /// hundreds of megabytes.
    std::string bulk_host;
    /// For a cutout of an all-sky survey (StarCatalogue::survey_cutout): the survey's name, such
    /// as "the H-alpha all-sky map of Finkbeiner (2003)", and the width and height of the field
    /// in degrees, which with centre is what the request sends; host and hosts are then those of
    /// the cutout service. Empty for a query for stars.
    std::string survey;
    double width = 0.0;
    double height = 0.0;
};

/// The files of Gaia DR3 for bulk download that a request is about to read (the sources or the
/// sampled spectra of a region of the sky), for the question whether that may happen.
struct BulkDownloadNotice {
    /// Whether the files hold sampled spectra; else sources.
    bool spectra = false;
    /// The names of the files, such as "XpSampledMeanSpectrum_000000-003111.csv.gz", and their
    /// bytes together.
    std::vector<std::string> files;
    std::uint64_t bytes = 0;
    /// Where they come from: cdn.gea.esac.esa.int.
    std::string host;
};

/// Unless the user chooses another: files of Gaia DR3 that take more than 500 MB together are
/// read only when asked for. One file of the sampled spectra takes 13 to 77 MB, one of the
/// sources about 210 to 235 MB, so that a field far from the Milky Way, whose sources lie in one
/// or two files, passes, and a request that would read many of them is asked about.
inline constexpr std::uint64_t default_bulk_ask_above = 500'000'000;

/// When the catalogue may read files of Gaia DR3 for bulk download (see star_catalogue.h, the
/// chain): files that take at most ask_above bytes together are read; more only where ask
/// answers true. Without ask the files are left out then, and the next service is asked.
struct BulkFilePolicy {
    std::uint64_t ask_above = default_bulk_ask_above;
    std::function<bool(const BulkDownloadNotice&)> ask;
};

/// How long a service of the chain that could not answer is left out in the running program
/// after the query or download in which it failed: later queries ask the others first, and the
/// one left out only when every other fails too. The query or download in which it failed
/// leaves it out to its end.
inline constexpr std::chrono::minutes catalogue_service_rest{10};

/// Where a query is, in figures: for a progress display and a summary of what the query did.
struct CatalogueProgress {
    enum class Step {
        /// The tiles of the cone were looked up in the local catalogue and the cache.
        stored,
        /// Sources are being fetched online.
        stars,
        /// Sampled spectra are being fetched online.
        spectra,
        /// The query has its answer.
        answered,
    };
    Step step = Step::stored;
    /// The magnitude limit of the query (G).
    double magnitude_limit = 0.0;
    /// The sky tiles of the cone, and of them those the local catalogue and the cache gave
    /// complete enough.
    std::size_t tiles = 0;
    std::size_t local_tiles = 0;
    std::size_t cached_tiles = 0;
    /// Tiles to fetch from the archive and those fetched so far.
    std::size_t tiles_to_fetch = 0;
    std::size_t tiles_fetched = 0;
    /// Sources received from the archive so far.
    std::size_t sources = 0;
    /// Spectra wanted, those the local catalogue and the cache had, those to fetch and those
    /// fetched so far.
    std::size_t spectra = 0;
    std::size_t stored_spectra = 0;
    std::size_t spectra_to_fetch = 0;
    std::size_t spectra_fetched = 0;
    /// The request under way in this step (from 1) and the requests the step sends; 0 before
    /// the first.
    std::size_t request = 0;
    std::size_t requests = 0;
    /// Requests answered in the whole query, the bytes of their answers, and the requests sent
    /// again, to the next service of the chain, after one could not answer them.
    std::size_t requests_sent = 0;
    std::uint64_t bytes = 0;
    std::size_t retries = 0;
    /// How much of the answer to the request under way has arrived. While a file of Gaia DR3
    /// for bulk download is read, how much of that file.
    TransferProgress answer;
    /// While files of Gaia DR3 for bulk download are read: the name of the file under way, the
    /// file (from 1) and the files of the request, and the bytes of them all; empty and 0
    /// otherwise.
    std::string bulk_file;
    std::size_t bulk_file_number = 0;
    std::size_t bulk_files = 0;
    std::uint64_t bulk_bytes = 0;
    /// With answered: the sources of the answer.
    std::size_t answer_sources = 0;
    /// Set by download_catalogue: the seconds since the download began, and the seconds the
    /// requests of the step under way are expected to take still, from the time its requests
    /// took so far; none until ten of them have been answered.
    double elapsed = 0.0;
    std::optional<double> remaining;
};

/// Called while a query runs, from the thread that runs it.
struct QueryControl {
    /// Stops the query when another thread sets it; may be null.
    const std::atomic<bool>* cancel = nullptr;
    /// Receives a line for each request before it is sent, such as "Asking for the stars of 4
    /// sky tiles down to G = 11.3 (request 2 of 9; 6 of 40 sky tiles fetched, 812 stars so far)",
    /// and lines that say which service answered and which were left out and why; may be empty.
    std::function<void(std::string_view message)> progress;
    /// Receives the figures: once the stored tiles are known, before and after each request,
    /// while an answer arrives as the transport reports it, and with the answer; may be empty.
    std::function<void(const CatalogueProgress& figures)> figures;
};

struct SurveyCutoutRequest;
struct SurveyCutout;

/// A source of stars.
class StarCatalogue {
  public:
    virtual ~StarCatalogue() = default;

    /// The sources in the cone. Throws CatalogueError (with what to do) when the catalogue cannot
    /// answer, std::invalid_argument for a query outside the ranges of ConeQuery, and
    /// CatalogueCancelled.
    [[nodiscard]] virtual ConeResult query(const ConeQuery& query,
                                           const QueryControl& control = {}) const = 0;

    /// The cutout of an all-sky survey on a grid (starbench/sky_survey.h): from the cache folder
    /// of the settings where it holds it, else asked online through the transport of the
    /// settings, after permit_online, and kept in the cache. Throws CatalogueError with what to
    /// do where it cannot (online queries off, not allowed, no answer), and CatalogueCancelled.
    /// This one throws CatalogueError: a catalogue of stars only.
    [[nodiscard]] virtual SurveyCutout survey_cutout(const SurveyCutoutRequest& request,
                                                     const QueryControl& control = {}) const;

    /// What the catalogue can say of itself, so that a result solved against it is known to be
    /// made again when it changes (preprocessing_journal.h): its source and release, and for a
    /// local catalogue a digest of the names, sizes and times of change of its files; empty where
    /// it can say nothing (this one).
    [[nodiscard]] virtual std::string identity() const;
};

/// The answer of query_as_deep_as_stored.
struct StoredDepthAnswer {
    ConeResult result;
    /// Why the stars end above the limit asked for: the reason the catalogue gave for not
    /// reaching it (offline and stored only so deep, an online query not allowed or failed);
    /// empty when the query was answered as asked.
    std::string shortfall;
};

/// For limits a process chooses itself ("automatic"), which ask for more stars than it needs:
/// the answer to query, or, where the catalogue cannot reach its limit (a CatalogueError other
/// than CatalogueCancelled), the answer of the stored sky tiles alone (ConeQuery::stored_only),
/// as deep as they go, with the reason in shortfall. Throws the first error again when the
/// stored tiles hold no star of the cone.
[[nodiscard]] StoredDepthAnswer query_as_deep_as_stored(const StarCatalogue& catalogue,
                                                        const ConeQuery& query,
                                                        const QueryControl& control = {});

/// The cache of the archive's answers unless the user chooses less or more: 2 GiB.
inline constexpr std::uint64_t default_catalogue_cache_budget = std::uint64_t{2} << 30;

/// Where the archive's answers come from and where they are kept.
struct CatalogueSettings {
    /// A local catalogue (download_catalogue, build_local_catalogue); empty for none. It is only
    /// read.
    std::filesystem::path local_folder;
    /// The cache of the archive's answers; empty to keep them only for the query. The same
    /// folder as the local catalogue is never trimmed, so that nothing downloaded is lost.
    std::filesystem::path cache_folder;
    /// The cache holds at most this many bytes; beyond it, the tiles used longest ago go.
    std::uint64_t cache_budget = default_catalogue_cache_budget;
    /// Sends requests to the archive; null when online queries are off.
    std::shared_ptr<HttpTransport> transport;
    /// Asked once per query, before the first request, whether it may be sent; empty to allow
    /// it. A query that is not allowed fails with a CatalogueError that says so.
    std::function<bool(const OnlineQueryNotice&)> permit_online;
    /// When the files of Gaia DR3 for bulk download may be read.
    BulkFilePolicy bulk_files;
};

/// A local catalogue: answers what its tiles cover, and fails with a CatalogueError that says
/// what is missing otherwise. Throws CatalogueError if the folder holds a catalogue of another
/// format.
[[nodiscard]] std::unique_ptr<StarCatalogue> open_local_catalogue(std::filesystem::path folder);

/// The archive with its cache (settings without a local folder), or the local catalogue and the
/// archive together.
[[nodiscard]] std::unique_ptr<StarCatalogue> open_star_catalogue(CatalogueSettings settings);

/// What build_local_catalogue fetches.
struct CatalogueBuildRequest {
    SkyPosition centre;
    /// Degrees, above 0 and at most 90 (the whole sky is not offered: about 1.8 billion sources).
    double radius = 0.0;
    double magnitude_limit = 0.0;
    /// Also the sampled spectra of the sources up to spectra_limit that have one.
    bool spectra = false;
    double spectra_limit = 15.0;
};

/// What build_local_catalogue did.
struct CatalogueBuildReport {
    /// Tiles of the region; those that were fetched, those already complete in the folder, and
    /// those copied from the cache.
    std::size_t tiles = 0;
    std::size_t fetched_tiles = 0;
    std::size_t kept_tiles = 0;
    std::size_t copied_tiles = 0;
    /// Spectra fetched, and requests sent.
    std::size_t spectra = 0;
    std::size_t requests = 0;
    /// The faintest magnitude to which every tile of the region is complete (below the limit
    /// only where 1/4096 of a tile holds more sources than the archive returns rows).
    double complete_through = 0.0;
};

/// Builds or extends a local catalogue in a folder (created if needed): fetches every sky tile
/// that touches the cone and is not yet complete to the magnitude limit there, and with spectra
/// the spectra it lacks, through the transport; tiles that the cache folder (may be empty) holds
/// complete enough are copied instead. Throws CatalogueError and CatalogueCancelled; what was
/// stored before a failure stays.
CatalogueBuildReport build_local_catalogue(const std::filesystem::path& folder,
                                           const CatalogueBuildRequest& request,
                                           HttpTransport& transport,
                                           const std::filesystem::path& cache_folder = {},
                                           const QueryControl& control = {});

// --- Downloading the catalogue -------------------------------------------------------------------
//
// download_catalogue fills a local catalogue with the stars of the whole sky or of a region down
// to a magnitude, for use without a network, and plan_catalogue_download says beforehand, without
// sending anything, what that takes. A download may be stopped at any time: each sky tile is
// stored as soon as its request is answered, and a download started again finds what is stored
// and asks only for the rest. It is polite to the archive: one request at a time, a pause after
// each, a longer pause after an answer that reports a fault of the archive's own service, and a
// stop after several of those in a row.

/// The pause after each answer of a download, before its next request. Requests go one at a time,
/// so a download never has more than one query running at the archive, and each answer takes the
/// archive seconds to compose; the pause leaves it a gap after every answer, however quick, and
/// keeps the small requests for spectra (50 stars each) to at most one a second. A longer pause
/// would not lighten the archive's load, which one request at a time bounds already, and would
/// slow the hundreds of requests for the spectra of a region.
inline constexpr std::chrono::milliseconds catalogue_download_pause{1000};
/// The pause after a request that no service answered, for a fault of its own or in time, before
/// the same request is sent again.
inline constexpr std::chrono::milliseconds catalogue_download_error_pause{60'000};
/// A download stops after this many such failures in a row.
inline constexpr int catalogue_download_error_limit = 3;
/// The faintest magnitude of a download of the whole sky: about 63 million stars and 3.3 GB.
/// Further down the size grows about fourfold every two magnitudes, and in the densest parts of
/// the Milky Way a single sky tile soon holds more stars than one request returns.
inline constexpr double whole_sky_faintest_limit = 16.0;
/// The most spectra a download of a region fetches: those of the brightest stars that have one.
inline constexpr std::size_t catalogue_download_most_spectra = 20000;

/// What download_catalogue fetches.
struct CatalogueDownloadRequest {
    /// The whole sky, or the cone of centre and radius.
    bool whole_sky = false;
    SkyPosition centre;
    /// Degrees, above 0 and at most 90.
    double radius = 0.0;
    /// The faintest G; at most whole_sky_faintest_limit for the whole sky.
    double magnitude_limit = 0.0;
    /// The sampled spectra of the stars that have one, down to spectra_limit (and the magnitude
    /// limit), at most most_spectra of them, the brightest. For a region only: for the whole sky
    /// they would be tens of millions.
    bool spectra = false;
    double spectra_limit = 15.0;
    std::size_t most_spectra = catalogue_download_most_spectra;
};

/// What a download takes, found before anything is sent. Figures marked as estimated come from
/// the number of stars of the whole sky by magnitude and a rough model of how their density
/// varies with galactic latitude and longitude (src/catalogue/sky_density.h).
struct CatalogueDownloadPlan {
    /// The sky tiles of the region; of them those the folder holds down to the limit or further,
    /// those the cache holds so (copied without a request), and those to fetch.
    std::size_t tiles = 0;
    std::size_t stored_tiles = 0;
    std::size_t cached_tiles = 0;
    std::size_t missing_tiles = 0;
    /// The requests for the missing tiles, grouped as they will be sent first, each expected to
    /// bring at most four fifths of the archive's row limit (gaia_archive_row_limit). A request
    /// whose answer reaches the limit, in a field denser than estimated, is split and its tiles
    /// are asked for again, a single tile in parts, so this is the least number of requests.
    std::size_t requests = 0;
    /// Estimated: the stars of the missing tiles, and of the whole region.
    double missing_stars = 0.0;
    double region_stars = 0.0;
    /// Estimated: the bytes the files of the missing tiles will take (64 bytes per tile and 52
    /// per star, as catalogue_size counts them).
    std::uint64_t missing_bytes = 0;
    /// The bytes of the folder now.
    std::uint64_t folder_bytes = 0;
    /// With spectra: the faintest G of the stars whose spectra are wanted (below spectra_limit
    /// where most_spectra stops them); how many are wanted, how many the folder or the cache has,
    /// how many are to be fetched, in how many requests, and the bytes they will take. Exact
    /// where the tiles are stored; for missing tiles estimated as though every star down to the
    /// spectra limit had a spectrum, which most of them do.
    double spectra_through = 0.0;
    std::size_t spectra = 0;
    std::size_t stored_spectra = 0;
    std::size_t missing_spectra = 0;
    std::size_t spectrum_requests = 0;
    std::uint64_t spectra_bytes = 0;
    bool spectra_estimated = false;
    /// With spectra to fetch, estimated: the files of Gaia DR3 for bulk download that hold them,
    /// which the download reads first (they hold every spectrum of their region), and their
    /// bytes. The files are cut by the number of all sources, about 534000 a file, so a file
    /// reaches beyond a small region; the run says the real figures before it reads them.
    std::size_t spectrum_files = 0;
    std::uint64_t spectrum_file_bytes = 0;
    /// The least time the pauses between the requests take, in seconds.
    double pause_seconds = 0.0;
};

/// Says what download_catalogue would do with the folder and the cache folder (may be empty), from
/// the files there and the estimates of the plan; sends nothing. Throws std::invalid_argument for
/// a request out of range, with the reason and the size for spectra of the whole sky, and
/// CatalogueError for a folder of another format.
[[nodiscard]] CatalogueDownloadPlan
plan_catalogue_download(const std::filesystem::path& folder,
                        const CatalogueDownloadRequest& request,
                        const std::filesystem::path& cache_folder = {});

/// How a download is controlled: QueryControl's cancel flag, messages and figures (with the
/// elapsed time and an estimate of the remaining one), and how it waits and tells the time.
struct CatalogueDownloadControl : QueryControl {
    /// Waits the pauses between requests; empty to sleep, returning early when cancel is set.
    /// Tests give one that only records the pause.
    std::function<void(std::chrono::milliseconds pause)> wait;
    /// The clock of the elapsed time; empty for std::chrono::steady_clock.
    std::function<std::chrono::steady_clock::time_point()> clock;
    /// When the files of Gaia DR3 for bulk download may be read.
    BulkFilePolicy bulk_files;
};

/// What download_catalogue did.
struct CatalogueDownloadReport {
    /// The tiles of the region; those already stored down to the limit, copied from the cache,
    /// and fetched.
    std::size_t tiles = 0;
    std::size_t stored_tiles = 0;
    std::size_t copied_tiles = 0;
    std::size_t fetched_tiles = 0;
    /// Spectra fetched and copied from the cache.
    std::size_t spectra = 0;
    std::size_t copied_spectra = 0;
    /// Requests answered, the bytes of their answers, and the times that no service of the chain
    /// could answer a request (for a fault of its own or in time), after which it was sent again.
    std::size_t requests = 0;
    std::uint64_t bytes = 0;
    std::size_t service_errors = 0;
    /// The faintest magnitude to which every tile of the region is complete (below the limit only
    /// where 1/4096 of a tile holds more sources than the archive returns rows).
    double complete_through = 0.0;
};

/// Downloads the stars of the request into a local catalogue folder (created if needed): every
/// tile of the region that the folder does not hold down to the limit or further, copied from the
/// cache folder (may be empty) where that holds it so, else fetched through the transport in
/// grouped requests; then, with spectra, the spectra the folder lacks. Each tile and each part of
/// the spectra is stored as its answer comes, so that a cancellation, a failure or a closed
/// program loses at most the request under way. Throws std::invalid_argument as
/// plan_catalogue_download does, CatalogueCancelled, and CatalogueError (what was stored stays).
CatalogueDownloadReport download_catalogue(const std::filesystem::path& folder,
                                           const CatalogueDownloadRequest& request,
                                           HttpTransport& transport,
                                           const std::filesystem::path& cache_folder = {},
                                           const CatalogueDownloadControl& control = {});

/// The folder of the downloaded catalogue unless the user chooses another: "catalogue" in the
/// user's local data folder of Starbench, which the graphical program uses too (Qt's
/// AppLocalDataLocation): $XDG_DATA_HOME/Starbench/Starbench (or ~/.local/share/Starbench/
/// Starbench) on Linux, ~/Library/Application Support/Starbench/Starbench on macOS,
/// %LOCALAPPDATA%\Starbench\Starbench on Windows (not the roaming folder: the data are large).
/// Empty when that location cannot be determined.
[[nodiscard]] std::filesystem::path standard_local_catalogue_folder();

/// What a local catalogue or a cache holds.
struct CatalogueCoverage {
    std::size_t tiles = 0;
    /// The area of its tiles in square degrees.
    double area = 0.0;
    /// The smallest and the largest magnitude to which its tiles are complete (0 without tiles).
    double faintest_common = 0.0;
    double faintest = 0.0;
    std::size_t sources = 0;
    std::size_t spectra = 0;
    std::uint64_t bytes = 0;
    /// The HEALPix order of its tiles and their indices, ascending.
    int order = 0;
    std::vector<std::int64_t> tile_indices;
};

/// Describes a catalogue folder. A folder that does not exist or holds nothing describes as
/// empty. Throws CatalogueError for a folder of another format.
[[nodiscard]] CatalogueCoverage describe_catalogue(const std::filesystem::path& folder);

/// The magnitude to which a catalogue folder covers a cone completely; nothing when a tile of
/// the cone is missing.
[[nodiscard]] std::optional<double> catalogue_coverage_of(const std::filesystem::path& folder,
                                                          const SkyPosition& centre, double radius);

/// Bytes in the tiles of a catalogue folder.
[[nodiscard]] std::uint64_t catalogue_size(const std::filesystem::path& folder);

/// Deletes the tiles of a catalogue folder (the folder stays). Only files of the catalogue
/// format are deleted; other files are left alone. Throws CatalogueError if a file cannot be
/// deleted.
void clear_catalogue(const std::filesystem::path& folder);

/// The cache folder of the archive's answers unless the user chooses another: "catalogue" next
/// to the history folder in the user's cache location (on Linux $XDG_CACHE_HOME, else
/// ~/.cache, then Starbench/Starbench; on macOS ~/Library/Caches/Starbench/Starbench; on Windows
/// %LOCALAPPDATA%\Starbench\Starbench\cache). Empty when that location cannot be determined.
[[nodiscard]] std::filesystem::path standard_catalogue_cache_folder();

} // namespace starbench
