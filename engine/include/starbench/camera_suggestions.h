// SPDX-License-Identifier: GPL-3.0-or-later

// What an image's header says about the camera, as suggestions for the settings of the camera of
// Spectrophotometric Colour Calibration (and of Flux Calibration, which has the same settings, and
// of Dual-Band Separation, which describes a colour camera the same way): the kind of camera, its
// sensor, the filter in front of a colour camera and the filters of a mono camera's channels. A
// suggestion is only ever offered: the program shows it, and the settings change only when the user
// (or a script) takes it. docs/architecture.md (section "Spectral colour calibration", "Suggestions
// from the header") gives the keywords and the rules.
//
// The header is read as follows:
// - The kind of camera: a mosaic pattern (BAYERPAT, COLORTYP with a pattern such as "RGGB", or
//   the ColorFilterArray element of an XISF file) or Starbench's record of a debayer (HISTORY
//   "Starbench debayer: ...") means a colour camera, and that is certain unless the camera table
//   names the camera as mono; otherwise the camera table, or the collections' own colour sensors
//   (DSLRs, smart telescopes), say which kind INSTRUME names.
// - The sensor: INSTRUME through the camera table (camera_table), or directly a colour sensor of
//   the collections whose model it names ("Canon EOS 600D", "Seestar S50").
// - The filter in front of a colour camera: FILTER against the collections' filters for the whole
//   camera. A mono camera's image of three channels has a filter per channel only where Combine
//   Channels recorded them (FILTER_R, FILTER_G, FILTER_B, starbench/channels.h); those are matched
//   against the red, green and blue filters, and three narrowband filters (H-alpha, O III, S II
//   by name, recognise_channel_filter) suggest narrowband lines at their wavelengths.
//
// Matching. Names are compared after normalisation (normalised_camera_name): letters and digits
// only, in lower case, without parts in brackets and an unclosed bracket at the end (a driver's
// "(ASCOM)", cut short as "(AS"), without the words of drivers ("CCD", "Camera", "ASCOM", "INDI",
// ...) and, where it is in front, the maker's name; a name with a ':' is tried in its parts
// ("ARTEMIS CCD: ATIK-383L"). A camera of the table matches when
// - its name equals the header's (also with its maker in front), or else
// - the header's name is the start of its name followed only by the words of variants of one
//   camera ("Pro", "Air", "Duo", "Cool", "Plus": "ASI2600MC" for ASI2600MC Pro, Air and Duo), or
//   its name is the start of the header's followed only by such words, a short number or a serial
//   number ("ASI2600MC Pro 1" of a second camera of the driver, "QHY600M-1a2b3c4d").
// A sensor is suggested only when every camera that matches has the same sensor and kind: a
// single candidate. A filter is suggested only when exactly one curve's name (with or without its
// maker, or its model where the model is a single filter) equals the header's after
// normalisation. Anything else is said in words: which name the header gives, and that the table
// or the collections do not know it, or which candidates it fits.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/spectral_curves.h>

#include <cstddef>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

// --- The table of cameras -----------------------------------------------------------------------

/// One camera of the table of cameras and their sensors.
struct CameraTableEntry {
    /// The maker, such as "ZWO".
    std::string maker;
    /// The camera as its maker names it, such as "ASI2600MC Pro".
    std::string camera;
    /// The sensor as the collections of curves name it, such as "Sony IMX571".
    std::string sensor;
    /// A colour (one-shot colour) camera rather than a mono one.
    bool colour = false;
    /// The maker's page that states the sensor.
    std::string source;
    /// The file and line it was read from, for messages; empty for an entry made in code.
    std::string origin;

    friend bool operator==(const CameraTableEntry&, const CameraTableEntry&) = default;
};

/// A line of a camera table that cannot be read. The message starts with "<file> line <n>: ".
class CameraTableError : public std::invalid_argument {
  public:
    using std::invalid_argument::invalid_argument;
};

/// Reads a camera table: one camera per line, five fields separated by tabs (maker, camera,
/// sensor, "colour" or "mono", source); lines starting with '#', empty lines and a first line
/// "maker<TAB>camera<TAB>..." are left out. file names it in messages. Throws CameraTableError
/// for a line with another number of fields, an empty maker, camera or sensor, or a kind other
/// than colour and mono.
[[nodiscard]] std::vector<CameraTableEntry> read_camera_table(std::string_view text,
                                                              std::string_view file);

/// The camera table that comes with Starbench: cameras.tsv in the folder "starbench" of
/// shipped_curve_folder(); empty if there is none.
[[nodiscard]] std::filesystem::path shipped_camera_table();

/// The user's own camera table: cameras.tsv in the folder of imported curves (folder, or
/// curve_folder() when empty); empty if there is no such folder. It need not exist.
[[nodiscard]] std::filesystem::path user_camera_table(const std::filesystem::path& folder = {});

