// SPDX-License-Identifier: GPL-3.0-or-later

// The frames of a preprocessing run and their groups, stacks and targets: what is recognised of
// each file (its kind and its values, each with where it came from), the night it was taken in,
// and how the files are sorted into groups of frames that are combined or calibrated together,
// into targets and into stacks. docs/architecture.md (section "Frames, groups and masters of
// preprocessing") gives the rules; preprocessing_masters.h assigns the masters to the groups.
//
// Kind. In this order: what the user set (Frame::kind_choice); IMAGETYP; the words of the folder
// names along the path, the nearest folder first; the words of the file name. The words are
// "bias", "dark", "flat", "light" (each also with an "s", "biases" too, and with "master" in front
// of it), and "flatdark", "darkflat", "flat dark", "dark flat" for darks of flats, which are
// darks. A name that names two kinds names none. Otherwise the kind is unknown.
//
// Values. From the header: FILTER, DIT else EXPTIME or EXPOSURE (none of these for an integration
// that gives only its total, TEXPTIME), DARKTIME, CCD-TEMP else SET-TEMP, GAIN, OFFSET, XBINNING,
// YBINNING, READOUTM, NCOMBINE, OBJECT, the CFA pattern, the dates. Where the header lacks them,
// the standard properties of an XISF image count as header values (RecognitionOptions::
// xisf_properties): Instrument:FrameExposureTime, else Instrument:ExposureTime of a frame that is
// no integration (NCOMBINE above 1 or "master" in IMAGETYP; that of an integration is its total),
// Instrument:Filter:Name, Instrument:Camera:Gain,
// Instrument:Camera:XBinning and YBinning, Instrument:Sensor:Temperature (else
// TargetTemperature) and Observation:Object:Name. Then the path (RecognitionOptions::
// path_values): KEY_value or KEY-value in the file name and in the folder names, the file name
// first, then the folders, the nearest first. The keys are FILTER; EXPOSURE, EXPTIME or EXP (a
// number with "s", "sec" or "secs" after it or not); BIN or BINNING (2, or 2x2); GAIN; OFFSET;
// TEMP or TEMPERATURE (a number with "C" after it or not); and every keyword asked for
// (RecognitionOptions::keywords), compared without regard to letter case. A number followed by
// "s" between separators ("180s", "dark 300 s.fit") in the file name gives the exposure always,
// in a folder name with path values. Where the header and the path both give a value and they
// differ, the header wins, or the path with RecognitionOptions::path_before_header; the frame's
// facts note the difference (FrameFacts::path_conflicts).
//
// Night. The date of the evening the frame began on: a night runs from noon to noon local time.
// Local time is DATE-LOC where the header has it, else DATE-OBS (UTC) moved by the longitude of
// the site (SITELONG, OBSGEO-L or LONG-OBS, east positive, at most 180 degrees) at 4 minutes per
// degree, else DATE-OBS as it is. A date without a time counts as noon local time, whatever the
// longitude: the night is the one of that date.
//
// Groups. Frames are grouped by their kind, whether they are masters, the filter (flats and
// lights), the exposure (not bias), the binning, the gain, the offset, the readout mode, the size
// and, for flats and lights, the night, and by the keywords kept apart in groups
// (GroupingOptions::keep_apart). A master is a group of its own. A frame that lacks a keyword kept
// apart is no different from the frames that have it: it joins them where the frames of its group
// have one value of the keyword, and stays apart from all where they have several.
//
// Targets and stacks. The target of a light is the name the user gave its group, else OBJECT;
// names are compared by their letters and digits alone, case folded (target_key). The lights of a
// target are stacked by filter and exposure: a light joins the first stack of its filter whose
// first light's exposure agrees with its own within GroupingOptions::stack_exposure, and by the
// keywords kept apart in stacks.

