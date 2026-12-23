// SPDX-License-Identifier: GPL-3.0-or-later

// Curves over wavelength for the spectrophotometric colour calibration: the transmission of a
// filter (or of one channel of a colour sensor), the quantum efficiency of a sensor, and white
// reference spectra (the spectrum that is to come out neutral). A curve is a list of points
// (wavelength in nanometres, value) and stands for the function that joins them by straight
// lines and is 0 outside its first and last wavelength. docs/procedures/spectral_curves.md gives
// the rules and the built-in curves, docs/formats/spectral-curves.md the file format of imported
// ones.
//
//     const std::vector<starbench::Curve> all = starbench::available_curves();
//     const starbench::Curve red = starbench::find_curve("ideal_red").value();
//     const starbench::Curve mine = starbench::import_curve_file(
//         "my_red_filter.csv", starbench::CurveKind::filter);   // stored in curve_folder()

#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// What a curve describes, which decides its values.
enum class CurveKind {
    /// The transmission of a filter, or the relative response of one channel of a colour sensor:
    /// fractions from 0 to 1.
    filter,
    /// The quantum efficiency of a sensor: fractions from 0 to 1.
    sensor,
    /// A white reference: a spectral flux density per unit wavelength (F_lambda), any positive
    /// scale, for instance W m^-2 nm^-1.
    white_reference,
};

/// "filter", "sensor" and "white_reference".
[[nodiscard]] std::string_view curve_kind_identifier(CurveKind kind);
/// The kind of one of those identifiers; nothing for any other text.
[[nodiscard]] std::optional<CurveKind> curve_kind_from_identifier(std::string_view identifier);

/// Whose response a curve of the kind filter is. A channel of a colour sensor has the sensor's
/// efficiency in it already, so that a curve of the sensor must not be added.
enum class CurveResponse {
    /// The transmission of a filter.
    filter,
    /// The response of one channel of a colour sensor.
    colour_sensor,
};

/// "filter" and "colour_sensor".
[[nodiscard]] std::string_view curve_response_identifier(CurveResponse response);
/// The response of one of those identifiers; nothing for any other text.
[[nodiscard]] std::optional<CurveResponse>
curve_response_from_identifier(std::string_view identifier);

/// One point of a curve.
struct CurvePoint {
    /// Nanometres.
    double wavelength = 0.0;
    double value = 0.0;

    friend bool operator==(const CurvePoint&, const CurvePoint&) = default;
};

/// A curve that breaks a rule, or a curve file that cannot be read. line() is the line of the
/// file for a problem with one line of it, 0 otherwise; the message starts with "line N: " then.
class CurveError : public std::invalid_argument {
  public:
    explicit CurveError(const std::string& message, std::size_t line = 0);
    [[nodiscard]] std::size_t line() const noexcept { return line_; }

  private:
    std::size_t line_ = 0;
};

/// What a curve of a collection of camera and filter curves describes: the "type" of the
/// collection's file format (see read_collection_file).
enum class CollectionCurveType {
    /// MONO_SENSOR: the quantum efficiency of a monochrome sensor; a curve of kind sensor.
    mono_sensor,
    /// OSC_SENSOR: the response of one channel of a colour sensor (one-shot colour), which
    /// includes the sensor's quantum efficiency; a curve of kind filter.
    colour_sensor,
    /// MONO_FILTER: a filter of a monochrome camera, such as the red one of an RGB set; kind
    /// filter.
    mono_filter,
    /// OSC_FILTER: a filter in front of the whole camera, such as a light pollution filter in
    /// front of a colour camera; kind filter.
    camera_filter,
    /// OSC_LPF: the filter built into a camera in front of its sensor (a camera's own blocking
    /// filter); kind filter.
    built_in_filter,
    /// WB_REF: a white reference spectrum; kind white_reference.
    white_reference,
};

/// What a type is, in words: "mono sensor", "colour sensor", "mono filter", "filter for the
/// whole camera", "camera's built-in filter", "white reference".
[[nodiscard]] std::string_view collection_curve_type_text(CollectionCurveType type);

