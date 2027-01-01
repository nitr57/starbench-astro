// SPDX-License-Identifier: GPL-3.0-or-later

// The catalogue format, version 1 (see tile_store.h and docs/formats/star-catalogue.md).
//
// A tile file (.stars): a header of 64 bytes, then one record of 52 bytes per source.
//
//     offset  type      header
//          0  char[8]   "SBSTARS1" (magic)
//          8  uint16    format version (1)
//         10  uint16    header size (64)
//         12  uint16    record size (52)
//         14  uint8     HEALPix order of the tile (6)
//         15  uint8     0
//         16  int64     tile index (nested)
//         24  uint64    number of sources
//         32  float64   complete through G
//         40  float64   epoch of the positions (2016.0)
//         48  int64     fetched, seconds since 1970-01-01 00:00 UTC
//         56  uint32    catalogue (1: Gaia DR3)
//         60  uint32    origin of the sources (0: not recorded, 1: the Gaia archive of ESA,
//                       2: VizieR at the CDS or a mirror, 3: the files of Gaia DR3 for bulk
//                       download)
//
//     offset  type      record
//          0  int64     source_id
//          8  float64   ra, degrees
//         16  float64   dec, degrees
//         24  float32   parallax, mas
//         28  float32   pmra (times cos dec), mas/yr
//         32  float32   pmdec, mas/yr
//         36  float32   G
//         40  float32   BP
//         44  float32   RP
//         48  uint32    flags: bit 0 has a sampled spectrum
//
// Missing values are NaN. Records are sorted by G, then source_id.
//
// A spectrum file (.spectra): a header of 32 bytes, then one record of 2752 bytes per source,
// sorted by source_id.
//
//     offset  type      header
//          0  char[8]   "SBSPECT1" (magic)
//          8  uint16    format version (1)
//         10  uint16    header size (32)
//         12  uint16    samples per spectrum (343)
//         14  uint8     HEALPix order of the tile (6)
//         15  uint8     origins of the spectra: bit 0 the Gaia archive of ESA, bit 1 VizieR,
//                       bit 2 the files of Gaia DR3 for bulk download
//                       (none: not recorded)
//         16  int64     tile index
//         24  uint64    number of spectra
//
// The origins take bytes that readers of format 1 skip, so files that record them and files
// that do not are read alike.
//
//     offset  type          record
//          0  int64         source_id
//          8  float32[343]  flux, W m^-2 nm^-1, at 336, 338, ..., 1020 nm
//       1380  float32[343]  flux error, W m^-2 nm^-1

#include "catalogue/tile_store.h"

#include "catalogue/gaia_release.h"
#include "catalogue/healpix.h"
#include "frames/acquisition.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <system_error>

namespace starbench::detail {

namespace {

constexpr std::size_t tile_header_size = 64;
constexpr std::size_t tile_record_size = 52;
constexpr std::size_t spectra_header_size = 32;
constexpr std::size_t spectra_record_size = 8 + 2 * 4 * SampledSpectrum::samples;
constexpr std::string_view tile_magic = "SBSTARS1";
constexpr std::string_view spectra_magic = "SBSPECT1";

using Bytes = std::vector<unsigned char>;

class Writer {
  public:
    void bytes(std::string_view text) { data_.insert(data_.end(), text.begin(), text.end()); }
    void u8(std::uint8_t value) { data_.push_back(value); }
    void u16(std::uint16_t value) { unsigned_value(value, 2); }
    void u32(std::uint32_t value) { unsigned_value(value, 4); }
    void u64(std::uint64_t value) { unsigned_value(value, 8); }
    void i64(std::int64_t value) { u64(static_cast<std::uint64_t>(value)); }
    void f32(float value) { u32(std::bit_cast<std::uint32_t>(value)); }
    void f64(double value) { u64(std::bit_cast<std::uint64_t>(value)); }
    [[nodiscard]] const Bytes& data() const noexcept { return data_; }

