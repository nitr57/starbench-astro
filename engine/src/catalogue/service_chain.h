// SPDX-License-Identifier: GPL-3.0-or-later

// The online services that serve Gaia DR3, in the order in which a query asks them (the chain of
// starbench/star_catalogue.h), the time limits of their requests, and the memory of the running
// program of the services that could not answer lately.
//
// The chain:
//   1. the Gaia archive of ESA, gea.esac.esa.int (gaia_archive.h): a request for the stars of a
//      field takes a few hundred kB and seconds, one for 50 spectra about 450 kB;
//   2. the files of Gaia DR3 for bulk download, cdn.gea.esac.esa.int (gaia_bulk.h): static files
//      on a content delivery network, which have answered when the archive's services did not,
//      but hold every source of a region with all its columns: 210 to 235 MB of sources and 13
//      to 77 MB of spectra a file, read once for a region and kept in the form the catalogue
//      stores, so that later fields around it come from the disk;
//   3. VizieR at the CDS in Strasbourg, vizier.cds.unistra.fr (vizier.h): small answers, but a
//      minute or more per sky tile and one request per spectrum, and often no answer at all;
//   4. the mirrors of VizieR that the CDS lists and that serve HTTPS: at the Center for
//      Astrophysics | Harvard & Smithsonian, at IDIA in South Africa and at IUCAA in India.
//      (The mirrors in Tokyo and Beijing are listed with plain HTTP, which the engine does not
//      use; the mirror at INASAN in Russia is left out.)
// Sources and spectra are asked for separately: a service that cannot give spectra may still
// give sources (the archive's DataLink service and its TAP service fail independently). A download
// of the spectra of a region reads the files first (bulk_first): they hold every spectrum of the
// region in a few requests, where the archive takes one request per 50 stars. The files are read
// only through a transport that can fetch parts of files (HttpTransport::fetches_files), and
// only as far as the BulkFilePolicy allows.
//
// Time limits (HttpRequest): the connection may take service_connect_limit, so that a host that
// cannot be reached costs seconds. The archive's answer may keep silent, from the request to its
// first byte and between bytes, for 20 seconds plus a second per 100 kB expected, at most 90
// seconds; its whole request may take a minute plus a second per 20 kB expected, at most 5
// minutes. VizieR works through a whole cone before its rows come, and its mirrors can be slow:
// a request for the sources of a sky tile may take a minute or more, with long silences within
// it. Its answers may therefore keep silent for 90 seconds plus a second per 100 kB, at most 3
// minutes, and take 3 minutes plus a second per 5 kB, at most 10 minutes. A service that hangs
// costs its silence once; after that it is left out (catalogue_service_rest).

#pragma once

#include "catalogue/tile_store.h"

#include <starbench/star_catalogue.h>

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

/// What a request asks for.
enum class ServiceKind {
    sources,
    spectra,
};

/// One service of the chain.
struct CatalogueService {
    enum class Protocol {
        /// The TAP and DataLink services of the Gaia archive (gaia_archive.h).
        gaia_archive,
        /// The ASU interface of VizieR (vizier.h).
        vizier,
        /// The files of Gaia DR3 for bulk download (gaia_bulk.h).
        gaia_bulk,
    };
    Protocol protocol = Protocol::gaia_archive;
    /// Such as "VizieR at the CDS in Strasbourg".
    std::string_view name;
    std::string_view host;

    [[nodiscard]] DataOrigin origin() const noexcept {
        switch (protocol) {
        case Protocol::gaia_archive:
            return DataOrigin::gaia_archive;
        case Protocol::gaia_bulk:
            return DataOrigin::gaia_bulk;
        case Protocol::vizier:
            break;
        }
        return DataOrigin::vizier;
    }
    /// The name with the host in parentheses.
    [[nodiscard]] std::string label() const;
};

/// The services of the chain, in the order in which they are asked.
[[nodiscard]] const std::vector<CatalogueService>& catalogue_services();

/// The longest the connection to a service may take.
inline constexpr std::chrono::seconds service_connect_limit{10};

/// Sets the time limits of a request to a service of the protocol whose answer is expected to
/// take about so many kilobytes.
void set_request_limits(HttpRequest& request, double expected_kilobytes,
                        CatalogueService::Protocol protocol);

/// The host of a URL ("https://host/path" gives "host"); the URL itself if it has none.
[[nodiscard]] std::string url_host(std::string_view url);

/// A service that could not answer, as the running program remembers it.
struct ServiceFailure {
    std::chrono::steady_clock::time_point when;
    std::string reason;
};

/// The last failure of the service for the kind of request, if it was within
/// catalogue_service_rest before now and the service has not answered since.
[[nodiscard]] std::optional<ServiceFailure>
recent_service_failure(const CatalogueService& service, ServiceKind kind,
                       std::chrono::steady_clock::time_point now);
/// Remembers that the service could not answer, and why.
void record_service_failure(const CatalogueService& service, ServiceKind kind, std::string reason,
                            std::chrono::steady_clock::time_point when);
/// Forgets the failures of the service for the kind of request: it answered.
void record_service_success(const CatalogueService& service, ServiceKind kind);
/// Forgets every failure (a fresh start, as for a test).
void forget_service_failures();

} // namespace starbench::detail
