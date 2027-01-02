// SPDX-License-Identifier: GPL-3.0-or-later

// Answering cone queries from sky tiles (starbench/star_catalogue.h): which tiles a cone needs,
// where each comes from (the local catalogue, the cache, the online services), and the sources of
// the cone, brightest first.
//
// A tile is complete through a magnitude: it holds every source of its sky area up to that G. A
// request to the archive asks for the sources of one or more whole tiles up to the query's limit,
// brightest first, at most the archive's row limit of them (HttpTransport::row_limit). The tiles
// are grouped in their nested order so that each request is expected to bring four fifths of
// that limit by a rough model of the sky's density (sky_density.h); a group may hold tiles that
// do not follow each other, as several ranges of source_id. When the archive returns as many rows
// as the limit, the tiles are complete only through the G of the last row (minus the smallest
// step, since sources of exactly that G may have been cut); their numbers of sources down to that
// G, scaled to the limit by the count by magnitude, then group the tiles anew into smaller
// requests, which are sent in a further round, until no request of several tiles reaches the
// limit. A single tile that still reaches it is complete through its last row for the time being
// and is asked for in parts in the next round: ranges of its source_id made of whole HEALPix pixels
// of order 12, grouped by the sources each pixel had in the answer (split_range). A part that
// reaches the limit is split again; the tile is stored anew once every part is there. Only where a
// single pixel of order 12 reaches the limit does the tile stay complete through a brighter G. No
// further round is sent once the answer is determined without it. The answer is complete through
// the least complete of its tiles, and holds only sources up to that magnitude, so that "the N
// brightest" are always the N brightest. A query of the stored tiles alone (ConeQuery::stored_only)
// ends there, as deep as the least complete of them goes.
//
// Each tile and each part of the spectra is stored as soon as its request is answered, so that a
// query that fails or is cancelled half-way keeps what it fetched and the next one asks only for
// the rest. Every request goes along the chain of services (service_chain.h): to the Gaia archive
// first, then to the files of Gaia DR3 for bulk download, and to VizieR at the CDS and its mirrors
// when those before cannot answer (no answer within the time limits, no connection, a fault of
// the service, an answer cut off or not in the expected form). VizieR is asked for one tile per
// request (vizier.h); the parts of its answer are taken as the archive's answers to single tiles.
// The files (gaia_bulk.h) hold whole regions: a request for tiles reads the files that hold them,
// and keeps besides every other tile that lies wholly in what it read, down to the same limit
// (stored in the cache, or in the folder of a download), so that the requests after it and the
// fields around it need nothing more; a request for spectra reads the files of its stars, keeps
// every spectrum in them, and answers for every star still wanted that lies in them. Nothing is
// stored from a file before its end and its checksum have been checked. A service that could not
// answer is left out for the rest of the query or download, and asked last for
// catalogue_service_rest afterwards; the messages say which service answered and which were left
// out and why. A request that no service could answer fails with each service's reason, and says
// which request it was and what was kept.
//
// The sources are asked for as a FITS binary table, which takes less than half the bytes of CSV.
// When the archive does not write one (it answers a format it does not know with a VOTable),
// the request is asked for once more as CSV, and so are the rest of the query or download; both
// give the same sources to the last bit (gaia_archive.h).
//
// Proper motions move sources across tile borders over the years, and Gaia's source_id holds a
// position rounded to about an arcminute; the cone is therefore widened by two arcminutes plus
// 11 arcseconds a year from the catalogue epoch (more than the fastest star moves) when the
// tiles are chosen. The sources themselves are tested against the cone at the query's epoch.
//
// A download (download_catalogue) fills the local catalogue with whole tiles, of the whole sky
// or of a region, in the same grouped requests as a query, and is paced by a Pacer: a pause
// after every answer, a longer one after a request that no service could answer (after which
// every service is asked again), and a stop after several such failures in a row. Its plan
// (plan_catalogue_download) looks only at the files that exist and counts the stars and bytes from
// the model of the sky's density (sky_density.h), so that it is quick for an empty folder and for a
// whole sky alike.

#include "catalogue/gaia_archive.h"
#include "catalogue/gaia_bulk.h"
#include "catalogue/gaia_release.h"
#include "catalogue/healpix.h"
#include "catalogue/service_chain.h"
#include "catalogue/sky_density.h"
#include "catalogue/tile_store.h"
#include "catalogue/vizier.h"
#include "external/sha256.h"
#include "frames/acquisition.h"
#include "io/file_time_text.h"
#include "text/number_text.h"

#include <starbench/sky_survey.h>
#include <starbench/star_catalogue.h>
#include <starbench/version.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

#include <cstdlib>

namespace starbench {

namespace {

using detail::CatalogueService;
using detail::DataOrigin;
using detail::ServiceKind;
using detail::StoredTile;
using detail::TileStore;

constexpr double degree = std::numbers::pi / 180.0;
constexpr int tile_order = detail::catalogue_tile_order;

constexpr double sky_area = detail::sky_area_square_degrees;

/// Requests go out one at a time from the whole program.
std::timed_mutex& network_mutex() {
    static std::timed_mutex mutex;
    return mutex;
}

void check_cancel(const QueryControl& control) {
    if (control.cancel != nullptr && control.cancel->load()) {
        throw CatalogueCancelled();
    }
}

/// Waits for the turn of a request, returning early with CatalogueCancelled when cancel is set
/// while another query's request is under way.
std::unique_lock<std::timed_mutex> wait_for_turn(const QueryControl& control) {
    std::unique_lock lock(network_mutex(), std::defer_lock);
    do {
        check_cancel(control);
    } while (!lock.try_lock_for(std::chrono::milliseconds(50)));
    return lock;
}

void report(const QueryControl& control, const std::string& message) {
    if (control.progress) {
        control.progress(message);
    }
}

std::string degrees_text(double value) {
    return detail::number_text(std::round(value * 1e4) / 1e4) + " degrees";
}

std::string cone_text(const SkyPosition& centre, double radius) {
    return "the cone of radius " + degrees_text(radius) + " around RA " + degrees_text(centre.ra) +
           ", Dec " + degrees_text(centre.dec);
}

double tile_margin(double epoch) {
    return 2.0 / 60.0 + std::abs(epoch - detail::gaia_sources.epoch) * 11.0 / 3600.0;
}

std::vector<std::int64_t> tiles_of_cone(const SkyPosition& centre, double radius) {
    return detail::healpix_cone(tile_order, centre, std::min(radius, 180.0));
}

/// The share of the archive's row limit that a request is planned to bring by the estimated
/// number of its sources: an estimate may be short by a quarter before the answer reaches the
/// limit. The rough model of the density agrees with real counts to about a tenth where it was
/// compared with them; the rest of the margin is for the Milky Way's plane, where it is coarser.
constexpr double request_fill = 0.8;

/// The most source_id ranges of one request (runs of tiles that follow each other), which keeps
/// the query short: a cone's tiles form a few dozen runs at most, the whole sky one.
constexpr std::size_t most_request_ranges = 32;

/// A part of a tile: a range of source_id and the number of sources expected in it.
struct SkyPart {
    detail::SourceRange range;
    double expected = 0.0;
};

/// The tiles of one request, ascending; or a single tile that is asked for in parts, a request
/// each, which follow each other and make up the tile.
struct RequestGroup {
    std::vector<std::int64_t> tiles;
    std::vector<SkyPart> parts = {};

    [[nodiscard]] std::size_t requests() const noexcept {
        return std::max<std::size_t>(parts.size(), 1);
    }
};

/// The source_id ranges of the tiles (ascending): one for each run of tiles that follow each
/// other.
std::vector<detail::SourceRange> source_ranges(const std::vector<std::int64_t>& tiles) {
    std::vector<detail::SourceRange> ranges;
    for (std::size_t i = 0; i < tiles.size();) {
        std::size_t end = i + 1;
        while (end < tiles.size() && tiles[end] == tiles[end - 1] + 1) {
            ++end;
        }
        ranges.push_back({detail::first_source_id(tile_order, tiles[i]),
                          detail::last_source_id(tile_order, tiles[end - 1])});
        i = end;
    }
    return ranges;
}

/// The number of sources of each tile with G up to the limit, estimated from the count by
/// magnitude and the rough model of the density.
std::vector<double> estimated_tile_sources(const std::vector<std::int64_t>& tiles, double limit) {
    const double mean = detail::estimated_sky_sources(limit) /
                        static_cast<double>(detail::healpix_pixels(tile_order));
    std::vector<double> estimates;
    estimates.reserve(tiles.size());
    for (const std::int64_t tile : tiles) {
        estimates.push_back(
            mean * detail::relative_sky_density(detail::healpix_centre(tile_order, tile), limit));
    }
    return estimates;
}

/// Groups the tiles (ascending), in their order, into requests whose expected sources (one
/// figure per tile) add up to at most budget, and that have at most most_request_ranges ranges.
/// A tile expected to hold more than the budget is a request of its own.
std::vector<RequestGroup> group_requests(const std::vector<std::int64_t>& tiles,
                                         const std::vector<double>& expected, double budget) {
    std::vector<RequestGroup> groups;
    RequestGroup group;
    double sum = 0.0;
    std::size_t ranges = 0;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const bool follows = !group.tiles.empty() && tiles[i] == group.tiles.back() + 1;
        if (!group.tiles.empty() &&
            (sum + expected[i] > budget || (!follows && ranges == most_request_ranges))) {
            groups.push_back(std::move(group));
            group = {};
            sum = 0.0;
            ranges = 0;
        }
        if (group.tiles.empty() || tiles[i] != group.tiles.back() + 1) {
            ++ranges;
        }
        group.tiles.push_back(tiles[i]);
        sum += expected[i];
    }
    if (!group.tiles.empty()) {
        groups.push_back(std::move(group));
    }
    return groups;
}

/// The requests a query or a download sends first for the tiles (ascending) down to the limit,
/// through a transport whose answers stop at row_limit rows.
std::vector<RequestGroup> plan_requests(const std::vector<std::int64_t>& tiles, double limit,
                                        std::size_t row_limit) {
    return group_requests(tiles, estimated_tile_sources(tiles, limit),
                          request_fill * static_cast<double>(row_limit));
}

/// The requests that ask again for the tiles of a request whose answer reached the row limit and
/// was complete only through G = through: grouped by the sources each tile had in the answer,
/// scaled from that magnitude to the limit by the count by magnitude, or by the estimate of the
/// model where that is more. Two requests at least, each for fewer tiles than the one before, so
/// that the rounds come to an end.
std::vector<RequestGroup> split_request(const RequestGroup& capped,
                                        const std::vector<std::size_t>& counts, double through,
                                        double limit, std::size_t row_limit) {
    const double scale =
        detail::estimated_sky_sources(limit) / detail::estimated_sky_sources(through);
    const std::vector<double> modelled = estimated_tile_sources(capped.tiles, limit);
    std::vector<double> expected(capped.tiles.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        expected[i] = std::max(static_cast<double>(counts[i]) * std::max(scale, 1.0), modelled[i]);
    }
    std::vector<RequestGroup> groups =
        group_requests(capped.tiles, expected, request_fill * static_cast<double>(row_limit));
    if (groups.size() < 2) {
        // The counts alone add up to more than the budget, so this is a safeguard: halves.
        const auto half = static_cast<std::ptrdiff_t>(capped.tiles.size() / 2);
        groups = {RequestGroup{{capped.tiles.begin(), capped.tiles.begin() + half}},
                  RequestGroup{{capped.tiles.begin() + half, capped.tiles.end()}}};
    }
    return groups;
}

/// The order of the HEALPix pixels that the parts of a tile are made of: the finest that source_id
/// holds, 4096 of them in a tile.
constexpr int part_order = 12;

/// The magnitude through which an answer that reached the row limit is complete: the step below
/// the G of its last row, since sources of exactly that G may have been cut.
double complete_below(float faintest) {
    return std::nextafter(static_cast<double>(faintest), -std::numeric_limits<double>::infinity());
}

/// The parts that ask again for a range of source_id of one tile (whole pixels of order 12) whose
/// answer reached the row limit and held the sources, the faintest of G = through: grouped by the
/// sources each pixel had, scaled to the limit by the count by magnitude, or to the estimate of the
/// model where that is more. Two parts at least; none for a single pixel, which cannot be split.
std::vector<SkyPart> split_range(const detail::SourceRange& range,
                                 const std::vector<CatalogueSource>& sources, double through,
                                 double limit, std::size_t row_limit) {
    const std::int64_t first = detail::pixel_of_source_id(part_order, range.first);
    const std::int64_t last = detail::pixel_of_source_id(part_order, range.last);
    if (first == last) {
        return {};
    }
    std::vector<std::int64_t> pixels(static_cast<std::size_t>(last - first + 1));
    std::iota(pixels.begin(), pixels.end(), first);
    const double share = static_cast<double>(pixels.size()) *
                         static_cast<double>(detail::healpix_pixels(tile_order)) /
                         static_cast<double>(detail::healpix_pixels(part_order));
    const double modelled =
        share *
        estimated_tile_sources({detail::pixel_of_source_id(tile_order, range.first)}, limit)[0];
    const double scale = std::max(
        {1.0, detail::estimated_sky_sources(limit) / detail::estimated_sky_sources(through),
         modelled / static_cast<double>(sources.size())});
    std::vector<double> expected(pixels.size(), 0.0);
    for (const CatalogueSource& source : sources) {
        const std::int64_t pixel = detail::pixel_of_source_id(part_order, source.source_id);
        expected[static_cast<std::size_t>(pixel - first)] += scale;
    }
    // The sources in the answer alone add up to more than the budget, so there are two groups.
    std::vector<SkyPart> parts;
    for (const RequestGroup& group :
         group_requests(pixels, expected, request_fill * static_cast<double>(row_limit))) {
        SkyPart part{{detail::first_source_id(part_order, group.tiles.front()),
                      detail::last_source_id(part_order, group.tiles.back())},
                     0.0};
        for (const std::int64_t pixel : group.tiles) {
            part.expected += expected[static_cast<std::size_t>(pixel - first)];
        }
        parts.push_back(part);
    }
    return parts;
}

/// What a round of requests for tiles did: the requests to send in the next round (for the tiles
/// of requests whose answer reached the row limit), the number of tiles and of requests.
struct Fetched {
    std::vector<RequestGroup> again;
    std::size_t tiles = 0;
    std::size_t requests = 0;
};

class Pacer;

/// The figures of a query or a download and where they go.
class Figures {
  public:
    /// A download gives its pacer, which times the figures and paces the requests.
    explicit Figures(const QueryControl& control, Pacer* pacer = nullptr)
        : control_(control), pacer_(pacer) {}