  private:
    void unsigned_value(std::uint64_t value, int size) {
        for (int i = 0; i < size; ++i) {
            data_.push_back(static_cast<unsigned char>(value >> (8 * i)));
        }
    }
    Bytes data_;
};

class Reader {
  public:
    Reader(const Bytes& data, std::size_t offset) : data_(data), offset_(offset) {}
    [[nodiscard]] std::uint64_t unsigned_value(int size) {
        std::uint64_t value = 0;
        for (int i = 0; i < size; ++i) {
            value |= std::uint64_t{data_[offset_ + static_cast<std::size_t>(i)]} << (8 * i);
        }
        offset_ += static_cast<std::size_t>(size);
        return value;
    }
    [[nodiscard]] std::uint8_t u8() { return static_cast<std::uint8_t>(unsigned_value(1)); }
    [[nodiscard]] std::uint16_t u16() { return static_cast<std::uint16_t>(unsigned_value(2)); }
    [[nodiscard]] std::uint32_t u32() { return static_cast<std::uint32_t>(unsigned_value(4)); }
    [[nodiscard]] std::uint64_t u64() { return unsigned_value(8); }
    [[nodiscard]] std::int64_t i64() { return static_cast<std::int64_t>(u64()); }
    [[nodiscard]] float f32() { return std::bit_cast<float>(u32()); }
    [[nodiscard]] double f64() { return std::bit_cast<double>(u64()); }
    [[nodiscard]] bool magic(std::string_view expected) {
        const bool equal = std::equal(expected.begin(), expected.end(),
                                      data_.begin() + static_cast<std::ptrdiff_t>(offset_));
        offset_ += expected.size();
        return equal;
    }

  private:
    const Bytes& data_;
    std::size_t offset_;
};

std::optional<Bytes> read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    Bytes data((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (stream.bad()) {
        return std::nullopt;
    }
    return data;
}

std::optional<Bytes> read_head(const std::filesystem::path& path, std::size_t size) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    Bytes data(size);
    stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size));
    if (stream.gcount() != static_cast<std::streamsize>(size)) {
        return std::nullopt;
    }
    return data;
}

/// Writes under a temporary name in the same folder and renames it over the target.
void write_file(const std::filesystem::path& path, const Bytes& data) {
    static std::atomic<std::uint64_t> counter{0};
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) {
        throw CatalogueError("cannot create the catalogue folder " + path_text(path.parent_path()) +
                             ": " + error.message());
    }
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path temporary = path;
    temporary += ".tmp-" + std::to_string(now) + "-" + std::to_string(counter.fetch_add(1));
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(data.data()),
                     static_cast<std::streamsize>(data.size()));
        stream.close();
        if (!stream) {
            std::filesystem::remove(temporary, error);
            throw CatalogueError("cannot write the catalogue file " + path_text(path));
        }
    }
    std::filesystem::rename(temporary, path, error);
    if (error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw CatalogueError("cannot write the catalogue file " + path_text(path) + ": " +
                             error.message());
    }
}

std::int64_t seconds_now() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::optional<TileSummary> parse_summary(const Bytes& data, std::int64_t index) {
    if (data.size() < tile_header_size) {
        return std::nullopt;
    }
    Reader reader(data, 0);
    if (!reader.magic(tile_magic) || reader.u16() != catalogue_format_version ||
        reader.u16() != tile_header_size || reader.u16() != tile_record_size ||
        reader.u8() != catalogue_tile_order) {
        return std::nullopt;
    }
    (void)reader.u8();
    TileSummary summary;
    summary.index = reader.i64();
    summary.sources = reader.u64();
    summary.complete_through = reader.f64();
    const double epoch = reader.f64();
    summary.fetched = reader.i64();
    const std::uint32_t catalogue = reader.u32();
    const std::uint32_t origin = reader.u32();
    if (summary.index != index || epoch != gaia_sources.epoch ||
        catalogue != gaia_sources.tile_code || !std::isfinite(summary.complete_through)) {
        return std::nullopt;
    }
    summary.origin = origin <= static_cast<std::uint32_t>(DataOrigin::gaia_bulk)
                         ? static_cast<DataOrigin>(origin)
                         : DataOrigin::unknown;
    return summary;
}

bool is_catalogue_file(const std::filesystem::path& path) {
    const std::string name = path.filename().string();
    return path.extension() == ".stars" || path.extension() == ".spectra" ||
           name.find(".stars.tmp-") != std::string::npos ||
           name.find(".spectra.tmp-") != std::string::npos;
}

/// The tile index of a file name such as "1234.stars"; nothing for other names.
std::optional<std::int64_t> index_of(const std::filesystem::path& path) {
    const std::string stem = path.stem().string();
    if (stem.empty() || stem.size() > 12 ||
        !std::all_of(stem.begin(), stem.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return std::nullopt;
    }
    return std::stoll(stem);
}

} // namespace

