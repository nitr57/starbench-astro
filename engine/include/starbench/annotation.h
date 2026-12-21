// SPDX-License-Identifier: GPL-3.0-or-later

// Annotation: the objects of the sky that a plate-solved picture shows, and the object catalogue
// they come from. The process annotate (engine/src/processes/annotate.cpp) draws them, with the
// coordinate grid, the compass, the scale bar and the caption, into the picture; it is meant as
// an adjustment layer above a finished picture.
//
// The object catalogue is not part of Starbench: it is made of files of other authors that the
// program, the command line or Python download on the user's request into the user's cache
// (object_catalogue_files names them, each pinned to a release by its address, its length and
// its SHA-256, and refused when it differs), or that the user gives by hand
// (install_object_catalogue_files), on a computer without network. It holds the objects of
// OpenNGC (NGC, IC, Messier and the objects of its addendum, with common names, sizes, position
// angles and types), the names of the IAU Catalog of Star Names and the Bayer and Flamsteed
// designations of the Bright Star Catalogue (5th revised edition).
//
// Further catalogues are optional sets (object_catalogue_sets), each fetched on its own when the
// user ticks it and agrees, in the same way: Sharpless's H II regions, Lynds's bright and dark
// nebulae, Barnard's dark nebulae, van den Bergh's reflection nebulae, Arp's peculiar galaxies,
// Hickson's compact groups, the Uppsala General Catalogue of galaxies, Abell's clusters of
// galaxies and the Strasbourg-ESO catalogue of planetary nebulae, as the tables of VizieR give
// them with their ReadMe, the boundaries of the constellations (Delporte 1930, VizieR VI/49)
// that the borders and names of constellations need, and the figure lines of the constellations
// (the IAU's charts with Sky & Telescope, as d3-celestial of O. Frohn gives them). Their objects
// join those of the catalogue by cross-identification (catalogue_sets.cpp states the rule): one
// object, one marker.
//
// The objects of a picture's field are kept as text, one object per line (write_sky_object_list,
// read_sky_object_list): the parameter "objects" of annotate holds them, so that a layer draws the
// same picture again without the catalogue, after the cache was cleared or on another computer.
// A line reads
//
//     kind | designation | others | name | RA | Dec | major | minor | PA | magnitude |
//     constellation
//
// with the kind's identifier (sky_object_kind_identifier), the designation that labels the
// object ("NGC 7331", "β Cep"), other designations separated by commas ("M 31, C 30", "HR 8238"),
// the common name (may be empty), the position in degrees (ICRS, J2000), the major and minor
// axes in arcminutes, the position angle of the major axis in degrees east of north and the
// magnitude (V where known, else B), and the constellation's IAU abbreviation; the last five may
// be empty where unknown. Lines that are
// empty or start with '#' are skipped. Numbers are written in the C locale. A list of a field
// with objects of optional sets starts with the line "# catalogues: " and their identifiers
// separated by commas (object_list_sets).

#pragma once

#include <starbench/star_catalogue.h>
#include <starbench/world_coordinates.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The kinds of object Annotation tells apart; each has its own marker and colour.
enum class SkyObjectKind {
    galaxy,
    /// A pair, triplet, group or cluster of galaxies.
    galaxy_group,
    open_cluster,
    globular_cluster,
    /// A star cluster with nebulosity.
    cluster_nebula,
    planetary_nebula,
    /// An emission nebula or HII region.
    emission_nebula,
    reflection_nebula,
    /// A nebula whose kind the catalogue does not say (OpenNGC's "Neb").
    nebula,
    dark_nebula,
    supernova_remnant,
    /// A star with a name or a Bayer or Flamsteed designation.
    star,
    /// Anything else: an asterism, a double star with a Messier number, a part of another object.
    other,
};

inline constexpr std::size_t sky_object_kind_count = 13;

/// The identifier of a kind in the object list, such as "open_cluster".
[[nodiscard]] std::string_view sky_object_kind_identifier(SkyObjectKind kind) noexcept;

/// The kind of an identifier; nothing for an unknown one.
[[nodiscard]] std::optional<SkyObjectKind> sky_object_kind_of(std::string_view identifier) noexcept;

/// The kind in words for a legend, such as "Open cluster".
[[nodiscard]] std::string_view sky_object_kind_label(SkyObjectKind kind) noexcept;

