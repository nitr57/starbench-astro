// SPDX-License-Identifier: GPL-3.0-or-later

// The arrangement of a run of preprocessing: what the user put together (the frames, the choices
// of masters, target names and references, the settings of the processes and of the run), the
// input of make_plan (preprocessing_plan.h) with the facts read from the frames. It is kept as a
// JSON file of version 2:
//
//   {"format": "starbench-preprocessing", "version": 2, "program_version": "0.2.0",
//    "output_folder": "/data/out",
//    "frames": [{"path": "/data/lights/L_0001.fits"},
//               {"path": "/data/masters/dark.xisf", "kind": "dark", "master": true}],
//    "recognition": {"kind_from_path": true, "xisf_properties": true, "path_values": true,
//                    "path_before_header": false, "keywords": ["PANEL"]},
//    "keep_apart": [{"keyword": "PANEL", "in": "stacks"}],
//    "tolerances": {"group_exposure": "0", "stack_exposure": "1%"},
//    "choices": [{"group": "<group key>", "role": "dark", "master": "file:/data/dark.xisf"}],
//    "targets": [{"group": "<group key>", "name": "M 31"}],
//    "references": [{"target": "<target key>", "light": "/data/lights/L_0007.fits"}],
//    "left_out": ["/data/lights/L_0012.fits"],
//    "processes": {"integration": {"on": true, "values": {"weights": "psf_signal"},
//                                  "own": [{"stack": "<stack key>", "values": {...}}]}},
//    "run": {"existing": "fail", "intermediate": "remove", "memory": 8192, "format": "input",
//            "compare_content": true, "preset": "balanced"}}
//
// - A frame's kind and master only where the user set them; recognition does the rest.
// - Values are texts as ParameterSet::to_text gives them, and only those that differ from the
//   preset's (the preset is written, so that it says which defaults were meant); "on" only where
//   it differs from the preset. An own setting names its scope by one member: "kind", "group",
//   "target" or "stack".
// - Tolerances: "1%" relative, "2s" in seconds, "any"; "0" is exact.
// - "memory" in MiB, only where the user chose a budget: 64 to 1048576 (memory_budget_fits), a
//   fraction where the budget is no whole number of MiB.
// - "compare_content" only where frames are compared by content.
// - "left_out" only where lights are left out by hand (Arrangement::left_out).
// - Reading ignores members it does not know, keeps the default of a value that does not fit and
//   says so in the remarks, and refuses another format, a newer version and the arrangements of
//   version 1, which the earlier Preprocessing window wrote: they are not converted.

#pragma once

