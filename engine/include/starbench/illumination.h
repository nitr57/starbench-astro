// SPDX-License-Identifier: GPL-3.0-or-later

// Field Illumination: how evenly an image is illuminated, measured from its sky background (or,
// for a flat, from its whole surface) and told in figures and plain words. Nothing here changes
// the image.
//
// What it measures. The background level on a grid of cells, each the clipped median of its
// samples as Gradient Removal measures it (stars and other samples that stand out are left out,
// and a cell where fewer than half of the samples are left is not used); a smooth surface through
// the cells that passes under galaxies and nebulae; and a model of the falloff, a radial term
// about a free centre times a plane, fitted with cells rejected. From these: how much darker the
// corners are than the centre (in per cent and magnitudes, with standard errors), where the
// falloff is centred, the slope across the image, the median of each of 3 x 3 tiles, a radial
// profile and the profiles along both diagonals, the shadows of dust, and a brighter patch at an
// edge or corner that the model does not explain. Each channel of a colour image and each place
// of the colour filter array of a raw frame is measured on its own as well.
//
// Four situations, which the header usually tells (read_illumination_header) and the caller
// can override:
// - an uncalibrated light frame: does it need flats? The falloff is measured above the offset of
//   the camera, which a master bias or dark given removes; without one the falloff found is a
//   lower bound.
// - a master flat: its falloff, centre, slope and dust shadows, and its level.
// - a flat-corrected light: what unevenness is left, and, with its master flat, whether the flat
//   corrected too much or too little (the correction test).
// - a stack of frames: what unevenness the stack holds, told as of a stack (see "Stacks" below).
//
// Stacks. The header tells a stack by the keywords listed at read_illumination_header. Whether
// its frames were divided by a flat is said only when the header says so (a calibration HISTORY
// carried into the stack, or CALSTAT); otherwise the verdict says it is not known instead of
// assuming either. What changes against a single frame:
// - The zero point of a stack is not known (a pedestal of the calibration, the normalisation of
//   the frames or a rescaling of the result shift it), so no offset is subtracted or assumed: the
//   falloff in per cent depends on it, its shape and centre do not. A master bias or dark is not
//   taken (ParameterError).
// - Rejection and normalisation, not noise, set most of the scatter of the cells, so the
//   standard errors, which take the cells as independent, are lower limits; the verdict says so.
// - Dithering and turning between frames blur dust shadows and the edges a stack's frames do
//   not all cover; samples of exactly 0 (an edge no frame covered, filled with 0) are left out.
//   Dust shadows found are named as such, none found says little.
// - A mosaic of several fields (HISTORY of Join Fields) has no single falloff: the falloff, the
//   brighter patches, dust and the correction test are left out, with the reason.
// - The correction test runs when a flat is given; the flat's dust shadows are not compared, and
//   the verdict says the test holds for frames not turned against each other.
//
// The correction test fits the background C of the corrected image against the flat F
// (normalised to its median) on the same cells:
//
//     C = A + B (1 / F - 1) + A (gx u + gy v),
//
// with u, v the position from the centre in half diagonals. An offset e left in the light (a
// dark or bias missing, or of another offset) makes C = (S F + e) / F = S + e / F: B = e > 0, the
// dim parts come out too bright (over-corrected). An offset left in the flat, or a flat of another
// shape, makes B < 0 (under-corrected). B is the offset in data units that would explain the
// error; 100 B / A (1 / F_min - 1) is the error in per cent at the dimmest part of the flat. The
// plane takes the gradient of the sky, which does not follow the flat. An offset error and a flat
// of the wrong shape (another filter, focus or rotation) look alike: the test cannot tell them
// apart, and the verdict names both.
//
// See docs/procedures/field_illumination.md for the methods, their sources and the limits of the
// words; the thresholds are the constants below.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/star_field.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// What the image is.
enum class IlluminationSituation {
    /// A light frame not yet divided by a flat.
    light,
    /// A master flat (or a single flat frame).
    flat,
    /// A light frame (or a stack measured as one) divided by a flat.
    corrected,
    /// A stack of frames, from this program or another (see "Stacks" above).
    stack,
};