/// An object of the sky.
struct SkyObject {
    SkyObjectKind kind = SkyObjectKind::other;
    /// The designation that labels it: "NGC 7331", "IC 434", "M 40", "β Cep", "58 Ori".
    std::string designation;
    /// Other designations: Messier ("M 31"), Caldwell ("C 30"), NGC and IC numbers of the same
    /// object, "HR 8238" for a star.
    std::vector<std::string> other_designations;
    /// The common name, such as "Andromeda Galaxy"; empty for none.
    std::string name;
    /// ICRS, J2000.
    SkyPosition position;
    /// Major and minor axis in arcminutes, the position angle of the major axis in degrees east
    /// of north, and the magnitude; NaN where unknown.
    double major = std::numeric_limits<double>::quiet_NaN();
    double minor = std::numeric_limits<double>::quiet_NaN();
    double position_angle = std::numeric_limits<double>::quiet_NaN();
    double magnitude = std::numeric_limits<double>::quiet_NaN();
    /// The IAU abbreviation of the constellation, such as "Cep"; empty where unknown.
    std::string constellation;

    friend bool operator==(const SkyObject&, const SkyObject&) = default;
};

/// A mistake in an object list: the message names the line; offset is the byte where the line
/// starts.
class SkyObjectListError : public std::runtime_error {
  public:
    SkyObjectListError(const std::string& message, std::size_t offset)
        : std::runtime_error(message), offset_(offset) {}
    [[nodiscard]] std::size_t offset() const noexcept { return offset_; }

  private:
    std::size_t offset_;
};

/// The objects as text, one line each (see the top of this file).
[[nodiscard]] std::string write_sky_object_list(std::span<const SkyObject> objects);

/// The objects of a text as write_sky_object_list writes it. Throws SkyObjectListError for a
/// line that is not of that form.
[[nodiscard]] std::vector<SkyObject> read_sky_object_list(std::string_view text);

/// One file of the object catalogue: where it comes from, pinned to a release.
struct ObjectCatalogueFile {
    /// The name of the file in the catalogue folder, such as "NGC.csv".
    std::string name;
    /// What it is, for a message: "OpenNGC, release v20260501: NGC and IC objects".
    std::string title;
    std::string url;
    /// The host of the address, for the question to the user.
    std::string host;
    std::uint64_t bytes = 0;
    /// SHA-256 in lower-case hexadecimal.
    std::string sha256;
    /// The licence or terms as read from the publisher, for the question and the notices.
    std::string licence;
    /// The credit that goes with the data.
    std::string credit;
};

/// The files of the object catalogue, in the order they are fetched.
[[nodiscard]] std::span<const ObjectCatalogueFile> object_catalogue_files();

/// An optional set of the object catalogue: a catalogue fetched only when the user ticks it.
struct ObjectCatalogueSet {
    /// Its identifier for the parameter "catalogues" of annotate and the command line, such as
    /// "sharpless".
    std::string identifier;
    /// What it holds, for the user: "Sharpless: H II regions".
    std::string title;
    /// Who made it and where it is published, such as "Sharpless (1959), VizieR VII/20".
    std::string source;
    /// Its words in the credit line of a picture.
    std::string credit;
    /// Whether it holds objects; not the boundaries or the figure lines of the constellations.
    bool objects = true;
    /// Its files, each with the table's ReadMe first.
    std::vector<ObjectCatalogueFile> files;
};

/// The optional sets, in the order their objects join the catalogue (which decides the
/// designation an object is labelled by, after those of OpenNGC).
[[nodiscard]] std::span<const ObjectCatalogueSet> object_catalogue_sets();

/// The set with the identifier, or null.
[[nodiscard]] const ObjectCatalogueSet* find_object_catalogue_set(std::string_view identifier);

/// The identifier of the set of the constellations' boundaries.
inline constexpr std::string_view constellation_set_identifier = "constellations";

/// The identifier of the set of the constellations' figure lines.
inline constexpr std::string_view constellation_lines_set_identifier = "constellation_lines";

/// The sets that a text names, separated by commas, spaces or lines, each once and in the order
/// of object_catalogue_sets. Throws CatalogueError for a name that is no set of objects.
[[nodiscard]] std::vector<std::string> object_catalogue_set_list(std::string_view text);