TileStore::TileStore(std::filesystem::path folder) : folder_(std::move(folder)) {
    const std::filesystem::path marker = folder_ / catalogue_marker_name;
    std::ifstream stream(marker);
    if (!stream) {
        return;
    }
    std::string line;
    std::getline(stream, line);
    if (!line.starts_with("Starbench star catalogue")) {
        throw CatalogueError(path_text(folder_) + " is not a Starbench star catalogue (its " +
                             catalogue_marker_name + " is of another kind)");
    }
    while (std::getline(stream, line)) {
        if (line.starts_with("format ")) {
            if (line != "format " + std::to_string(catalogue_format_version)) {
                throw CatalogueError("the star catalogue in " + path_text(folder_) + " has the " +
                                     line + ", which this version of Starbench cannot read");
            }
            return;
        }
    }
}

std::filesystem::path TileStore::tile_path(std::int64_t index) const {
    return folder_ / "tiles" / std::to_string(index / 256) / (std::to_string(index) + ".stars");
}

std::filesystem::path TileStore::spectra_path(std::int64_t index) const {
    return folder_ / "tiles" / std::to_string(index / 256) / (std::to_string(index) + ".spectra");
}

void TileStore::write_marker() const {
    const std::filesystem::path marker = folder_ / catalogue_marker_name;
    std::error_code error;
    if (std::filesystem::exists(marker, error)) {
        return;
    }
    const std::string text = "Starbench star catalogue\nformat " +
                             std::to_string(catalogue_format_version) + "\ncatalogue " +
                             std::string(gaia_sources.name) + "\ntiles HEALPix nested order 6\n";
    write_file(marker, Bytes(text.begin(), text.end()));
}

std::optional<TileSummary> TileStore::read_summary(std::int64_t index) const {
    const auto data = read_head(tile_path(index), tile_header_size);
    if (!data) {
        return std::nullopt;
    }
    auto summary = parse_summary(*data, index);
    std::error_code error;
    const auto size = std::filesystem::file_size(tile_path(index), error);
    if (!summary || error || size != tile_header_size + summary->sources * tile_record_size) {
        return std::nullopt;
    }
    return summary;
}

std::optional<StoredTile> TileStore::read_tile(std::int64_t index) const {
    const auto data = read_file(tile_path(index));
    if (!data) {
        return std::nullopt;
    }
    const auto summary = parse_summary(*data, index);
    if (!summary || data->size() != tile_header_size + summary->sources * tile_record_size) {
        return std::nullopt;
    }
    StoredTile tile;
    tile.index = index;
    tile.complete_through = summary->complete_through;
    tile.fetched = summary->fetched;
    tile.origin = summary->origin;
    tile.sources.reserve(static_cast<std::size_t>(summary->sources));
    Reader reader(*data, tile_header_size);
    for (std::uint64_t i = 0; i < summary->sources; ++i) {
        CatalogueSource source;
        source.source_id = reader.i64();
        source.position.ra = reader.f64();
        source.position.dec = reader.f64();
        source.parallax = reader.f32();
        source.pm_ra = reader.f32();
        source.pm_dec = reader.f32();
        source.g = reader.f32();
        source.bp = reader.f32();
        source.rp = reader.f32();
        source.has_spectrum = (reader.u32() & 1U) != 0;
        if (!(source.position.ra >= 0.0 && source.position.ra < 360.0) ||
            !(source.position.dec >= -90.0 && source.position.dec <= 90.0)) {
            return std::nullopt;
        }
        tile.sources.push_back(source);
    }
    return tile;
}

void TileStore::write_tile(const StoredTile& tile) const {
    write_marker();
    std::vector<CatalogueSource> sources = tile.sources;
    std::sort(sources.begin(), sources.end(),
              [](const CatalogueSource& a, const CatalogueSource& b) {
                  return a.g != b.g ? a.g < b.g : a.source_id < b.source_id;
              });
    Writer writer;
    writer.bytes(tile_magic);
    writer.u16(catalogue_format_version);
    writer.u16(tile_header_size);
    writer.u16(tile_record_size);
    writer.u8(catalogue_tile_order);
    writer.u8(0);
    writer.i64(tile.index);
    writer.u64(sources.size());
    writer.f64(tile.complete_through);
    writer.f64(gaia_sources.epoch);
    writer.i64(tile.fetched != 0 ? tile.fetched : seconds_now());
    writer.u32(gaia_sources.tile_code);
    writer.u32(static_cast<std::uint32_t>(tile.origin));
    for (const CatalogueSource& source : sources) {
        writer.i64(source.source_id);
        writer.f64(source.position.ra);
        writer.f64(source.position.dec);
        writer.f32(source.parallax);
        writer.f32(source.pm_ra);
        writer.f32(source.pm_dec);
        writer.f32(source.g);
        writer.f32(source.bp);
        writer.f32(source.rp);
        writer.u32(source.has_spectrum ? 1U : 0U);
    }
    write_file(tile_path(tile.index), writer.data());
}