#pragma once

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::preprocessing {

enum class FrameKind { bias, dark, flat, light };

/// The kinds in the order they are listed.
inline constexpr std::array<FrameKind, 4> frame_kinds{FrameKind::bias, FrameKind::dark,
                                                      FrameKind::flat, FrameKind::light};

/// "bias", "dark", "flat", "light".
[[nodiscard]] std::string_view frame_kind_identifier(FrameKind kind) noexcept;
[[nodiscard]] std::optional<FrameKind> frame_kind_from_identifier(std::string_view identifier);

/// The kind an IMAGETYP value names, such as "Light Frame", "FLAT", "Master Dark", "Bias" or
/// "Zero": a text that contains both "flat" and "dark" names a dark (of flats); then "light",
/// "science" or exactly "object" a light, "flat" a flat, "dark" a dark, "bias", "offset" or
/// exactly "zero" a bias, without regard to letter case. Nothing for any other text.
[[nodiscard]] std::optional<FrameKind> kind_from_image_type(std::string_view image_type);

/// Whether an IMAGETYP value names a dark of flats: it contains "flat" and "dark".
[[nodiscard]] bool image_type_names_flat_dark(std::string_view image_type);

/// What the words of a folder or file name say of the kind (see the top of this file).
struct NamedKind {
    FrameKind kind = FrameKind::light;
    /// A dark of flats ("flatdark", "flat dark", ...).
    bool flat_dark = false;
};
[[nodiscard]] std::optional<NamedKind> kind_from_name(std::string_view name);

/// The exposure a file name gives, as a number followed by "s", "sec" or "secs" between
/// separators (start, end, '_', '-', white space, and '.' after it), such as "180s" or "0.50 s";
/// the extension is not looked at.
[[nodiscard]] std::optional<double> exposure_from_file_name(std::string_view file_name);

/// A day of the calendar (proleptic Gregorian).
struct CalendarDate {
    int year = 1970;
    int month = 1;
    int day = 1;

    /// Days since 1970-01-01, negative before.
    [[nodiscard]] std::int64_t days() const noexcept;
    [[nodiscard]] static CalendarDate from_days(std::int64_t days) noexcept;
    /// "2026-11-13".
    [[nodiscard]] std::string text() const;
    /// The date of "YYYY-MM-DD" (exactly so), or nothing.
    [[nodiscard]] static std::optional<CalendarDate> parse(std::string_view text);

    friend auto operator<=>(const CalendarDate&, const CalendarDate&) = default;
};

/// The night the header dates the frame to (see the top of this file).
[[nodiscard]] std::optional<CalendarDate> night_of(const ImageMetadata& metadata);

/// Where a value came from.
enum class ValueSource {
    /// Not known.
    none,
    /// Set by the user.
    user,
    /// A header keyword (IMAGETYP for a kind).
    header,
    /// A standard property of an XISF image.
    xisf_property,
    /// A folder name along the path.
    folder_name,
    /// The file name.
    file_name,
};

/// "none", "user", "header", "xisf_property", "folder_name", "file_name".
[[nodiscard]] std::string_view value_source_identifier(ValueSource source) noexcept;

/// A value with where it came from.
template <typename Value> struct Recognised {
    std::optional<Value> value;
    ValueSource source = ValueSource::none;

    [[nodiscard]] bool has_value() const noexcept { return value.has_value(); }
    explicit operator bool() const noexcept { return value.has_value(); }
    [[nodiscard]] const Value& operator*() const { return *value; }
    [[nodiscard]] const Value* operator->() const { return &*value; }

    friend bool operator==(const Recognised&, const Recognised&) = default;
};

/// A value that the header and the path give differently.
struct PathConflict {
    /// The key: "FILTER", "EXPOSURE", "XBINNING", "YBINNING", "GAIN", "OFFSET", "TEMPERATURE" or
    /// a keyword asked for, in upper case.
    std::string key;
    std::string header_value;
    std::string path_value;
    /// Whether the path's value is taken (RecognitionOptions::path_before_header).
    bool path_taken = false;

    friend bool operator==(const PathConflict&, const PathConflict&) = default;
};

/// What is recognised of a file.
struct FrameFacts {
    FileFormat format = FileFormat::fits;
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    SampleFormat sample_format = SampleFormat::uint16;
    /// IMAGETYP as written, without the spaces around it.
    std::string image_type;
    /// The kind recognised (not what the user set; Frame::kind_choice holds that).
    Recognised<FrameKind> kind;
    /// Whether the source of the kind names a dark of flats.
    bool flat_dark = false;
    Recognised<std::string> filter;
    /// READOUTM and OBJECT as written, without the spaces around them.
    std::string readout_mode;
    Recognised<std::string> object;
    /// Seconds; see the top of this file.
    Recognised<double> exposure;
    /// The time a master dark is scaled by to the frame (dark_scaling_time,
    /// starbench/calibration.h); never from the path.
    std::optional<double> dark_time;
    /// Degrees Celsius.
    Recognised<double> temperature;
    Recognised<double> gain;
    Recognised<double> offset;
    Recognised<double> x_binning;
    Recognised<double> y_binning;
    /// NCOMBINE.
    std::optional<double> combined;
    std::optional<CalendarDate> night;
    /// The CFA pattern as the engine reads it (read_cfa_pattern), such as "RGGB"; empty for none.
    std::string cfa_pattern;
    /// The letters of a pattern of colour filters that is none of those, such as the 36 of
    /// X-Trans: the frame is a mosaic that Debayer cannot take. Empty for none, and for a text
    /// that names no colours.
    std::string unknown_cfa_pattern;
    /// How many images the file holds (ImageFileInfo::image_count); the first is the frame.
    std::size_t image_count = 1;
    /// What the HISTORY says of the bias of a master (dark_bias_from_header,
    /// starbench/calibration.h); nothing where it says nothing.
    std::optional<bool> includes_bias;
    /// The values of the keywords asked for (RecognitionOptions::keywords), by the keyword in
    /// upper case, from the header or the path; a keyword without a value is not listed.
    std::map<std::string, Recognised<std::string>> keywords;
    /// Values that the header and the path give differently.
    std::vector<PathConflict> path_conflicts;

    /// Whether the header says the file is a master: NCOMBINE above 1, an IMAGETYP that contains
    /// "master", or floating-point samples.
    [[nodiscard]] bool says_master() const;
};

struct RecognitionOptions {
    /// The kind from the folder and file names where IMAGETYP names none.
    bool kind_from_path = true;
    /// The standard properties of XISF images where the header lacks a value.
    bool xisf_properties = true;
    /// KEY_value in the path, and an exposure in folder names.
    bool path_values = true;
    /// Where header and path differ, the path's value.
    bool path_before_header = false;
    /// Keywords whose values are recognised (FrameFacts::keywords), such as "PANEL": from the
    /// header, else from the path.
    std::vector<std::string> keywords;
};

/// What is recognised of the file at path (UTF-8, '/' or the system's separator) from its
/// description.
[[nodiscard]] FrameFacts recognise(const ImageFileInfo& info, std::string_view path,
                                   const RecognitionOptions& options = {});

/// The header keywords whose values are offered for Keep apart by: OBJECT, TELESCOP, INSTRUME,
/// FOCALLEN, PIERSIDE, ROTATOR.
[[nodiscard]] const std::vector<std::string>& keep_apart_candidates();

/// One file.
struct Frame {
    /// UTF-8, with '/' as separator.
    std::string path;
    /// The kind the user set; nothing to take the recognised one.
    std::optional<FrameKind> kind_choice;
    /// The user's decision whether the file is a master; nothing for what the header says.
    std::optional<bool> master_choice;
    /// Nothing until it is read, or when it cannot be read (problem says why).
    std::optional<FrameFacts> facts;
    std::string problem;

    /// The user's kind, else the recognised one; nothing if neither.
    [[nodiscard]] std::optional<FrameKind> kind() const;
    /// Where the kind came from.
    [[nodiscard]] ValueSource kind_source() const;
    /// Whether the frame is used as a finished master. Lights and frames of unknown kind never
    /// are.
    [[nodiscard]] bool master() const;
};

/// Reads the description of the file (inspect_image_header) and recognises it; a file that
/// cannot be read keeps its problem.
[[nodiscard]] Frame read_frame(const std::string& path, std::optional<FrameKind> kind_choice = {},
                               const RecognitionOptions& options = {});

/// Whether a comes before b when runs of ASCII digits compare as numbers: "light_2" before
/// "light_10".
[[nodiscard]] bool natural_less(std::string_view a, std::string_view b);

/// The frame files of a file or folder: the file itself, or every FITS, XISF, TIFF and camera raw
/// file of the folder and its subfolders (by their extension), in the order of natural_less. Each
/// path is absolute and lexically normal, in UTF-8 with '/' as separator, as an arrangement holds
/// it. Throws std::runtime_error with a sentence (that begins with the path) where there is no such
/// file or folder, the folder cannot be read or holds no such file.
[[nodiscard]] std::vector<std::string> frame_files(const std::filesystem::path& file_or_folder);

/// Where a keyword kept apart sets frames apart.
enum class KeepApartScope {
    /// The groups: the masters and the calibration follow it.
    groups,
    /// The stacks.
    stacks,
    both,
};

[[nodiscard]] std::string_view keep_apart_scope_identifier(KeepApartScope scope) noexcept;
[[nodiscard]] std::optional<KeepApartScope> keep_apart_scope_from_identifier(std::string_view text);

struct KeepApart {
    /// A header keyword or a key of the path, compared without regard to letter case.
    std::string keyword;
    KeepApartScope scope = KeepApartScope::both;
};

/// How far apart two exposures may be to be taken as one.
struct Tolerance {
    enum class Kind {
        /// A share of the larger: 0.01 is 1 %; 0 asks for the same value.
        relative,
        /// Seconds.
        seconds,
        /// Any exposures are taken as one.
        any,
    };
    Kind kind = Kind::relative;
    double value = 0.0;

    /// Whether a and b are taken as one.
    [[nodiscard]] bool within(double a, double b) const noexcept;
};

struct GroupingOptions {
    /// The keywords' values are those of FrameFacts::keywords: the frames must have been
    /// recognised with them (RecognitionOptions::keywords).
    std::vector<KeepApart> keep_apart;
    /// Exposures of one group: the same value (as six significant digits) by default.
    Tolerance group_exposure;
    /// Exposures of one stack: within 1 %.
    Tolerance stack_exposure{Tolerance::Kind::relative, 0.01};
};

/// The keywords of the options kept apart in the scope (both counts for either), in upper case,
/// in their order.
[[nodiscard]] std::vector<std::string> kept_apart_in(const GroupingOptions& options,
                                                     KeepApartScope scope);

/// The colour filters of the sensor as far as they decide how lights are treated: "Bayer" whatever
/// the colour it begins at, "X-Trans", "mono" without any, "RGB" for an image in colour, else the
/// pattern Debayer does not know.
[[nodiscard]] std::string colour_filters_of(const FrameFacts& facts);

/// Frames that are combined or calibrated together.
struct Group {
    /// Stable while the values that make the group stay, such as
    /// "flat|L|0.5|1x1|100|500|Low Conversion Gain|3840x2160x1|2026-11-13", with
    /// "|KEYWORD=value" for each keyword kept apart in groups that its frames have, and "|CFA="
    /// with the kind of colour filters for lights that only it tells apart; a master's ends in its
    /// path; "unknown" for frames of unknown kind.
    std::string key;
    /// Nothing for the group of frames of unknown kind.
    std::optional<FrameKind> kind;
    bool master = false;
    /// False for the group of a kind's files that cannot be read.
    bool readable = true;
    /// Indices into the frame list, by path.
    std::vector<std::size_t> frames;
    /// The facts of the first frame: what the frames have in common. With a group exposure
    /// tolerance, the exposure is the shortest of the group's.
    FrameFacts facts;
    /// The mean temperature of the frames that record one, and the lowest and highest.
    std::optional<double> temperature;
    std::optional<double> lowest_temperature;
    std::optional<double> highest_temperature;
    /// The values of the keywords kept apart in groups, by keyword in upper case.
    std::map<std::string, std::string> kept_apart;
    /// The colour filters of lights that only these tell apart from another group
    /// (colour_filters_of); empty otherwise.
    std::string colour_filters;
    /// Frames whose IMAGETYP names another kind than theirs, and the first such IMAGETYP.
    std::size_t other_image_type = 0;
    std::string other_image_type_text;
    /// Whether a frame's exposure was read from its file name.
    bool exposure_from_file_name = false;
    /// Frames whose header and path give a value differently.
    std::size_t path_conflicts = 0;
};

/// Sorts the frames that have been read into groups: frames of unknown kind first, then in the
/// order of the kinds, readable before unreadable, raw frames before masters, then by filter,
/// night (not for masters), exposure and key. Frames not yet read are left out; frames that
/// cannot be read make a group of their own per kind.
[[nodiscard]] std::vector<Group> group_frames(const std::vector<Frame>& frames,
                                              const GroupingOptions& options = {});

/// The text by which target names are compared: their letters and digits, the case of Latin,
/// Greek and Cyrillic letters folded. Empty for a name without any.
[[nodiscard]] std::string target_key(std::string_view name);

/// The user's names of the targets of groups of lights, by the group's key.
using TargetNames = std::map<std::string, std::string>;

/// The name of the target of a light of the group: the user's name of the group (where it has
/// letters or digits), else OBJECT, without the spaces around it.
[[nodiscard]] std::string target_name_of(const Frame& frame, const Group& group,
                                         const TargetNames& names);

struct Target {
    /// target_key of the name; empty for lights without a name.
    std::string key;
    /// The name as first written; empty for lights without a name.
    std::string name;
    /// The lights, by index into the frame list, in the order of the groups and their frames.
    std::vector<std::size_t> frames;
    /// The groups of lights that hold them.
    std::vector<std::size_t> groups;
};

/// The targets of the readable groups of lights, by name in natural order, the target without a
/// name last. Only the groups listed in groups_used count (all if it is empty).
[[nodiscard]] std::vector<Target> find_targets(const std::vector<Group>& groups,
                                               const std::vector<Frame>& frames,
                                               const TargetNames& names,
                                               const std::vector<std::size_t>& groups_used = {});

/// Lights of a target that are integrated together.
struct Stack {
    /// The target's key, the filter, the exposure, the values of the keywords kept apart in
    /// stacks and the colour filters where they are: "m31|L|180|PANEL=2|CFA=Bayer".
    std::string key;
    std::string filter;
    /// The first light's exposure; nothing for lights without one.
    std::optional<double> exposure;
    /// The lights, by index into the frame list, in the target's order.
    std::vector<std::size_t> frames;
    /// The nights of the lights, in order, each once.
    std::vector<CalendarDate> nights;
    /// The values of the keywords kept apart in stacks, by keyword in upper case.
    std::map<std::string, std::string> kept_apart;
    /// The colour filters of lights that only these tell apart from another stack
    /// (colour_filters_of); empty otherwise.
    std::string colour_filters;
};

/// The stacks of the target, by filter (natural order, letter case ignored), then exposure.
[[nodiscard]] std::vector<Stack> find_stacks(const Target& target, const std::vector<Frame>& frames,
                                             const GroupingOptions& options = {});

/// "L · 180 s · 2026-11-13", "Bias frames", a master's file name, "Kind unknown" or "Files that
/// cannot be read": the group in English, without what sets it apart from groups of the same
/// title.
[[nodiscard]] std::string group_title(const Group& group, const std::vector<Frame>& frames);

/// A number as texts give it: the fewest digits up to six significant ones, '.' as decimal
/// separator, independent of the locale ("180", "0.5", "1e-07").
[[nodiscard]] std::string number_text(double value);

} // namespace starbench::preprocessing
