// SPDX-License-Identifier: GPL-3.0-or-later

// Cosmetic correction: the defective pixels of frames (hot, cold and dead pixels, defective
// columns and rows) found in a master dark, read from a defect map or a list of defects, or
// found in each frame itself, and replaced by the median of their neighbours of the same colour;
// and, where asked, the line pattern of the sensor (starbench/line_pattern.h) removed in the same
// pass over the files. It builds on starbench/defects.h; see
// docs/procedures/cosmetic_correction.md for the sources, the list format and the order of the
// steps.

#pragma once

#include <starbench/defects.h>
#include <starbench/frame_combination.h>
#include <starbench/frame_io.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/line_pattern.h>
#include <starbench/process.h>
#include <starbench/publication.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// One line of a defect list. Coordinates count from 0 at the top left pixel of the image as
/// loaded, as everywhere in Starbench.
struct DefectListEntry {
    enum class Kind { pixel, column, row };
    Kind kind = Kind::pixel;
    /// The column of a pixel or column, the row of a row.
    std::size_t position = 0;
    /// The row of a pixel.
    std::size_t row = 0;
    /// The first and last row of a column, the first and last column of a row (both included);
    /// nothing for the whole height or width.
    std::optional<std::pair<std::size_t, std::size_t>> range;

    friend bool operator==(const DefectListEntry&, const DefectListEntry&) = default;
};

/// Reads a defect list: one defect per line, "pixel X Y", "column X", "column X FIRST LAST",
/// "row Y" or "row Y FIRST LAST" (words in any letter case), blank lines and text after '#'
/// ignored. Throws ParameterError naming the line for anything else.
[[nodiscard]] std::vector<DefectListEntry> parse_defect_list(std::string_view text);

/// The list as text that parse_defect_list reads back.
[[nodiscard]] std::string defect_list_text(std::span<const DefectListEntry> entries);

/// The credits of Cosmetic Correction (starbench/credit.h): the idea of its test across the
/// colours of raw frames, for the window, the command line, Python and MCP.
[[nodiscard]] std::vector<Credit> cosmetic_correction_credits();

/// Where Cosmetic Correction takes the defects from and how it finds them.
struct CosmeticCorrectionOptions {
    /// A master dark (with or without its bias): its hot and cold pixels and defective columns
    /// are found by make_defect_map with the limits of dark (whose neighbours are ignored; see
    /// neighbours below).
    std::optional<std::filesystem::path> master_dark;
    DefectMapOptions dark;
    /// With a master dark: every sample of the dark above this level (in units of the samples)
    /// marks a hot pixel as well, whatever its neighbours. Nothing leaves this out.
    std::optional<double> dark_hot_level;
    /// A defect map (from make_defect_map, or an image of the frames' size with 1 for hot and 0.5
    /// for cold pixels).
    std::optional<std::filesystem::path> defect_map;
    /// A defect list (parse_defect_list). Its pixels are always replaced, also in stars.
    std::optional<std::filesystem::path> defect_list;
    /// Finds defects in each frame itself (DefectDetectionOptions); cfa_star_test is on, and
    /// star_fwhm is automatic: measured in each frame, 2 pixels for raw colour data
    /// (choose_star_width).
    bool detect = true;
    DefectDetectionOptions detection{.hot_sigma = 5.0,
                                     .cold_sigma = 5.0,
                                     .star_fwhm = automatic_star_fwhm,
                                     .cfa_star_test = true};
    DefectNeighbours neighbours = DefectNeighbours::automatic;
    /// Finds the defects that recur at the same place in the frames of a run (SeriesDefectFinder,
    /// series_defect_options: the limits, sharpest stars and test across the colours of
    /// detection, judged on the average of the frames) and replaces them in every frame with the
    /// defects of the sources: one more pass over the frames before they are corrected. Only a
    /// run of frames has a series (cosmetic_correct_frames, Calibration's cosmetic correction);
    /// cosmetic_correct_image leaves it out. With fewer than fewest_series_frames frames it finds
    /// nothing and the report says so. In raw colour frames it leaves the hot pixels bright
    /// enough for the detection in each frame (more than its hot_sigma) to that detection and to
    /// the sources. It does not count as a source for check_cosmetic_sources.
    bool series = true;
    /// Removes the line pattern of each frame (remove_line_pattern) after its defects are
    /// replaced, so that defective lines and hot pixels are gone before the lines are measured.
    /// Nothing (the default) leaves it out. Calibration's cosmetic correction within its run
    /// refuses it (CalibrationOptions::cosmetic_correction).
    std::optional<LinePatternOptions> line_pattern;
    /// Per-run open frames and result destinations (frame_io.h). cosmetic_correct_frames reads a
    /// master dark or defect map that is a FITS file without ROWORDER and has no entry in
    /// io.row_orders in the order in which its hot pixels lie as in the frames, else in that in
    /// which the first frame is stored.
    FrameIO io = {};
};

