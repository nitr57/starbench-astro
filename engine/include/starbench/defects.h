// SPDX-License-Identifier: GPL-3.0-or-later

// Defective pixels of a sensor: hot, cold and dead pixels and defective columns, found in a
// master dark (a defect map, made once for a night) or in each frame, and replaced by the median
// of their neighbours. See docs/procedures/cosmetic_correction.md for the tests, the limits and
// the literature.

#pragma once

#include <starbench/colour_filter_array.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// Which samples are the neighbours of a pixel, both for judging it and for replacing it.
enum class DefectNeighbours {
    /// cfa for a single-channel image whose header names the filters of a 2 x 2 cell (BAYERPAT with
    /// four letters of colours), adjacent otherwise.
    automatic,
    /// The eight adjacent pixels of the same channel.
    adjacent,
    /// Raw data of a sensor with a colour filter array of 2 x 2 cells: the eight pixels of the
    /// same filter colour, two pixels away (the same place of the neighbouring cells).
    cfa,
};

[[nodiscard]] std::string_view defect_neighbours_identifier(DefectNeighbours neighbours) noexcept;
[[nodiscard]] std::optional<DefectNeighbours>
defect_neighbours_from_identifier(std::string_view text);

/// The neighbours an image gets with a choice: automatic resolved by its channels and header.
[[nodiscard]] DefectNeighbours resolve_defect_neighbours(DefectNeighbours neighbours,
                                                         const Image& image) noexcept;

/// The samples of a defect map: an image of the frames' size with one channel (for every channel
/// of the frames) or the frames' channels. A sample of 0.75 or more marks a hot pixel, one of
/// 0.25 to below 0.75 a cold pixel; others (0, NaN) mark none.
inline constexpr float defect_map_hot = 1.0F;
inline constexpr float defect_map_cold = 0.5F;

/// How make_defect_map finds defective pixels in a master dark. Each pixel is compared with the
/// median of its neighbours; the differences, freed of the patterns of rows and columns, are
/// measured in units of the local noise (1.4826 times their MAD in tiles of 64 x 64).
struct DefectMapOptions {
    /// Pixels more than this many noise units above their neighbours are hot, more than
    /// cold_sigma below them cold. 0 leaves the test out. The noise of a master dark is that of
    /// one dark frame divided by the square root of their number, so 20 units are a few noise
    /// units of a single exposure: smaller differences the dark subtracts within the noise of
    /// the lights.
    double hot_sigma = 20.0;
    double cold_sigma = 20.0;
    /// The worst share (0 to 1) of the pixels of each channel above (below) their neighbours is
    /// hot (cold) as well, such as 0.001 for the worst 0.1 %. 0 leaves this out.
    double hot_share = 0.0;
    double cold_share = 0.0;
    /// Columns whose median difference from their neighbours lies more than this many robust
    /// standard deviations from that of all columns are defective in their whole height: hot
    /// above, cold below. 0 leaves the test out.
    double column_sigma = 5.0;
    DefectNeighbours neighbours = DefectNeighbours::automatic;
};

/// What make_defect_map found, per channel of the dark.
struct DefectMapReport {
    DefectNeighbours neighbours = DefectNeighbours::adjacent;
    /// The median of the local noise, in units of the samples.
    std::vector<double> noise;
    /// Hot and cold pixels, those of defective columns included.
    std::vector<std::uint64_t> hot;
    std::vector<std::uint64_t> cold;
    std::vector<std::uint64_t> hot_columns;
    std::vector<std::uint64_t> cold_columns;
    /// Pixels of the channel, for shares.
    std::uint64_t pixels = 0;
    /// A map that marks more than 1 % of the pixels of a channel.
    std::vector<std::string> warnings;
};

struct DefectMap {
    /// Samples defect_map_hot, defect_map_cold and 0, one channel per channel of the dark, with
    /// the keywords IMAGETYP, DEFHOT, DEFCOLD, BAYERPAT (if the dark has it) and HISTORY entries.
    Image image;
    DefectMapReport report;
};

/// Finds the defective pixels of a master dark (with or without its bias). dark_name names it
/// in the HISTORY. Throws ParameterError for a limit or share that is not a valid number,
/// ProcessError for an empty image or cfa neighbours for an image with several channels or
/// fewer than 2 x 2 pixels, and ProcessCancelled. The result is the same with any number of
/// threads.
[[nodiscard]] DefectMap make_defect_map(const Image& dark, const DefectMapOptions& options = {},
                                        std::string_view dark_name = {},
                                        const ExecutionContext& context = {});