/// "light", "flat", "corrected", "stack".
[[nodiscard]] std::string_view illumination_situation_identifier(IlluminationSituation situation);
[[nodiscard]] std::optional<IlluminationSituation>
illumination_situation_from_identifier(std::string_view identifier);

/// What the header of an image tells about it.
struct IlluminationHeader {
    IlluminationSituation situation = IlluminationSituation::light;
    /// What the situation was read from, such as "IMAGETYP 'Master Flat'" or "HISTORY 'divided by
    /// master flat ...'"; empty when the header says nothing (a light is assumed).
    std::string evidence;
    /// Whether the header says that the offset of the camera was taken out: a master bias or dark
    /// subtracted (Starbench calibrate), a master subtracted from every flat (Starbench
    /// combine_frames), or the image divided by a flat.
    bool offset_removed = false;
    /// The file name of the master flat the image was divided by, as its calibration HISTORY
    /// gives it; empty for none.
    std::string flat_file;
    /// Whether the image is a stack of frames, and what says so, such as "NCOMBINE = 40" (see
    /// read_illumination_header); the number of frames combined where a keyword gives it, else 0.
    bool stack = false;
    std::string stack_evidence;
    std::size_t frames = 0;
    /// Whether the header says that the image, or the frames of a stack, were divided by a flat,
    /// and what says so (a calibration HISTORY or CALSTAT); false when it does not say.
    bool flat_divided = false;
    std::string flat_evidence;
    /// Whether the image is a mosaic of several fields (HISTORY "Join Fields: ...").
    bool mosaic = false;
    /// The reference that local normalisation matched the frames of a stack to (HISTORY "local
    /// normalisation for ... the result, reference ..."); empty for none.
    std::string local_normalisation;
};

/// Reads what the header says. The situation:
/// - a flat when IMAGETYP names a flat but not a dark flat;
/// - else a stack when a keyword says so and IMAGETYP names no dark, bias or offset:
///   NCOMBINE above 1 (the convention of IRAF imcombine; written by this program's Integration
///   and Drizzle Integration, by Seti Astro Suite Pro), STACKCNT above 1 (Siril), NSTACK above 1
///   or STACKED true (Seti Astro Suite Pro), SNAPSHOT above 1 (the number of images combined, in
///   the published FITS keyword list of another implementation), IMAGETYP naming a stack or a
///   master light, or a HISTORY of this program's Integration, Drizzle Integration or Join
///   Fields (which makes a mosaic);
/// - else a flat-corrected image when this program's calibration HISTORY says "divided by master
///   flat <file>", or when the header says in another way that the frame was divided by a flat
///   (below), which names no file;
/// - else a light frame.
/// That the image or the frames of a stack were divided by a flat: this program's calibration
/// HISTORY, Siril's ("Calibrated with a master flat"), Seti Astro Suite Pro's ("Calibrated: ...
/// flat division"), or CALSTAT holding F (the same published keyword list).
[[nodiscard]] IlluminationHeader read_illumination_header(const ImageMetadata& metadata);

/// Where a master flat file lies against the image's file (find_illumination_flat).
enum class IlluminationFlatPlace {
    /// In the image's folder.
    beside,
    /// In a subfolder of the image's folder with one of illumination_flat_folders.
    beside_folder,
    /// In the folder above the image's.
    above,
    /// In a subfolder of the folder above with one of illumination_flat_folders.
    above_folder,
};

/// "beside", "beside_folder", "above", "above_folder".
[[nodiscard]] std::string_view illumination_flat_place_identifier(IlluminationFlatPlace place);