/// The defects of the sources of the options, as one map.
struct CosmeticDefects {
    /// A defect map of the frames' size (see defect_map_hot): the dark's and the map's defects,
    /// and those of the list as cold ones, which correct_defects always replaces. Empty without
    /// any source.
    Image map;
    /// Pixels of the map marked from the master dark (hot and cold, those of defective columns
    /// included), the defective columns of the dark (as make_defect_map counts them: in raw CFA
    /// data a column of the frame holds two places of the pattern and counts twice), and the
    /// pixels marked from the defect map and from the list, over all channels.
    std::uint64_t dark_hot = 0;
    std::uint64_t dark_cold = 0;
    std::uint64_t dark_columns = 0;
    std::uint64_t from_map = 0;
    std::uint64_t listed = 0;
    /// Remarks such as a dark with implausibly many defects; cosmetic_correct_frames adds those
    /// of the series (SeriesDefectReport::warnings), such as a memory budget too small for it.
    std::vector<std::string> warnings;
};

/// The options of the series (CosmeticCorrectionOptions::series): those of detection.
[[nodiscard]] SeriesDefectOptions series_defect_options(const CosmeticCorrectionOptions& options);

/// What became of a frame in find_series_defects.
struct SeriesFrame {
    /// added: its samples joined the series; failed: it could not join (error says why);
    /// not_started: left out after a failure with stop_on_error.
    enum class Status { added, failed, not_started };
    Status status = Status::not_started;
    std::string error;
};

/// Finds the defects that recur in frame files (SeriesDefectFinder). The first frame that joins
/// sets the series, read alone; the others are read as many at once as the memory budget holds
/// besides the series (SeriesDefectFinder::memory_size), each with twice its samples (the frame
/// and what loading it takes) and series_measuring_bytes. Where the budget is less than the
/// series with one such frame, or than what finish holds (series_finishing_bytes), the frames
/// are read one at a time and the report's warnings say so ("the memory budget of {1} is less
/// than the series of defects needs ({2}); its frames are read one at a time"). The CFA pattern
/// of a frame is that of read_cfa_pattern with the description of its file, on the pixel grid of
/// the frame as loaded, and neighbours are resolved for each frame as calibration resolves them:
/// automatic is cfa for a frame of one channel with a pattern, however its file names it
/// (BAYERPAT or the XISF ColorFilterArray element), and otherwise as resolve_defect_neighbours.
/// outcome, if not null, gets one entry per frame; without it a frame that cannot join (it
/// cannot be read, or its size, channels or pattern differ from those of the first frame) throws
/// ProcessError. With stop_on_error the frames after the first that fails, in the order of the
/// list, do not join, also those read at once with it: a frame joins only once those before it
/// have joined; those left are not_started, and the series is judged on the frames added.
/// Throws ProcessCancelled; ParameterError as check_series_defects, before any frame is read. The
/// result does not depend on the budget or the threads.
[[nodiscard]] SeriesDefects
find_series_defects(std::span<const std::filesystem::path> frames,
                    const SeriesDefectOptions& options, DefectNeighbours neighbours,
                    std::size_t memory_budget, const ExecutionContext& context = {},
                    std::vector<SeriesFrame>* outcome = nullptr, bool stop_on_error = false,
                    const FrameIO& io = {});

/// Merges the marks of a series into a defect map of the frames' size: per sample the larger
/// kind of the two (hot above cold above none, a sample of the map read as correct_defects reads
/// it, so that NaN marks none), written as defect_map_hot, defect_map_cold or 0; an empty map
/// becomes the series' marks. A series map of another size or channels, or an empty one, changes
/// nothing. Calibration and Cosmetic Correction merge the series' marks with it.
void add_series_defects(Image& map, const Image& series);

/// Checks the options without reading a file: the limits of detection and of the dark, the
/// level. Throws ParameterError.
void check_cosmetic_correction(const CosmeticCorrectionOptions& options);

/// Throws ProcessError "nothing to correct" when the options name no defect source, leave
/// detection off and do not remove the line pattern.
void check_cosmetic_sources(const CosmeticCorrectionOptions& options);

/// Reads the master dark, the defect map and the defect list of the options and makes them one
/// map for frames of the given size and channels. loaded_dark, if not null, is the master dark as
/// the caller loaded it (calibration takes its own); options.master_dark then only names it.
/// Throws ParameterError as check_cosmetic_correction and for a list that cannot be read,
/// ProcessError with a message for the user for a file that cannot be read, a dark or map of
/// another size than the frames, a list that reaches outside them and cfa neighbours that do not
/// fit, and ProcessCancelled.
[[nodiscard]] CosmeticDefects cosmetic_defects(const CosmeticCorrectionOptions& options,
                                               std::size_t width, std::size_t height,
                                               std::size_t channels,
                                               const ExecutionContext& context = {},
                                               const Image* loaded_dark = nullptr);

/// The same for one image in memory. A dark or map that does not record the order of its rows is
/// read in the one in which its hot pixels lie as in the image, else from the top; io.row_orders of
/// the options keeps it, for the HISTORY of cosmetic_correct_image.
[[nodiscard]] CosmeticDefects cosmetic_defects(CosmeticCorrectionOptions& options,
                                               const Image& image,
                                               const ExecutionContext& context = {});