#include <starbench/calibration.h>
#include <starbench/image_io.h>
#include <starbench/preprocessing_frames.h>
#include <starbench/preprocessing_masters.h>
#include <starbench/preprocessing_settings.h>

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::preprocessing {

/// What becomes of the calibrated, debayered and registered lights once nothing of the run reads
/// them any more. Masters, defect maps, the registration records, stacks and logs always stay.
enum class Intermediates {
    /// Each is removed after the last step that reads it.
    remove,
    /// The calibrated and debayered lights stay, the registered ones are removed.
    keep_calibrated,
    keep_all,
};

[[nodiscard]] std::string_view intermediates_identifier(Intermediates intermediates) noexcept;
[[nodiscard]] std::optional<Intermediates>
intermediates_from_identifier(std::string_view identifier);

/// The memory budget a run takes, in MiB: from 64 MiB to 1 TiB. The arrangement file, the command
/// line, Python and MCP take the same; the plan gives a problem for one outside.
inline constexpr std::size_t smallest_memory_mib = 64;
inline constexpr std::size_t largest_memory_mib = 1048576;

/// Whether a memory budget in bytes lies in the range a run takes.
[[nodiscard]] constexpr bool memory_budget_fits(std::size_t bytes) noexcept {
    constexpr std::size_t mebibyte = std::size_t{1} << 20U;
    return bytes >= smallest_memory_mib * mebibyte && bytes <= largest_memory_mib * mebibyte;
}

/// The settings of the run as a whole.
struct RunSettings {
    /// What becomes of a result that exists: the step fails (Fail), makes it again (Replace), or
    /// takes it where the run's trusted journal says it is unchanged; without one the run is
    /// refused where results exist (Skip; preprocessing_run.h).
    ExistingResults existing = ExistingResults::fail;
    Intermediates intermediates = Intermediates::remove;
    /// The memory budget of every step's engine function, in bytes; none for the default of the
    /// computer that runs it (default_frame_memory_budget), which the file then does not carry.
    /// It lies in the range memory_budget_fits says.
    std::optional<std::size_t> memory_budget;
    /// The memory budget the run takes.
    [[nodiscard]] std::size_t memory() const {
        return memory_budget ? *memory_budget : default_frame_memory_budget();
    }
    /// The file format of every result: none for that of the frames (FITS where they are neither
    /// FITS nor XISF).
    std::optional<FileFormat> format;
    /// Compare frames by content: the record of the run (preprocessing_journal.h) knows each raw
    /// frame and given master by its path, size and time of change, and with this by the digest
    /// of its content as well, which reads every one of them once per change. Off by default.
    bool compare_content = false;

    friend bool operator==(const RunSettings&, const RunSettings&) = default;
};

/// A frame as the user added it: its kind and whether it is a master only where the user set
/// them.
struct ArrangedFrame {
    std::string path;
    std::optional<FrameKind> kind;
    std::optional<bool> master;

    friend bool operator==(const ArrangedFrame&, const ArrangedFrame&) = default;
};

/// The user's references: for a target's key, the path of the light (as added) chosen as its
/// reference.
using References = std::map<std::string, std::string>;

/// The lights left out of their stacks by hand, by their paths as added: what a review of the
/// lights decides (Frame Review's "Review before integrating"), beside what its rules leave out.
using LeftOut = std::set<std::string>;

struct Arrangement {
    std::string output_folder;
    std::vector<ArrangedFrame> frames;
    RecognitionOptions recognition;
    GroupingOptions grouping;
    Choices choices;
    TargetNames targets;
    References references;
    /// The lights left out by hand: neither their stack's local normalisation nor its
    /// integration takes them (make_plan puts them on those steps, so that they enter their
    /// digests and not those of the steps before).
    LeftOut left_out;
    Settings settings;
    RunSettings run;
};

[[nodiscard]] bool operator==(const Arrangement& a, const Arrangement& b);

/// The facts of the arrangement's frames: read_frame of each, with the user's kind, the master
/// choice and the recognition options; in the order of the arrangement.
[[nodiscard]] std::vector<Frame> read_frames(const Arrangement& arrangement);

/// A tolerance as text ("1%", "2s", "any", "0"), and back (none for other text).
[[nodiscard]] std::string tolerance_text(const Tolerance& tolerance);
[[nodiscard]] std::optional<Tolerance> tolerance_from_text(std::string_view text);

/// The arrangement as the text of its file (JSON, UTF-8), with the program's version.
[[nodiscard]] std::string arrangement_json(const Arrangement& arrangement);

/// A text that is no arrangement of a version this program reads, with a sentence that says why.
class ArrangementError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// Reads an arrangement from the text of its file. remarks, if given, receives a sentence for
/// each value that does not fit and was left at its default. Throws ArrangementError for text
/// that is no JSON object, another format, version 1 or a newer version than 2.
[[nodiscard]] Arrangement parse_arrangement(std::string_view text,
                                            std::vector<std::string>* remarks = nullptr);

/// Reads and writes an arrangement file (written under a temporary name, renamed when complete).
/// Throws ArrangementError for a file that cannot be read or written, and as parse_arrangement.
[[nodiscard]] Arrangement read_arrangement(const std::filesystem::path& path,
                                           std::vector<std::string>* remarks = nullptr);
void write_arrangement(const Arrangement& arrangement, const std::filesystem::path& path);

/// The output folder of the arrangement as a plan takes it: absolute (against the current folder
/// of the program where it is relative) and lexically normal, without a separator at its end;
/// empty for none. make_plan and resumed_arrangement take it so, and the surfaces as they set it.
[[nodiscard]] std::filesystem::path output_folder_path(std::string_view output_folder);
/// The same as the text of an arrangement (UTF-8, '/' as separator).
[[nodiscard]] std::string output_folder_text(std::string_view output_folder);

/// The arrangement of the latest run into an output folder, to run it again and so resume it:
/// the one the run's journal holds from its start (preprocessing_journal.h), or where it holds
/// none, logs/arrangement.json, which the run writes at its end. Its output folder is that folder
/// and its existing results Skip, so that the journal decides what is taken. Throws
/// ArrangementError as read_arrangement, and where the folder holds no arrangement of a run.
[[nodiscard]] Arrangement resumed_arrangement(const std::filesystem::path& output_folder,
                                              std::vector<std::string>* remarks = nullptr);

} // namespace starbench::preprocessing
