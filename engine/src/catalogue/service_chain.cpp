// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogue/service_chain.h"

#include "catalogue/gaia_archive.h"
#include "catalogue/gaia_bulk.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <utility>

namespace starbench::detail {

namespace {

struct FailureMemory {
    std::mutex mutex;
    std::map<std::pair<ServiceKind, std::string>, ServiceFailure> failures;
};

FailureMemory& memory() {
    static FailureMemory instance;
    return instance;
}

std::pair<ServiceKind, std::string> key(const CatalogueService& service, ServiceKind kind) {
    return {kind, std::string(service.host)};
}

} // namespace

std::string CatalogueService::label() const {
    return std::string(name) + " (" + std::string(host) + ")";
}

const std::vector<CatalogueService>& catalogue_services() {
    using Protocol = CatalogueService::Protocol;
    static const std::vector<CatalogueService> services{
        {Protocol::gaia_archive, "the Gaia archive of ESA", gaia_archive_host},
        {Protocol::gaia_bulk, "the files of Gaia DR3 for bulk download at ESA", gaia_bulk_host},
        {Protocol::vizier, "VizieR at the CDS in Strasbourg", "vizier.cds.unistra.fr"},
        {Protocol::vizier, "the VizieR mirror at CfA/Harvard, USA", "vizier.cfa.harvard.edu"},
        {Protocol::vizier, "the VizieR mirror at IDIA, South Africa", "vizier.idia.ac.za"},
        {Protocol::vizier, "the VizieR mirror at IUCAA, India", "vizier.iucaa.in"},
    };
    return services;
}

void set_request_limits(HttpRequest& request, double expected_kilobytes,
                        CatalogueService::Protocol protocol) {
    const double kilobytes = std::max(0.0, expected_kilobytes);
    const auto seconds = [](double value) {
        return std::chrono::milliseconds(std::llround(value * 1000.0));
    };
    request.connect_limit = service_connect_limit;
    if (protocol == CatalogueService::Protocol::gaia_archive) {
        request.silence_limit = seconds(std::min(20.0 + kilobytes / 100.0, 90.0));
        request.time_limit = seconds(std::min(60.0 + kilobytes / 20.0, 300.0));
    } else {
        request.silence_limit = seconds(std::min(90.0 + kilobytes / 100.0, 180.0));
        request.time_limit = seconds(std::min(180.0 + kilobytes / 5.0, 600.0));
    }
}

std::string url_host(std::string_view url) {
    const auto scheme = url.find("://");
    if (scheme == std::string_view::npos) {
        return std::string(url);
    }
    const std::string_view rest = url.substr(scheme + 3);
    return std::string(rest.substr(0, std::min(rest.find('/'), rest.size())));
}

std::optional<ServiceFailure> recent_service_failure(const CatalogueService& service,
                                                     ServiceKind kind,
                                                     std::chrono::steady_clock::time_point now) {
    FailureMemory& kept = memory();
    const std::lock_guard lock(kept.mutex);
    const auto found = kept.failures.find(key(service, kind));
    if (found == kept.failures.end() || now - found->second.when >= catalogue_service_rest) {
        return std::nullopt;
    }
    return found->second;
}

void record_service_failure(const CatalogueService& service, ServiceKind kind, std::string reason,
                            std::chrono::steady_clock::time_point when) {
    FailureMemory& kept = memory();
    const std::lock_guard lock(kept.mutex);
    kept.failures[key(service, kind)] = {when, std::move(reason)};
}

void record_service_success(const CatalogueService& service, ServiceKind kind) {
    FailureMemory& kept = memory();
    const std::lock_guard lock(kept.mutex);
    kept.failures.erase(key(service, kind));
}

void forget_service_failures() {
    FailureMemory& kept = memory();
    const std::lock_guard lock(kept.mutex);
    kept.failures.clear();
}

} // namespace starbench::detail