/// DefectDetectionOptions::star_fwhm that has the width chosen for each image (choose_star_width).
inline constexpr double automatic_star_fwhm = 0.0;

/// How defects are found in a frame itself. A pixel is hot when it is more than hot_sigma noise
/// units above the median of its neighbours and too sharp for a star of star_fwhm pixels or
/// more: its third brightest neighbour, or (with adjacent neighbours) the mean of its four direct
/// neighbours, lies too far below the share of its light such a star gives them, the noise and a
/// star's shot noise allowed for (see docs/procedures/cosmetic_correction.md); cold when it is
/// more than cold_sigma units below that median and below the darker quarter of the pixels at
/// distance 3 around it as well. The noise is that of the differences from the neighbours'
/// median, measured as for the map.
struct DefectDetectionOptions {
    double hot_sigma = 5.0;
    double cold_sigma = 5.0;
    /// The full width at half maximum, in pixels of the frame, of the sharpest stars that must
    /// be kept, taken as Gaussian: the width of the core at half its height, which can be much
    /// less than a width measured from second moments, which the wings widen. A smaller value
    /// keeps sharper stars and finds only stronger defects. It also decides which hot pixels of
    /// a map that lie in a star are kept (see DefectCorrectionOptions). automatic_star_fwhm (the
    /// default) chooses it for each image (choose_star_width); a value set by hand is at least
    /// 0.5.
    double star_fwhm = automatic_star_fwhm;
    /// For raw CFA data (cfa neighbours): a pixel that the test of sharpness finds too sharp for
    /// a star is still kept when the pixels next to it, which have other filter colours,
    /// carry light as well: along each axis at least one of the two (left or right, above or
    /// below) must lie more than 3 noise units of its own colour above its background and carry at
    /// least half the share of its light that a star of star_fwhm gives it (with the margins
    /// of the test of sharpness). A star spreads its light along both axes, a hot pixel does not,
    /// and a defective column lights only the pixels above and below. The pixels of the same
    /// colour lie two pixels away, where an undersampled star has little light left, so this
    /// test keeps the cores of sharp stars that the other alone would replace.
    bool cfa_star_test = false;
};

/// What correct_defects replaces.
struct DefectCorrectionOptions {
    /// Find defects in the image itself, with the limits of detection.
    bool detect = false;
    /// The limits of detection, and the sharpest stars to keep. star_fwhm applies to the pixels
    /// of a map as well: a hot pixel of the map whose third brightest neighbour lies more than 5
    /// noise units above the background, and which is not too sharp for a star of star_fwhm,
    /// lies in a star and keeps its calibrated value, which is nearer the star's than the median
    /// of its neighbours.
    DefectDetectionOptions detection;
    DefectNeighbours neighbours = DefectNeighbours::automatic;
};

/// Where the FWHM of the sharpest stars to keep came from (StarWidth).
enum class StarWidthSource {
    /// None was chosen: the correction neither detected defects nor judged hot pixels of a map
    /// (or did not run).
    none,
    /// Set by hand (DefectDetectionOptions::star_fwhm).
    given,
    /// Automatic: automatic_star_width_factor times the width the image's stars measure, at most
    /// largest_automatic_star_fwhm.
    measured,
    /// Automatic, but fewer than fewest_width_stars stars could be measured: fallback_star_fwhm.
    too_few_stars,
    /// Automatic for raw CFA data judged by the neighbours of the same colour (cfa neighbours),
    /// which is not measured: raw_colour_star_fwhm with the test across the colours
    /// (DefectDetectionOptions::cfa_star_test, which runs with detection only),
    /// fallback_star_fwhm without it, as for the hot pixels of a map alone.
    raw_colour,
};

/// "none", "given", "measured", "too_few_stars" or "raw_colour".
[[nodiscard]] std::string_view star_width_source_identifier(StarWidthSource source) noexcept;

/// The automatic choice: this share of the measured width, at most largest_automatic_star_fwhm.
/// The measured width is the median FWHM along the shortest axis of an elliptical Gaussian fitted
/// to the pixels of each star (measure_stars), which for an undersampled star includes the width
/// of the pixel and for a profile with wings (Moffat) is widened by them; the cores of stars
/// begin to be cut at about this width itself, so the share leaves a margin for the stars sharper
/// than the median. See docs/developer/recorded-figures.md, "Calibration and cosmetic correction",
/// for the measurements.
inline constexpr double automatic_star_width_factor = 0.8;
inline constexpr double largest_automatic_star_fwhm = 2.0;
/// Automatic with too few stars, and for raw CFA data without the test across the colours (also
/// where it is set but nothing is detected, a map alone).
inline constexpr double fallback_star_fwhm = 1.0;
/// Automatic for raw CFA data with the test across the colours: the sharpest stars of an
/// undersampled colour sensor, for which that test keeps the cores and finds the hot pixels.
inline constexpr double raw_colour_star_fwhm = 2.0;
/// The least number of stars the automatic choice measures; with fewer it takes
/// fallback_star_fwhm.
inline constexpr std::size_t fewest_width_stars = 10;
/// The stars are measured in a window of at most this many pixels on each side at the centre of
/// the image, or in the whole image where the window has too few of them.
inline constexpr std::size_t star_width_window = 1024;