/// The sets of an object list, from its first line "# catalogues: ..."; empty for a list without
/// one.
[[nodiscard]] std::vector<std::string> object_list_sets(std::string_view text);

/// The folder of the object catalogue unless the program chooses another: "objects" next to the
/// cache of the star catalogue (standard_catalogue_cache_folder), which the program, the command
/// line and Python share. The environment variable STARBENCH_OBJECT_CATALOGUE names another
/// folder. Empty when the cache location cannot be determined.
[[nodiscard]] std::filesystem::path standard_object_catalogue_folder();

/// The folder the process annotate reads the catalogue from when its objects are not given:
/// standard_object_catalogue_folder() unless set_object_catalogue_folder chose another.
[[nodiscard]] std::filesystem::path object_catalogue_folder();

/// Makes the process annotate read the catalogue from this folder (empty: the standard one),
/// for the whole program. Thread-safe.
void set_object_catalogue_folder(std::filesystem::path folder);

/// Which files of the catalogue a folder holds, checked by their length and SHA-256.
struct ObjectCatalogueState {
    /// Per file of object_catalogue_files: whether the folder holds it, unchanged.
    std::vector<bool> present;
    /// The bytes of the files it lacks.
    std::uint64_t missing_bytes = 0;

    [[nodiscard]] bool complete() const noexcept;
};

/// What the folder holds. A file that is there but differs counts as missing.
[[nodiscard]] ObjectCatalogueState object_catalogue_state(const std::filesystem::path& folder);

/// The same for another list of files, such as the invented files of a test.
[[nodiscard]] ObjectCatalogueState
object_catalogue_state(const std::filesystem::path& folder,
                       std::span<const ObjectCatalogueFile> files);

/// What a download is doing, for a progress display.
struct ObjectCatalogueControl {
    /// Stops the download when another thread sets it; may be null.
    const std::atomic<bool>* cancel = nullptr;
    /// A line before each file ("Fetching NGC.csv (3.9 MB) from raw.githubusercontent.com"); may
    /// be empty.
    std::function<void(std::string_view message)> messages;
    /// The bytes that arrived and the bytes of all files to fetch; may be empty.
    std::function<void(std::uint64_t arrived, std::uint64_t total)> progress;
};

/// Fetches the files the folder lacks (created if needed) through the transport, each from its
/// address, and keeps each whose length and SHA-256 are those of object_catalogue_files; a file
/// that differs is refused and not kept. Throws CatalogueError (naming the file and what
/// differed, or why it could not be fetched) and CatalogueCancelled; files fetched before stay.
void download_object_catalogue(const std::filesystem::path& folder, HttpTransport& transport,
                               const ObjectCatalogueControl& control = {});

/// The same for another list of files, such as the invented files of a test.
void download_object_catalogue(const std::filesystem::path& folder, HttpTransport& transport,
                               const ObjectCatalogueControl& control,
                               std::span<const ObjectCatalogueFile> files);

/// Copies files that the user got by other means into the folder: each file is recognised by
/// its SHA-256, whatever its name, among the files of the catalogue and of every optional set.
/// Returns the names of the catalogue files they gave. Throws
/// CatalogueError for a file that cannot be read or is none of the catalogue's files (the
/// message names it and what is expected); the files before it stay installed.
std::vector<std::string>
install_object_catalogue_files(const std::filesystem::path& folder,
                               std::span<const std::filesystem::path> files);

/// The same for another list of catalogue files, such as the invented files of a test.
std::vector<std::string>
install_object_catalogue_files(const std::filesystem::path& folder,
                               std::span<const std::filesystem::path> files,
                               std::span<const ObjectCatalogueFile> catalogue_files);

/// The objects of the catalogue's files given as their text (the Bright Star Catalogue
/// uncompressed), in the order open_object_catalogue keeps them. Throws CatalogueError for a
/// file of OpenNGC without the columns it reads.
[[nodiscard]] std::vector<SkyObject> read_object_catalogue(std::string_view ngc,
                                                           std::string_view addendum,
                                                           std::string_view star_names,
                                                           std::string_view bright_stars);

/// The catalogue read from a folder that holds all its files.
class ObjectCatalogue {
  public:
    explicit ObjectCatalogue(std::vector<SkyObject> objects, std::vector<std::string> sets = {});