    CatalogueProgress now;
    /// The archive did not write a FITS table for a request of this query or download, so the
    /// stars are asked for as CSV from then on.
    bool csv_answers = false;
    /// "query", "download" or "build": what the messages call the work.
    std::string_view work_name = "query";
    /// The services that could not answer in this query or download, by kind of request and
    /// host, with the reason; they are left out to its end.
    std::map<std::pair<ServiceKind, std::string_view>, std::string> failed_services;
    /// The service that answered the last request of each kind, so that a change is said.
    std::array<const CatalogueService*, 2> answered{};
    /// When the files of Gaia DR3 for bulk download may be read; none for the defaults.
    const BulkFilePolicy* bulk = nullptr;
    /// Whether the files are asked before the archive for spectra (a download of a region).
    bool bulk_first = false;
    /// Whether what is fetched is kept (in a cache or a local catalogue), which the messages say.
    bool kept = true;

    void tell();
    void say(const std::string& message) const { report(control_, message); }
    [[nodiscard]] const QueryControl& control() const noexcept { return control_; }

    /// Runs the work of one request: at once for a query; for a download after the pause, and
    /// again (with every service of the chain) after no service could answer.
    template <typename Work> auto attempt(const Work& work);

  private:
    const QueryControl& control_;
    Pacer* pacer_;
};

std::string seconds_text(std::chrono::milliseconds pause) {
    return detail::number_text(static_cast<double>(pause.count()) / 1000.0) + " seconds";
}

/// The politeness and the clock of a download: a pause after every answer, a longer one after a
/// request that no service of the chain could answer for a fault of its own or no answer in time,
/// after which the same request is sent again to every service, and a stop after
/// catalogue_download_error_limit such failures in a row. It also gives the figures the elapsed
/// time and, once enough requests of the step under way have been answered, the time they are
/// expected to take still.
class Pacer {
  public:
    explicit Pacer(const CatalogueDownloadControl& control)
        : control_(control), start_(now_time()) {}

    template <typename Work> auto attempt(Figures& figures, const Work& work) {
        for (;;) {
            if (wait_.count() > 0) {
                pause(wait_);
            }
            try {
                auto result = work();
                wait_ = catalogue_download_pause;
                failures_ = 0;
                return result;
            } catch (const CatalogueCancelled&) {
                throw;
            } catch (const CatalogueServiceError& error) {
                failed(figures, error.what());
            } catch (const CatalogueTimeout& error) {
                failed(figures, error.what());
            }
            // After the pause every service has a fresh chance.
            figures.failed_services.clear();
        }
    }

    /// Sets the elapsed time and the estimate of the remaining one.
    void time(CatalogueProgress& now) {
        const double elapsed = std::chrono::duration<double>(now_time() - start_).count();
        now.elapsed = elapsed;
        // A step's requests: those of the stars (twice, where a second round asks for the tiles
        // of groups that reached the row limit) and those of the spectra.
        if (now.step != pass_step_ || now.requests != pass_requests_) {
            pass_step_ = now.step;
            pass_requests_ = now.requests;
            pass_start_ = elapsed;
            pass_sent_ = now.requests_sent;
        }
        const std::size_t answered = now.requests_sent - pass_sent_;
        now.remaining.reset();
        // Ten answers in, the time per request says something; before, a slow first answer or
        // a quick empty one would make the estimate wild.
        constexpr std::size_t least_answered = 10;
        if (answered >= least_answered && now.requests > answered &&
            (now.step == CatalogueProgress::Step::stars ||
             now.step == CatalogueProgress::Step::spectra)) {
            now.remaining = (elapsed - pass_start_) / static_cast<double>(answered) *
                            static_cast<double>(now.requests - answered);
        }
    }

    [[nodiscard]] std::size_t service_errors() const noexcept { return service_errors_; }

    /// Waits, returning early with CatalogueCancelled when cancel is set.
    void pause(std::chrono::milliseconds duration) const {
        if (control_.wait) {
            control_.wait(duration);
        } else {
            constexpr std::chrono::milliseconds step{50};
            const auto end = std::chrono::steady_clock::now() + duration;
            while (std::chrono::steady_clock::now() < end) {
                check_cancel(control_);
                std::this_thread::sleep_for(std::min<std::chrono::steady_clock::duration>(
                    step, end - std::chrono::steady_clock::now()));
            }
        }
        check_cancel(control_);
    }

  private:
    [[nodiscard]] std::chrono::steady_clock::time_point now_time() const {
        return control_.clock ? control_.clock() : std::chrono::steady_clock::now();
    }

    void failed(Figures& figures, const std::string& why) {
        ++failures_;
        ++service_errors_;
        if (failures_ >= catalogue_download_error_limit) {
            throw CatalogueError("the online services could not answer " +
                                 std::to_string(failures_) +
                                 " times in a row, so the download stops; the last time, " + why);
        }
        wait_ = catalogue_download_error_pause;
        figures.say("The request could not be answered (" + why + "); asking again in " +
                    seconds_text(wait_));
    }