/// The FWHM of the sharpest stars kept in an image, and how it was chosen.
struct StarWidth {
    /// The FWHM used, in pixels.
    double fwhm = fallback_star_fwhm;
    StarWidthSource source = StarWidthSource::none;
    /// The width the stars measure (see automatic_star_width_factor), in pixels, and the number
    /// of stars it is the median of; NaN and 0 where they were not measured (raw CFA data) or
    /// too few were found (the number found then).
    double measured = std::numeric_limits<double>::quiet_NaN();
    std::size_t stars = 0;
    /// For a value set by hand above the measured width: that the cores of the sharpest stars
    /// may be taken for defects. Empty otherwise.
    std::string warning;
};

/// The sharpest stars to keep in an image, before its defects are replaced: the value of the
/// options, or for automatic_star_fwhm the automatic choice (StarWidthSource). The stars are
/// measured for an image judged by adjacent neighbours (resolve_defect_neighbours), also for a
/// value set by hand, which then gets the warning; single hot pixels do not count as stars. Only
/// the image's pixels count, not its header (but BAYERPAT for automatic neighbours). Throws
/// ProcessCancelled. The result is the same with any number of threads.
[[nodiscard]] StarWidth choose_star_width(const Image& image,
                                          const DefectCorrectionOptions& options,
                                          const ExecutionContext& context = {});

/// The width and how it was chosen, short enough for a HISTORY entry, such as "1.21 px, 0.8 x
/// 1.51 px measured on 143 stars" or "1.5 px, set by hand; stars measure 1.38 px"; empty for
/// StarWidthSource::none.
[[nodiscard]] std::string star_width_text(const StarWidth& width);

/// What correct_defects did, in samples (pixels of each channel).
struct DefectCorrection {
    /// The sharpest stars kept (choose_star_width), where detection or a map asked for them;
    /// the options' value, not measured, otherwise.
    StarWidth star_width;
    /// Samples treated as hot or cold: marked by the map or found in the frame.
    std::uint64_t hot = 0;
    std::uint64_t cold = 0;
    /// Of these, those the map marked and those found in the frame.
    std::uint64_t from_map = 0;
    std::uint64_t found = 0;
    /// Hot pixels of the map that lie in a star and were kept (not counted above).
    std::uint64_t kept_in_stars = 0;
    /// Replaced by the median of their neighbours, and set to NaN for want of a neighbour that is
    /// finite and not a defect itself.
    std::uint64_t replaced = 0;
    std::uint64_t without_neighbours = 0;
};

/// Checks the options: a FWHM of at least 0.5 pixels or automatic_star_fwhm and, with detection,
/// limits above 0. Throws ParameterError.
void check_defect_correction(const DefectCorrectionOptions& options);

/// Replaces the defects of an image: the pixels a map marks (may be null), but for hot ones that
/// lie in a star, and with detection those found in the image. The sharpest stars kept are chosen
/// first (choose_star_width). Every defect gets the median of
/// its neighbours (see DefectNeighbours) that are finite and not defects themselves, or NaN if
/// there is none. Does not touch the metadata. Throws ProcessError for a map of another size or
/// channel count and for cfa neighbours that do not fit the image, ParameterError as
/// check_defect_correction, and ProcessCancelled, in which case the image is unchanged. The
/// result is the same with any number of threads.
DefectCorrection correct_defects(Image& image, const Image* map,
                                 const DefectCorrectionOptions& options,
                                 const ExecutionContext& context = {});

/// How SeriesDefectFinder judges the average of a series of frames: with the limits and the test
/// across the colours of the detection in a single frame (DefectDetectionOptions), in units of
/// the noise of the average, which is about that of one frame over the square root of their
/// number.
struct SeriesDefectOptions {
    double hot_sigma = 5.0;
    double cold_sigma = 5.0;
    /// The sharpest stars of the average to keep: automatic_star_fwhm (the default) measures
    /// the average's stars (SeriesDefectFinder::finish), a value set by hand is at least 0.5.
    double star_fwhm = automatic_star_fwhm;
    bool cfa_star_test = true;
};