/// The names of the subfolders looked in, compared without regard to case: those the scripts and
/// stacking of Siril and Seti Astro Suite Pro write masters to ("masters", "process",
/// "Master_Calibration_Files"), and the usual ones of calibration files.
inline constexpr std::array<std::string_view, 8> illumination_flat_folders{
    "masters", "master", "master_calibration_files", "calibration", "calib", "flats",
    "flat",    "process"};
/// The most entries listed of one folder, and the most file headers read in one search.
inline constexpr std::size_t illumination_flat_most_entries = 1000;
inline constexpr std::size_t illumination_flat_most_headers = 32;

/// A master flat file that fits the image.
struct IlluminationFlatCandidate {
    std::filesystem::path path;
    IlluminationFlatPlace place = IlluminationFlatPlace::beside;
    /// Whether its name is the one the image's HISTORY gives.
    bool named = false;
};

/// A file looked at that does not fit, and why ("another size: ...").
struct IlluminationFlatRefusal {
    std::filesystem::path path;
    std::string reason;
};

/// What find_illumination_flat looked at and found.
struct IlluminationFlatSearch {
    /// The file name the image's HISTORY gives (without folders); empty for none.
    std::string named;
    /// The folders looked in, in order, and those that could not be read.
    std::vector<std::filesystem::path> folders;
    std::vector<std::filesystem::path> unreadable;
    /// The files that fit, in the order found, and those that do not.
    std::vector<IlluminationFlatCandidate> candidates;
    std::vector<IlluminationFlatRefusal> refused;
    /// How many headers were read; whether a bound stopped the search before its end.
    std::size_t headers_read = 0;
    bool bound_reached = false;
    /// The candidate taken: the only one that fits, when it is the one named or none is named.
    /// Of several that fit none is taken: the caller lets the user choose.
    std::optional<std::size_t> taken;
};

/// Whether a master flat is looked for: for a flat-corrected image, and for a stack whose header
/// names its flat or says its frames were divided by one.
[[nodiscard]] bool illumination_flat_wanted(const IlluminationHeader& header,
                                            IlluminationSituation situation);

/// Looks for the master flat of the image in image_file (whose pixels have width x height x
/// channels samples and whose header is given) in a bounded, predictable way:
/// - the folders: the image's, its subfolders named as in illumination_flat_folders, the folder
///   above, and its subfolders so named; one level only, no symbolic links followed, nothing
///   else read; a folder of more than illumination_flat_most_entries entries is not looked through
///   at all, and at most illumination_flat_most_headers file headers in all;
/// - when the HISTORY names a file, the files of that name (without regard to case); when none
///   of them fits, or no name is given, the image files whose names hold "flat" and that are
///   masters (IMAGETYP naming a master, a count of frames above 1, or "master" or "stacked" in
///   the name);
/// - a candidate fits when its size and channels are the image's, and where both headers say
///   them, its binning (XBINNING, YBINNING), camera (INSTRUME) and filter (FILTER); its IMAGETYP,
///   if given, must name a flat.
/// Never throws for a folder or file that cannot be read: it is listed.
[[nodiscard]] IlluminationFlatSearch find_illumination_flat(const std::filesystem::path& image_file,
                                                            std::size_t width, std::size_t height,
                                                            std::size_t channels,
                                                            const ImageMetadata& header);

/// Where the master flat of a correction test came from.
enum class IlluminationFlatOrigin {
    /// Given by the caller (the user chose it).
    chosen,
    /// The one the HISTORY names, found by find_illumination_flat.
    named,
    /// The only one find_illumination_flat found that fits, the HISTORY naming none.
    found,
};

/// "chosen", "named", "found".
[[nodiscard]] std::string_view illumination_flat_origin_identifier(IlluminationFlatOrigin origin);

/// The master flat of a correction test: where it came from, where it lies (for a file found or
/// chosen among those found), and its file name for the words (empty for an image without one).
struct IlluminationFlatSource {
    IlluminationFlatOrigin origin = IlluminationFlatOrigin::chosen;
    std::optional<IlluminationFlatPlace> place;
    std::string name;
};