    const CatalogueDownloadControl& control_;
    std::chrono::steady_clock::time_point start_;
    /// The pause before the next request: none before the first.
    std::chrono::milliseconds wait_{0};
    int failures_ = 0;
    std::size_t service_errors_ = 0;
    CatalogueProgress::Step pass_step_ = CatalogueProgress::Step::stored;
    std::size_t pass_requests_ = 0;
    double pass_start_ = 0.0;
    std::size_t pass_sent_ = 0;
};

void Figures::tell() {
    if (pacer_ != nullptr) {
        pacer_->time(now);
    }
    if (control_.figures) {
        control_.figures(now);
    }
}

template <typename Work> auto Figures::attempt(const Work& work) {
    if (pacer_ == nullptr) {
        return work();
    }
    return pacer_->attempt(*this, work);
}

std::string magnitude_text(double limit) {
    return "G = " + detail::number_text(std::round(limit * 100.0) / 100.0);
}

std::string count_text(std::size_t count, std::string_view one, std::string_view more) {
    return std::to_string(count) + " " + std::string(count == 1 ? one : more);
}

/// Bytes of an answer, for the time limits of a request (service_chain.h): a source takes about
/// 61 bytes in the archive's FITS, 149 in its CSV and about 120 in VizieR's text; a spectrum about
/// 9 kB in the archive's CSV and about 20 kB in VizieR's text, a row per sample.
constexpr double kilobytes_per_source = 0.15;
constexpr double kilobytes_per_spectrum = 20.0;

/// Sends a request and reads its answer; what arrives is counted in the figures.
template <typename Read>
auto send(HttpTransport& transport, const HttpRequest& request, Figures& figures,
          const Read& read) {
    const QueryControl& control = figures.control();
    const auto turn = wait_for_turn(control);
    figures.now.answer = {};
    figures.tell();
    const HttpResponse response =
        transport.post_reporting(request, control.cancel, [&](const TransferProgress& arrived) {
            figures.now.answer = arrived;
            figures.tell();
        });
    check_cancel(control);
    ++figures.now.requests_sent;
    figures.now.bytes += response.body.size();
    figures.now.answer.received = response.body.size();
    return read(response);
}

/// Asks the archive for the sources of the ranges: as a FITS table, unless the archive did not
/// write one for an earlier request of the query or download; when it does not write one now, as
/// CSV, this time and from then on.
std::vector<CatalogueSource> ask_for_sources(HttpTransport& transport,
                                             const std::vector<detail::SourceRange>& ranges,
                                             double limit, std::size_t rows, double kilobytes,
                                             Figures& figures, const std::string& what) {
    const auto request = [&](detail::AnswerFormat format) {
        HttpRequest made = detail::tile_request(ranges, limit, rows, format);
        detail::set_request_limits(made, kilobytes, CatalogueService::Protocol::gaia_archive);
        return made;
    };
    if (!figures.csv_answers) {
        std::optional<std::vector<CatalogueSource>> sources =
            send(transport, request(detail::AnswerFormat::fits), figures,
                 [](const HttpResponse& response) {
                     return detail::fits_not_written(response)
                                ? std::nullopt
                                : std::optional(detail::parse_tile_response(response));
                 });
        if (sources) {
            return std::move(*sources);
        }
        figures.csv_answers = true;
        figures.say("The Gaia archive did not write its answer to " + what +
                    " as a FITS table; asking for the stars as CSV from now on");
    }
    return send(transport, request(detail::AnswerFormat::csv), figures,
                detail::parse_tile_response);
}

std::string minutes_text(std::chrono::steady_clock::duration duration) {
    const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(duration).count();
    return minutes < 1 ? std::string("less than a minute")
                       : count_text(static_cast<std::size_t>(minutes), "minute", "minutes");
}

/// The files of Gaia DR3 for bulk download were not read for a request: the policy of the user
/// did not allow so many bytes. The chain goes on with the next service, and the files are left
/// out for the rest of the query or download, without counting as a failure of the service.
class BulkLeftOut : public CatalogueError {
  public:
    using CatalogueError::CatalogueError;
};

/// The services of the chain for a kind of request in the order of this query or download: the
/// files only through a transport that can fetch them, and first for the spectra of a download.
std::vector<const CatalogueService*> chain_order(const Figures& figures, ServiceKind kind,
                                                 const HttpTransport& transport) {
    std::vector<const CatalogueService*> order;
    for (const CatalogueService& service : detail::catalogue_services()) {
        if (service.protocol == CatalogueService::Protocol::gaia_bulk) {
            if (!transport.fetches_files()) {
                continue;
            }
            if (figures.bulk_first && kind == ServiceKind::spectra) {
                order.insert(order.begin(), &service);
                continue;
            }
        }
        order.push_back(&service);
    }
    return order;
}

/// What a service of the chain answered: the name of what it gave ("stars"), the services before
/// it in the chain that were left out, and why.
std::string answered_text(const Figures& figures, ServiceKind kind, const CatalogueService& service,
                          const std::vector<const CatalogueService*>& order,
                          std::chrono::steady_clock::time_point now) {
    std::string text = std::string(kind == ServiceKind::sources ? "The stars" : "The spectra") +
                       " come from " + service.label();
    std::vector<std::string> passed;
    for (const CatalogueService* before : order) {
        if (before == &service) {
            break;
        }
        if (const auto failed = figures.failed_services.find({kind, before->host});
            failed != figures.failed_services.end()) {
            passed.push_back(before->label() + " could not answer (" + failed->second + ")");
        } else if (const auto earlier = detail::recent_service_failure(*before, kind, now)) {
            passed.push_back(before->label() + " was left out: it could not answer " +
                             minutes_text(now - earlier->when) + " ago (" + earlier->reason + ")");
        }
    }
    for (std::size_t i = 0; i < passed.size(); ++i) {
        text += (i == 0 ? "; " : ", and ") + passed[i];
    }
    return text;
}

/// Runs attempt(service) along the chain of services for one request (what names it, "request 2
/// of 9") until one answers, and returns its answer. Services that failed in this query or
/// download are left out; those that failed in the running program within
/// catalogue_service_rest are asked after the others. Each failure is said, remembered and
/// counted; when no service answers, the error names each with its reason: a
/// CatalogueServiceError when one of them failed for a reason that may pass (no answer in time or
/// a fault of the service), else a CatalogueError. Files that the policy did not allow to read
/// (BulkLeftOut) are left out likewise, but not remembered as a failure of the service.
template <typename Attempt>
auto ask_chain(Figures& figures, ServiceKind kind, const std::string& what,
               const HttpTransport& transport, const Attempt& attempt) {
    const auto now = std::chrono::steady_clock::now();
    const std::vector<const CatalogueService*> order = chain_order(figures, kind, transport);
    std::vector<const CatalogueService*> first;
    std::vector<const CatalogueService*> last;
    std::vector<std::string> reasons;
    for (const CatalogueService* service : order) {
        if (const auto failed = figures.failed_services.find({kind, service->host});
            failed != figures.failed_services.end()) {
            reasons.push_back(service->label() +
                              ": left out after it could not answer earlier in " + "this " +
                              std::string(figures.work_name) + " (" + failed->second + ")");
        } else if (detail::recent_service_failure(*service, kind, now)) {
            last.push_back(service);
        } else {
            first.push_back(service);
        }
    }
    first.insert(first.end(), last.begin(), last.end());
    bool passing = false;
    for (std::size_t i = 0; i < first.size(); ++i) {
        const CatalogueService& service = *first[i];
        try {
            auto answer = attempt(service);
            detail::record_service_success(service, kind);
            auto& answered = figures.answered[static_cast<std::size_t>(kind)];
            if (answered != &service) {
                answered = &service;
                figures.say(answered_text(figures, kind, service, order, now));
            }
            return answer;
        } catch (const CatalogueCancelled&) {
            throw;
        } catch (const CatalogueError& error) {
            const bool left_out = dynamic_cast<const BulkLeftOut*>(&error) != nullptr;
            passing = passing || dynamic_cast<const CatalogueServiceError*>(&error) != nullptr ||
                      dynamic_cast<const CatalogueTimeout*>(&error) != nullptr;
            const std::string reason = error.what();
            figures.failed_services[{kind, service.host}] = reason;
            if (!left_out) {
                detail::record_service_failure(service, kind, reason,
                                               std::chrono::steady_clock::now());
            }
            reasons.push_back(service.label() + ": " + reason);
            std::string said = left_out
                                   ? service.label() + " are left out for the rest of this " +
                                         std::string(figures.work_name) + ": " + reason
                                   : service.label() + " could not answer " + what + " (" + reason +
                                         "); it is left out for the rest of this " +
                                         std::string(figures.work_name) + " and asked last for " +
                                         minutes_text(catalogue_service_rest);
            if (i + 1 < first.size()) {
                ++figures.now.retries;
                said += "; asking " + first[i + 1]->label();
            }
            said.front() =
                static_cast<char>(std::toupper(static_cast<unsigned char>(said.front())));
            figures.say(said);
        }
    }
    std::string text = "no online service could answer: ";
    for (std::size_t i = 0; i < reasons.size(); ++i) {
        text += (i == 0 ? "" : "; ") + reasons[i];
    }
    if (passing) {
        throw CatalogueServiceError(text);
    }
    throw CatalogueError(text);
}

// --- The files of Gaia DR3 for bulk download ---------------------------------------------------

/// The policy where a query or download gives none.
const BulkFilePolicy& default_bulk_policy() {
    static const BulkFilePolicy policy;
    return policy;
}

/// Bytes for a sentence: "77 MB", "1.2 GB".
std::string megabytes_text(std::uint64_t bytes) {
    const double value = static_cast<double>(bytes);
    if (value >= 1e9) {
        return detail::number_text(std::round(value / 1e8) / 10.0) + " GB";
    }
    return detail::number_text(std::max(1.0, std::round(value / 1e6))) + " MB";
}

/// Sends a request for a part of a file of the size (when known) and counts what arrives in the
/// figures: the bytes of the file that have arrived, of its size.
HttpPartResponse send_part(HttpTransport& transport, const HttpPartRequest& request,
                           Figures& figures, std::optional<std::uint64_t> size) {
    const QueryControl& control = figures.control();
    const auto turn = wait_for_turn(control);
    HttpPartResponse response =
        transport.get_part(request, control.cancel, [&](const TransferProgress& arrived) {
            figures.now.answer = {request.first + arrived.received, size};
            figures.tell();
        });
    check_cancel(control);
    figures.now.bytes += response.body.size();
    figures.now.answer = {request.first + response.body.size(), size ? size : response.file_size};
    figures.tell();
    return response;
}

/// The list of a table's files: the one the running program has, else fetched.
std::vector<detail::BulkFile> bulk_index(HttpTransport& transport, detail::BulkTable table,
                                         Figures& figures) {
    if (auto remembered = detail::remembered_bulk_index(table)) {
        return std::move(*remembered);
    }
    const std::string text = detail::fetch_bulk_text(
        [&](const HttpPartRequest& request) {
            return send_part(transport, request, figures, std::nullopt);
        },
        detail::bulk_index_url(table), "_MD5SUM.txt");
    ++figures.now.requests_sent;
    std::vector<detail::BulkFile> files = detail::parse_bulk_index(text, table);
    detail::remember_bulk_index(table, files);
    return files;
}

/// The sizes of the files of a request, once the policy allows to read them; throws BulkLeftOut
/// otherwise. Says what is read, and how much it is.
std::vector<std::uint64_t> bulk_sizes(HttpTransport& transport, detail::BulkTable table,
                                      const std::vector<const detail::BulkFile*>& files,
                                      Figures& figures) {
    std::vector<std::uint64_t> sizes;
    BulkDownloadNotice notice;
    notice.spectra = table == detail::BulkTable::spectra;
    notice.host = std::string(detail::gaia_bulk_host);
    for (const detail::BulkFile* file : files) {
        const std::string url = detail::bulk_folder_url(table) + file->name;
        std::optional<std::uint64_t> size = detail::remembered_bulk_size(url);
        if (!size) {
            size = detail::bulk_file_size(
                [&](const HttpPartRequest& request) {
                    return send_part(transport, request, figures, std::nullopt);
                },
                url, file->name);
            detail::remember_bulk_size(url, *size);
        }
        sizes.push_back(*size);
        notice.files.push_back(file->name);
        notice.bytes += *size;
    }
    const BulkFilePolicy& policy = figures.bulk != nullptr ? *figures.bulk : default_bulk_policy();
    const std::string amount =
        count_text(files.size(), "file", "files") + ", " + megabytes_text(notice.bytes);
    if (notice.bytes > policy.ask_above) {
        if (!policy.ask) {
            throw BulkLeftOut("they would take " + amount + ", more than the " +
                              megabytes_text(policy.ask_above) + " read without asking");
        }
        if (!policy.ask(notice)) {
            throw BulkLeftOut("reading " + amount + " was not allowed");
        }
    }
    figures.say("Downloading Gaia's " + std::string(notice.spectra ? "spectra" : "stars") +
                " for this region of the sky from " + std::string(detail::gaia_bulk_host) + ": " +
                amount + (figures.kept ? ", once; later runs use the stored copy" : "") + " (" +
                notice.files.front() + (files.size() > 1 ? " and more" : "") + ")");
    figures.now.bulk_files = files.size();
    figures.now.bulk_bytes = notice.bytes;
    return sizes;
}

/// Reads a file into the reader, with the figures of the file under way.
void read_into(HttpTransport& transport, detail::BulkTable table, const detail::BulkFile& file,
               std::uint64_t size, std::size_t number, detail::BulkTableReader& reader,
               Figures& figures) {
    CatalogueProgress& now = figures.now;
    now.bulk_file = file.name;
    now.bulk_file_number = number;
    now.answer = {0, size};
    figures.tell();
    detail::read_bulk_file(
        [&](const HttpPartRequest& request) {
            return send_part(transport, request, figures, size);
        },
        detail::bulk_folder_url(table) + file.name, file, size, {},
        [&](std::string_view text) { reader.add(text); });
    reader.finish();
    ++now.requests_sent;
}

void end_bulk_figures(CatalogueProgress& now) {
    now.bulk_file.clear();
    now.bulk_file_number = 0;
    now.bulk_files = 0;
    now.bulk_bytes = 0;
}

/// The sources of some tiles of a request, as one answer brought them.
struct TilePart {
    std::vector<std::int64_t> tiles;
    std::vector<CatalogueSource> sources;
};

/// The part of a request for the sources of tiles that one answer brought: from the archive all of
/// them, from VizieR and from the files a tile.
struct TileAnswer {
    TilePart part;
    DataOrigin origin = DataOrigin::unknown;
    /// Whether the service stops its answers at the row limit (the files hold every source).
    bool row_limited = true;
};

/// What an answer brought could not be stored: no fault of the service that gave it, so the
/// chain does not ask the next one, and the work ends with the cause.
struct NotStored {
    std::exception_ptr cause;
};

/// Hands an answer, or a part of one, to store while the chain is under way.
template <typename Store, typename Brought>
void store_from_chain(const Store& store, Brought&& brought) {
    try {
        store(std::forward<Brought>(brought));
    } catch (...) {
        throw NotStored{std::current_exception()};
    }
}

/// Runs the work of one request, turning a failure into one that says which request failed; a
/// cancellation stays one.
template <typename Work> auto naming_failure(const std::string& what, const Work& work) {
    try {
        return work();
    } catch (const CatalogueCancelled&) {
        throw;
    } catch (const CatalogueServiceError& error) {
        throw CatalogueServiceError(what + " failed: " + error.what());
    } catch (const CatalogueError& error) {
        throw CatalogueError(what + " failed: " + error.what());
    }
}

/// Reads the files of Gaia DR3 that hold the tiles (ascending) and hands their sources down to
/// the limit to taken, a tile at a time, as soon as the file that completes the tile has been read
/// and checked. Every other tile that lies wholly in the files read goes to extra likewise; tiles
/// that reach into files not read are left out.
void bulk_tiles(HttpTransport& transport, const std::vector<std::int64_t>& tiles, double limit,
                Figures& figures, const std::function<void(TileAnswer&&)>& taken,
                const std::function<void(StoredTile&&)>& extra) {
    using detail::BulkTable;
    const std::vector<detail::BulkFile> index = bulk_index(transport, BulkTable::sources, figures);
    std::vector<const detail::BulkFile*> files;
    const std::vector<std::size_t> numbers = detail::bulk_files_of_tiles(index, tiles);
    for (const std::size_t number : numbers) {
        files.push_back(&index[number]);
    }
    const std::vector<std::uint64_t> sizes =
        bulk_sizes(transport, BulkTable::sources, files, figures);
    const std::set<std::int64_t> asked(tiles.begin(), tiles.end());
    std::set<std::size_t> read;
    // The tiles of the files read so far that are not yet whole.
    std::map<std::int64_t, StoredTile> open;
    const auto fetched_at = std::chrono::duration_cast<std::chrono::seconds>(
                                std::chrono::system_clock::now().time_since_epoch())
                                .count();
    for (std::size_t i = 0; i < files.size(); ++i) {
        const detail::BulkFile& file = *files[i];
        std::map<std::int64_t, std::vector<CatalogueSource>> found;
        detail::BulkTableReader reader(BulkTable::sources, file.name, file.first_pixel,
                                       file.last_pixel);
        reader.wanted = [limit](float g) { return g <= limit; };
        reader.on_source = [&found](const CatalogueSource& source) {
            found[detail::pixel_of_source_id(tile_order, source.source_id)].push_back(source);
        };
        read_into(transport, BulkTable::sources, file, sizes[i], i + 1, reader, figures);
        // Only now, with the file checked, does anything of it count.
        for (const std::int64_t tile : detail::bulk_file_tiles(file)) {
            StoredTile& stored = open[tile];
            stored.index = tile;
            stored.complete_through = limit;
            stored.fetched = fetched_at;
            stored.origin = DataOrigin::gaia_bulk;
            if (auto sources = found.find(tile); sources != found.end()) {
                stored.sources.insert(stored.sources.end(), sources->second.begin(),
                                      sources->second.end());
            }
        }
        read.insert(numbers[i]);
        for (auto it = open.begin(); it != open.end();) {
            if (!detail::bulk_tile_within(index, read, it->first)) {
                ++it;
                continue;
            }
            StoredTile tile = std::move(it->second);
            it = open.erase(it);
            std::sort(tile.sources.begin(), tile.sources.end(),
                      [](const CatalogueSource& a, const CatalogueSource& b) {
                          return a.g != b.g ? a.g < b.g : a.source_id < b.source_id;
                      });
            if (asked.contains(tile.index)) {
                store_from_chain(taken, TileAnswer{.part = {{tile.index}, std::move(tile.sources)},
                                                   .origin = DataOrigin::gaia_bulk,
                                                   .row_limited = false});
            } else if (extra) {
                store_from_chain(extra, std::move(tile));
            }
        }
    }
    end_bulk_figures(figures.now);
}

/// Asks the chain for the sources of the tiles of a request (ascending) down to the limit, at
/// most rows per answer: the archive in one request for all of them, VizieR in one per tile, the
/// files of Gaia DR3 in those that hold them (and the other whole tiles in them go to extra). Each
/// answer goes to taken as it comes, which takes its tiles out of tiles, so that after a failure
/// the next service is asked for the rest.
void ask_for_tiles(HttpTransport& transport, const std::vector<std::int64_t>& tiles, double limit,
                   std::size_t rows, Figures& figures, const std::string& what,
                   const std::function<void(TileAnswer&&)>& taken,
                   const std::function<void(StoredTile&&)>& extra) {
    ask_chain(figures, ServiceKind::sources, what, transport, [&](const CatalogueService& service) {
        const std::vector<std::int64_t> wanted = tiles;
        const std::vector<double> expected = estimated_tile_sources(wanted, limit);
        if (service.protocol == CatalogueService::Protocol::gaia_archive) {
            const double sources = std::accumulate(expected.begin(), expected.end(), 0.0);
            std::vector<CatalogueSource> found = ask_for_sources(
                transport, source_ranges(wanted), limit, rows,
                std::min(sources, static_cast<double>(rows)) * kilobytes_per_source, figures, what);
            store_from_chain(
                taken, TileAnswer{.part = {wanted, std::move(found)}, .origin = service.origin()});
            return true;
        }
        if (service.protocol == CatalogueService::Protocol::gaia_bulk) {
            bulk_tiles(transport, wanted, limit, figures, taken, extra);
            return true;
        }
        for (std::size_t i = 0; i < wanted.size(); ++i) {
            HttpRequest request = detail::vizier_tile_request(service.host, wanted[i], limit, rows);
            detail::set_request_limits(
                request, std::min(expected[i], static_cast<double>(rows)) * kilobytes_per_source,
                service.protocol);
            std::vector<CatalogueSource> found =
                send(transport, request, figures, [&](const HttpResponse& response) {
                    return detail::parse_vizier_tile_response(response, wanted[i], limit);
                });
            store_from_chain(taken, TileAnswer{.part = {{wanted[i]}, std::move(found)},
                                               .origin = service.origin()});
        }
        return true;
    });
}

/// What a service answered for a part of a tile.
struct PartAnswer {
    std::vector<CatalogueSource> sources;
    DataOrigin origin = DataOrigin::unknown;
    /// The files of Gaia DR3 give every source of the tile, not only those of the part.
    bool whole_tile = false;
};

/// Asks the chain for the sources of a part of a tile down to the limit, at most rows of them from
/// the archive or VizieR; the files of Gaia DR3 give the whole tile, and the other whole tiles in
/// them go to extra.
PartAnswer ask_for_part(HttpTransport& transport, std::int64_t tile, const SkyPart& part,
                        double limit, std::size_t rows, Figures& figures, const std::string& what,
                        const std::function<void(StoredTile&&)>& extra) {
    return ask_chain(
        figures, ServiceKind::sources, what, transport, [&](const CatalogueService& service) {
            PartAnswer answer;
            answer.origin = service.origin();
            if (service.protocol == CatalogueService::Protocol::gaia_bulk) {
                bulk_tiles(
                    transport, {tile}, limit, figures,
                    [&](TileAnswer&& brought) { answer.sources = std::move(brought.part.sources); },
                    extra);
                answer.whole_tile = true;
                return answer;
            }
            const double kilobytes =
                std::min(part.expected, static_cast<double>(rows)) * kilobytes_per_source;
            if (service.protocol == CatalogueService::Protocol::gaia_archive) {
                answer.sources =
                    ask_for_sources(transport, {part.range}, limit, rows, kilobytes, figures, what);
            } else {
                HttpRequest request =
                    detail::vizier_part_request(service.host, tile, part.range, limit, rows);
                detail::set_request_limits(request, kilobytes, service.protocol);
                answer.sources =
                    send(transport, request, figures, [&](const HttpResponse& response) {
                        return detail::parse_vizier_tile_response(response, tile, limit);
                    });
            }
            for (const CatalogueSource& source : answer.sources) {
                if (source.source_id < part.range.first || source.source_id > part.range.last) {
                    throw CatalogueError("the answer to " + what + " holds the source " +
                                         detail::integer_text(source.source_id) +
                                         ", which is outside the requested part of the sky tile");
                }
            }
            return answer;
        });
}

/// Asks for the parts of a tile (RequestGroup::parts), a request each, splits those whose answer
/// reaches the row limit further, and returns the tile made of them; requests counts the answers.
/// The tile is complete down to the limit unless a single pixel of order 12 reaches the row limit.
StoredTile fetch_in_parts(HttpTransport& transport, const RequestGroup& group, double limit,
                          std::size_t row_limit, Figures& figures, std::size_t& requests,
                          const std::function<void(StoredTile&&)>& extra) {
    CatalogueProgress& now = figures.now;
    StoredTile stored;
    stored.index = group.tiles.front();
    stored.complete_through = limit;
    std::optional<DataOrigin> origin;
    // The parts still to ask for, the next one last.
    std::vector<SkyPart> waiting(group.parts.rbegin(), group.parts.rend());
    std::size_t parts = waiting.size();
    for (std::size_t number = 1; !waiting.empty(); ++number) {
        const SkyPart part = waiting.back();
        waiting.pop_back();
        ++now.request;
        const std::string what =
            "request " + std::to_string(now.request) + " of " + std::to_string(now.requests);
        const std::string wanted = "part " + std::to_string(number) + " of " +
                                   std::to_string(parts) + " of a dense sky tile down to " +
                                   magnitude_text(limit);
        figures.say("Asking for the stars of " + wanted + " (" + what + "; " +
                    std::to_string(now.tiles_fetched) + " of " +
                    std::to_string(now.tiles_to_fetch) + " sky tiles fetched, " +
                    count_text(now.sources, "star", "stars") + " so far)");
        PartAnswer answer =
            naming_failure("The " + what + ", for the stars of " + wanted + ",", [&] {
                return figures.attempt([&] {
                    return ask_for_part(transport, stored.index, part, limit, row_limit, figures,
                                        what, extra);
                });
            });
        ++requests;
        now.sources += answer.sources.size();
        figures.tell();
        if (answer.whole_tile) {
            stored.complete_through = limit;
            stored.origin = answer.origin;
            stored.sources = std::move(answer.sources);
            now.request += waiting.size();
            return stored;
        }
        if (answer.sources.size() >= row_limit) {
            float faintest = -std::numeric_limits<float>::infinity();
            for (const CatalogueSource& source : answer.sources) {
                faintest = std::max(faintest, source.g);
            }
            const std::vector<SkyPart> split = split_range(
                part.range, answer.sources, static_cast<double>(faintest), limit, row_limit);
            if (!split.empty()) {
                waiting.insert(waiting.end(), split.rbegin(), split.rend());
                parts += split.size();
                now.requests += split.size();
                continue;
            }
            stored.complete_through = std::min(stored.complete_through, complete_below(faintest));
        }
        // The parts of one tile can come from different services: the file then names none.
        stored.origin = !origin || *origin == answer.origin ? answer.origin : DataOrigin::unknown;
        origin = stored.origin;
        stored.sources.insert(stored.sources.end(), answer.sources.begin(), answer.sources.end());
    }
    std::erase_if(stored.sources, [&](const CatalogueSource& source) {
        return static_cast<double>(source.g) > stored.complete_through;
    });
    std::sort(stored.sources.begin(), stored.sources.end(),
              [](const CatalogueSource& a, const CatalogueSource& b) {
                  return a.g != b.g ? a.g < b.g : a.source_id < b.source_id;
              });
    return stored;
}

/// Sends a round of requests for tiles down to the limit, and hands each tile to keep as soon as
/// its request is answered, so that a later failure or cancellation does not lose it. The tiles
/// of a request of several tiles whose answer reached the row limit are grouped anew for the next
/// round (Fetched::again), and a single tile whose answer reached it is split into parts there;
/// a group of parts gives its tile once all of them are there. Tiles that a request to the files
/// of Gaia DR3 brought besides its own go to keep as well where a later request of the round wants
/// them (which then asks only for the rest, or is not sent), else to extra (may be empty).
Fetched fetch_tiles(HttpTransport& transport, const std::vector<RequestGroup>& groups, double limit,
                    Figures& figures, const std::function<void(StoredTile&&)>& keep,
                    const std::function<void(StoredTile&&)>& extra = {}) {
    Fetched fetched;
    const std::size_t row_limit = std::max<std::size_t>(transport.row_limit(), 1);
    CatalogueProgress& now = figures.now;
    now.step = CatalogueProgress::Step::stars;
    now.magnitude_limit = limit;
    std::set<std::int64_t> later;
    for (const RequestGroup& group : groups) {
        now.tiles_to_fetch += group.tiles.size();
        later.insert(group.tiles.begin(), group.tiles.end());
    }
    now.requests = 0;
    for (const RequestGroup& group : groups) {
        now.requests += group.requests();
    }
    now.request = 0;
    const auto brought = [&](StoredTile&& tile) {
        if (later.erase(tile.index) > 0) {
            ++fetched.tiles;
            ++now.tiles_fetched;
            keep(std::move(tile));
        } else if (extra) {
            extra(std::move(tile));
        }
    };
    for (const RequestGroup& planned : groups) {
        if (!planned.parts.empty()) {
            if (later.erase(planned.tiles.front()) == 0) {
                now.request += planned.requests();
                continue;
            }
            try {
                StoredTile tile = fetch_in_parts(transport, planned, limit, row_limit, figures,
                                                 fetched.requests, brought);
                ++fetched.tiles;
                ++now.tiles_fetched;
                keep(std::move(tile));
            } catch (const NotStored& failure) {
                std::rethrow_exception(failure.cause);
            }
            figures.tell();
            continue;
        }
        ++now.request;
        RequestGroup group;
        for (const std::int64_t tile : planned.tiles) {
            if (later.erase(tile) > 0) {
                group.tiles.push_back(tile);
            }
        }
        if (group.tiles.empty()) {
            // An earlier request brought them all from the files of Gaia DR3.
            continue;
        }
        const std::size_t wanted = group.tiles.size();
        const std::string what =
            "request " + std::to_string(now.request) + " of " + std::to_string(now.requests);
        figures.say("Asking for the stars of " + count_text(wanted, "sky tile", "sky tiles") +
                    " down to " + magnitude_text(limit) + " (" + what + "; " +
                    std::to_string(now.tiles_fetched) + " of " +
                    std::to_string(now.tiles_to_fetch) + " sky tiles fetched, " +
                    count_text(now.sources, "star", "stars") + " so far)");
        const std::string named = "The " + what + ", for the stars of " +
                                  count_text(wanted, "sky tile", "sky tiles") + " down to " +
                                  magnitude_text(limit) + ",";
        const auto take = [&](const TileAnswer& answer) {
            const TilePart& part = answer.part;
            ++fetched.requests;
            const bool capped = answer.row_limited && part.sources.size() >= row_limit;
            double complete = limit;
            float faintest = -std::numeric_limits<float>::infinity();
            if (capped) {
                for (const CatalogueSource& source : part.sources) {
                    faintest = std::max(faintest, source.g);
                }
                complete = std::min(limit, complete_below(faintest));
            }
            std::map<std::int64_t, StoredTile> part_tiles;
            for (const std::int64_t tile : part.tiles) {
                StoredTile& stored = part_tiles[tile];
                stored.index = tile;
                stored.complete_through = complete;
                stored.origin = answer.origin;
            }
            for (const CatalogueSource& source : part.sources) {
                const std::int64_t tile = detail::pixel_of_source_id(tile_order, source.source_id);
                const auto found = part_tiles.find(tile);
                if (found == part_tiles.end()) {
                    throw CatalogueError("the answer to " + what + " holds the source " +
                                         detail::integer_text(source.source_id) +
                                         ", which is outside the requested sky tiles");
                }
                found->second.sources.push_back(source);
                ++now.sources;
            }
            if (capped && part.tiles.size() > 1) {
                std::vector<std::size_t> counts;
                for (const std::int64_t tile : part.tiles) {
                    counts.push_back(part_tiles[tile].sources.size());
                }
                for (RequestGroup& split :
                     split_request(RequestGroup{part.tiles}, counts, static_cast<double>(faintest),
                                   limit, row_limit)) {
                    fetched.again.push_back(std::move(split));
                }
            }
            if (capped && part.tiles.size() == 1) {
                const std::int64_t tile = part.tiles.front();
                std::vector<SkyPart> parts =
                    split_range({detail::first_source_id(tile_order, tile),
                                 detail::last_source_id(tile_order, tile)},
                                part.sources, static_cast<double>(faintest), limit, row_limit);
                if (!parts.empty()) {
                    fetched.again.push_back(RequestGroup{part.tiles, std::move(parts)});
                }
            }
            std::erase_if(group.tiles,
                          [&](std::int64_t tile) { return part_tiles.contains(tile); });
            for (auto& [index, tile] : part_tiles) {
                ++fetched.tiles;
                ++now.tiles_fetched;
                keep(std::move(tile));
            }
        };
        try {
            naming_failure(named, [&] {
                return figures.attempt([&] {
                    ask_for_tiles(transport, group.tiles, limit, row_limit, figures, what, take,
                                  brought);
                    return true;
                });
            });
        } catch (const NotStored& failure) {
            std::rethrow_exception(failure.cause);
        }
        figures.tell();
    }
    return fetched;
}

/// The spectra of an answer and the service they came from, and the stars it answered for
/// (beyond those asked for, where files of Gaia DR3 held more of the stars still wanted).
struct SpectraAnswer {
    std::map<std::int64_t, SampledSpectrum> spectra;
    DataOrigin origin = DataOrigin::unknown;
    std::vector<std::int64_t> answered;
};

/// Reads the files of Gaia DR3 that hold the spectra of the sources (ascending), hands all the
/// spectra of each file to all (once the file has been checked), and answers for every source of
/// pending (ascending, the sources still wanted) that lies in them.
SpectraAnswer
bulk_spectra(HttpTransport& transport, const std::vector<std::int64_t>& ids,
             const std::vector<std::int64_t>& pending, Figures& figures,
             const std::function<void(const std::map<std::int64_t, SampledSpectrum>&)>& all) {
    using detail::BulkTable;
    const std::vector<detail::BulkFile> index = bulk_index(transport, BulkTable::spectra, figures);
    std::set<std::size_t> numbers;
    for (const std::int64_t id : ids) {
        numbers.insert(detail::bulk_file_of_source(index, id));
    }
    std::vector<const detail::BulkFile*> files;
    for (const std::size_t number : numbers) {
        files.push_back(&index[number]);
    }
    const std::vector<std::uint64_t> sizes =
        bulk_sizes(transport, BulkTable::spectra, files, figures);
    SpectraAnswer answer;
    answer.origin = DataOrigin::gaia_bulk;
    for (std::size_t i = 0; i < files.size(); ++i) {
        const detail::BulkFile& file = *files[i];
        std::map<std::int64_t, SampledSpectrum> spectra;
        detail::BulkTableReader reader(BulkTable::spectra, file.name, file.first_pixel,
                                       file.last_pixel);
        reader.on_spectrum = [&spectra](std::int64_t id, const SampledSpectrum& spectrum) {
            spectra.emplace(id, spectrum);
        };
        read_into(transport, BulkTable::spectra, file, sizes[i], i + 1, reader, figures);
        if (all) {
            store_from_chain(all, spectra);
        }
        const auto first =
            std::lower_bound(pending.begin(), pending.end(),
                             detail::first_source_id(detail::bulk_file_order, file.first_pixel));
        const auto last =
            std::upper_bound(pending.begin(), pending.end(),
                             detail::last_source_id(detail::bulk_file_order, file.last_pixel));
        for (auto it = first; it != last; ++it) {
            answer.answered.push_back(*it);
            if (const auto found = spectra.find(*it); found != spectra.end()) {
                answer.spectra.emplace(*it, found->second);
            }
        }
    }
    end_bulk_figures(figures.now);
    return answer;
}

/// Asks the chain for the spectra of the sources (ascending): the archive in one request,
/// VizieR in one per source (vizier.h), the files of Gaia DR3 in those that hold them (pending
/// are the sources still wanted, which they answer for as well). What VizieR answered goes
/// to taken together, after a failure too, since storing a spectrum writes the file of its tile
/// anew; taken takes the sources out of ids, so that after a failure the next service is asked for
/// the rest. What the others answer is returned.
SpectraAnswer
ask_for_spectra(HttpTransport& transport, const std::vector<std::int64_t>& ids,
                const std::vector<std::int64_t>& pending, Figures& figures, const std::string& what,
                const std::function<void(SpectraAnswer&&)>& taken,
                const std::function<void(const std::map<std::int64_t, SampledSpectrum>&)>& all) {
    return ask_chain(
        figures, ServiceKind::spectra, what, transport, [&](const CatalogueService& service) {
            SpectraAnswer answer;
            answer.origin = service.origin();
            answer.answered = ids;
            if (service.protocol == CatalogueService::Protocol::gaia_archive) {
                HttpRequest request = detail::spectrum_request(ids);
                detail::set_request_limits(request,
                                           static_cast<double>(ids.size()) * kilobytes_per_spectrum,
                                           service.protocol);
                answer.spectra = send(transport, request, figures, detail::parse_spectrum_response);
                return answer;
            }
            if (service.protocol == CatalogueService::Protocol::gaia_bulk) {
                return bulk_spectra(transport, ids, pending, figures, all);
            }
            SpectraAnswer arrived{.spectra = {}, .origin = service.origin(), .answered = {}};
            const auto store_arrived = [&] {
                if (!arrived.answered.empty()) {
                    store_from_chain(taken, std::move(arrived));
                }
            };
            try {
                for (const std::int64_t id : std::exchange(answer.answered, {})) {
                    HttpRequest request = detail::vizier_spectrum_request(service.host, id);
                    detail::set_request_limits(request, kilobytes_per_spectrum, service.protocol);
                    arrived.spectra.merge(
                        send(transport, request, figures, detail::parse_vizier_spectrum_response));
                    arrived.answered.push_back(id);
                    ++figures.now.spectra_fetched;
                }
            } catch (...) {
                store_arrived();
                throw;
            }
            store_arrived();
            return answer;
        });
}

/// The spectra of a file of Gaia DR3 by tile, for storing.
std::map<std::int64_t, std::map<std::int64_t, SampledSpectrum>>
spectra_by_tile(const std::map<std::int64_t, SampledSpectrum>& spectra) {
    std::map<std::int64_t, std::map<std::int64_t, SampledSpectrum>> by_tile;
    for (const auto& [id, spectrum] : spectra) {
        by_tile[detail::pixel_of_source_id(tile_order, id)].emplace(id, spectrum);
    }
    return by_tile;
}

/// Fetches the spectra of the sources (ascending) in parts of spectrum_request_sources, and
/// hands the spectra to keep as soon as a request for them is answered, so that a later failure or
/// cancellation does not lose it. Where the files of Gaia DR3 answer a part, they answer for
/// every source still wanted that they hold, and every spectrum of them goes to all (may be
/// empty) for storing.
void fetch_spectra(
    HttpTransport& transport, const std::vector<std::int64_t>& ids, Figures& figures,
    std::size_t& requests,
    const std::function<void(std::map<std::int64_t, SampledSpectrum>&&, DataOrigin)>& keep,
    const std::function<void(const std::map<std::int64_t, SampledSpectrum>&)>& all = {}) {
    const auto batches_of = [](std::size_t count) {
        return (count + detail::spectrum_request_sources - 1) / detail::spectrum_request_sources;
    };
    CatalogueProgress& now = figures.now;
    now.step = CatalogueProgress::Step::spectra;
    now.spectra_to_fetch += ids.size();
    now.requests = batches_of(ids.size());
    now.request = 0;
    std::vector<std::int64_t> pending = ids;
    while (!pending.empty()) {
        ++now.request;
        std::vector<std::int64_t> part(
            pending.begin(),
            pending.begin() + static_cast<std::ptrdiff_t>(
                                  std::min(pending.size(), detail::spectrum_request_sources)));
        const std::string what =
            "request " + std::to_string(now.request) + " of " + std::to_string(now.requests);
        figures.say("Asking for " + std::to_string(part.size()) + " sampled spectra (" + what +
                    "; " + std::to_string(now.spectra_fetched) + " of " +
                    std::to_string(now.spectra_to_fetch) + " spectra fetched)");
        const std::string named = "The " + what + ", for the sampled spectra of " +
                                  count_text(part.size(), "star", "stars") + ",";
        const auto take = [&](SpectraAnswer&& answer) {
            std::sort(answer.answered.begin(), answer.answered.end());
            const auto answered = [&](std::int64_t id) {
                return std::binary_search(answer.answered.begin(), answer.answered.end(), id);
            };
            std::erase_if(answer.spectra, [&](const auto& entry) {
                return !answered(entry.first) ||
                       !std::binary_search(pending.begin(), pending.end(), entry.first);
            });
            std::erase_if(pending, answered);
            std::erase_if(part, answered);
            now.spectra_fetched = now.spectra_to_fetch - pending.size();
            keep(std::move(answer.spectra), answer.origin);
        };
        try {
            take(naming_failure(named, [&] {
                return figures.attempt([&] {
                    return ask_for_spectra(transport, part, pending, figures, what, take, all);
                });
            }));
        } catch (const NotStored& failure) {
            std::rethrow_exception(failure.cause);
        }
        ++requests;
        now.requests = now.request + batches_of(pending.size());
        figures.tell();
    }
}

/// Stores a tile that came besides those asked for, unless the store holds it as deep already.
void store_unless_deeper(const TileStore& store, const StoredTile& tile) {
    if (const auto summary = store.read_summary(tile.index);
        summary && summary->complete_through >= tile.complete_through) {
        return;
    }
    store.write_tile(tile);
}

/// For the message of a failed request: what the requests before it fetched and where that is
/// kept, so that next (the next query) asks only for the rest; empty when they fetched nothing
/// or nothing keeps it.
std::string kept_text(const CatalogueProgress& now, std::string_view where,
                      std::string_view next = "the next query") {
    if (where.empty() || (now.tiles_fetched == 0 && now.spectra_fetched == 0)) {
        return {};
    }
    std::string kept;
    if (now.tiles_fetched > 0) {
        kept = count_text(now.tiles_fetched, "sky tile", "sky tiles");
    }
    if (now.spectra_fetched > 0) {
        kept += (kept.empty() ? "" : " and ") + std::string("the spectra of ") +
                count_text(now.spectra_fetched, "star", "stars");
    }
    return ". What the requests before it fetched (" + kept + ") is kept in " + std::string(where) +
           ", so that " + std::string(next) + " asks only for the rest";
}

/// What a query that needs no request was answered from.
std::string stored_text(const CatalogueProgress& now) {
    std::vector<std::string> parts;
    if (now.local_tiles > 0) {
        parts.push_back("the local catalogue (" +
                        count_text(now.local_tiles, "sky tile", "sky tiles") + ")");
    }
    if (now.cached_tiles > 0) {
        parts.push_back("the cache (" + count_text(now.cached_tiles, "sky tile", "sky tiles") +
                        ")");
    }
    std::string from = parts.empty() ? std::string("the stored sky tiles") : parts.front();
    if (parts.size() > 1) {
        from += " and " + parts.back();
    }
    return "The stars down to " + magnitude_text(now.magnitude_limit) + " come from " + from;
}

/// The tiles a query works with, with where each came from.
struct TileSource {
    const StoredTile* tile = nullptr;
    enum class Origin { local, cache, online } origin = Origin::online;
};

double completeness(const std::vector<std::int64_t>& needed,
                    const std::map<std::int64_t, TileSource>& chosen) {
    double complete = std::numeric_limits<double>::infinity();
    for (const std::int64_t index : needed) {
        const auto found = chosen.find(index);
        if (found == chosen.end() || found->second.tile == nullptr) {
            return -std::numeric_limits<double>::infinity();
        }
        complete = std::min(complete, found->second.tile->complete_through);
    }
    return complete;
}

ConeResult assemble(const ConeQuery& query, const std::vector<std::int64_t>& needed,
                    const std::map<std::int64_t, TileSource>& chosen) {
    ConeResult result;
    const double complete = std::min(query.magnitude_limit, completeness(needed, chosen));
    result.complete_through = complete;
    if (!std::isfinite(complete)) {
        return result;
    }
    const double epoch = query.epoch.value_or(detail::gaia_sources.epoch);
    for (const std::int64_t index : needed) {
        const TileSource& source = chosen.at(index);
        switch (source.origin) {
        case TileSource::Origin::local:
            ++result.local_tiles;
            break;
        case TileSource::Origin::cache:
            ++result.cached_tiles;
            break;
        case TileSource::Origin::online:
            ++result.fetched_tiles;
            break;
        }
        for (const CatalogueSource& catalogue_source : source.tile->sources) {
            if (!(catalogue_source.g <= complete)) {
                continue;
            }
            const SkyPosition position = query.epoch ? position_at_epoch(catalogue_source, epoch)
                                                     : catalogue_source.position;
            const double distance = angular_distance(query.centre, position);
            if (distance > query.radius) {
                continue;
            }
            CatalogueStar star{catalogue_source, position, distance, nullptr};
            if (!query.accept || query.accept(star)) {
                result.stars.push_back(std::move(star));
            }
        }
    }
    std::sort(result.stars.begin(), result.stars.end(),
              [](const CatalogueStar& a, const CatalogueStar& b) {
                  return a.source.g != b.source.g ? a.source.g < b.source.g
                                                  : a.source.source_id < b.source.source_id;
              });
    if (query.max_sources > 0 && result.stars.size() > query.max_sources) {
        result.stars.resize(query.max_sources);
    }
    return result;
}

bool determined(const ConeQuery& query, const ConeResult& result) {
    return result.complete_through >= query.magnitude_limit ||
           (query.max_sources > 0 && result.stars.size() >= query.max_sources);
}

void check_cone(const SkyPosition& centre, double radius, double limit) {
    if (!(centre.dec >= -90.0 && centre.dec <= 90.0) || !std::isfinite(centre.ra)) {
        throw std::invalid_argument("the centre of the cone must have a declination from -90 to "
                                    "90 degrees and a finite right ascension");
    }
    if (!(radius > 0.0 && radius <= 90.0)) {
        throw std::invalid_argument("the radius of the cone must be above 0 and at most 90 "
                                    "degrees");
    }
    if (!(limit >= -2.0 && limit <= 22.0)) {
        throw std::invalid_argument("the magnitude limit must be from -2 to 22 (Gaia reaches "
                                    "G = 21)");
    }
}

SkyPosition normalised(SkyPosition position) {
    position.ra = std::fmod(position.ra, 360.0);
    if (position.ra < 0.0) {
        position.ra += 360.0;
    }
    if (position.ra >= 360.0) {
        position.ra = 0.0;
    }
    return position;
}

/// How to download what a query lacks: where, and the options of the command line for it.
std::string download_text(const ConeQuery& query, bool spectra) {
    return "in the program with Edit > Settings > Star Catalogue > Download (a region around RA " +
           detail::number_text(std::round(query.centre.ra * 1e3) / 1e3) + ", Dec " +
           detail::number_text(std::round(query.centre.dec * 1e3) / 1e3) + ", radius " +
           detail::number_text(std::ceil(query.radius * 1e2) / 1e2) + " degrees or more, down to " +
           magnitude_text(query.magnitude_limit) + " or fainter" +
           (spectra ? ", with spectra" : "") +
           "), or with 'starbench-cli catalogue download' (starbench.download_catalogue in Python)";
}

std::string what_to_do(const ConeQuery& query, bool spectra) {
    return "Download this part of the sky where there is a network, " +
           download_text(query, spectra) +
           ", or allow online queries (in the program: Edit > Settings > Star Catalogue).";
}

bool same_folder(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code error;
    if (std::filesystem::equivalent(a, b, error) && !error) {
        return true;
    }
    const auto clean = [](const std::filesystem::path& path) {
        std::error_code ignored;
        const std::filesystem::path full = std::filesystem::weakly_canonical(path, ignored);
        return ignored ? path.lexically_normal() : full;
    };
    return clean(a) == clean(b);
}

class LayeredCatalogue final : public StarCatalogue {
  public:
    LayeredCatalogue(CatalogueSettings settings, bool local_only)
        : settings_(std::move(settings)), local_only_(local_only) {
        if (!settings_.local_folder.empty()) {
            local_.emplace(settings_.local_folder);
        }
        if (!local_only_ && !settings_.cache_folder.empty()) {
            cache_.emplace(settings_.cache_folder);
            // A cache in the folder of the local catalogue keeps what it fetches for good: what
            // was downloaded there is never deleted to make room.
            trim_cache_ = !local_ || !same_folder(settings_.local_folder, settings_.cache_folder);
        }
    }