    /// Every object, deep-sky objects first, then stars.
    [[nodiscard]] std::span<const SkyObject> objects() const noexcept { return objects_; }
    /// The optional sets whose objects it holds.
    [[nodiscard]] const std::vector<std::string>& sets() const noexcept { return sets_; }

    /// The objects within radius degrees of the centre, in the catalogue's order.
    [[nodiscard]] std::vector<SkyObject> objects_in_cone(const SkyPosition& centre,
                                                         double radius) const;

  private:
    std::vector<SkyObject> objects_;
    std::vector<std::string> sets_;
};

/// Reads the catalogue of the folder with the optional sets of objects given; the same folder
/// with the same files and sets is read once per program. Throws CatalogueError when files are
/// missing or cannot be read (the message says how to get them) and for a set that is not one.
[[nodiscard]] std::shared_ptr<const ObjectCatalogue>
open_object_catalogue(const std::filesystem::path& folder, std::span<const std::string> sets = {});

/// The longest text of objects that annotate takes: about 400 objects, what a picture can label
/// many times over, and what a process icon or a project keeps without trouble.
inline constexpr std::size_t maximum_object_list_length = 32000;

/// The objects that Annotation needs for a picture with this solution: those of the catalogue
/// within the field's radius and a margin, so that a crop or a rotation of the picture afterwards
/// needs nothing more. As text for the parameter "objects" of annotate. Where they would make a
/// text longer than maximum_object_list_length (a field of many degrees), the most important are
/// kept: Messier and Caldwell objects and named ones first, then the largest objects and the
/// brightest stars, as Annotation labels them. The list names the catalogue's optional sets in
/// its first line.
[[nodiscard]] std::string field_object_list(const ObjectCatalogue& catalogue,
                                            const WorldCoordinates& solution, std::size_t width,
                                            std::size_t height);

/// The credit line for a picture annotated with the catalogue and the optional sets given.
[[nodiscard]] std::string object_catalogue_credit(std::span<const std::string> sets = {});

/// The longest text of the constellations' boundaries that annotate takes: those of the whole
/// sky come near it, and a process icon or a project keeps it without trouble.
inline constexpr std::size_t maximum_constellation_list_length = 32000;

/// The boundaries of the constellations that reach into the field of a picture with this
/// solution (and a margin, as field_object_list keeps; a narrower one where the text would be
/// longer than maximum_constellation_list_length), as text for the parameter
/// "constellations" of annotate: one constellation per line, its IAU abbreviation and the
/// corners of its outline at the equinox of B1875, as the IAU defined them (right ascension in
/// hours, declination in degrees). Throws CatalogueError when the set of the boundaries is not
/// stored in the folder.
[[nodiscard]] std::string field_constellation_list(const std::filesystem::path& folder,
                                                   const WorldCoordinates& solution,
                                                   std::size_t width, std::size_t height);

/// The longest text of the constellations' figure lines that annotate takes: those of the whole
/// sky take about two thirds of it.
inline constexpr std::size_t maximum_figure_list_length = 32000;

/// The figure lines of the constellations that pass through the field of a picture with this
/// solution (and the margin of field_object_list; a narrower one where the text would be longer
/// than maximum_figure_list_length), as text for the parameter "figures" of annotate: a row per
/// line, the constellation's IAU abbreviation and the stars the line joins, right ascension in
/// hours and declination in degrees (J2000). A field that no line reaches gives the single row
/// figure_list_none. Throws CatalogueError when the set of the figure lines is not stored in the
/// folder, or its file cannot be read.
[[nodiscard]] std::string field_figure_list(const std::filesystem::path& folder,
                                            const WorldCoordinates& solution, std::size_t width,
                                            std::size_t height);

/// The text of the parameter "figures" for a field that no line reaches, so that it counts as
/// kept.
inline constexpr std::string_view figure_list_none = "# No figure line reaches the field.\n";

/// The text of the parameter "figures" kept by a layer made while the figure lines were not
/// stored: the layer draws none and says so, until the parameter is emptied.
inline constexpr std::string_view figure_list_not_stored =
    "# The figure lines were not stored when the layer was made.\n";

/// The name of a constellation by its IAU abbreviation in any case ("Ori", "ORI", "SER1"):
/// "Orion"; empty for an unknown one.
[[nodiscard]] std::string constellation_name(std::string_view abbreviation);

} // namespace starbench
