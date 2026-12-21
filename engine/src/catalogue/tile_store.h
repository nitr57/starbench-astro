// SPDX-License-Identifier: GPL-3.0-or-later

// A folder of sky tiles in Starbench's own catalogue format, version 1: the local catalogue and
// the cache of the archive's answers alike. docs/architecture.md ("Star catalogue") describes the
// format; in short:
//
//     <folder>/starbench-catalogue.txt        what the folder is, with the format version
//     <folder>/tiles/<index / 256>/<index>.stars    the sources of one tile
//     <folder>/tiles/<index / 256>/<index>.spectra  sampled spectra of some of its sources
//
// Tiles are HEALPix pixels of order 6 in the nested numbering (healpix.h); index / 256 is the
// pixel of order 2 that holds the tile. All numbers are little-endian; floating-point numbers are
// IEEE 754. A file is written under a temporary name and renamed over the old one, so a reader
// sees either the old or the new file, never a part.

#pragma once

#include <starbench/star_catalogue.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace starbench::detail {

/// The tiles' format version that this code reads and writes.
inline constexpr int catalogue_format_version = 1;

/// The name of the file that marks a catalogue folder.
inline constexpr const char* catalogue_marker_name = "starbench-catalogue.txt";

/// The service that sources or spectra came from, as the files record it. Files written before
/// it was recorded say unknown.
enum class DataOrigin : std::uint8_t {
    unknown = 0,
    /// The Gaia archive of ESA.
    gaia_archive = 1,
    /// VizieR, at the CDS or one of its mirrors.
    vizier = 2,
    /// The files of Gaia DR3 for bulk download that ESA publishes (gaia_bulk.h).
    gaia_bulk = 3,
};

/// A set of origins, one bit each (origin_bit), as a spectrum file records those of its spectra.
using DataOrigins = std::uint8_t;

/// The bit of an origin in DataOrigins; none for unknown.
[[nodiscard]] constexpr DataOrigins origin_bit(DataOrigin origin) noexcept {
    return origin == DataOrigin::unknown
               ? DataOrigins{0}
               : static_cast<DataOrigins>(1U << (static_cast<unsigned>(origin) - 1U));
}

/// The sources of one tile.
struct StoredTile {
    /// The nested HEALPix index at catalogue_tile_order.
    std::int64_t index = 0;
    /// Every source of the tile with G up to this magnitude is in sources.
    double complete_through = 0.0;
    /// When the tile was fetched, in seconds since 1970-01-01 00:00 UTC.
    std::int64_t fetched = 0;
    /// The service the sources came from.
    DataOrigin origin = DataOrigin::unknown;
    /// The sources by G, equal G by source_id.
    std::vector<CatalogueSource> sources;
};

/// The header of a tile file, read without its sources.
struct TileSummary {
    std::int64_t index = 0;
    double complete_through = 0.0;
    std::int64_t fetched = 0;
    DataOrigin origin = DataOrigin::unknown;
    std::uint64_t sources = 0;
};

/// The files of a folder; the object holds nothing else, so its functions are const and may be
/// called from several threads (each file is replaced whole).
class TileStore {
  public:
    /// A store in the folder, which need not exist yet. Throws CatalogueError if it is the folder
    /// of a catalogue in another format.
    explicit TileStore(std::filesystem::path folder);

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }

    /// The tile, if the folder has it and its file is intact; a damaged file counts as missing.
    [[nodiscard]] std::optional<StoredTile> read_tile(std::int64_t index) const;
    /// The header of the tile's file, likewise.
    [[nodiscard]] std::optional<TileSummary> read_summary(std::int64_t index) const;

    /// Stores the tile in place of the one there was. Throws CatalogueError.
    void write_tile(const StoredTile& tile) const;

    /// The spectra stored for sources of the tile (empty when there are none or the file is
    /// damaged).
    [[nodiscard]] std::map<std::int64_t, SampledSpectrum> read_spectra(std::int64_t index) const;
    /// Adds spectra to those stored for the tile, from the origins (added to those the file
    /// records). Throws CatalogueError.
    void add_spectra(std::int64_t index, const std::map<std::int64_t, SampledSpectrum>& spectra,
                     DataOrigins origins = 0) const;
    /// The origins of the spectra stored for the tile (none when there are none).
    [[nodiscard]] DataOrigins spectra_origins(std::int64_t index) const;

    /// Marks the tile as used now (its files' modification time), for trim().
    void touch(std::int64_t index) const;

    /// The tiles that have a tile file, ascending.
    [[nodiscard]] std::vector<std::int64_t> tiles() const;
    /// Bytes in tile and spectrum files.
    [[nodiscard]] std::uint64_t size() const;
    /// The number of spectra in the tile's spectrum file.
    [[nodiscard]] std::uint64_t spectrum_count(std::int64_t index) const;
    /// The source_ids of the spectra stored for the tile, read without the spectra (empty when
    /// there are none or the file is damaged).
    [[nodiscard]] std::set<std::int64_t> spectrum_ids(std::int64_t index) const;

    /// Deletes the tiles used longest ago (by modification time) until the store holds at most
    /// budget bytes; tiles in keep stay.
    void trim(std::uint64_t budget, const std::set<std::int64_t>& keep) const;

    /// Deletes every tile and spectrum file. Throws CatalogueError if one cannot be deleted.
    void clear() const;

    [[nodiscard]] std::filesystem::path tile_path(std::int64_t index) const;
    [[nodiscard]] std::filesystem::path spectra_path(std::int64_t index) const;

  private:
    void write_marker() const;

    std::filesystem::path folder_;
};

} // namespace starbench::detail
