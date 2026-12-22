// SPDX-License-Identifier: GPL-3.0-or-later

// The settings of the camera under which a frame was taken, as its header keywords record them,
// and the comparison of two frames' settings, for the warnings of combine_frames and
// calibrate_frames.

#pragma once

#include <starbench/image.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

/// Settings read from header keywords; each is empty when the header does not give it as a
/// number (an integer, a real or a string that holds a number):
/// - exposure: the exposure of one frame in seconds: DIT, else EXPTIME, else EXPOSURE. An
///   integration writes its total exposure as EXPTIME and TEXPTIME and the exposure of each
///   frame, where the frames have the same, as DIT (integrate_frames), so that a master made by
///   Integration compares and scales by the exposure of its frames, which is that of its data;
///   a header with TEXPTIME and no DIT, an integration of frames of several exposures, gives
///   none: it has a total only. The reader of XISF files gives the exposure of one frame that a
///   property names (Instrument:FrameExposureTime) as DIT where the header has a TEXPTIME, so
///   that such a master has its frame exposure here;
/// - dark_time: DARKTIME, in seconds (the time the dark current built up, which may differ from
///   the exposure);
/// - temperature: CCD-TEMP, else SET-TEMP, in degrees Celsius;
/// - gain: GAIN; offset: OFFSET;
/// - binning: XBINNING and YBINNING.
struct AcquisitionSettings {
    std::optional<double> exposure;
    std::optional<double> dark_time;
    std::optional<double> temperature;
    std::optional<double> gain;
    std::optional<double> offset;
    std::optional<double> x_binning;
    std::optional<double> y_binning;
};

[[nodiscard]] AcquisitionSettings acquisition_settings(const ImageMetadata& metadata);

/// A keyword with a finite number, and that number.
struct NumericKeyword {
    /// Of the metadata searched, and valid as long as they are.
    const HeaderKeyword* keyword = nullptr;
    double value = 0.0;
};

/// The first keyword of that name (compared without regard to letter case) whose value is a
/// finite number (an integer, a real or a string that holds one), as that number: an occurrence
/// without one (empty, a text, not finite) hides none that follows it, such as the EXPTIME the
/// reader of XISF files adds from a property after an empty one of the file.
[[nodiscard]] std::optional<NumericKeyword> find_numeric_keyword(const ImageMetadata& metadata,
                                                                 std::string_view name);

/// The number of find_numeric_keyword alone.
[[nodiscard]] std::optional<double> numeric_keyword(const ImageMetadata& metadata,
                                                    std::string_view name);

/// The exposure a file's data stand for, in seconds: TEXPTIME, else EXPTIME, else EXPOSURE; for
/// an integration the total of its frames (DIT holds the exposure of one of them).
[[nodiscard]] std::optional<double> total_exposure(const ImageMetadata& metadata);

/// An exposure time written as text (an XISF property, a keyword's value), in seconds: a finite
/// number at or above 0, spaces around it allowed; nothing for anything else, a negative number
/// included. The reader of XISF files and the recognition of Preprocessing take exposure
/// properties by this rule.
[[nodiscard]] std::optional<double> exposure_seconds(std::string_view text);

/// Which settings compare_settings looks at.
struct SettingsToCompare {
    bool exposure = true;
    bool temperature = true;
    bool gain = true;
    bool offset = true;
    bool binning = true;
};

/// Exposures that differ by more than this fraction of the longer one, and temperatures that
/// differ by more than this many degrees, are reported; gain, offset and binning whenever they
/// differ.
inline constexpr double exposure_tolerance = 0.01;
inline constexpr double temperature_tolerance = 1.0;

/// One sentence per setting that both frames record and that differs, such as "its exposure
/// (120 s) differs from that of the master dark (180 s)". subject names the frame the sentence
/// is about, reference the other one.
[[nodiscard]] std::vector<std::string> compare_settings(const AcquisitionSettings& frame,
                                                        const AcquisitionSettings& reference,
                                                        std::string_view subject,
                                                        std::string_view reference_name,
                                                        const SettingsToCompare& which = {});

/// A number as text for messages, independent of the locale: the fewest digits up to six
/// significant ones.
[[nodiscard]] std::string number_text(double value);

/// A path as UTF-8 text for messages and header entries.
[[nodiscard]] std::string path_text(const std::filesystem::path& path);

} // namespace starbench::detail