/// "chosen", "named by the HISTORY, found beside the image", "found in the subfolder masters of
/// the folder above", ...: where the flat came from, in English words for the reports.
[[nodiscard]] std::string illumination_flat_source_words(const IlluminationFlatSource& source,
                                                         const std::filesystem::path& path = {});

/// How to measure.
struct IlluminationOptions {
    /// The situation; nothing to take it from the header.
    std::optional<IlluminationSituation> situation;
    /// Cells along the longer side of the image (16 to 128).
    std::size_t cells = 48;
    /// How far, in noise widths, a sample may stand out from the sky of its cell (2 to 10).
    double tolerance = 2.5;
    /// A master bias or dark of the image's size and channels, subtracted before measuring; null
    /// for none. Not for a stack.
    const Image* offset = nullptr;
    /// The master flat for the correction test; null for none. With it, where it came from (for
    /// the report; none for a flat given without saying).
    const Image* flat = nullptr;
    std::optional<IlluminationFlatSource> flat_source;
    /// What find_illumination_flat found, if it was made (copied into the report, whose verdict
    /// names several candidates or a named file not found); null for none.
    const IlluminationFlatSearch* flat_search = nullptr;
    /// Whether to look for dust shadows.
    bool dust = true;
    /// Whether to measure the places of a colour filter array separately when the header of a
    /// one-channel image names its pattern.
    bool cfa_places = true;
};

/// The centres of the cells, in pixels from the top left corner.
struct IlluminationGrid {
    std::size_t columns = 0;
    std::size_t rows = 0;
    std::vector<double> x;
    std::vector<double> y;
    /// The edges of the columns and rows, in pixels.
    std::vector<std::size_t> x_edges;
    std::vector<std::size_t> y_edges;
};

/// The model of the falloff fitted to the cells:
///
///     M(u, v) = s (1 + gx u + gy v) (1 + a2 r^2 + a4 r^4),  r^2 = (u - p)^2 + (v - q)^2,
///
/// with u, v the position from the image centre and p, q the centre of the falloff, all in half
/// diagonals of the image, so that the corners lie at distance 1. Shares are of the model at the
/// image centre; positive shares are darker.
struct FalloffFit {
    /// Whether the fit converged with enough cells.
    bool fitted = false;
    /// The model at the image centre, in data units.
    double level = 0.0;
    /// The centre of the falloff in pixels from the top left, and its standard errors.
    double centre_x = 0.0;
    double centre_y = 0.0;
    double centre_x_error = 0.0;
    double centre_y_error = 0.0;
    /// Whether the centre is known: the falloff is at least illumination_centre_falloff and the
    /// larger error is at most illumination_centre_error of the half diagonal.
    bool centre_known = false;
    /// Whether the centre cannot be told apart from a slope: in any image but a flat, a
    /// slope of at least illumination_centre_slope of the falloff (and three standard errors)
    /// trades with a shift of the centre, so the centre is not known then.
    bool centre_confounded = false;
    /// a2 and a4.
    double curve2 = 0.0;
    double curve4 = 0.0;
    /// gx and gy: the slope per half diagonal.
    double slope_x = 0.0;
    double slope_y = 0.0;
    /// How much darker each corner is than the image centre (top left, top right, bottom left,
    /// bottom right), and the standard errors.
    std::array<double, 4> corners{};
    std::array<double, 4> corner_errors{};
    /// The mean of the four corners, and its standard error: the falloff. The slope cancels in
    /// it to first order.
    double falloff = 0.0;
    double falloff_error = 0.0;
    /// The slope alone: the brightest corner of the plane over the darkest, less 1; its standard
    /// error; and the direction towards the brighter side in degrees from the x axis towards y
    /// (clockwise as shown).
    double tilt = 0.0;
    double tilt_error = 0.0;
    double tilt_direction = 0.0;
    /// The scatter of the cells about the model (1.4826 MAD), as a share of the median of the
    /// cells it was fitted to.
    double scatter = 0.0;
    std::size_t cells_used = 0;
    std::size_t cells = 0;
};