/// The quality marker of a collection's curve (1 to 5) in words, as the collection's
/// documentation defines it: 1 "data of unknown provenance", 2 "scanned from a plot published by
/// the maker or another reputable source", 3 "tabulated data of lower resolution from the
/// maker, or academic data of ideal standard filters", 4 "tabulated data of high resolution
/// (2 nm or finer) from the maker", 5 "calibrated by the user on their own equipment". Empty for
/// any other number.
[[nodiscard]] std::string_view curve_quality_text(int quality);

/// Where a curve of a collection that comes with Starbench stands in its collection.
struct CollectionEntry {
    /// The collection's name, such as "Siril SPCC database".
    std::string collection;
    /// The file within the collection's folder, with '/' between folders, such as
    /// "osc_sensors/Sony_IMX571.json".
    std::string file;
    CollectionCurveType type = CollectionCurveType::mono_sensor;
    /// The maker ("manufacturer"); "Generic" where the file gives none.
    std::string maker;
    /// The model: the sensor, or the set of filters that the curve belongs to. The channels of
    /// one colour sensor, and the filters of one set, share it.
    std::string model;
    /// The channel in lower-case words ("red", "green", "blue", "luminance", "blue and green",
    /// "ultraviolet", "infrared", ...); empty where the file gives none.
    std::string channel;
    /// The quality marker, 1 to 5 (curve_quality_text).
    int quality = 0;
    /// Where the data come from, as the file says ("dataSource").
    std::string data_source;
    /// The file's comment on the curve; often empty.
    std::string comment;

    friend bool operator==(const CollectionEntry&, const CollectionEntry&) = default;
};

/// The description of a curve.
struct CurveInfo {
    /// Unique among the available curves: 1 to 64 characters of a-z, 0-9, '_', '-' and '.'.
    std::string identifier;
    /// For display: one line, not empty.
    std::string name;
    CurveKind kind = CurveKind::filter;
    /// Where the curve comes from: the formula, or the publication or file and its terms.
    std::string source;
    /// For a curve of a collection that comes with Starbench (collection_curves): its maker,
    /// model, channel, quality and data source. Nothing for the built-in and imported curves.
    std::optional<CollectionEntry> collection = std::nullopt;
    /// For an imported curve of the kind filter: whose response it is, as its import said it;
    /// nothing where the import did not say it, as before version 0.2.1. For a curve of a
    /// collection its entry says it (colour_sensor_channel).
    std::optional<CurveResponse> response = std::nullopt;

    friend bool operator==(const CurveInfo&, const CurveInfo&) = default;
};

/// The shortest and longest wavelength a curve may have, in nanometres.
inline constexpr double shortest_curve_wavelength = 100.0;
inline constexpr double longest_curve_wavelength = 3000.0;

/// A curve over wavelength. Its points are checked when it is made (see the constructor), so a
/// curve that exists is valid, except the empty one a default constructor gives, which functions
/// that need a curve refuse with CurveError.
class Curve {
  public:
    Curve() = default;

    /// Throws CurveError unless: the identifier and name follow CurveInfo's rules; there are at
    /// least two points; every number is finite; the wavelengths lie from
    /// shortest_curve_wavelength to longest_curve_wavelength and never decrease, with at most two
    /// points at one wavelength (a step: the value jumps there); the values are at least 0, at
    /// most 1 for filters and sensors, and at least one is above 0.
    Curve(CurveInfo info, std::vector<CurvePoint> points);

    [[nodiscard]] bool empty() const noexcept { return points_.empty(); }
    [[nodiscard]] const CurveInfo& info() const noexcept { return info_; }
    [[nodiscard]] const std::string& identifier() const noexcept { return info_.identifier; }
    [[nodiscard]] const std::string& name() const noexcept { return info_.name; }
    [[nodiscard]] CurveKind kind() const noexcept { return info_.kind; }
    [[nodiscard]] const std::string& source() const noexcept { return info_.source; }
    [[nodiscard]] std::span<const CurvePoint> points() const noexcept { return points_; }

    /// The first and last wavelength; 0 for the empty curve.
    [[nodiscard]] double first_wavelength() const noexcept;
    [[nodiscard]] double last_wavelength() const noexcept;

    /// The value at a wavelength by linear interpolation between the points around it; 0 outside
    /// the curve, and at a step the value after it.
    [[nodiscard]] double value_at(double wavelength) const noexcept;

    /// The largest value.
    [[nodiscard]] double peak() const noexcept;

