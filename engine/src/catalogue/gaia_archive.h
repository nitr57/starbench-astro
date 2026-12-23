// SPDX-License-Identifier: GPL-3.0-or-later

// The requests to the public Gaia archive of ESA and the reading of its answers, as the archive's
// public documentation describes the services (https://www.cosmos.esa.int/web/gaia-users/archive,
// "Programmatic access" and "DataLink products"):
//
// - Sources: the synchronous TAP service, POST https://gea.esac.esa.int/tap-server/tap/sync with
//   REQUEST=doQuery, LANG=ADQL, FORMAT=fits (or csv) and QUERY, an ADQL query of
//   gaiadr3.gaia_source for one or more ranges of source_id (each one or more whole sky tiles
//   that follow each other, see healpix.h) and G up to a limit, brightest first, at most the
//   archive's row limit (gaia_archive_row_limit in starbench/star_catalogue.h).
//   With FORMAT=fits the answer is a FITS file (Content-Type application/fits): a primary HDU
//   without data, then a binary table (fits_table.h) of one row of 61 bytes per source, the
//   columns named as in the query: source_id K, ra, dec, parallax, pmra and pmdec D,
//   phot_g_mean_mag, phot_bp_mean_mag and phot_rp_mean_mag E, has_xp_sampled L, with no TNULLn,
//   TSCALn or TZEROn; a null real is NaN. A table cut at the row limit says nothing of it, and
//   an empty one has NAXIS2 = 0 and no data blocks. A format the service does not know gets a
//   VOTable with HTTP status 200 and QUERY_STATUS OK instead.
//   With FORMAT=csv the answer is CSV with a header line of the column names; an empty value is
//   a null. Both print the same values: the CSV writes the shortest decimal that reads back as
//   the table's double or float, so the two give the same sources to the last bit.
//   An error comes with an HTTP status other than 200 and a VOTable whose INFO element named
//   QUERY_STATUS holds the message, whichever format was asked for. The service sends its
//   answers without compression, also when asked for gzip.
// - Spectra: the DataLink service, POST https://gea.esac.esa.int/data-server/data with
//   RETRIEVAL_TYPE=XP_SAMPLED, ID (source_ids separated by commas), RELEASE=Gaia DR3, FORMAT=CSV
//   and DATA_STRUCTURE=DATAMODEL_GAIA (one row per source in one file). The answer is CSV with
//   the columns source_id, solution_id, ra, dec, flux and flux_error, the last two as a list of
//   343 numbers in parentheses, "(1.2E-13, 1.3E-13, ...)", in W m^-2 nm^-1; sources without a
//   sampled spectrum are left out, and an answer without any is empty. The documentation limits
//   anonymous requests to spectrum_request_sources sources each.

#pragma once

#include <starbench/star_catalogue.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

inline constexpr std::string_view gaia_archive_host = "gea.esac.esa.int";
inline constexpr std::string_view gaia_tap_url = "https://gea.esac.esa.int/tap-server/tap/sync";
inline constexpr std::string_view gaia_datalink_url = "https://gea.esac.esa.int/data-server/data";

/// The most sources of one request for spectra.
inline constexpr std::size_t spectrum_request_sources = 50;

/// The source_ids from first to last.
struct SourceRange {
    std::int64_t first = 0;
    std::int64_t last = 0;

    friend bool operator==(const SourceRange&, const SourceRange&) = default;
};

/// Percent-encoding of a form value (RFC 3986 unreserved characters stay as they are).
[[nodiscard]] std::string form_encode(std::string_view text);

/// The ADQL query for the sources of the source_id ranges (at least one) with G up to the limit,
/// at most rows of them, brightest first.
[[nodiscard]] std::string tile_query(const std::vector<SourceRange>& ranges, double limit,
                                     std::size_t rows);

/// The form in which the archive is asked to write the sources.
enum class AnswerFormat {
    /// A FITS binary table: about 61 bytes a source, where CSV takes about 149.
    fits,
    csv,
};

/// The request for the sources of the source_id ranges.
[[nodiscard]] HttpRequest tile_request(const std::vector<SourceRange>& ranges, double limit,
                                       std::size_t rows, AnswerFormat format = AnswerFormat::fits);

/// The request for the spectra of the sources.
[[nodiscard]] HttpRequest spectrum_request(const std::vector<std::int64_t>& source_ids);

/// An answer that ends before its end, such as a FITS table with fewer bytes than its rows take:
/// the transfer was cut off. As after a request that got no answer in time, the next service is
/// asked.
class IncompleteAnswer : public CatalogueTimeout {
  public:
    using CatalogueTimeout::CatalogueTimeout;
};

/// Whether an answer to a request in AnswerFormat::fits is no FITS file and no error either
/// (HTTP status 200 and no VOTable QUERY_STATUS ERROR): the archive did not write the format, and
/// the request is to be asked for in CSV.
[[nodiscard]] bool fits_not_written(const HttpResponse& response);

/// Reads the answer to tile_request: a FITS table when it starts as a FITS file does, else CSV.
/// Throws IncompleteAnswer for a FITS table that ends early, CatalogueError for an answer that is
/// not such a table (with the archive's own message when it sent one).
[[nodiscard]] std::vector<CatalogueSource> parse_tile_response(const HttpResponse& response);

/// Reads the CSV answer to spectrum_request. Throws CatalogueError like parse_tile_response.
[[nodiscard]] std::map<std::int64_t, SampledSpectrum>
parse_spectrum_response(const HttpResponse& response);

/// The message of a VOTable error answer (the text of INFO name="QUERY_STATUS" value="ERROR"),
/// with XML character references decoded and white space collapsed; empty if there is none.
[[nodiscard]] std::string votable_error(std::string_view body);

} // namespace starbench::detail
