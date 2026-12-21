// SPDX-License-Identifier: GPL-3.0-or-later

#include "spcc_database.h"

#include "external/sha256.h"
#include "io/format.h"

#include <starbench/spcc_database.h>
#include <starbench/star_catalogue.h>

#include <zlib.h>

#include <charconv>
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <system_error>

namespace starbench {
namespace {

constexpr std::size_t max_download = 4 * 1024 * 1024;
// Git's tar stream for spcc_revision. Verify before interpreting any header. The gzip wrapper
// can change. Never extract paths, run scripts or merge an unreviewed upstream revision.
constexpr std::size_t tar_size = 10854400;
constexpr std::string_view tar_digest =
    "cd8d25f318e54b20314cfcdd687473bf84d85c85eb9516b744273d70c3015a2b";

std::string read_archive(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    const auto size = static_cast<std::streamoff>(input.tellg());
    if (size <= 0 || size > static_cast<std::streamoff>(max_download)) {
        throw CurveError("Missing, empty or oversized SPCC archive");
    }
    std::string data(static_cast<std::size_t>(size), '\0');
    if (!input.seekg(0).read(data.data(), static_cast<std::streamsize>(size))) {
        throw CurveError("Cannot read the SPCC archive");
    }
    return data;
}

std::string verified_tar(std::string_view data) {
    if (data.empty() || data.size() > max_download) {
        throw CurveError("Unexpected SPCC download size");
    }
    std::string tar(tar_size, '\0');
    z_stream stream{};
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
    stream.avail_in = static_cast<uInt>(data.size());
    stream.next_out = reinterpret_cast<Bytef*>(tar.data());
    stream.avail_out = static_cast<uInt>(tar.size());
    if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK) {
        throw CurveError("Cannot initialise the SPCC decompressor");
    }
    const int result = inflate(&stream, Z_FINISH);
    const bool complete = result == Z_STREAM_END && !stream.avail_in && !stream.avail_out;
    inflateEnd(&stream);
    if (!complete || detail::sha256_hex(tar) != tar_digest) {
        throw CurveError("The SPCC archive is incomplete or does not match the reviewed revision");
    }
    return tar;
}

std::string field(std::string_view bytes) { return std::string(bytes.substr(0, bytes.find('\0'))); }

std::vector<Curve> parse_archive(std::string_view data) {
    const std::string tar = verified_tar(data);
    std::string_view rest(tar);
    const std::string root = "siril-spcc-database-" + std::string(spcc_revision) + "/";
    std::map<std::string, std::string_view> files;
    constexpr std::size_t block = 512;
    while (rest.size() >= block && rest.front() != '\0') {
        const auto header = rest.substr(0, block);
        rest.remove_prefix(block);
        std::size_t size = 0;
        const auto length = header.substr(124, 12);
        if (std::from_chars(length.data(), length.data() + length.size(), size, 8).ec !=
                std::errc{} ||
            size > rest.size()) {
            throw CurveError("Invalid SPCC archive entry");
        }
        const auto body = rest.substr(0, size);
        const auto padded = ((size + block - 1) / block) * block;
        if (padded > rest.size()) {
            throw CurveError("Truncated SPCC archive");
        }
        rest.remove_prefix(padded);
        if (header[156] != '0') {
            continue;
        }
        const auto prefix = field(header.substr(345, 155));
        const auto name = (prefix.empty() ? "" : prefix + "/") + field(header.substr(0, 100));
        if (!name.starts_with(root) || !name.ends_with(".json")) {
            continue;
        }
        const auto relative = name.substr(root.size());
        // As in the original collection: no root-level files and no case-only M9iii duplicate.
        if (relative.find('/') != std::string::npos && relative != "wb_refs/Star_M9iii.json") {
            files.emplace(relative, body);
        }
    }
    std::vector<Curve> curves;
    std::set<std::string> ids;
    for (const auto& [name, json] : files) {
        for (auto& curve : read_collection_file(json, name, curve_collections().front())) {
            if (!ids.insert(curve.identifier()).second) {
                throw CurveError("Duplicate SPCC identifier: " + curve.identifier());
            }
            curves.push_back(std::move(curve));
        }
    }
    if (files.size() != 271 || curves.size() != 407) {
        throw CurveError("Incomplete SPCC collection");
    }
    return curves;
}

struct Database {
    std::mutex mutex;
    std::string problem;
    std::vector<Curve> curves;

    Database() {
        const auto path = spcc_database_file();
        std::error_code error;
        if (!path.empty() && std::filesystem::exists(path, error)) {
            try {
                curves = parse_archive(read_archive(path));
            } catch (const CurveError& e) {
                problem = e.what();
            }
        }
        if (error) {
            problem = error.message();
        }
    }
};

Database& database() {
    static Database instance;
    return instance;
}

void install(std::string_view bytes, const std::atomic<bool>* cancel) {
    auto curves = parse_archive(bytes);
    const auto file = spcc_database_file();
    if (file.empty()) {
        throw CurveError("No user data folder for the SPCC database");
    }
    auto& db = database();
    const std::lock_guard lock(db.mutex);
    if (cancel && cancel->load()) {
        throw CatalogueCancelled();
    }
    std::filesystem::create_directories(file.parent_path());
    detail::save_through_temporary_file(file, [&](const std::filesystem::path& temporary) {
        std::ofstream output(temporary, std::ios::binary);
        output.exceptions(std::ios::badbit | std::ios::failbit);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        output.close();
        if (cancel && cancel->load()) {
            throw CatalogueCancelled();
        }
    });
    // This revision has just one possible verified content. Never invalidate a published vector.
    if (db.curves.empty()) {
        db.curves = std::move(curves);
    }
    db.problem.clear();
}

} // namespace

const std::vector<Curve>& detail::spcc_curves(std::string* problem) {
    static const std::vector<Curve> empty;
    auto& db = database();
    const std::lock_guard lock(db.mutex);
    if (problem) {
        *problem = db.problem;
    }
    return db.curves.empty() ? empty : db.curves;
}

bool spcc_database_installed() { return !detail::spcc_curves().empty(); }

void download_spcc_database(HttpTransport& transport, bool consent,
                            const std::atomic<bool>* cancel) {
    if (!consent) {
        throw CurveError("Downloading the Siril SPCC database requires explicit consent");
    }
    if (cancel && cancel->load()) {
        throw CatalogueCancelled();
    }
    using namespace std::chrono_literals;
    const auto revision = std::string(spcc_revision);
    const auto response =
        transport.get_part({.url = "https://gitlab.com/free-astro/siril-spcc-database/-/archive/" +
                                   revision + "/siril-spcc-database-" + revision + ".tar.gz",
                            .first = 0,
                            .length = max_download,
                            .connect_limit = 15s,
                            .silence_limit = 30s,
                            .time_limit = 90s},
                           cancel, {});
    if (cancel && cancel->load()) {
        throw CatalogueCancelled();
    }
    if (response.status != 200 && response.status != 206) {
        throw CurveError("GitLab returned HTTP " + std::to_string(response.status));
    }
    install(response.body, cancel);
}

} // namespace starbench
