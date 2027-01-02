// SPDX-License-Identifier: GPL-3.0-or-later

// Which release of Gaia the catalogue gives: the names and numbers by which the services and the
// stored files tell one release from another. The sources and the spectra have one each, because a
// release need not publish both: Gaia DR4 has no sampled mean spectra.
//
// This is not a switch. What else belongs to a release, and what Gaia DR4 would need, is in
// docs/developer/star-catalogue-services.md, section "How to extend it".

#pragma once

#include <starbench/star_catalogue.h>

#include <cstdint>
#include <string_view>

namespace starbench::detail {

/// A release as the catalogue takes its sources from it.
struct GaiaSourceRelease {
    /// As ESA writes it; also in the marker of a catalogue folder and in StarCatalogue::identity,
    /// by which finished steps of Preprocessing are recognised.
    std::string_view name;
    /// The epoch of the positions, a Julian year (TCB), and as the messages write it.
    double epoch = 0.0;
    std::string_view epoch_text;
    /// The number of the release in a tile file (tile_store.cpp).
    std::uint32_t tile_code = 0;
    /// The table of the Gaia archive, and its column that says whether a source has a sampled
    /// spectrum; the files for bulk download have the same columns.
    std::string_view archive_table;
    std::string_view spectrum_column;
    /// The folder of the files for bulk download, with a slash at the end.
    std::string_view bulk_folder;
    std::string_view vizier_table;
};

/// A release as the catalogue takes its sampled mean BP/RP spectra from it. Spectra are found by
/// the source_id of their source, so it must be the release of the sources.
struct GaiaSpectrumRelease {
    /// RELEASE and RETRIEVAL_TYPE of a request to the archive's DataLink service.
    std::string_view name;
    std::string_view retrieval_type;
    std::string_view bulk_folder;
    std::string_view vizier_table;
    /// Sampled spectra are published for sources brighter than this G.
    double faintest = 0.0;
};

inline constexpr GaiaSourceRelease gaia_sources{
    .name = "Gaia DR3",
    .epoch = gaia_dr3_epoch,
    .epoch_text = "2016.0",
    .tile_code = 1,
    .archive_table = "gaiadr3.gaia_source",
    .spectrum_column = "has_xp_sampled",
    .bulk_folder = "https://cdn.gea.esac.esa.int/Gaia/gdr3/gaia_source/",
    .vizier_table = "I/355/gaiadr3",
};

inline constexpr GaiaSpectrumRelease gaia_spectra{
    .name = "Gaia DR3",
    .retrieval_type = "XP_SAMPLED",
    .bulk_folder = "https://cdn.gea.esac.esa.int/Gaia/gdr3/Spectroscopy/xp_sampled_mean_spectrum/",
    .vizier_table = "I/355/xpsample",
    .faintest = 15.0,
};

static_assert(gaia_sources.name == gaia_spectra.name);

} // namespace starbench::detail