    /// The integral over wavelength (value times nanometres): the trapezoidal rule on the curve's
    /// own points, which is the exact integral of the curve as defined (straight lines between
    /// the points).
    [[nodiscard]] double integral() const noexcept;

    /// The curve at the wavelengths of grid (rising), with the same description: value_at at
    /// each of them. Throws CurveError for a grid of fewer than two points or not rising.
    [[nodiscard]] Curve resampled(std::span<const double> grid) const;

    friend bool operator==(const Curve&, const Curve&) = default;

  private:
    CurveInfo info_;
    std::vector<CurvePoint> points_;
};

/// Whether the curve is known to be the response of a colour sensor's channel: an imported curve
/// by its response, a curve of a collection by its type.
[[nodiscard]] bool colour_sensor_channel(const Curve& curve);

/// The product of curves as one curve, for showing the combined response of a channel: the exact
/// product at every point of the curves and, between them, at most step nanometres apart, so that
/// the straight lines between the points stay within step^2 / 8 times the second derivative of
/// the product. Integrals use the exact product instead (synthetic_photometry.h). The result
/// spans the wavelengths where all curves are defined. Throws CurveError for no curves, an empty
/// one, curves that do not overlap or step not above 0.
[[nodiscard]] Curve curve_product(std::span<const Curve> curves, CurveInfo info, double step = 1.0);

// --- Curves from formulas ---------------------------------------------------------------------

/// A rectangular band pass: transmission 1 from lower to upper nanometres, 0 outside. The
/// identifier is "band_<lower>_<upper>" unless given.
[[nodiscard]] Curve band_pass(double lower, double upper, std::string identifier = {},
                              std::string name = {});

/// A rectangular narrowband filter of full width width nanometres around centre.
[[nodiscard]] Curve narrowband_filter(double centre, double width, std::string identifier = {},
                                      std::string name = {});

/// A quantum efficiency of 1 from 300 to 1100 nm: for a sensor whose curve is not known.
[[nodiscard]] Curve flat_quantum_efficiency();

/// The spectrum of a black body of temperature kelvin (Planck's law, F_lambda, scaled to 1 at
/// 550 nm), from 200 to 2500 nm every 2 nm. Temperature from 1000 to 100000 K. The identifier is
/// "black_body_<temperature>" unless given.
[[nodiscard]] Curve black_body(double temperature, std::string identifier = {},
                               std::string name = {});

/// How a flat spectrum is flat.
enum class FlatSpectrum {
    /// Constant energy per unit wavelength (F_lambda constant).
    energy,
    /// Constant number of photons per unit wavelength (F_lambda proportional to 1 / lambda).
    photons,
    /// Constant energy per unit frequency (F_nu constant, F_lambda proportional to
    /// 1 / lambda^2), the spectrum of colour 0 in the AB magnitude system.
    frequency,
};

/// A flat spectrum from 200 to 2500 nm every 2 nm, 1 at 550 nm.
[[nodiscard]] Curve flat_spectrum(FlatSpectrum flat);

/// The curves that come with Starbench, in a fixed order (docs/procedures/spectral_curves.md lists
/// them with their sources): those computed from formulas, then measured white references (a
/// solar spectrum and galaxy templates, licensed under CC BY 4.0, each with its attribution in its
/// source note).
[[nodiscard]] const std::vector<Curve>& builtin_curves();

/// The identifier of the white reference a colour calibration should start with: the template of
/// Sb galaxies, the light of an average spiral galaxy, so that the integrated light of a typical
/// galaxy comes out neutral.
inline constexpr std::string_view default_white_reference = "galaxy_sb";

// --- Collections of camera and filter curves ----------------------------------------------------

/// A collection of curves of sensors, filters and white references that comes with Starbench as
/// files of the JSON format of the Siril SPCC database, in a folder of its own below
/// shipped_curve_folder().
struct CurveCollection {
    /// The folder below shipped_curve_folder().
    std::string_view folder;
    /// The name shown with its curves.
    std::string_view name;
    /// The start of its curves' identifiers, before a '.': "spcc", "starbench".
    std::string_view prefix;
};

/// The shipped collections in listing order. The optional Siril database expands the
/// basic SPCC collection, retaining its identifiers. See spcc_database.h.
[[nodiscard]] std::span<const CurveCollection> curve_collections();

