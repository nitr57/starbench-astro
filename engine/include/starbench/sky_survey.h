// SPDX-License-Identifier: GPL-3.0-or-later

// All-sky surveys that a process compares an image with, fetched at run time for the image's
// field from hips2fits, the cutout service of the CDS in Strasbourg, which cuts a HiPS (the
// hierarchical sky tiling of the IVOA) to any grid in the gnomonic projection. Gradient Removal
// by Reference takes the H-alpha all-sky map of Finkbeiner (2003) as its reference this way
// (starbench/reference_gradient.h). docs/processes/reference_gradient_removal.md ("A survey as the
// reference") states the source, the grid rule and the limits,
// docs/developer/star-catalogue-services.md the request.
//
// Each survey is one entry of sky_surveys(): the identifier of its HiPS at the CDS, its unit,
// the resolution where it is finest and where it is coarsest, what it is a reference for, and
// its attribution. Another HiPS survey is another entry.
//
// The request (survey_cutout_url) is a GET of
//   https://<host>/hips-image-services/hips2fits?hips=<HiPS>&width=<w>&height=<h>&format=fits
//   &wcs=<the grid as FITS WCS keywords in JSON: NAXIS1/2, CTYPE1/2 RA---TAN and DEC--TAN,
//   CRVAL1/2, CRPIX1/2, CD1_1..CD2_2>
// which the service honours exactly, rotation and parity included (its answer gives the same
// grid as PC with CDELT); the service takes no POST. It sends the centre of the field, its size
// and its orientation, and the name and version of Starbench as the user agent; nothing else.
// The answer is a FITS file of 32-bit floats, rows in the order of the grid's y (the first row is
// y from 0 to 1), with NaN where the HiPS has no value; an error is a JSON object with a title
// and a description. The hosts: alasky.cds.unistra.fr, then its mirror alaskybis.cds.unistra.fr
// where the first does not answer.
//
// The grid rule (survey_cutout_request): the gnomonic projection at the image's centre with the
// image's orientation and parity, pixels of max(finest resolution / 2, longer side / 1024): what
// the survey resolves where it is finest (two samples across its beam), and no finer than the
// 1024 working pixels along the longer side of Gradient Removal by Reference. The cutout holds
// the whole image: the bounding box of 33 points along each edge of the image, with 2 pixels to
// spare on every side.
//
// The cache: the answers are kept in the folder "surveys" of the star catalogue's cache folder
// (CatalogueSettings::cache_folder), one file per request named after the HiPS and a hash of the
// request, the oldest removed beyond survey_cache_budget. A second request for the same grid
// asks nothing.

#pragma once

#include <starbench/credit.h>
#include <starbench/image.h>
#include <starbench/star_catalogue.h>
#include <starbench/world_coordinates.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// What a survey shows, for the images it is a reference for.
enum class SurveyBand {
    /// The H-alpha line, 656.3 nm.
    h_alpha,
};

/// An all-sky survey served as a HiPS by the CDS.
struct SkySurvey {
    /// The identifier of the choice of a parameter, such as "halpha_survey".
    std::string_view identifier;
    /// The label of that choice, such as "H-alpha all-sky map".
    std::string_view label;
    /// The name in a sentence, such as "the H-alpha all-sky map of Finkbeiner (2003)".
    std::string_view name;
    /// The identifier of the HiPS at the CDS, such as "CDS/P/Finkbeiner".
    std::string_view hips;
    /// The unit of its samples, such as "rayleighs".
    std::string_view unit;
    /// The resolution (FWHM, arcseconds) where the survey is finest and where it is coarsest.
    double finest = 0.0;
    double coarsest = 0.0;
    /// Where the survey is finest and where coarsest, for the texts: "where VTSS or SHASSA cover
    /// it".
    std::string_view finest_where;
    std::string_view coarsest_where;
    SurveyBand band = SurveyBand::h_alpha;
    /// For the credits (survey_credits): the makers of the data, the terms of the data as their
    /// distributors state them, and the address of their publication; the licence of the HiPS
    /// and its address.
    std::string_view author;
    std::string_view terms;
    std::string_view address;
    std::string_view hips_licence;
    std::string_view hips_address;
};

/// The surveys, in the order in which a choice offers them.
[[nodiscard]] const std::vector<SkySurvey>& sky_surveys();

/// The credits of a process that takes the survey as a reference, for the part of it named so:
/// the data, and the HiPS of the CDS with its cutout service.
[[nodiscard]] std::vector<Credit> survey_credits(const SkySurvey& survey, std::string_view part);

/// The survey of the identifier; null for none.
[[nodiscard]] const SkySurvey* find_sky_survey(std::string_view identifier);

/// The hosts of hips2fits, in the order in which they are asked.
inline constexpr std::array<std::string_view, 2> survey_cutout_hosts{"alasky.cds.unistra.fr",
                                                                     "alaskybis.cds.unistra.fr"};

/// The name of the service in a sentence.
inline constexpr std::string_view survey_cutout_service = "hips2fits at the CDS";

/// The most bytes the folder "surveys" of the cache holds; beyond it, the files used longest ago
/// go.
inline constexpr std::uint64_t survey_cache_budget = std::uint64_t{256} << 20U;

