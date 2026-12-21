// SPDX-License-Identifier: GPL-3.0-or-later

// The frames of the preprocessing window and their groups, in the window's types and words: the
// engine recognises the frames and groups them (starbench/preprocessing_frames.h, which gives the
// rules); this file turns what it finds into the window's header and group, and adds the texts
// for the user. docs/architecture.md (section "Preprocessing") says how the window uses them.
//
// A frame has a kind (bias, dark, flat or light), which comes from where the user put the file;
// for files dropped elsewhere the engine recognises one from IMAGETYP, then from the folder names
// and the file name. A bias, dark or flat file is a finished master when its header says so
// (NCOMBINE above 1, an IMAGETYP that contains "master") or its samples are floating point, which
// capture programs do not write; the user can decide otherwise. The window reads the header as
// before: without the values of the path and of XISF properties but the exposure, which the
// reader of XISF files gives as EXPTIME (recognition_options, frame_header).

#pragma once

#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/preprocessing_frames.h>

#include <QDate>
#include <QString>
#include <QStringList>

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace starbench::app::preprocessing {

enum class FrameKind { bias, dark, flat, light };

/// The kinds in the order the window lists them.
inline constexpr std::array<FrameKind, 4> frame_kinds{FrameKind::bias, FrameKind::dark,
                                                      FrameKind::flat, FrameKind::light};

/// "bias", "dark", "flat", "light": the identifiers of the arrangement file.
[[nodiscard]] QString kind_identifier(FrameKind kind);
[[nodiscard]] std::optional<FrameKind> kind_from_identifier(const QString& identifier);

/// The kind an IMAGETYP value names, such as "Light Frame", "FLAT", "Master Dark", "Bias" or
/// "Zero"; a dark flat counts as a dark. Nothing for any other text.
[[nodiscard]] std::optional<FrameKind> kind_from_image_type(const QString& image_type);

/// The exposure a file name gives, as a number followed by "s", such as "180s" or "0.50s",
/// between separators: for masters whose header does not record it.
[[nodiscard]] std::optional<double> exposure_from_file_name(const QString& file_name);

/// The night a header dates the frame to (see the top of this file).
[[nodiscard]] std::optional<QDate> night_of(const ImageMetadata& metadata);

/// What the window reads from the header of a file.
struct FrameHeader {
    FileFormat format = FileFormat::fits;
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    SampleFormat sample_format = SampleFormat::uint16;
    /// IMAGETYP, FILTER and READOUTM as written, without the spaces around them.
    QString image_type;
    QString filter;
    QString readout_mode;
    /// OBJECT as written, without the spaces around it: the target the frame shows.
    QString object;
    /// DIT (the exposure of each frame of an integration), else EXPTIME or EXPOSURE, in seconds;
    /// else, from the file name.
    std::optional<double> exposure;
    bool exposure_from_name = false;
    /// The time a master dark is scaled by to the frame (dark_scaling_time,
    /// starbench/calibration.h): DARKTIME, else the exposure as the header gives it; never from
    /// the file name.
    std::optional<double> dark_time;
    /// CCD-TEMP or SET-TEMP in degrees Celsius.
    std::optional<double> temperature;
    std::optional<double> gain;
    std::optional<double> offset;
    std::optional<double> x_binning;
    std::optional<double> y_binning;
    /// NCOMBINE.
    std::optional<double> combined;
    std::optional<QDate> night;
    /// The CFA pattern as the engine reads it (read_cfa_pattern), such as "RGGB"; empty for
    /// none.
    QString cfa_pattern;
    /// The letters of a pattern the engine does not know, such as that of X-Trans, and the number
    /// of images in the file (FrameFacts).
    QString unknown_cfa_pattern;
    std::size_t image_count = 1;
    /// What the HISTORY says of the bias of a master (dark_bias_from_header,
    /// starbench/calibration.h): false where a master was subtracted from its frames when it was
    /// made; nothing where it says nothing.
    std::optional<bool> includes_bias;
    /// The kind IMAGETYP names, else the folder names along the path (the nearest first), else
    /// the file name; nothing where none does.
    std::optional<FrameKind> recognised_kind;
    /// Whether that names a dark of flats ("Master Flat Dark", a folder "flatdarks").
    bool flat_dark = false;

    /// Whether the header says the file is a master: NCOMBINE above 1, an IMAGETYP that
    /// contains "master", or floating-point samples.
    [[nodiscard]] bool says_master() const;
};

/// How the window has the engine recognise its files: the kind from the path, but no values of
/// the path; XISF properties, of which frame_header keeps only the exposure.
[[nodiscard]] ::starbench::preprocessing::RecognitionOptions recognition_options();

/// The header as the window reads it from the description of a file and its name (or path).
[[nodiscard]] FrameHeader frame_header(const ImageFileInfo& info, const QString& file_name);

/// The engine's facts as the window's header, and back.
[[nodiscard]] FrameHeader header_of(const ::starbench::preprocessing::FrameFacts& facts);
[[nodiscard]] ::starbench::preprocessing::FrameFacts facts_of(const FrameHeader& header);

/// The kinds of the window and of the engine.
[[nodiscard]] ::starbench::preprocessing::FrameKind engine_kind(FrameKind kind);
[[nodiscard]] FrameKind kind_of(::starbench::preprocessing::FrameKind kind);

/// One file of the list.
struct Frame {
    /// The absolute path, with '/' as separator.
    QString path;
    FrameKind kind = FrameKind::light;
    /// The user's decision whether the file is a master; nothing for what the header says.
    std::optional<bool> master_choice;
    /// Nothing until it is read, or when it cannot be read (problem says why).
    std::optional<FrameHeader> header;
    QString problem;

    /// Whether the frame is used as a finished master. Lights never are.
    [[nodiscard]] bool master() const;
};

/// Reads the header of the file (inspect_image_header); a file that cannot be read keeps its
/// problem.
[[nodiscard]] Frame read_frame(const QString& path, FrameKind kind);

/// Whether a comes before b when runs of digits compare as numbers: "light_2" before
/// "light_10".
[[nodiscard]] bool natural_less(const QString& a, const QString& b);

/// The image files among paths, in the order given, each folder replaced by the image files it
/// holds (by their extensions: FITS, XISF, TIFF, camera raw), in its subfolders too, sorted by
/// path with natural_less. Files given by name are kept whatever their extension.
[[nodiscard]] QStringList image_files(const QStringList& paths);

/// Frames that are combined or calibrated together.
struct Group {
    /// Stable among runs and in saved arrangements: the values that make the group, such as
    /// "flat|L|0.5|1x1|100|500|Low Conversion Gain|3840x2160x1|2026-11-13"; a master's ends
    /// in its path.
    QString key;
    FrameKind kind = FrameKind::light;
    bool master = false;
    /// False for the group of a kind's files that cannot be read.
    bool readable = true;
    /// Indices into the frame list, by path.
    std::vector<std::size_t> frames;
    /// The header of the first frame: what the frames have in common.
    FrameHeader header;
    /// The lowest and highest temperature of the frames that record one, and their mean.
    std::optional<double> temperature;
    std::optional<double> lowest_temperature;
    std::optional<double> highest_temperature;
    /// Things the user should know about the group, such as frames whose IMAGETYP names
    /// another kind.
    QStringList remarks;
    /// What sets the group apart from groups of its kind that would have the same title, such
    /// as "32 × 16" or "gain 200"; empty if none would.
    QString distinction;
};

/// Sorts the frames that have been read into groups (group_frames of the engine), in the order of
/// the kinds, raw frames before masters, then by filter, night (not for masters), exposure and
/// key. Frames not yet read are left out; frames that cannot be read make a group of their own per
/// kind.
[[nodiscard]] std::vector<Group> group_frames(const std::vector<Frame>& frames);

/// The frames and groups as the engine takes them: each frame with its kind as the user's and,
/// with facts, its header; each group with its header as facts.
[[nodiscard]] ::starbench::preprocessing::Frame engine_frame(const Frame& frame, bool facts = true);
[[nodiscard]] std::vector<::starbench::preprocessing::Frame>
engine_frames(const std::vector<Frame>& frames, bool facts = true);
[[nodiscard]] ::starbench::preprocessing::Group engine_group(const Group& group);
[[nodiscard]] std::vector<::starbench::preprocessing::Group>
engine_groups(const std::vector<Group>& groups);

/// Texts for the user.
[[nodiscard]] QString kind_name(FrameKind kind);
/// "180 s", "0.5 s".
[[nodiscard]] QString exposure_text(double seconds);
/// "1×1", or empty when the header records no binning.
[[nodiscard]] QString binning_text(const FrameHeader& header);
/// "3840 × 2160", with the channels when there are several.
[[nodiscard]] QString size_text(const FrameHeader& header);
/// "-10 °C".
[[nodiscard]] QString temperature_text(double degrees);
/// A number as the program writes it in texts: the fewest digits up to six significant ones,
/// with a point as decimal separator.
[[nodiscard]] QString number_text(double value);
/// The night as "2026-11-13".
[[nodiscard]] QString night_text(const QDate& night);
/// What tells the group apart, such as "L · 180 s · 2026-11-13" (with its distinction, if it has
/// one), or a master's file name.
[[nodiscard]] QString group_title(const Group& group, const std::vector<Frame>& frames);

} // namespace starbench::app::preprocessing