    std::string identity() const override {
        // Every service, the cache and a local catalogue give the stars of the same release;
        // what a local catalogue holds, and whether the services may be asked beyond it, decide
        // how deep the stars go.
        std::string text(detail::gaia_sources.name);
        if (!settings_.local_folder.empty()) {
            std::vector<std::string> files;
            std::error_code error;
            for (std::filesystem::recursive_directory_iterator entry(settings_.local_folder, error),
                 end;
                 !error && entry != end; entry.increment(error)) {
                std::error_code ignored;
                if (!entry->is_regular_file(ignored)) {
                    continue;
                }
                const std::uintmax_t size = entry->file_size(ignored);
                const auto time = entry->last_write_time(ignored);
                const std::u8string name =
                    entry->path().lexically_relative(settings_.local_folder).generic_u8string();
                files.push_back(std::string(name.begin(), name.end()) + " " + std::to_string(size) +
                                " " +
                                starbench::detail::file_time_text(time.time_since_epoch().count()));
            }
            std::sort(files.begin(), files.end());
            std::string listing;
            for (const std::string& file : files) {
                listing += file + "\n";
            }
            text += ", local " + detail::sha256_hex(listing);
        }
        if (!local_only_ && settings_.transport) {
            text += ", online";
        }
        return text;
    }