std::map<std::int64_t, SampledSpectrum> TileStore::read_spectra(std::int64_t index) const {
    std::map<std::int64_t, SampledSpectrum> spectra;
    const auto data = read_file(spectra_path(index));
    if (!data || data->size() < spectra_header_size) {
        return spectra;
    }
    Reader reader(*data, 0);
    if (!reader.magic(spectra_magic) || reader.u16() != catalogue_format_version ||
        reader.u16() != spectra_header_size || reader.u16() != SampledSpectrum::samples ||
        reader.u8() != catalogue_tile_order) {
        return spectra;
    }
    (void)reader.u8();
    const std::int64_t stored_index = reader.i64();
    const std::uint64_t count = reader.u64();
    if (stored_index != index ||
        data->size() != spectra_header_size + count * spectra_record_size) {
        return spectra;
    }
    for (std::uint64_t i = 0; i < count; ++i) {
        const std::int64_t id = reader.i64();
        SampledSpectrum spectrum;
        for (float& value : spectrum.flux) {
            value = reader.f32();
        }
        for (float& value : spectrum.flux_error) {
            value = reader.f32();
        }
        spectra.emplace(id, spectrum);
    }
    return spectra;
}

void TileStore::add_spectra(std::int64_t index,
                            const std::map<std::int64_t, SampledSpectrum>& spectra,
                            DataOrigins origins) const {
    if (spectra.empty()) {
        return;
    }
    write_marker();
    std::map<std::int64_t, SampledSpectrum> all = read_spectra(index);
    if (!all.empty()) {
        origins |= spectra_origins(index);
    }
    for (const auto& [id, spectrum] : spectra) {
        all[id] = spectrum;
    }
    Writer writer;
    writer.bytes(spectra_magic);
    writer.u16(catalogue_format_version);
    writer.u16(spectra_header_size);
    writer.u16(SampledSpectrum::samples);
    writer.u8(catalogue_tile_order);
    writer.u8(origins);
    writer.i64(index);
    writer.u64(all.size());
    for (const auto& [id, spectrum] : all) {
        writer.i64(id);
        for (const float value : spectrum.flux) {
            writer.f32(value);
        }
        for (const float value : spectrum.flux_error) {
            writer.f32(value);
        }
    }
    write_file(spectra_path(index), writer.data());
}

DataOrigins TileStore::spectra_origins(std::int64_t index) const {
    const auto data = read_head(spectra_path(index), spectra_header_size);
    if (!data) {
        return 0;
    }
    Reader reader(*data, 0);
    if (!reader.magic(spectra_magic)) {
        return 0;
    }
    Reader origins_reader(*data, 15);
    return origins_reader.u8();
}

std::uint64_t TileStore::spectrum_count(std::int64_t index) const {
    const auto data = read_head(spectra_path(index), spectra_header_size);
    if (!data) {
        return 0;
    }
    Reader reader(*data, 0);
    if (!reader.magic(spectra_magic)) {
        return 0;
    }
    Reader count_reader(*data, 24);
    return count_reader.u64();
}

std::set<std::int64_t> TileStore::spectrum_ids(std::int64_t index) const {
    std::set<std::int64_t> ids;
    const std::filesystem::path path = spectra_path(index);
    const auto head = read_head(path, spectra_header_size);
    if (!head) {
        return ids;
    }
    Reader reader(*head, 0);
    if (!reader.magic(spectra_magic) || reader.u16() != catalogue_format_version ||
        reader.u16() != spectra_header_size || reader.u16() != SampledSpectrum::samples ||
        reader.u8() != catalogue_tile_order) {
        return ids;
    }
    (void)reader.u8();
    const std::int64_t stored_index = reader.i64();
    const std::uint64_t count = reader.u64();
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (stored_index != index || error ||
        size != spectra_header_size + count * spectra_record_size) {
        return ids;
    }
    std::ifstream stream(path, std::ios::binary);
    Bytes id(8);
    for (std::uint64_t i = 0; i < count; ++i) {
        stream.seekg(static_cast<std::streamoff>(spectra_header_size + i * spectra_record_size));
        stream.read(reinterpret_cast<char*>(id.data()), 8);
        if (stream.gcount() != 8) {
            return {};
        }
        Reader id_reader(id, 0);
        ids.insert(id_reader.i64());
    }
    return ids;
}