/// A profile through the cells: positions in half diagonals from the image centre (signed along a
/// diagonal: negative towards its first corner), and the median level of the cells there as a
/// share of the centre (1 at the centre); NaN where no cell is used.
struct IlluminationProfile {
    std::vector<double> positions;
    std::vector<double> values;
};

/// A shadow of dust: where it is (pixels from the top left), how wide (pixels), and how deep (a
/// share of the level around it).
struct DustShadow {
    double x = 0.0;
    double y = 0.0;
    double diameter = 0.0;
    double depth = 0.0;
};

/// One channel, one place of a colour filter array, or all together.
struct IlluminationPart {
    /// "the image", "red", "green", "blue", "green 1", "green 2", "channel 1", ...
    std::string name;
    /// The median of the cell levels, in data units.
    double level = 0.0;
    /// The level of every cell row by row (NaN where none), in data units.
    std::vector<double> cells;
    /// The smooth surface through the cells that passes under objects, in data units; and the
    /// cells it took for objects.
    std::vector<double> background;
    std::vector<char> objects;
    FalloffFit fit;
    /// The median cell level of each of 3 x 3 tiles (row by row from the top left) over that of
    /// the centre tile; NaN for a tile without cells.
    std::array<double, 9> tiles{};
    IlluminationProfile radial;
    /// From the top left to the bottom right corner, and from the bottom left to the top right.
    IlluminationProfile diagonal_down;
    IlluminationProfile diagonal_up;
};

/// A patch at an edge or a corner brighter than the falloff model: a tile of the 3 x 3 grid (not
/// the centre; row by row from the top left), how much brighter (a share of the level), and the
/// standard error.
struct LocalExcess {
    std::size_t tile = 0;
    double size = 0.0;
    double error = 0.0;
};

/// Why the correction test was not made or gives no result.
enum class CorrectionProblem {
    none,
    /// The flat has another size or other channels than the image.
    size,
    /// Too few cells of the image look like sky.
    too_few_cells,
    /// The flat lifts its dimmest part by less than illumination_least_flat_falloff.
    weak_flat,
    /// The flat's falloff and a plane have nearly the same shape over the cells.
    degenerate,
};

/// The correction test of a flat-corrected image against its master flat.
struct CorrectionTest {
    /// Whether the test was made; problem says why not.
    bool tested = false;
    /// Whether it gives a result: problem says why not (the flat's falloff too weak, or the sky's
    /// gradient and the falloff not told apart).
    bool judged = false;
    CorrectionProblem reason = CorrectionProblem::none;
    std::string problem;
    /// The flat's size and channels.
    std::size_t flat_width = 0;
    std::size_t flat_height = 0;
    std::size_t flat_channels = 0;
    /// 1 / F - 1 at the dimmest part of the flat (its first percentile over the cells): how much
    /// the flat lifts that part.
    double flat_falloff = 0.0;
    /// 100 B / A (1 / F_min - 1) / 100: the error at the dimmest part as a share; positive too
    /// bright (over-corrected), negative too dark (under-corrected); and its standard error.
    double error = 0.0;
    double error_error = 0.0;
    /// B: the offset in data units that explains the error, and its standard error.
    double offset = 0.0;
    double offset_error = 0.0;
    /// The plane of the sky: the brightest corner over the darkest, less 1, and the direction
    /// towards it.
    double sky_tilt = 0.0;
    double sky_direction = 0.0;
    /// The correlation of B with the plane in the fit.
    double correlation = 0.0;
    /// Whether the cells within half the half diagonal were left out, since an object covers the
    /// centre.
    bool outer_only = false;
    std::size_t cells_used = 0;
    /// The flat's dust shadows that remain in the image as shadows (the dust moved, or the flat is
    /// of another night), and those that show brighter than their surroundings (over-corrected).
    std::vector<DustShadow> remaining_dust;
    std::vector<DustShadow> bright_dust;
};