    SurveyCutout survey_cutout(const SurveyCutoutRequest& request,
                               const QueryControl& control) const override {
        if (local_only_) {
            // A local catalogue alone holds stars, and asks nothing online.
            CatalogueSettings offline;
            return fetch_survey_cutout(offline, request, control);
        }
        return fetch_survey_cutout(settings_, request, control);
    }

    ConeResult query(const ConeQuery& raw_query, const QueryControl& control) const override {
        ConeQuery query = raw_query;
        check_cone(query.centre, query.radius, query.magnitude_limit);
        if (query.epoch && !(std::abs(*query.epoch - detail::gaia_sources.epoch) <= 1000.0)) {
            throw std::invalid_argument("the epoch must be within 1000 years of 2016");
        }
        query.centre = normalised(query.centre);
        check_cancel(control);

        const double epoch = query.epoch.value_or(detail::gaia_sources.epoch);
        const std::vector<std::int64_t> needed =
            tiles_of_cone(query.centre, query.radius + tile_margin(epoch));

        // Tiles read from the folders and fetched, owned here; chosen points into them.
        std::map<std::int64_t, StoredTile> local_tiles;
        std::map<std::int64_t, StoredTile> cached_tiles;
        std::map<std::int64_t, StoredTile> online_tiles;
        std::map<std::int64_t, TileSource> chosen;
        for (const std::int64_t index : needed) {
            choose(index, query.magnitude_limit, local_tiles, cached_tiles, chosen);
        }
        ConeResult result = assemble(query, needed, chosen);
        Figures figures(control);
        figures.bulk = &settings_.bulk_files;
        figures.kept = cache_.has_value();
        CatalogueProgress& now = figures.now;
        now.magnitude_limit = query.magnitude_limit;
        now.tiles = needed.size();
        std::vector<std::int64_t> missing;
        for (const std::int64_t index : needed) {
            const TileSource& source = chosen[index];
            if (source.tile == nullptr || source.tile->complete_through < query.magnitude_limit) {
                missing.push_back(index);
            } else if (source.origin == TileSource::Origin::local) {
                ++now.local_tiles;
            } else {
                ++now.cached_tiles;
            }
        }
        const bool determined_here = determined(query, result);
        if (determined_here || query.stored_only) {
            // Brighter stars than the limit can already give the answer; a query of the stored
            // tiles alone takes them as deep as they go.
            now.local_tiles = result.local_tiles;
            now.cached_tiles = result.cached_tiles;
            missing.clear();
        }
        now.step = CatalogueProgress::Step::stored;
        now.tiles_to_fetch = missing.size();
        figures.tell();
        if (query.stored_only && !std::isfinite(result.complete_through)) {
            figures.say("The stored sky tiles do not cover " +
                        cone_text(query.centre, query.radius));
        } else if (missing.empty()) {
            CatalogueProgress told = now;
            if (query.stored_only) {
                told.magnitude_limit = result.complete_through;
            }
            figures.say(stored_text(told));
        }
        // fetch_tiles counts the tiles of its requests itself.
        now.tiles_to_fetch = 0;
        std::size_t requests = 0;
        bool permitted = false;
        // What a failed request leaves: the tiles and spectra fetched before it, in the cache.
        const std::string kept_in = cache_ ? "the cache" : "";
        try {
            if (!determined_here && !query.stored_only) {
                std::optional<double> local_depth;
                if (std::all_of(needed.begin(), needed.end(),
                                [&](std::int64_t index) { return local_tiles.contains(index); })) {
                    local_depth = std::numeric_limits<double>::infinity();
                    for (const auto& [index, tile] : local_tiles) {
                        local_depth = std::min(*local_depth, tile.complete_through);
                    }
                }
                HttpTransport& transport =
                    online(query, missing.size(), permitted, "stars", local_depth);
                std::vector<RequestGroup> groups =
                    plan_requests(missing, query.magnitude_limit, transport.row_limit());
                while (!groups.empty()) {
                    Fetched fetched = fetch_tiles(
                        transport, groups, query.magnitude_limit, figures,
                        [&](StoredTile&& tile) {
                            if (cache_) {
                                cache_->write_tile(tile);
                            }
                            const std::int64_t index = tile.index;
                            online_tiles[index] = std::move(tile);
                            chosen[index] = {&online_tiles[index], TileSource::Origin::online};
                        },
                        [&](StoredTile&& tile) {
                            // A tile around the field that the files of Gaia DR3 brought.
                            if (cache_) {
                                store_unless_deeper(*cache_, tile);
                            }
                        });
                    requests += fetched.requests;
                    result = assemble(query, needed, chosen);
                    if (determined(query, result)) {
                        break;
                    }
                    groups = std::move(fetched.again);
                }
            }
            if (query.spectra) {
                add_spectra(query, result, permitted, requests, figures);
            }
        } catch (const CatalogueCancelled&) {
            throw;
        } catch (const CatalogueError& error) {
            throw CatalogueError(error.what() + kept_text(now, kept_in));
        }
        result.requests = requests;
        if (cache_ && trim_cache_ && requests > 0) {
            cache_->trim(settings_.cache_budget,
                         std::set<std::int64_t>(needed.begin(), needed.end()));
        }
        now.step = CatalogueProgress::Step::answered;
        now.answer_sources = result.stars.size();
        figures.tell();
        return result;
    }