/// Checks the options of a series: limits above 0 and a star FWHM of at least 0.5 pixels or
/// automatic_star_fwhm. Throws ParameterError. For a program that runs a series, before any
/// frame is read.
void check_series_defects(const SeriesDefectOptions& options);

/// A series of fewer frames finds nothing: the average is less than about 2.8 times (the root of
/// 8) less noisy than one frame, and with 6 frames the agreement below could no longer keep a
/// cosmic-ray hit and a chance agreement of the noise apart (docs/developer/recorded-figures.md,
/// "Calibration and cosmetic correction"). A pixel is judged only where at least this many
/// frames, and at least half of the frames, gave it a finite sample; so are its neighbours.
inline constexpr std::size_t fewest_series_frames = 8;
/// A pixel of the average is a defect only where it lies above (hot) or below (cold) the median
/// of its neighbours in at least nine of ten (rounded up) of the frames that gave it a finite
/// sample, as a defect does in every frame; a cosmic-ray hit, a satellite trail and a star that
/// dithering moves over the pixel do so in a few.
[[nodiscard]] std::size_t series_frames_agreeing(std::size_t frames) noexcept;
/// The most frames a series takes.
inline constexpr std::size_t most_series_frames = 65535;
/// Bytes a series holds per sample of a frame while the frames are added: the sum of the
/// frames (4) and the counts of the frames with a finite sample and of those above and below
/// the neighbours (2 each).
inline constexpr std::size_t series_bytes_per_sample = 10;
/// The most bytes SeriesDefectFinder::add holds at one time for a frame of the given size and
/// channels (cfa for neighbours of the same CFA colour), besides the frame and the series: the
/// side of its neighbours of each sample (1 byte) and, for the plane being measured (a channel
/// or a place of the CFA cell), its differences from the neighbours, the kinds and the copy that
/// the spread of the differences may need (9 bytes per sample of the plane).
[[nodiscard]] std::size_t series_measuring_bytes(std::size_t width, std::size_t height,
                                                 std::size_t channels, bool cfa) noexcept;
/// The most bytes SeriesDefectFinder::finish holds at one time for frames of the given size and
/// channels, the series it starts from included: it releases the sums and counts once the
/// average and the agreement of each pixel are made, and the map of the columns once the
/// average is judged.
[[nodiscard]] std::size_t series_finishing_bytes(std::size_t width, std::size_t height,
                                                 std::size_t channels, bool cfa) noexcept;

/// What a series found.
struct SeriesDefectReport {
    /// The frames added.
    std::size_t frames = 0;
    /// Whether the average was judged: at least fewest_series_frames frames.
    bool judged = false;
    /// The neighbours of the frames (automatic resolved by the first).
    DefectNeighbours neighbours = DefectNeighbours::adjacent;
    /// The sharpest stars of the average kept, and how they were chosen; for raw colour frames
    /// measured on the mean of each 2 x 2 cell of the average, its widening by the cell taken
    /// out.
    StarWidth star_width;
    /// Samples marked hot and cold, over all channels.
    std::uint64_t hot = 0;
    std::uint64_t cold = 0;
    /// Remarks about the run of the series, such as a memory budget too small for it.
    std::vector<std::string> warnings;
};

/// "a series of 35 frames: 812 hot and 3 cold pixels", or "a series of 5 frames, fewer than 8:
/// nothing found from it".
[[nodiscard]] std::string series_defects_text(const SeriesDefectReport& report);

struct SeriesDefects {
    /// A defect map of the frames' size and channels (samples defect_map_hot, defect_map_cold
    /// and 0), with the keywords IMAGETYP, DEFHOT and DEFCOLD and HISTORY entries; empty where
    /// the average was not judged.
    Image map;
    SeriesDefectReport report;
};

