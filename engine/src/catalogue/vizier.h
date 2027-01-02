// SPDX-License-Identifier: GPL-3.0-or-later

// The requests to VizieR (the CDS in Strasbourg and its mirrors) for Gaia DR3 and the reading of
// its answers, as VizieR's public documentation describes the ASU interface ("Summary of ASU
// qualifications for VizieR", viz-bin/asu-tsv, and the help on constraints):
//
// - POST https://<host>/viz-bin/asu-tsv with a form of ASU arguments: -source (the table), -out
//   (the columns), -c (a centre in decimal degrees, a sign before the declination) with -c.rd (a
//   radius in degrees), constraints on columns (Source=a..b for a range, Source=a,b,c for a list,
//   Gmag=<=x), -sort and -out.max (the most rows). A constraint on Source applies within a cone;
//   without one the table of 1.8 billion sources answers only to an equality.
// - The answer is tab-separated text: lines that start with # (a description of the service, the
//   query and the columns; an error is a line "#INFO<tab>Error=<message>", which comes with HTTP
//   status 200, also when the mirror's database cannot be reached), an empty line, then
//   for a table with rows a line of column names, a line of units, a line of dashes and one line
//   per row, values padded with spaces, an empty value for a null. A table without rows has no
//   column lines at all. VizieR ignores a column or constraint it does not know rather than
//   refusing it, and says nothing when -out.max cuts the rows; the reader therefore checks the
//   columns, their units, the order and the constraints of every row.
//
// Tables (catalogue I/355 of VizieR, the Gaia DR3 release of the CDS, which copies the archive's):
// - I/355/gaiadr3, one row per source; the columns read here and the archive's columns they hold:
//   Source (source_id, I19), RA_ICRS and DE_ICRS (ra and dec at epoch 2016.0 in ICRS, degrees,
//   F15.11), Plx (parallax, mas, F9.4), pmRA (pmra, the proper motion in right ascension times the
//   cosine of the declination) and pmDE (pmdec), mas/yr, F9.3, Gmag, BPmag and RPmag
//   (phot_g_mean_mag, phot_bp_mean_mag, phot_rp_mean_mag, mag, F9.6), XPsamp (has_xp_sampled, 0 or
//   1). The values are the archive's, written with those decimals: magnitudes read back as the
//   archive's float or one step of a float beside it, positions to 5e-12 degrees, parallaxes to
//   5e-5 mas and proper motions to 5e-4 mas/yr.
// - I/355/xpsample, one row per source and wavelength: Source, lambda (nm, 336 to 1020 in steps of
//   2, 343 rows per source), Flux and e_Flux (flux and flux_error of the archive's sampled mean
//   spectrum, W/m2/nm, 8 significant digits, so each reads back as the archive's float or one
//   step of a float beside it).
//
// A tile is asked for with a cone that holds it (its centre, its bounding radius and the two
// arcminutes by which a source may lie outside the tile of its source_id) and the range of its
// source_ids, so that the cone's sources of neighbouring tiles are left out by VizieR; a part of a
// tile with the same cone and the narrower range of the part's source_ids. A spectrum
// is asked for by its source_id alone, one source per request: the table of spectra has 343 rows
// for each of 220 million sources, and VizieR works through every row of a cone before it
// answers, so that a list of source_ids within a cone as wide as a tile takes far longer than
// the requests for each of them by the equality, which it finds at once.

#pragma once

#include "catalogue/gaia_archive.h"
#include "catalogue/gaia_release.h"

#include <starbench/star_catalogue.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

inline constexpr std::string_view vizier_source_table = gaia_sources.vizier_table;
inline constexpr std::string_view vizier_spectrum_table = gaia_spectra.vizier_table;

/// The URL of the ASU interface (tab-separated values) of a VizieR host.
[[nodiscard]] std::string vizier_url(std::string_view host);

/// The request for the sources of a tile (at catalogue_tile_order) with G up to the limit, at
/// most rows of them, brightest first.
[[nodiscard]] HttpRequest vizier_tile_request(std::string_view host, std::int64_t tile,
                                              double limit, std::size_t rows);

/// The same for a part of the tile: the sources whose source_id lies in the range, which lies
/// within the tile's.
[[nodiscard]] HttpRequest vizier_part_request(std::string_view host, std::int64_t tile,
                                              const SourceRange& part, double limit,
                                              std::size_t rows);

/// The request for the sampled spectrum of a source.
[[nodiscard]] HttpRequest vizier_spectrum_request(std::string_view host, std::int64_t source_id);

/// A table of an ASU answer: the names of the columns, their units, and the values of each row
/// with the padding taken off.
struct AsuTable {
    std::vector<std::string> columns;
    std::vector<std::string> units;
    std::vector<std::vector<std::string>> rows;
};

/// Reads an ASU answer in tab-separated values. Throws CatalogueServiceError for an HTTP status
/// that says the service is unavailable (404, 408, 429, 500 and above) and for an error that the
/// answer reports about the service itself (its database or a server it needs cannot be reached),
/// CatalogueError for another status, for another error that the answer reports and for an
/// answer of another form.
[[nodiscard]] AsuTable parse_asu_tsv(const HttpResponse& response, std::string_view what);

/// Reads the answer to vizier_tile_request or vizier_part_request: the sources of the tile with G
/// up to the limit. Throws as parse_asu_tsv, and CatalogueError when the answer does not keep to
/// the request.
[[nodiscard]] std::vector<CatalogueSource>
parse_vizier_tile_response(const HttpResponse& response, std::int64_t tile, double limit);

/// Reads the answer to vizier_spectrum_request: the spectrum of each source that has one, every
/// one with all 343 samples. Throws as parse_asu_tsv.
[[nodiscard]] std::map<std::int64_t, SampledSpectrum>
parse_vizier_spectrum_response(const HttpResponse& response);

} // namespace starbench::detail