/// What cosmetic correction did to one image.
struct CosmeticCorrection {
    DefectCorrection defects;
    /// The neighbours used, automatic resolved.
    DefectNeighbours neighbours = DefectNeighbours::adjacent;
    /// What the removal of the line pattern found, where the options ask for it.
    std::optional<LinePatternReport> line_pattern;
};

/// Replaces the defects of an image: those of the map (may be null; see cosmetic_defects) and,
/// with detection, those found in it. Writes the counts of the hot and cold pixels and of those
/// without neighbours as DEFHOT, DEFCOLD and DEFNAN (not where only the line pattern is removed).
/// Adds HISTORY entries with the counts, the files of the sources and the limits, and where
/// detection or the map asked for them one with the sharpest stars kept and how they were chosen
/// (DefectCorrection::star_width). replaced, if not
/// null, becomes a map of the image's size and channels that marks the samples that were
/// replaced: 1 where the new value is lower than the old one or none, 0.5 where it is higher
/// (defect_map_hot, defect_map_cold), so it can serve as a defect map itself; it marks the
/// defects only, not the line pattern. With options.line_pattern the line pattern is removed
/// after the defects, with a HISTORY entry of what was found; where it changed the image and the
/// header has noise keywords (NOISE00, ...), they are measured again on the result as
/// calibration measures them, with a HISTORY entry. Throws as correct_defects, the image
/// unchanged then, and as remove_line_pattern, with the defects replaced and the pattern not. The
/// result is the same with any number of threads.
CosmeticCorrection cosmetic_correct_image(Image& image, const Image* map,
                                          const CosmeticCorrectionOptions& options,
                                          Image* replaced = nullptr,
                                          const ExecutionContext& context = {});

/// Where and how cosmetic_correct_frames writes its results: the rules of CalibrationOutput.
struct CosmeticOutput {
    std::filesystem::path directory;
    std::string suffix = "_cc";
    /// FITS or XISF; empty for the input's format if it is one of them, else FITS.
    std::optional<FileFormat> format;
    /// float32 (default), uint16 or uint32.
    SampleFormat sample_format = SampleFormat::float32;
    bool overwrite = false;
    /// Stop at the first frame that fails, in the order of the list: no frame after it is
    /// written or fails, also one worked on at once with it (CosmeticFrame::Status::
    /// not_started), as with one thread. With the series, whose pass over the frames comes
    /// before every result, a frame that fails in it stops that pass: the frames before it are
    /// corrected, those after are left out.
    bool stop_on_error = false;
    /// Bytes for the frames corrected at once (about four times a frame each, eight with the
    /// line pattern), and for the series and the frames read for it at once
    /// (find_series_defects).
    std::size_t memory_budget = default_frame_memory_budget();
    BeforePublish before_publish = {};
};

struct CosmeticFrame {
    std::filesystem::path input;
    std::filesystem::path output;
    enum class Status { corrected, failed, not_started };
    Status status = Status::not_started;
    std::string error;
    CosmeticCorrection correction;
    /// The samples outside 0 to 1 that an integer sample format of the output limited in the
    /// result (SaveResult::limited of starbench/image_io.h); empty for float32.
    SampleRangeCount limited;
};

struct CosmeticReport {
    std::vector<CosmeticFrame> frames;
    std::size_t corrected = 0;
    std::size_t failed = 0;
    /// The defects of the sources; its map is left empty.
    CosmeticDefects sources;
    /// What the series found (CosmeticCorrectionOptions::series); nothing with the series off.
    std::optional<SeriesDefectReport> series;
};

/// The file cosmetic_correct_frames writes for one input.
[[nodiscard]] std::filesystem::path cosmetic_output_path(const std::filesystem::path& input,
                                                         const CosmeticOutput& output);

/// Corrects frame files into the output folder. Before any frame is read it refuses an empty
/// list, invalid options, suffix or format and results that would replace an input or each other,
/// and reads the sources for the size of the first frame (ProcessError, ParameterError; with the
/// series also its limits, check_series_defects). With the series (and at least
/// fewest_series_frames frames) every frame is read once more before the correction
/// (find_series_defects), and the defects it finds join those of the sources
/// (add_series_defects); each result's HISTORY names them. A frame that fails (unreadable, of
/// another size or CFA pattern than the series, an existing result) is reported with its message
/// and the others go on, unless stop_on_error (CosmeticOutput::stop_on_error). Throws
/// ProcessCancelled when cancelled; the results written by then are complete files and no
/// partial file is left. The results do not depend on the threads or the budget.
[[nodiscard]] CosmeticReport cosmetic_correct_frames(std::span<const std::filesystem::path> frames,
                                                     const CosmeticCorrectionOptions& options,
                                                     const CosmeticOutput& output,
                                                     const ExecutionContext& context = {});

} // namespace starbench