  private:
    void choose(std::int64_t index, double limit, std::map<std::int64_t, StoredTile>& local_tiles,
                std::map<std::int64_t, StoredTile>& cached_tiles,
                std::map<std::int64_t, TileSource>& chosen) const {
        TileSource best;
        if (local_) {
            if (auto tile = local_->read_tile(index)) {
                local_tiles[index] = std::move(*tile);
                best = {&local_tiles[index], TileSource::Origin::local};
                if (best.tile->complete_through >= limit) {
                    chosen[index] = best;
                    return;
                }
            }
        }
        if (cache_) {
            if (auto tile = cache_->read_tile(index)) {
                cached_tiles[index] = std::move(*tile);
                const StoredTile* cached = &cached_tiles[index];
                if (best.tile == nullptr ||
                    cached->complete_through > best.tile->complete_through) {
                    best = {cached, TileSource::Origin::cache};
                    cache_->touch(index);
                }
            }
        }
        chosen[index] = best;
    }

    /// The transport, once it is clear that the query may use it; otherwise a CatalogueError
    /// that says what is missing and what to do.
    /// local_depth is the magnitude down to which the local catalogue holds every tile of the
    /// cone, if it holds them all.
    HttpTransport& online(const ConeQuery& query, std::size_t tiles, bool& permitted,
                          std::string_view what, std::optional<double> local_depth = {}) const {
        const bool spectra = what != "stars";
        const std::string missing =
            !spectra ? "has no stars down to G = " + detail::number_text(query.magnitude_limit) +
                           " for " + cone_text(query.centre, query.radius)
                     : "lacks sampled spectra of stars in " + cone_text(query.centre, query.radius);
        std::string local_state = "does not cover it";
        if (!spectra && local_depth) {
            local_state = "has it only down to " + magnitude_text(*local_depth);
        }
        std::string stored;
        if (local_ && cache_) {
            stored = "the local catalogue in " + detail::path_text(local_->folder()) + " " +
                     local_state + ", nor does the cache";
        } else if (local_) {
            stored =
                "the local catalogue in " + detail::path_text(local_->folder()) + " " + local_state;
        } else if (cache_) {
            stored = "the cache does not cover it";
        } else {
            stored = "there is no local catalogue";
        }
        if (local_only_) {
            throw CatalogueError("The local catalogue in " + detail::path_text(local_->folder()) +
                                 " " + missing + (spectra ? "" : ": it " + local_state) +
                                 ". Download this part of the sky into it, " +
                                 download_text(query, spectra) + ".");
        }
        if (settings_.transport == nullptr) {
            throw CatalogueError("The star catalogue " + missing + ": " + stored +
                                 ", and online queries are off. " + what_to_do(query, spectra));
        }
        if (!permitted && settings_.permit_online) {
            OnlineQueryNotice notice;
            notice.centre = query.centre;
            notice.radius = query.radius;
            notice.tiles = tiles;
            for (const CatalogueService& service : detail::catalogue_services()) {
                if (service.protocol == CatalogueService::Protocol::gaia_bulk) {
                    if (!settings_.transport->fetches_files()) {
                        continue;
                    }
                    notice.bulk_host = service.host;
                }
                notice.hosts.emplace_back(service.host);
            }
            notice.host = notice.hosts.front();
            if (!settings_.permit_online(notice)) {
                throw CatalogueError("The star catalogue " + missing + ": " + stored +
                                     ", and the online query was not allowed. " +
                                     what_to_do(query, spectra));
            }
        }
        permitted = true;
        return *settings_.transport;
    }

    void add_spectra(const ConeQuery& query, ConeResult& result, bool& permitted,
                     std::size_t& requests, Figures& figures) const {
        std::map<std::int64_t, std::vector<std::size_t>> by_tile;
        for (std::size_t i = 0; i < result.stars.size(); ++i) {
            if (result.stars[i].source.has_spectrum) {
                by_tile[detail::pixel_of_source_id(tile_order, result.stars[i].source.source_id)]
                    .push_back(i);
            }
        }
        std::vector<std::int64_t> missing;
        std::size_t wanted = 0;
        for (const auto& [tile, stars] : by_tile) {
            std::map<std::int64_t, SampledSpectrum> stored;
            if (local_) {
                stored = local_->read_spectra(tile);
            }
            if (cache_) {
                for (auto& [id, spectrum] : cache_->read_spectra(tile)) {
                    stored.emplace(id, spectrum);
                }
            }
            wanted += stars.size();
            for (const std::size_t i : stars) {
                CatalogueStar& star = result.stars[i];
                if (const auto found = stored.find(star.source.source_id); found != stored.end()) {
                    star.spectrum = std::make_shared<const SampledSpectrum>(found->second);
                } else {
                    missing.push_back(star.source.source_id);
                }
            }
        }
        CatalogueProgress& now = figures.now;
        now.spectra = wanted;
        now.stored_spectra = wanted - missing.size();
        if (missing.empty() || query.stored_only) {
            return;
        }
        std::sort(missing.begin(), missing.end());
        HttpTransport& transport = online(query, 0, permitted, "spectra");
        std::map<std::int64_t, CatalogueStar*> by_id;
        for (CatalogueStar& star : result.stars) {
            by_id.emplace(star.source.source_id, &star);
        }
        // Each part goes into the cache as it comes, so that a failure later keeps it.
        fetch_spectra(
            transport, missing, figures, requests,
            [&](std::map<std::int64_t, SampledSpectrum>&& fetched, DataOrigin origin) {
                std::map<std::int64_t, std::map<std::int64_t, SampledSpectrum>> to_store;
                for (const auto& [id, spectrum] : fetched) {
                    if (const auto found = by_id.find(id); found != by_id.end()) {
                        found->second->spectrum = std::make_shared<const SampledSpectrum>(spectrum);
                    }
                    to_store[detail::pixel_of_source_id(tile_order, id)].emplace(id, spectrum);
                }
                if (cache_) {
                    for (const auto& [tile, spectra] : to_store) {
                        cache_->add_spectra(tile, spectra, detail::origin_bit(origin));
                    }
                }
            },
            [&](const std::map<std::int64_t, SampledSpectrum>& file) {
                // Every spectrum of a file of Gaia DR3, for the fields around this one.
                if (cache_) {
                    for (const auto& [tile, spectra] : spectra_by_tile(file)) {
                        cache_->add_spectra(tile, spectra,
                                            detail::origin_bit(DataOrigin::gaia_bulk));
                    }
                }
            });
    }