/// The most pixels of a cutout along the longer side of the field, which sets the size of its
/// pixels (survey_pixel_scale): the working grid of Gradient Removal by Reference holds no more.
/// The cutout itself can be longer, by its margins and by the shape of a wide field on the grid.
inline constexpr std::size_t most_cutout_side = 1024;

/// What a cutout asks for: the survey and the grid.
struct SurveyCutoutRequest {
    /// The identifier of the survey (SkySurvey::identifier).
    std::string survey;
    /// The gnomonic projection without distortion, its reference pixel at the centre of the grid.
    WorldCoordinates grid;
    std::size_t width = 0;
    std::size_t height = 0;
};

/// A cutout: one channel in the survey's unit, NaN where it has no value, the grid's solution in
/// the header, with rows in the order of the grid's y.
struct SurveyCutout {
    Image image;
    /// Whether it came from the cache; else the host that sent it.
    bool from_cache = false;
    std::string host;
};

/// The pixel of a cutout in arcseconds for a field whose longer side spans so many degrees: the
/// grid rule.
[[nodiscard]] double survey_pixel_scale(const SkySurvey& survey, double longer_side);

/// The angles the image's sides span through its solution, in degrees: the width and the height,
/// measured through its centre.
[[nodiscard]] std::array<double, 2> field_extent(const WorldCoordinates& solution,
                                                 std::size_t width, std::size_t height);

/// The cutout that holds an image of the size with the solution, by the grid rule. Throws
/// std::invalid_argument for a solution that is not valid() or an empty image.
[[nodiscard]] SurveyCutoutRequest survey_cutout_request(const SkySurvey& survey,
                                                        const WorldCoordinates& solution,
                                                        std::size_t width, std::size_t height);

/// The query of the request (after "?"), the same for every host.
[[nodiscard]] std::string survey_cutout_query(const SkySurvey& survey,
                                              const SurveyCutoutRequest& request);

/// The file in a cache folder of the star catalogue that holds the answer to the request:
/// "surveys/<the HiPS with _ for />-<16 hexadecimal digits of the FNV-1a hash of the query>.fits".
[[nodiscard]] std::filesystem::path survey_cache_file(const std::filesystem::path& cache_folder,
                                                      const SurveyCutoutRequest& request);

/// The URL of the request at the host.
[[nodiscard]] std::string survey_cutout_url(const SkySurvey& survey,
                                            const SurveyCutoutRequest& request,
                                            std::string_view host);

/// The cutout of a FITS file the service sent for the request: the primary image of BITPIX -32
/// or -64 with the request's width and height, whose world coordinates are the request's grid.
/// Throws CatalogueError that says what is wrong.
[[nodiscard]] Image read_survey_cutout(std::string_view bytes, const SurveyCutoutRequest& request);

/// The answer of a cutout from the cache, else online, as StarCatalogue::survey_cutout says:
/// with the cache folder, transport and question of the settings.
[[nodiscard]] SurveyCutout fetch_survey_cutout(const CatalogueSettings& settings,
                                               const SurveyCutoutRequest& request,
                                               const QueryControl& control = {});

/// How finely a survey resolves a cutout.
enum class SurveyResolution {
    /// Everywhere at its finest resolution.
    finest,
    /// At its finest in part of the field and at its coarsest elsewhere.
    mixed,
    /// Everywhere at its coarsest.
    coarsest,
    /// Not told: pixels coarser than half the finest resolution, or too few values.
    unknown,
};

/// Tells how finely the survey resolves a cutout of pixels of so many arcseconds by the share of
/// its variance at the finest scales: the variance of each sample less the mean of its eight
/// neighbours over that about a plane fitted to the cutout. A map smoothed to its finest
/// resolution keeps about 10^-3 to 10^-1 of its variance there at pixels of half that
/// resolution, one smoothed to 1 degree less than 10^-4
/// (docs/processes/reference_gradient_removal.md); 10^-3.5 divides them. The whole cutout below it
/// is at its coarsest; above it, with a quarter below, mixed.
[[nodiscard]] SurveyResolution survey_resolution(const Image& cutout, const SkySurvey& survey,
                                                 double pixel_scale);

/// The variance share that survey_resolution compares, as its logarithm to base 10, for the
/// pixels in [left, right) x [top, bottom); nothing where fewer than 16 can be measured or the
/// plane leaves no variance.
[[nodiscard]] std::optional<double> fine_variance_share(const Image& cutout, std::size_t left,
                                                        std::size_t top, std::size_t right,
                                                        std::size_t bottom);

/// The division of survey_resolution, as the logarithm of the share.
inline constexpr double fine_share_limit = -3.5;

/// Writes the resolution of an image (FWHM, arcseconds) into its header as BMAJ and BMIN in
/// degrees, the keywords with which radio maps state their beam.
void write_beam(ImageMetadata& metadata, double fwhm);

/// The resolution an image's header states (FWHM, arcseconds): the geometric mean of BMAJ and
/// BMIN, BMAJ alone where BMIN is missing; nothing without BMAJ or with values that are not
/// positive.
[[nodiscard]] std::optional<double> read_beam(const ImageMetadata& metadata);

} // namespace starbench