void TileStore::touch(std::int64_t index) const {
    std::error_code error;
    const auto now = std::filesystem::file_time_type::clock::now();
    std::filesystem::last_write_time(tile_path(index), now, error);
    std::filesystem::last_write_time(spectra_path(index), now, error);
}

std::vector<std::int64_t> TileStore::tiles() const {
    std::vector<std::int64_t> result;
    std::error_code error;
    const std::filesystem::path root = folder_ / "tiles";
    for (auto it = std::filesystem::recursive_directory_iterator(root, error);
         !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
        if (it->path().extension() == ".stars") {
            if (const auto index = index_of(it->path());
                index && *index < healpix_pixels(catalogue_tile_order)) {
                result.push_back(*index);
            }
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

std::uint64_t TileStore::size() const {
    std::uint64_t total = 0;
    std::error_code error;
    const std::filesystem::path root = folder_ / "tiles";
    for (auto it = std::filesystem::recursive_directory_iterator(root, error);
         !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
        if (it->is_regular_file(error) && is_catalogue_file(it->path())) {
            total += it->file_size(error);
        }
    }
    return total;
}

void TileStore::trim(std::uint64_t budget, const std::set<std::int64_t>& keep) const {
    struct Entry {
        std::filesystem::file_time_type used;
        std::int64_t index = 0;
        std::uint64_t bytes = 0;
    };
    std::map<std::int64_t, Entry> entries;
    std::uint64_t total = 0;
    std::error_code error;
    const std::filesystem::path root = folder_ / "tiles";
    for (auto it = std::filesystem::recursive_directory_iterator(root, error);
         !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
        const auto index = index_of(it->path());
        if (!index || !is_catalogue_file(it->path()) || !it->is_regular_file(error)) {
            continue;
        }
        const std::uint64_t bytes = it->file_size(error);
        total += bytes;
        Entry& entry = entries[*index];
        entry.index = *index;
        entry.bytes += bytes;
        entry.used = std::max(entry.used, it->last_write_time(error));
    }
    if (total <= budget) {
        return;
    }
    std::vector<Entry> order;
    for (const auto& [index, entry] : entries) {
        if (!keep.contains(index)) {
            order.push_back(entry);
        }
    }
    std::sort(order.begin(), order.end(), [](const Entry& a, const Entry& b) {
        return a.used != b.used ? a.used < b.used : a.index < b.index;
    });
    for (const Entry& entry : order) {
        if (total <= budget) {
            break;
        }
        std::filesystem::remove(tile_path(entry.index), error);
        std::filesystem::remove(spectra_path(entry.index), error);
        total -= std::min(total, entry.bytes);
    }
}

void TileStore::clear() const {
    std::error_code error;
    const std::filesystem::path root = folder_ / "tiles";
    if (!std::filesystem::exists(root, error)) {
        return;
    }
    std::vector<std::filesystem::path> files;
    std::vector<std::filesystem::path> folders;
    for (auto it = std::filesystem::recursive_directory_iterator(root, error);
         !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
        if (it->is_directory(error)) {
            folders.push_back(it->path());
        } else if (is_catalogue_file(it->path())) {
            files.push_back(it->path());
        }
    }
    if (error) {
        throw CatalogueError("cannot read the catalogue folder " + path_text(root) + ": " +
                             error.message());
    }
    for (const auto& file : files) {
        std::filesystem::remove(file, error);
        if (error) {
            throw CatalogueError("cannot delete " + path_text(file) + ": " + error.message());
        }
    }
    // Folders that are empty now; one that still holds other files stays.
    folders.push_back(root);
    for (const auto& folder : folders) {
        std::error_code ignored;
        if (std::filesystem::is_empty(folder, ignored)) {
            std::filesystem::remove(folder, ignored);
        }
    }
}

} // namespace starbench::detail