    CatalogueSettings settings_;
    bool local_only_;
    bool trim_cache_ = true;
    std::optional<TileStore> local_;
    std::optional<TileStore> cache_;
};

// --- Downloading -------------------------------------------------------------------------------

/// The bytes of a tile file: its header and a record per star (tile_store.cpp).
constexpr double tile_header_bytes = 64.0;
constexpr double tile_record_bytes = 52.0;
/// The bytes of a spectrum in a spectrum file.
constexpr double spectrum_record_bytes = 8.0 + 2.0 * 4.0 * SampledSpectrum::samples;
/// The archive publishes sampled spectra for sources brighter than this.
constexpr double faintest_spectra = detail::gaia_spectra.faintest;
/// The files of Gaia DR3 for bulk download (gaia_bulk.h): about 534000 sources of every magnitude
/// a file (1.8 billion in 3386 files), and about 3.3 kB a sampled spectrum in the compressed files
/// of the spectra (as their first megabytes show), so that the whole table of the spectra, about
/// as many as stars down to G = 15, takes about 100 GB.
constexpr double sources_per_bulk_file = 534000.0;
constexpr double bulk_bytes_per_spectrum = 3300.0;
constexpr double bulk_files = 3386.0;

/// A rough count for a sentence: "about 2.5 million", "about 51 000".
std::string rough_count(double count) {
    if (count >= 1e9) {
        return detail::number_text(std::round(count / 1e8) / 10.0) + " billion";
    }
    if (count >= 1e6) {
        return detail::number_text(std::round(count / 1e5) / 10.0) + " million";
    }
    // Two significant digits.
    const double step = count >= 100.0 ? std::pow(10.0, std::floor(std::log10(count)) - 1.0) : 1.0;
    return detail::integer_text(static_cast<std::int64_t>(std::round(count / step) * step));
}

/// Bytes in decimal units with one decimal: "6.9 GB".
std::string rough_bytes(double bytes) {
    constexpr std::array<std::pair<double, std::string_view>, 3> units{
        {{1e9, "GB"}, {1e6, "MB"}, {1e3, "kB"}}};
    for (const auto& [size, unit] : units) {
        if (bytes >= size) {
            return detail::number_text(std::round(bytes / size * 10.0) / 10.0) + " " +
                   std::string(unit);
        }
    }
    return detail::integer_text(static_cast<std::int64_t>(bytes)) + " bytes";
}

/// The faintest G of the spectra of a download.
double spectra_through(const CatalogueDownloadRequest& request) {
    return std::min({request.spectra_limit, request.magnitude_limit, faintest_spectra});
}

void check_download(const CatalogueDownloadRequest& request) {
    if (request.whole_sky) {
        if (!(request.magnitude_limit >= -2.0 &&
              request.magnitude_limit <= whole_sky_faintest_limit)) {
            throw std::invalid_argument(
                "the magnitude limit of a download of the whole sky must be from -2 to " +
                detail::number_text(whole_sky_faintest_limit) +
                ": further down a sky tile in the Milky Way holds more stars than one request to "
                "the archive returns, and the whole sky takes several gigabytes; download a "
                "region for fainter stars");
        }
    } else {
        check_cone(request.centre, request.radius, request.magnitude_limit);
    }
    if (!request.spectra) {
        return;
    }
    if (!std::isfinite(request.spectra_limit)) {
        throw std::invalid_argument("the magnitude limit of the spectra must be a number");
    }
    if (request.most_spectra == 0) {
        throw std::invalid_argument("the most spectra must be at least 1");
    }
    if (request.whole_sky) {
        // Every star down to the limit has a spectrum, near enough, for the size.
        const double count = detail::estimated_sky_sources(spectra_through(request));
        throw std::invalid_argument(
            "spectra are downloaded for a region only, not for the whole sky: down to " +
            magnitude_text(spectra_through(request)) + " the whole sky has about " +
            rough_count(count) + " stars with a spectrum, which would take about " +
            rough_count(std::ceil(count / static_cast<double>(detail::spectrum_request_sources))) +
            " requests and " + rough_bytes(count * spectrum_record_bytes) + ", or " +
            rough_bytes(detail::estimated_sky_sources(faintest_spectra) * bulk_bytes_per_spectrum) +
            " of the files of Gaia DR3 for bulk download. Download the stars of the whole sky "
            "without spectra, and spectra for a region "
            "(a centre and a radius) around the images to calibrate");
    }
}

/// The tiles of the region, ascending.
std::vector<std::int64_t> download_tiles(const CatalogueDownloadRequest& request) {
    if (request.whole_sky) {
        std::vector<std::int64_t> all(static_cast<std::size_t>(detail::healpix_pixels(tile_order)));
        for (std::size_t i = 0; i < all.size(); ++i) {
            all[i] = static_cast<std::int64_t>(i);
        }
        return all;
    }
    // The margin of build_local_catalogue: source_id holds a position rounded to an arcminute.
    return tiles_of_cone(normalised(request.centre), request.radius + 2.0 / 60.0);
}

/// The cache, unless it is none or the folder of the download itself.
std::optional<TileStore> other_cache(const std::filesystem::path& cache_folder,
                                     const std::filesystem::path& folder) {
    std::optional<TileStore> cache;
    if (!cache_folder.empty() && !same_folder(cache_folder, folder)) {
        cache.emplace(cache_folder);
    }
    return cache;
}

/// Where the tiles of a region are: stored in the folder down to the limit, in the cache so, or
/// missing; each ascending.
struct Survey {
    std::vector<std::int64_t> stored;
    std::vector<std::int64_t> cached;
    std::vector<std::int64_t> missing;
};

Survey survey_tiles(const TileStore& store, const std::optional<TileStore>& cache,
                    const std::vector<std::int64_t>& tiles, double limit,
                    const QueryControl& control) {
    // Only files that are there are opened: a whole sky has 49152 tiles.
    const std::vector<std::int64_t> in_store = store.tiles();
    const std::vector<std::int64_t> in_cache = cache ? cache->tiles() : std::vector<std::int64_t>();
    Survey survey;
    for (const std::int64_t index : tiles) {
        if ((index & 1023) == 0) {
            check_cancel(control);
        }
        if (std::binary_search(in_store.begin(), in_store.end(), index)) {
            if (const auto summary = store.read_summary(index);
                summary && summary->complete_through >= limit) {
                survey.stored.push_back(index);
                continue;
            }
        }
        if (std::binary_search(in_cache.begin(), in_cache.end(), index)) {
            if (const auto summary = cache->read_summary(index);
                summary && summary->complete_through >= limit) {
                survey.cached.push_back(index);
                continue;
            }
        }
        survey.missing.push_back(index);
    }
    return survey;
}

/// A star whose spectrum a download wants.
struct SpectrumCandidate {
    float g = 0.0F;
    std::int64_t source_id = 0;
    std::int64_t tile = 0;
};

bool brighter(const SpectrumCandidate& a, const SpectrumCandidate& b) {
    return a.g != b.g ? a.g < b.g : a.source_id < b.source_id;
}

/// The stars of a tile that have a spectrum down to through.
void add_candidates(const StoredTile& tile, double through,
                    std::vector<SpectrumCandidate>& candidates) {
    for (const CatalogueSource& source : tile.sources) {
        if (source.has_spectrum && source.g <= through) {
            candidates.push_back({source.g, source.source_id, tile.index});
        }
    }
}

/// The spectra a download of a region fetches after its tiles: those of the brightest stars with
/// a spectrum (at most most_spectra) that the folder lacks, copied from the cache where it has
/// them, else fetched in parts, each stored as it comes.
void download_spectra(const TileStore& store, const std::optional<TileStore>& cache,
                      const std::vector<std::int64_t>& tiles,
                      const CatalogueDownloadRequest& request, HttpTransport& transport,
                      Figures& figures, CatalogueDownloadReport& report) {
    const QueryControl& control = figures.control();
    std::vector<SpectrumCandidate> candidates;
    for (const std::int64_t index : tiles) {
        check_cancel(control);
        if (const auto tile = store.read_tile(index)) {
            add_candidates(*tile, spectra_through(request), candidates);
        }
    }
    std::sort(candidates.begin(), candidates.end(), brighter);
    if (candidates.size() > request.most_spectra) {
        candidates.resize(request.most_spectra);
    }
    std::map<std::int64_t, std::vector<std::int64_t>> by_tile;
    for (const SpectrumCandidate& candidate : candidates) {
        by_tile[candidate.tile].push_back(candidate.source_id);
    }
    std::vector<std::int64_t> missing;
    for (const auto& [index, ids] : by_tile) {
        check_cancel(control);
        const std::set<std::int64_t> stored = store.spectrum_ids(index);
        std::vector<std::int64_t> lacking;
        for (const std::int64_t id : ids) {
            if (!stored.contains(id)) {
                lacking.push_back(id);
            }
        }
        if (cache && !lacking.empty()) {
            std::map<std::int64_t, SampledSpectrum> copied;
            for (auto& [id, spectrum] : cache->read_spectra(index)) {
                if (std::find(lacking.begin(), lacking.end(), id) != lacking.end()) {
                    copied.emplace(id, spectrum);
                }
            }
            store.add_spectra(index, copied, cache->spectra_origins(index));
            report.copied_spectra += copied.size();
            std::erase_if(lacking, [&](std::int64_t id) { return copied.contains(id); });
        }
        missing.insert(missing.end(), lacking.begin(), lacking.end());
    }
    CatalogueProgress& now = figures.now;
    now.spectra = candidates.size();
    now.stored_spectra = candidates.size() - missing.size();
    figures.tell();
    if (missing.empty()) {
        figures.say("The spectra of the " + count_text(candidates.size(), "star", "stars") +
                    " with one down to " + magnitude_text(spectra_through(request)) +
                    " are stored");
        return;
    }
    std::sort(missing.begin(), missing.end());
    std::size_t requests = 0;
    // The files of Gaia DR3 hold every spectrum of a region in a few requests, where the archive
    // takes one per 50 stars: they are asked first.
    figures.bulk_first = true;
    fetch_spectra(
        transport, missing, figures, requests,
        [&](std::map<std::int64_t, SampledSpectrum>&& fetched, DataOrigin origin) {
            for (const auto& [index, spectra] : spectra_by_tile(fetched)) {
                store.add_spectra(index, spectra, detail::origin_bit(origin));
            }
            report.spectra += fetched.size();
        },
        [&](const std::map<std::int64_t, SampledSpectrum>& file) {
            for (const auto& [index, spectra] : spectra_by_tile(file)) {
                store.add_spectra(index, spectra, detail::origin_bit(DataOrigin::gaia_bulk));
            }
        });
    figures.bulk_first = false;
}

#if defined(_WIN32)
std::filesystem::path environment_folder(const wchar_t* name) {
#if defined(__MINGW32__)
    const wchar_t* found = _wgetenv(name);
    return found != nullptr ? std::filesystem::path(found) : std::filesystem::path();
#else
    wchar_t* value = nullptr;
    std::size_t size = 0;
    if (_wdupenv_s(&value, &size, name) != 0 || value == nullptr) {
        return {};
    }
    std::filesystem::path result(value);
    std::free(value);
    return result;
#endif
}
#else
std::filesystem::path environment_folder(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr && *value != '\0' ? std::filesystem::path(value)
                                              : std::filesystem::path();
}
#endif

} // namespace

SkyPosition position_at_epoch(const CatalogueSource& source, double epoch) {
    if (!std::isfinite(source.pm_ra) || !std::isfinite(source.pm_dec)) {
        return source.position;
    }
    const double ra = source.position.ra * degree;
    const double dec = source.position.dec * degree;
    const double years = epoch - detail::gaia_sources.epoch;
    // Milliarcseconds to radians.
    constexpr double mas = degree / 3600.0 / 1000.0;
    const double east = static_cast<double>(source.pm_ra) * mas * years;
    const double north = static_cast<double>(source.pm_dec) * mas * years;
    // The unit vector, and the directions of growing right ascension (p) and declination (q).
    const double x =
        std::cos(dec) * std::cos(ra) - east * std::sin(ra) - north * std::sin(dec) * std::cos(ra);
    const double y =
        std::cos(dec) * std::sin(ra) + east * std::cos(ra) - north * std::sin(dec) * std::sin(ra);
    const double z = std::sin(dec) + north * std::cos(dec);
    double new_ra = std::atan2(y, x) / degree;
    if (new_ra < 0.0) {
        new_ra += 360.0;
    }
    if (new_ra >= 360.0) {
        new_ra = 0.0;
    }
    return {new_ra, std::atan2(z, std::hypot(x, y)) / degree};
}

std::string catalogue_user_agent() { return "Starbench/" + std::string(version()); }

HttpPartResponse HttpTransport::get_part(const HttpPartRequest& request,
                                         const std::atomic<bool>* /*cancel*/,
                                         const std::function<void(const TransferProgress&)>&
                                         /*received*/) {
    throw CatalogueError("this transport cannot fetch parts of files (" +
                         detail::url_host(request.url) + ")");
}

HttpResponse HttpTransport::get(const HttpRequest& request, const std::atomic<bool>* /*cancel*/) {
    throw CatalogueError("this transport cannot fetch pages (" + detail::url_host(request.url) +
                         ")");
}

SurveyCutout StarCatalogue::survey_cutout(const SurveyCutoutRequest& /*request*/,
                                          const QueryControl& /*control*/) const {
    throw CatalogueError("this star catalogue cannot fetch survey data");
}

std::string StarCatalogue::identity() const { return {}; }

std::unique_ptr<StarCatalogue> open_local_catalogue(std::filesystem::path folder) {
    CatalogueSettings settings;
    settings.local_folder = std::move(folder);
    if (settings.local_folder.empty()) {
        throw std::invalid_argument("the local catalogue needs a folder");
    }
    return std::make_unique<LayeredCatalogue>(std::move(settings), true);
}

std::unique_ptr<StarCatalogue> open_star_catalogue(CatalogueSettings settings) {
    return std::make_unique<LayeredCatalogue>(std::move(settings), false);
}

StoredDepthAnswer query_as_deep_as_stored(const StarCatalogue& catalogue, const ConeQuery& query,
                                          const QueryControl& control) {
    try {
        return StoredDepthAnswer{.result = catalogue.query(query, control), .shortfall = {}};
    } catch (const CatalogueCancelled&) {
        throw;
    } catch (const CatalogueError& error) {
        ConeQuery stored = query;
        stored.stored_only = true;
        ConeResult result = catalogue.query(stored, control);
        if (result.stars.empty() || !std::isfinite(result.complete_through)) {
            throw;
        }
        result.complete_through = std::min(result.complete_through, query.magnitude_limit);
        return StoredDepthAnswer{.result = std::move(result), .shortfall = error.what()};
    }
}

CatalogueBuildReport build_local_catalogue(const std::filesystem::path& folder,
                                           const CatalogueBuildRequest& request,
                                           HttpTransport& transport,
                                           const std::filesystem::path& cache_folder,
                                           const QueryControl& control) {
    check_cone(request.centre, request.radius, request.magnitude_limit);
    if (request.spectra && !std::isfinite(request.spectra_limit)) {
        throw std::invalid_argument("the magnitude limit of the spectra must be a number");
    }
    TileStore store(folder);
    std::optional<TileStore> cache;
    if (!cache_folder.empty()) {
        cache.emplace(cache_folder);
    }
    const SkyPosition centre = normalised(request.centre);
    const std::vector<std::int64_t> tiles = tiles_of_cone(centre, request.radius + 2.0 / 60.0);
    CatalogueBuildReport report_out;
    report_out.tiles = tiles.size();
    std::vector<std::int64_t> missing;
    for (const std::int64_t index : tiles) {
        check_cancel(control);
        if (const auto summary = store.read_summary(index);
            summary && summary->complete_through >= request.magnitude_limit) {
            ++report_out.kept_tiles;
            continue;
        }
        if (cache) {
            if (auto tile = cache->read_tile(index);
                tile && tile->complete_through >= request.magnitude_limit) {
                store.write_tile(*tile);
                store.add_spectra(index, cache->read_spectra(index), cache->spectra_origins(index));
                ++report_out.copied_tiles;
                continue;
            }
        }
        missing.push_back(index);
    }
    Figures figures(control);
    figures.work_name = "build";
    figures.now.magnitude_limit = request.magnitude_limit;
    figures.now.tiles = tiles.size();
    figures.now.local_tiles = report_out.kept_tiles;
    figures.now.cached_tiles = report_out.copied_tiles;
    figures.tell();
    double complete = std::numeric_limits<double>::infinity();
    try {
        std::vector<RequestGroup> groups =
            plan_requests(missing, request.magnitude_limit, transport.row_limit());
        for (bool first = true; !groups.empty(); first = false) {
            Fetched fetched = fetch_tiles(
                transport, groups, request.magnitude_limit, figures,
                [&](StoredTile&& tile) { store.write_tile(tile); },
                [&](StoredTile&& tile) { store_unless_deeper(store, tile); });
            report_out.requests += fetched.requests;
            report_out.fetched_tiles += first ? fetched.tiles : 0;
            groups = std::move(fetched.again);
        }
        for (const std::int64_t index : tiles) {
            check_cancel(control);
            const auto tile = store.read_tile(index);
            if (!tile) {
                throw CatalogueError("the catalogue file " +
                                     detail::path_text(store.tile_path(index)) +
                                     " cannot be read back");
            }
            complete = std::min(complete, tile->complete_through);
            if (!request.spectra) {
                continue;
            }
            const auto stored = store.read_spectra(index);
            std::vector<std::int64_t> wanted;
            for (const CatalogueSource& source : tile->sources) {
                if (source.has_spectrum && source.g <= request.spectra_limit &&
                    !stored.contains(source.source_id)) {
                    wanted.push_back(source.source_id);
                }
            }
            if (wanted.empty()) {
                continue;
            }
            std::sort(wanted.begin(), wanted.end());
            std::map<std::int64_t, SampledSpectrum> from_cache;
            if (cache) {
                for (const auto& [id, spectrum] : cache->read_spectra(index)) {
                    if (std::binary_search(wanted.begin(), wanted.end(), id)) {
                        from_cache.emplace(id, spectrum);
                    }
                }
                std::erase_if(wanted, [&](std::int64_t id) { return from_cache.contains(id); });
                store.add_spectra(index, from_cache, cache->spectra_origins(index));
            }
            // In parts, each stored as it comes, so that a cancelled or failed build keeps what
            // it fetched.
            fetch_spectra(
                transport, wanted, figures, report_out.requests,
                [&](std::map<std::int64_t, SampledSpectrum>&& spectra, DataOrigin origin) {
                    store.add_spectra(index, spectra, detail::origin_bit(origin));
                    report_out.spectra += spectra.size();
                },
                [&](const std::map<std::int64_t, SampledSpectrum>& file) {
                    for (const auto& [file_tile, spectra] : spectra_by_tile(file)) {
                        store.add_spectra(file_tile, spectra,
                                          detail::origin_bit(DataOrigin::gaia_bulk));
                    }
                });
        }
    } catch (const CatalogueCancelled&) {
        throw;
    } catch (const CatalogueError& error) {
        throw CatalogueError(error.what() + kept_text(figures.now, "the local catalogue"));
    }
    report_out.complete_through = tiles.empty() ? request.magnitude_limit : complete;
    figures.now.step = CatalogueProgress::Step::answered;
    figures.tell();
    return report_out;
}