/// The user's cameras (user_camera_table of folder, if it exists) and then those that come with
/// Starbench, read anew. A camera of the user's replaces the one of the same maker and camera
/// (normalised_camera_name) that comes with Starbench. A file that cannot be read is left out, with
/// its problem added to problems.
[[nodiscard]] std::vector<CameraTableEntry>
camera_table(std::vector<std::string>* problems = nullptr,
             const std::filesystem::path& folder = {});

/// A name of a camera, sensor or filter as the matching compares it (see the top of this file):
/// letters and digits in lower case, without bracketed parts and the words of drivers. The
/// maker is not taken away here.
[[nodiscard]] std::string normalised_camera_name(std::string_view name);

// --- Suggestions --------------------------------------------------------------------------------

/// What a suggestion is about.
enum class SuggestionTopic {
    /// The kind of camera: colour or mono.
    camera_kind,
    /// The sensor: of a colour camera (colour_sensor) or a mono one (sensor).
    sensor,
    /// The filter in front of a colour camera.
    front_filter,
    /// The filters of a mono camera's three channels.
    channel_filters,
};

/// How the header answered.
enum class SuggestionStatus {
    /// One answer: settings to take.
    suggested,
    /// The header names something that fits more than one answer; candidates lists them.
    ambiguous,
    /// The header names something the table and the collections do not know.
    unknown,
    /// The header says something that cannot be used here (such as one filter for three
    /// channels).
    unusable,
};

/// One finding of the header.
struct CameraSuggestion {
    SuggestionTopic topic = SuggestionTopic::camera_kind;
    SuggestionStatus status = SuggestionStatus::suggested;
    /// Follows from the header alone, without a table or a name: a colour camera from a mosaic
    /// pattern or a debayer record. A user interface may take such a suggestion into settings
    /// that nobody has set yet.
    bool certain = false;
    /// The keywords read, such as "BAYERPAT" or "INSTRUME".
    std::vector<std::string> keywords = {};
    /// What the header says, as it says it (the camera's name, the filter's name; for a mosaic
    /// pattern the pattern).
    std::string header_text = {};
    /// What is suggested, as a person reads it: "colour camera", "Sony IMX571", "Optolong L-Pro";
    /// for channel filters the three joined by ", ". Empty unless suggested.
    std::string suggestion = {};
    /// For a sensor from the camera table: the table's camera ("ZWO ASI2600MC Pro").
    std::string matched_camera = {};
    /// For ambiguous: what it fits, as a person reads it.
    std::vector<std::string> candidates = {};
    /// The settings of Spectrophotometric Colour Calibration that the suggestion stands for, by
    /// their identifiers ("camera", "colour_sensor", "sensor", "front_filter", "filters",
    /// "red_filter", "red_centre", ...); empty unless suggested.
    std::vector<std::pair<std::string, ParameterValue>> settings = {};
    /// The finding in one English sentence, for the command line, scripts and logs.
    std::string text = {};

    friend bool operator==(const CameraSuggestion&, const CameraSuggestion&) = default;
};

/// What the header suggests: at most one finding per topic, in the order of the topics. A topic
/// the header says nothing about has no finding, except the sensor, whose finding says that the
/// header names no camera when it has no INSTRUME.
struct CameraSuggestions {
    std::vector<CameraSuggestion> findings;
    /// The camera tables that were left out because they cannot be read, each with its file, line
    /// and reason, where the suggestions read the tables themselves.
    std::vector<std::string> table_problems = {};

    /// The finding of the topic; null if there is none.
    [[nodiscard]] const CameraSuggestion* find(SuggestionTopic topic) const noexcept;
    /// Whether any finding suggests settings (certain ones only, if certain_only).
    [[nodiscard]] bool suggests(bool certain_only = false) const noexcept;
};

/// The suggestions for an image's header: metadata, its number of channels (0 when not known)
/// and the pattern of an XISF ColorFilterArray element (ImageFileInfo::cfa_pattern; empty for
/// none), from the curves known (the collections' curves among them; others are left alone) and
/// a camera table.
[[nodiscard]] CameraSuggestions suggest_camera(const ImageMetadata& metadata, std::size_t channels,
                                               std::span<const Curve> curves,
                                               std::span<const CameraTableEntry> table,
                                               std::string_view cfa_element = {});

/// The same from the available curves (available_curves) and camera_table().
[[nodiscard]] CameraSuggestions suggest_camera(const ImageMetadata& metadata, std::size_t channels,
                                               std::string_view cfa_element = {});

/// Takes the suggested settings (only the certain ones, if certain_only) into parameters of
/// Spectrophotometric Colour Calibration, Flux Calibration or Dual-Band Separation, whose colour
/// camera takes the kind and the colour sensor, and the filter in front as its filter curve
/// (Mixing: Curves, filter as a curve); a setting the process does not have, or whose value it
/// refuses, is left out. Returns the identifiers of the parameters set. Parameters of another
/// process are left as they are.
std::vector<std::string> take_camera_suggestions(ParameterSet& parameters,
                                                 const CameraSuggestions& suggestions,
                                                 bool certain_only = false);

} // namespace starbench