/// The folder that holds the collections' folders: the one set with set_shipped_curve_folder,
/// or else the first of these that holds at least one of them: the folder an installation puts
/// them in, relative to the program (share/starbench/curves next to bin, or Resources/curves in
/// the bundle on macOS), and, for a build that is not a package, the folder data/curves of the
/// source tree it was built from and the folder of the installation prefix. Empty if there is
/// none.
[[nodiscard]] std::filesystem::path shipped_curve_folder();

/// Sets the folder of the collections for this process; an empty path restores the search.
void set_shipped_curve_folder(const std::filesystem::path& folder);

/// Reads a file of a collection: a JSON array of objects (or one object), each a curve with the
/// members "model", "name", "type" (MONO_SENSOR, OSC_SENSOR, MONO_FILTER, OSC_FILTER, OSC_LPF or
/// WB_REF), "dataQualityMarker" (1 to 5), "dataSource", "manufacturer", "version", "channel"
/// (needed for OSC_SENSOR, RED, GREEN or BLUE, and MONO_FILTER), "wavelength" {"value": [...],
/// "units": nm, micrometer, angstrom or m} and "values" {"value": [...], "range": the value
/// that stands for 1, such as 100 for percent}; others ("comment", "is_dslr") are read or left
/// alone. Wavelengths are converted to nanometres; the values of filters and sensors are
/// divided by the range, and those of white references taken as they are. A range that the
/// values clearly contradict (range 1 with values up to 100, or range 100 with none above 1) is
/// read as the values show and said in the source note, and values up to 1 % above the range
/// count as 1. Points out of order are sorted, and points at one wavelength averaged.
/// In the Starbench collection a single mono sensor can list other models in "proxyFor".
/// These copies are labelled as approximations and take their identifiers from the model
/// names using the same conversion as for file stems.
///
/// file is the path within the collection's folder, '/' between folders, used in the
/// identifiers and messages; its stem, in lower case with other characters than a-z, 0-9, '-'
/// and '.' replaced by '_', gives the identifier "<prefix>.<stem>", followed for a file of
/// several curves by '.' and the channel of a colour sensor or the name of the curve in the same
/// form. Throws CurveError, the message starting with file, for a file that is not such JSON
/// or holds a curve that breaks a rule of Curve.
[[nodiscard]] std::vector<Curve> read_collection_file(std::string_view text, std::string_view file,
                                                      const CurveCollection& collection);

/// The curves of the collections in folder (one folder per collection, its files in it and in
/// its folders below, *.json other than *schema.json), read anew: each collection in turn, its
/// files sorted by path. A file that cannot be read is left out, with its problem added to
/// problems, if given; so is a curve whose identifier another one has already.
[[nodiscard]] std::vector<Curve>
read_curve_collections(const std::filesystem::path& folder,
                       std::vector<std::string>* problems = nullptr);

/// The bundled curves and the optional verified database, if installed. Each snapshot
/// remains valid for the life of the program, including across installation.
[[nodiscard]] const std::vector<Curve>&
collection_curves(std::vector<std::string>* problems = nullptr);

// --- Imported curves --------------------------------------------------------------------------

/// The folder of imported curves: the one set with set_curve_folder, or by default the folder
/// "curves" in the user's data folder of Starbench, which is the one the graphical program uses
/// for its data (Qt's AppDataLocation for the organisation and application "Starbench"):
/// $XDG_DATA_HOME/Starbench/Starbench (or ~/.local/share/Starbench/Starbench) on Linux,
/// ~/Library/Application Support/Starbench/Starbench on macOS and
/// %APPDATA%\Starbench\Starbench on Windows. Empty if none can be found (no home folder).
[[nodiscard]] std::filesystem::path curve_folder();

/// Sets the folder of imported curves for this process; an empty path restores the default.
void set_curve_folder(const std::filesystem::path& folder);

/// How a curve file is read (see read_curve_text for the format).
struct CurveImportOptions {
    CurveKind kind = CurveKind::filter;
    /// From the file name when empty: its stem in lower case, other characters than a-z, 0-9,
    /// '-' and '.' replaced with '_'.
    std::string identifier;
    /// The file's stem when empty.
    std::string name;
    /// The source note; "Imported from <file name>" when empty.
    std::string source;
    /// The column of the values, counted from 1; the wavelengths are always column 1.
    std::size_t column = 2;
    /// CurveInfo::response; for the kind filter only.
    std::optional<CurveResponse> response = std::nullopt;
};