CatalogueDownloadPlan plan_catalogue_download(const std::filesystem::path& folder,
                                              const CatalogueDownloadRequest& request,
                                              const std::filesystem::path& cache_folder) {
    check_download(request);
    const double limit = request.magnitude_limit;
    const std::vector<std::int64_t> tiles = download_tiles(request);
    const TileStore store(folder);
    const std::optional<TileStore> cache = other_cache(cache_folder, folder);
    const Survey survey = survey_tiles(store, cache, tiles, limit, {});

    CatalogueDownloadPlan plan;
    plan.tiles = tiles.size();
    plan.stored_tiles = survey.stored.size();
    plan.cached_tiles = survey.cached.size();
    plan.missing_tiles = survey.missing.size();
    plan.requests = plan_requests(survey.missing, limit, gaia_archive_row_limit).size();
    const auto all_tiles = static_cast<double>(detail::healpix_pixels(tile_order));
    const auto sum = [](const std::vector<double>& values) {
        return std::accumulate(values.begin(), values.end(), 0.0);
    };
    plan.missing_stars = sum(estimated_tile_sources(survey.missing, limit));
    plan.region_stars = sum(estimated_tile_sources(tiles, limit));
    plan.missing_bytes = static_cast<std::uint64_t>(
        std::llround(tile_header_bytes * static_cast<double>(plan.missing_tiles) +
                     tile_record_bytes * plan.missing_stars));
    plan.folder_bytes = store.size();

    if (request.spectra) {
        const double through = spectra_through(request);
        // Exact for the tiles that are there (in the folder or, to be copied, in the cache).
        std::vector<SpectrumCandidate> known;
        std::set<std::int64_t> have;
        for (const auto* list : {&survey.stored, &survey.cached}) {
            const bool in_cache = list == &survey.cached;
            for (const std::int64_t index : *list) {
                const auto tile = in_cache ? cache->read_tile(index) : store.read_tile(index);
                if (!tile) {
                    continue;
                }
                const std::size_t before = known.size();
                add_candidates(*tile, through, known);
                if (known.size() == before) {
                    continue;
                }
                have.merge(store.spectrum_ids(index));
                if (cache) {
                    have.merge(cache->spectrum_ids(index));
                }
            }
        }
        std::sort(known.begin(), known.end(), brighter);
        const double unknown = sum(estimated_tile_sources(survey.missing, through));
        plan.spectra_estimated = plan.missing_tiles > 0;
        const auto stored_among = [&](std::size_t count) {
            return static_cast<std::size_t>(std::count_if(
                known.begin(), known.begin() + static_cast<std::ptrdiff_t>(count),
                [&](const SpectrumCandidate& star) { return have.contains(star.source_id); }));
        };
        plan.spectra_through = through;
        if (!plan.spectra_estimated) {
            plan.spectra = std::min(known.size(), request.most_spectra);
            if (known.size() > request.most_spectra) {
                plan.spectra_through = static_cast<double>(known[plan.spectra - 1].g);
            }
            plan.stored_spectra = stored_among(plan.spectra);
        } else {
            const double total = static_cast<double>(known.size()) + unknown;
            plan.spectra = static_cast<std::size_t>(
                std::llround(std::min(total, static_cast<double>(request.most_spectra))));
            if (total > static_cast<double>(request.most_spectra)) {
                const double area =
                    static_cast<double>(plan.tiles) * detail::sky_area_square_degrees / all_tiles;
                // How dense the region is compared with the mean, by the model.
                const double share = sum(estimated_tile_sources(tiles, through)) /
                                     (detail::estimated_sky_sources(through) / all_tiles *
                                      static_cast<double>(plan.tiles));
                plan.spectra_through = detail::limit_for_count(
                    area, static_cast<double>(request.most_spectra), share, -2.0, through);
            }
            plan.stored_spectra = std::min(plan.spectra, stored_among(known.size()));
        }
        plan.missing_spectra = plan.spectra - plan.stored_spectra;
        plan.spectrum_requests = (plan.missing_spectra + detail::spectrum_request_sources - 1) /
                                 detail::spectrum_request_sources;
        plan.spectra_bytes = static_cast<std::uint64_t>(
            std::llround(spectrum_record_bytes * static_cast<double>(plan.missing_spectra)));
        if (plan.missing_spectra > 0) {
            // The files that hold the region (one more for its edges), each with the spectra of
            // its area at the density of the region.
            const double all_sources = sum(estimated_tile_sources(tiles, 21.0));
            const double files =
                std::min(bulk_files, std::ceil(all_sources / sources_per_bulk_file) + 1.0);
            const double spectra_per_file = sources_per_bulk_file *
                                            sum(estimated_tile_sources(tiles, faintest_spectra)) /
                                            std::max(all_sources, 1.0);
            plan.spectrum_files = static_cast<std::size_t>(files);
            plan.spectrum_file_bytes = static_cast<std::uint64_t>(
                std::llround(files * spectra_per_file * bulk_bytes_per_spectrum));
        }
    }
    const std::size_t requests = plan.requests + plan.spectrum_requests;
    plan.pause_seconds = requests > 1
                             ? static_cast<double>(requests - 1) *
                                   std::chrono::duration<double>(catalogue_download_pause).count()
                             : 0.0;
    return plan;
}

CatalogueDownloadReport download_catalogue(const std::filesystem::path& folder,
                                           const CatalogueDownloadRequest& request,
                                           HttpTransport& transport,
                                           const std::filesystem::path& cache_folder,
                                           const CatalogueDownloadControl& control) {
    check_download(request);
    const double limit = request.magnitude_limit;
    const std::vector<std::int64_t> tiles = download_tiles(request);
    const TileStore store(folder);
    const std::optional<TileStore> cache = other_cache(cache_folder, folder);
    Pacer pacer(control);
    Figures figures(control, &pacer);
    figures.work_name = "download";
    figures.bulk = &control.bulk_files;
    CatalogueProgress& now = figures.now;
    now.magnitude_limit = limit;
    now.tiles = tiles.size();

    Survey survey = survey_tiles(store, cache, tiles, limit, control);
    CatalogueDownloadReport report_out;
    report_out.tiles = tiles.size();
    report_out.stored_tiles = survey.stored.size();
    for (const std::int64_t index : survey.cached) {
        check_cancel(control);
        if (auto tile = cache->read_tile(index); tile && tile->complete_through >= limit) {
            store.write_tile(*tile);
            store.add_spectra(index, cache->read_spectra(index), cache->spectra_origins(index));
            ++report_out.copied_tiles;
        } else {
            survey.missing.push_back(index);
        }
    }
    std::sort(survey.missing.begin(), survey.missing.end());
    std::vector<std::int64_t> missing = std::move(survey.missing);
    now.local_tiles = report_out.stored_tiles;
    now.cached_tiles = report_out.copied_tiles;
    figures.tell();
    figures.say(
        count_text(report_out.stored_tiles + report_out.copied_tiles, "sky tile", "sky tiles") +
        " of " + std::to_string(tiles.size()) + " are stored down to " + magnitude_text(limit) +
        " or further; " + count_text(missing.size(), "sky tile is", "sky tiles are") + " to fetch");
    try {
        std::vector<RequestGroup> groups = plan_requests(missing, limit, transport.row_limit());
        for (bool first = true; !groups.empty(); first = false) {
            Fetched fetched = fetch_tiles(
                transport, groups, limit, figures,
                [&](StoredTile&& tile) { store.write_tile(tile); },
                [&](StoredTile&& tile) { store_unless_deeper(store, tile); });
            report_out.fetched_tiles += first ? fetched.tiles : 0;
            groups = std::move(fetched.again);
        }
        if (request.spectra) {
            download_spectra(store, cache, tiles, request, transport, figures, report_out);
        }
    } catch (const CatalogueCancelled&) {
        throw;
    } catch (const CatalogueError& error) {
        throw CatalogueError(error.what() +
                             kept_text(now, "the local catalogue in " + detail::path_text(folder),
                                       "the download, started again,"));
    }
    double complete = std::numeric_limits<double>::infinity();
    for (const std::int64_t index : tiles) {
        const auto summary = store.read_summary(index);
        if (!summary) {
            throw CatalogueError("the catalogue file " + detail::path_text(store.tile_path(index)) +
                                 " cannot be read back");
        }
        complete = std::min(complete, summary->complete_through);
    }
    report_out.complete_through = tiles.empty() ? limit : complete;
    report_out.requests = now.requests_sent;
    report_out.bytes = now.bytes;
    report_out.service_errors = pacer.service_errors();
    now.step = CatalogueProgress::Step::answered;
    figures.tell();
    return report_out;
}

CatalogueCoverage describe_catalogue(const std::filesystem::path& folder) {
    const TileStore store(folder);
    CatalogueCoverage coverage;
    coverage.order = tile_order;
    coverage.faintest_common = std::numeric_limits<double>::infinity();
    for (const std::int64_t index : store.tiles()) {
        const auto summary = store.read_summary(index);
        if (!summary) {
            continue;
        }
        coverage.tile_indices.push_back(index);
        coverage.sources += static_cast<std::size_t>(summary->sources);
        coverage.spectra += static_cast<std::size_t>(store.spectrum_count(index));
        coverage.faintest_common = std::min(coverage.faintest_common, summary->complete_through);
        coverage.faintest = std::max(coverage.faintest, summary->complete_through);
    }
    coverage.tiles = coverage.tile_indices.size();
    if (coverage.tiles == 0) {
        coverage.faintest_common = 0.0;
    }
    coverage.area = static_cast<double>(coverage.tiles) * sky_area /
                    static_cast<double>(detail::healpix_pixels(tile_order));
    coverage.bytes = store.size();
    return coverage;
}

std::optional<double> catalogue_coverage_of(const std::filesystem::path& folder,
                                            const SkyPosition& centre, double radius) {
    check_cone(centre, radius, 0.0);
    const TileStore store(folder);
    double complete = std::numeric_limits<double>::infinity();
    for (const std::int64_t index : tiles_of_cone(normalised(centre), radius + 2.0 / 60.0)) {
        const auto summary = store.read_summary(index);
        if (!summary) {
            return std::nullopt;
        }
        complete = std::min(complete, summary->complete_through);
    }
    return complete;
}

std::uint64_t catalogue_size(const std::filesystem::path& folder) {
    return TileStore(folder).size();
}

void clear_catalogue(const std::filesystem::path& folder) { TileStore(folder).clear(); }

std::filesystem::path standard_catalogue_cache_folder() {
    std::filesystem::path base;
#if defined(_WIN32)
    base = environment_folder(L"LOCALAPPDATA");
    if (base.empty()) {
        return {};
    }
    return base / "Starbench" / "Starbench" / "cache" / "catalogue";
#elif defined(__APPLE__)
    base = environment_folder("HOME");
    if (base.empty()) {
        return {};
    }
    return base / "Library" / "Caches" / "Starbench" / "Starbench" / "catalogue";
#else
    base = environment_folder("XDG_CACHE_HOME");
    if (base.empty() || base.is_relative()) {
        const std::filesystem::path home = environment_folder("HOME");
        if (home.empty()) {
            return {};
        }
        base = home / ".cache";
    }
    return base / "Starbench" / "Starbench" / "catalogue";
#endif
}

std::filesystem::path standard_local_catalogue_folder() {
    std::filesystem::path base;
#if defined(_WIN32)
    base = environment_folder(L"LOCALAPPDATA");
    if (base.empty()) {
        return {};
    }
#elif defined(__APPLE__)
    base = environment_folder("HOME");
    if (base.empty()) {
        return {};
    }
    base = base / "Library" / "Application Support";
#else
    base = environment_folder("XDG_DATA_HOME");
    if (base.empty() || base.is_relative()) {
        const std::filesystem::path home = environment_folder("HOME");
        if (home.empty()) {
            return {};
        }
        base = home / ".local" / "share";
    }
#endif
    return base / "Starbench" / "Starbench" / "catalogue";
}

} // namespace starbench