/// What the report finds worth saying.
enum class IlluminationFindingKind {
    /// The falloff: size the mean of the corners.
    falloff,
    /// Where the falloff is centred: size the distance from the image centre in pixels.
    centre,
    /// The slope: size as FalloffFit::tilt.
    tilt,
    /// The parts (colours) fall off differently: size the largest less the smallest falloff.
    colour,
    /// Dust shadows: size their count.
    dust,
    /// A brighter patch at an edge or corner: size as LocalExcess::size.
    local_excess,
    /// The correction: size CorrectionTest::error.
    over_corrected,
    under_corrected,
    /// The correction is right within its error: size the bound.
    correct,
    /// Dust shadows of the flat that remain: size their count.
    remaining_dust,
    /// The offset is not known: the falloff is a lower bound.
    offset_unknown,
    /// The level of a flat is low or near saturation: size the level as a share of 1.
    flat_level,
    /// Something cannot be judged from the image: size 0.
    cannot_judge,
    /// What holds for a stack (detail): 0 the header does not say whether its frames were
    /// divided by a flat, 1 it says they were (size: the frames combined, 0 if not known); 2 its
    /// zero point is not known; 3 its standard errors are lower limits; 4 local normalisation
    /// matched its frames to a reference; 5 what the correction test of a stack holds for.
    stack,
};

/// "falloff", "centre", "tilt", "colour", "dust", "local_excess", "over_corrected",
/// "under_corrected", "correct", "remaining_dust", "offset_unknown", "flat_level",
/// "cannot_judge", "stack".
[[nodiscard]] std::string_view illumination_finding_identifier(IlluminationFindingKind kind);

/// The slope, as a share of the falloff, from which the centre of the falloff in a light or a
/// corrected image cannot be told apart from the slope of the sky: a falloff about a shifted
/// centre differs from one about the image centre times a plane only in terms of the third
/// order in the radius. Set from synthetic lights with a gradient or a glow in one corner.
inline constexpr double illumination_centre_slope = 0.5;

/// How strong a falloff is, by its share: even below illumination_slight, slight below
/// illumination_marked, marked below illumination_strong, strong above.
enum class IlluminationStrength { even, slight, marked, strong };

struct IlluminationFinding {
    IlluminationFindingKind kind = IlluminationFindingKind::falloff;
    double size = 0.0;
    double error = 0.0;
    /// A direction in degrees from the x axis towards y (clockwise as shown): of the slope, and
    /// of the centre of the falloff from the image centre.
    double direction = 0.0;
    /// What else the kind needs: for centre 0 off the image centre, 1 on it (within 2 standard
    /// errors), 2 not known closely, 3 not to be told apart from the slope; for dust the count;
    /// for remaining_dust 0 for the flat's shadows still dark, 1 for those brighter (the count is
    /// the size); for local_excess the tile; for flat_level 0 for a good level, 1 low, 2 near
    /// saturation; for cannot_judge what (0 the falloff, 1 the correction, 2 the dust of a stack
    /// against its flat); for the correction findings 1 when only the outer cells were used.
    std::size_t detail = 0;
    /// The finding in a plain English sentence with its figures.
    std::string sentence;
};

/// The limits of the words. A falloff below 2 % is even, up to 10 % slight, up to 25 % marked,
/// above that strong. Below 2 % a falloff hides in the gradients of the sky; above 25 % the
/// corners lose more than a quarter of their light.
inline constexpr double illumination_slight = 0.02;
inline constexpr double illumination_marked = 0.10;
inline constexpr double illumination_strong = 0.25;
/// The centre of the falloff is given only from this falloff on, and only with a standard error
/// of at most this share of the half diagonal.
inline constexpr double illumination_centre_falloff = 0.03;
inline constexpr double illumination_centre_error = 0.10;
/// A correction error is named only from this share at the dimmest part on, and at least
/// illumination_significance standard errors.
inline constexpr double illumination_correction_error = 0.005;
inline constexpr double illumination_significance = 3.0;
/// A slope is named only from this share from corner to corner on, and at least
/// illumination_significance standard errors.
inline constexpr double illumination_least_tilt = 0.01;
/// Above this correlation of the flat's falloff with a gradient of the sky the correction test
/// does not tell them apart.
inline constexpr double illumination_most_correlation = 0.95;
/// The correction test needs a flat that lifts its dimmest part by at least this share.
inline constexpr double illumination_least_flat_falloff = 0.01;