/// Reads a curve from text: one point per line, the wavelength in column 1 and the value in
/// options.column, separated by a semicolon, a tab, a comma or spaces (the first of these that the
/// first data line has, except that a comma counts only when the line has no spaces between
/// numbers other than next to a comma). Numbers are written as in C: [sign] digits [. digits]
/// [e [sign] digits]; with a semicolon, tab or space separator a comma may stand for the decimal
/// point. Empty lines and lines starting with '#' are left out. The first other line is a header
/// if its first field is not a number; its columns may be separated by another of the marks than
/// the numbers (not by spaces) where it has as many of them.
///
/// Wavelengths are in nanometres unless the header of column 1 names a unit ("nm", "A", "Å",
/// "angstrom", "um", "µm", "micron", in any case, alone or in brackets) or, without such a name,
/// unless the longest wavelength is at most 5 (micrometres) or the shortest at least 1500
/// (ångström). Values of filters and sensors are fractions unless the header of the value column
/// has "%" or "percent" or, without a header saying so, a value is above 1: then they are percent.
/// Throws CurveError with the line number for a line that cannot be read, and for a curve that
/// breaks the rules of Curve, and for options.response with a kind other than filter. file_name is
/// used for the defaults of options and in messages.
[[nodiscard]] Curve read_curve_text(std::string_view text, const CurveImportOptions& options,
                                    std::string_view file_name = "curve");

/// Reads a curve file as read_curve_text does. Throws CurveError also for a file that cannot be
/// read.
[[nodiscard]] Curve read_curve_file(const std::filesystem::path& file,
                                    const CurveImportOptions& options);

/// Reads a curve file and stores the curve in folder (curve_folder() when empty) as
/// "<identifier>.csv", so that available_curves lists it. Throws CurveError for a file that
/// cannot be read, an identifier of a built-in curve or of a collection's curve, an identifier
/// already imported (unless replace), and a folder that cannot be written.
Curve import_curve_file(const std::filesystem::path& file, const CurveImportOptions& options,
                        bool replace = false, const std::filesystem::path& folder = {});

/// Writes a curve in the format of stored curves: comment lines "# identifier: ...", "# name: ...",
/// "# kind: ...", "# response: ..." (where it is known, see CurveInfo::response), "# source: ..."
/// and then "wavelength_nm,value" and one line per point, numbers
/// in the C locale, written so that they read back as the same doubles.
[[nodiscard]] std::string curve_text(const Curve& curve);

/// Reads a stored curve (as curve_text writes it). Throws CurveError.
[[nodiscard]] Curve read_stored_curve(std::string_view text, std::string_view file_name);

/// The imported curves of folder (curve_folder() when empty), sorted by identifier. Files that
/// cannot be read are left out and their problems added to problems, if given.
[[nodiscard]] std::vector<Curve> imported_curves(const std::filesystem::path& folder = {},
                                                 std::vector<std::string>* problems = nullptr);

/// The built-in curves, then the curves of the collections (collection_curves) and then the
/// imported ones (an imported curve with the identifier of a built-in one or of a collection's
/// is left out, with a problem).
[[nodiscard]] std::vector<Curve> available_curves(const std::filesystem::path& folder = {},
                                                  std::vector<std::string>* problems = nullptr);

/// Calls visit with each available curve in the order of available_curves, without copying the
/// built-in and the collections' curves; problems as there.
void for_each_available_curve(const std::function<void(const Curve&)>& visit,
                              const std::filesystem::path& folder = {},
                              std::vector<std::string>* problems = nullptr);

/// The available curve of an identifier; nothing if there is none.
[[nodiscard]] std::optional<Curve> find_curve(std::string_view identifier,
                                              const std::filesystem::path& folder = {});

/// Removes an imported curve from folder (curve_folder() when empty). Returns whether there was
/// one. Throws CurveError if the file cannot be removed.
bool remove_imported_curve(std::string_view identifier, const std::filesystem::path& folder = {});

} // namespace starbench