/// Finds the defects that recur at the same place of the sensor in the frames of one run: hot
/// and cold pixels too faint for the test of a single frame, which cannot tell them from a sharp
/// star. Each frame, before registration, has the level of each of its planes (each place of the
/// CFA cell) taken off and is divided by its noise (the robust spread of the differences of its
/// pixels from the median of their neighbours, one per channel), so that pedestals, sky levels
/// and exposures do not matter; the frames are summed, and per pixel the frames are counted that
/// gave it a finite sample and in which it lies above and below the median of its neighbours.
/// finish judges the average over each pixel's finite samples as a single frame is judged
/// (correct_defects with detection, its noise measured on itself), a cold pixel also below the
/// darker quarter of the ring around it by the cold limit, and keeps what agrees in at least
/// series_frames_agreeing of the pixel's frames. Stars that dithering moves blur in the average
/// and agree in few frames; stars that stay keep their shape there and are kept as in a single
/// frame. The agreement shows that a pixel lies on the same side of its neighbours in the frames,
/// not that its light comes from the sensor; where the average cannot tell a defect from a star,
/// the pixel is kept: in raw colour data, whose pixels of a colour lie two apart, a hot pixel more
/// than hot_sigma noise units of a frame above its neighbours (which the detection in each frame
/// is there for), one whose light the pixels of the other colours around it may carry (as the
/// test across the colours of a frame judges them, with 2 noise units of the average above their
/// background in place of 3: more than that, and at least the share of the candidate's excess
/// that a star of the width gives them, less two noise units) and any hot pixel where the stars
/// of the average are too few to measure their width (see
/// docs/procedures/cosmetic_correction.md). The series knows nothing of the registration of the
/// frames. Defective columns of the average are left to the column test of a dark's map. The result
/// does not depend on the order in which the frames are added or on the threads.
class SeriesDefectFinder {
  public:
    explicit SeriesDefectFinder(const SeriesDefectOptions& options = {});
    ~SeriesDefectFinder();
    SeriesDefectFinder(const SeriesDefectFinder&) = delete;
    SeriesDefectFinder& operator=(const SeriesDefectFinder&) = delete;
    SeriesDefectFinder(SeriesDefectFinder&&) = delete;
    SeriesDefectFinder& operator=(SeriesDefectFinder&&) = delete;

    /// Adds a frame, which may be called from several threads at once. neighbours are those its
    /// own correction takes (resolved), pattern its CFA pattern on the pixel grid of the frame as
    /// loaded (read_cfa_pattern with the description of its file, moved by an overscan cut out;
    /// nothing for none), so that frames whose headers name the same filters on the same pixels
    /// in other words agree; automatic neighbours resolve to cfa for a frame of one channel with
    /// a pattern, as calibration resolves them. The first frame added whole sets the size,
    /// channels, neighbours and pattern; throws ProcessError for a frame that differs in any of
    /// them, for cfa neighbours that do not fit, beyond most_series_frames and after finish, and
    /// ProcessCancelled. The frame is measured first, which reports progress up to 1 and is
    /// where it is cancelled; its samples are then added at once, with nothing called back and
    /// without a point of cancellation, on this thread where the threads cannot take them: a
    /// frame that throws (also from the progress callback, or for want of memory) leaves the
    /// series as it was, and one that returns is added whole.
    void add(const Image& frame, DefectNeighbours neighbours,
             const std::optional<CfaPattern>& pattern, const ExecutionContext& context = {});
    /// The same, asking may_join (if set) once the frame is measured and before any of its
    /// samples is added: false leaves the series as it was and returns false. A run that stops at
    /// the first frame that fails waits there for the frames before this one to be decided, so
    /// that which frames join does not depend on the threads.
    bool add(const Image& frame, DefectNeighbours neighbours,
             const std::optional<CfaPattern>& pattern, const ExecutionContext& context,
             const std::function<bool()>& may_join);

    /// The frames added so far.
    [[nodiscard]] std::size_t frames() const;

    /// The bytes the series holds while frames are added (series_bytes_per_sample per sample of
    /// the frames, from the first frame added on; 0 before), and the most finish holds
    /// (series_finishing_bytes) for frames of the series' size.
    [[nodiscard]] std::size_t memory_size() const;
    [[nodiscard]] std::size_t finishing_memory_size() const;
    /// series_measuring_bytes for a frame of the series' size; 0 before the first frame.
    [[nodiscard]] std::size_t measuring_memory_size() const;

    /// Judges the average and gives the map, once all frames are added; with fewer than
    /// fewest_series_frames an empty map. A finder is finished once: it releases its sums as it
    /// goes, and refuses frames and another finish afterwards (ProcessError). A finish that is
    /// cancelled or fails releases them too (memory_size is 0 then) and is no less final.
    /// Throws ParameterError as check_series_defects (the finder unchanged then) and
    /// ProcessCancelled.
    [[nodiscard]] SeriesDefects finish(const ExecutionContext& context = {});

  private:
    struct State;
    SeriesDefects finish_judging(const ExecutionContext& context,
                                 const std::function<void()>& release);
    std::unique_ptr<State> state_;
};

} // namespace starbench