[[nodiscard]] IlluminationStrength illumination_strength(double falloff) noexcept;

/// Why the falloff cannot be judged.
enum class IlluminationProblem {
    none,
    /// The image has fewer than 4 cells along a side.
    too_small,
    /// Too few cells look like sky to fit the model.
    too_few_cells,
    /// An object covers the centre.
    centre_covered,
    /// A mosaic of several fields, each with its own falloff.
    mosaic,
};

struct IlluminationReport {
    IlluminationSituation situation = IlluminationSituation::light;
    /// Whether the situation came from the header, and what the header says.
    bool situation_from_header = true;
    IlluminationHeader header;
    /// Whether the offset of the camera is out of the image: removed as the header says, or an
    /// offset image given. Without it the falloff of a light or flat is a lower bound.
    bool offset_known = false;
    std::size_t width = 0;
    std::size_t height = 0;
    /// "one channel", "3 channels", "colour filter array RGGB".
    std::string layout;
    IlluminationGrid grid;
    /// All parts together (for one channel the image itself), and each part when there are
    /// several.
    IlluminationPart overall;
    std::vector<IlluminationPart> parts;
    /// Whether the falloff can be judged; problem says why not.
    bool judged = false;
    IlluminationProblem reason = IlluminationProblem::none;
    std::string problem;
    /// Whether an object covers the centre, so that its halo cannot be told from a falloff.
    bool centre_covered = false;
    /// The dust shadows found, whether they were looked for, and the smallest depth that would
    /// have been found.
    bool dust_searched = false;
    double dust_limit = 0.0;
    std::vector<DustShadow> dust;
    std::vector<LocalExcess> excess;
    std::optional<CorrectionTest> correction;
    /// Where the flat of the correction test came from, and what the search found (as given in
    /// the options).
    std::optional<IlluminationFlatSource> flat_source;
    std::optional<IlluminationFlatSearch> flat_search;
    /// The smooth background of all parts as per cent of its value at the image centre, for a
    /// map with contour lines (scatter is the error of one value).
    FieldMap map;
    /// What is worth saying, in order; and the sentences together.
    std::vector<IlluminationFinding> findings;
    std::string verdict;
};

/// Measures the image. header is the image's header (the situation, the offset, the pattern of a
/// colour filter array); it may be the image's own metadata. Throws ParameterError for options
/// out of range or an offset or flat that does not fit the image (a flat of another size is not
/// an error: the correction test then says why it was not made), and ProcessCancelled.
[[nodiscard]] IlluminationReport inspect_illumination(const Image& image,
                                                      const ImageMetadata& header,
                                                      const IlluminationOptions& options = {},
                                                      const ExecutionContext& context = {});

/// The smooth background of the report at every pixel, as an image of the size and channels
/// measured (a raw colour frame gets the background of each place at its pixels), in data units
/// with the offset taken out if one was given.
[[nodiscard]] Image illumination_background(const IlluminationReport& report,
                                            const ExecutionContext& context = {});

/// The image divided by its smooth background over the background's value at the image centre,
/// each part on its own: the illumination made even. offset, if given, is subtracted first, as
/// for the measurement. Throws ProcessError unless the centre level is finite and positive.
/// Other invalid divisors give NaN in the affected samples and a caution counting pixels.
[[nodiscard]] Image illumination_flattened(const Image& image, const IlluminationReport& report,
                                           const Image* offset = nullptr,
                                           const ExecutionContext& context = {});

} // namespace starbench
