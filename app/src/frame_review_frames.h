// SPDX-License-Identifier: GPL-3.0-or-later

// The frames of Frame Review (frame_review_window.h), without widgets: what is read of a file for
// looking at it quickly, what is measured of it, the marks kept for the session, and the move of
// rejected files into a subfolder beside them.
//
// Reduced copies. The view of a whole frame shows a reduced copy: the frame in blocks of step x
// step pixels, each pixel of the copy the mean of the finite samples of its block (area
// averaging, so that a thin trail or a faint cloud stays visible as it would on the screen),
// step the least whole number that brings the longest side within the longest side asked for.
// Files whose rows lie in the file as they are (ImageRowReader::direct) are read a band of step
// rows at a time, so that a reduced copy needs the memory of a band and the copy only; any other
// file is decoded whole first. A colour mosaic (one channel with a Bayer pattern,
// read_cfa_pattern) has an even step, so that every block holds whole cells: in grey each pixel
// is the mean of its block, the pattern gone; in colour (the quick colour for looking) the mean
// of the block's red, green and blue sites each, which is what a superpixel debayer followed by
// the same area averaging gives. The full frame, read for a view of more than the copy holds,
// is the frame as loaded; a colour mosaic in colour is debayered bilinearly (debayer_image) at
// its full size, in grey it is the mosaic as it is. Only the channels a display shows are kept
// (display_channel_count): the first three, or the first as grey.
//
// The stretch. Frames are linear; the view shows them with the transfers that
// suggest_display_transfers gives (the rule of the image windows' display stretch,
// display_stretch.h), taken from the statistics of the reduced copy: either those of one
// reference frame for every frame, so that a brighter sky, thin cloud or a lost guide star shows
// as a change of brightness, or each frame's own, so that the detail of each shows. The channels
// of a colour frame are stretched together (linked, the colour balance kept) or each by its own
// statistics.
//
// Numbers. measure_frame loads the frame and measures its stars as the Frames page of Star
// Measurement does (measure_stars, summarise_star_field, frame_star_weight), with one difference:
// where more than review_sample_stars stars are found, only a sample of them is fitted
// (StarDetectionOptions::sample_stars: that many spread over the field and its brightness, and
// the brightest for the weight only), since finding the stars takes most of the time and the
// medians of the sample agree with those of every star (FWHM within 2 %, eccentricity within
// 0.02 and the weight within 2 % on synthetic fields of 3000 to 9000 stars, also where the
// stars' width and shape change with their brightness and where the brightest are crowded). It
// gives the stars found by the
// detection, the stars used of those fitted, the median FWHM and eccentricity, the background,
// the noise and the weight. A colour mosaic is measured in cells of 2 x 2 pixels (grey, half the
// size), its widths given in pixels of the frame.
//
// From the header (read_facts), where it has them: the PSF signal that calibration and debayering
// write (PSFFLXnn ...) and noise NOISEnn supply both PSF measures used for frame weighting
// in Integration (signal weight and SNR, starbench/psf_signal.h; the mean over
// the channels, for a frame of one channel without NOISE00 with the noise measured); the airmass
// (AIRMASS, else from the altitude CENTALT or OBJCTALT by the formula of K. A. Pickering, "The
// Southern Limits of the Ancient Star Catalog and the Commentary of Hipparchos", DIO 12 (2002),
// 3-27); and the focuser's temperature (FOCTEMP, else FOCUSTEM). They cost nothing beyond the
// header, which is read anyway.
//
// Keeping the numbers. The numbers of a file are kept by its path with its size and time of
// change, in memory for the session and in a file of the program's cache folder between runs
// (standard_numbers_file), together with the version of the measurement (numbers_version), so
// that a set measured once is not measured again while its files and the measurement stay the
// same. Each record holds the time it was measured, by the clock (milliseconds since 1970, as
// the clock gives it), and the order of its last use (found or measured: the clock's time, or one
// more than the last use where the clock has not moved on); Measure Anew leaves a mark with the
// time it forgot the numbers. The file keeps the numbers of at most most_numbers_kept files,
// those used last, and the marks for forgotten_kept_for, also beside numbers measured after them
// and past those numbers leaving the file, so that numbers measured before a mark, which another
// run may still hold, do not come back. It is read once, when numbers are first asked for,
// and written by save_numbers, which holds a lock file beside it (NumbersStore::lock_file; a lock
// of a run that has ended, or older than a few seconds, is taken over) while it takes in what
// other runs of the program wrote meanwhile, path by path the newer of the two by the time
// measured (a mark beats the numbers measured before it, and numbers measured at its time or
// after it beat the mark; the same measurement keeps the later use), and writes beside the file
// and renames. Where another run holds the lock longer than the wait, the lock cannot be made, the
// file is there but cannot be read, or it cannot be written, nothing is written, the numbers stay
// to be written by the next save and the save says why. A file that is not there is an empty one;
// a record that is not whole, or holds a field of the wrong kind, is left out and its frame
// measured anew.
//
// Marks by hand. How a frame is marked by hand (frame_review_rules.h: rejected, kept against the
// rules, or not at all) is kept by its path for as long as the program runs, so that a set of
// files reviewed again finds its marks.
//
// Moving. Rejected files can be moved into a subfolder beside each of them ("rejected" unless
// the user names another): never deleted and never written over. A file whose name the subfolder
// holds already stays where it is and is named; a subfolder that cannot be made, or a name that
// is no folder name, refuses the move before anything moves. Files moved can be moved back while
// the window is open, unless their old place has been taken since.

#pragma once

#include "file_browser_files.h"
#include "frame_review_rules.h"

#include <starbench/display.h>
#include <starbench/image.h>
#include <starbench/psf_signal.h>
#include <starbench/statistics.h>

#include <QString>
#include <QStringList>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace starbench::app::review {

/// How a colour mosaic is shown: grey, as the mosaic is, or in a quick colour for looking.
enum class MosaicLook { grey, colour };

/// What the review reads of a file's header for its list.
struct FrameFacts {
    /// The size and the time of the last change of the file when it was read (milliseconds since
    /// 1970), by which a changed file is told.
    std::int64_t size = 0;
    std::int64_t modified = 0;
    browser::FileHeader header;
    /// The moment the exposure began, in milliseconds since 1970 (UTC), for sorting by time:
    /// DATE-OBS, else DATE-LOC; none without either.
    std::optional<std::int64_t> moment;
    /// The PSF signal of the header, per channel (empty without it), and NOISEnn per channel
    /// (NaN where there is none).
    std::vector<PsfSignalChannel> psf_signal;
    std::vector<double> noise;
    /// The exposure a weight formula takes, in seconds (review::formula_exposure of the engine);
    /// NaN without one.
    double formula_exposure = 0.0;
    /// The airmass and the focuser's temperature in degrees Celsius; NaN without them.
    double airmass = 0.0;
    double focus_temperature = 0.0;
};

/// Reads the header of the file. Throws ImageIoError.
[[nodiscard]] FrameFacts read_facts(const QString& path);

/// A reduced copy of a frame (see the top of this file).
struct Reduced {
    std::shared_ptr<const Image> image;
    /// Pixel (i, j) of the copy is the mean of the block from (i * step, j * step) of the frame.
    std::size_t step = 1;
    /// The size of the frame.
    std::size_t width = 0;
    std::size_t height = 0;
    /// Whether the frame is a colour mosaic, and the look it was read in.
    bool mosaic = false;
    MosaicLook look = MosaicLook::grey;
    /// Of the copy, one per channel shown.
    std::vector<ChannelStatistics> statistics;
    /// The file's size and time of change when it was read.
    std::int64_t size = 0;
    std::int64_t modified = 0;

    /// Bytes the copy holds.
    [[nodiscard]] std::size_t bytes() const noexcept;
};

/// The step of a frame of that size for a copy of at most longest_side pixels a side (even for a
/// mosaic).
[[nodiscard]] std::size_t reduction_step(std::size_t width, std::size_t height,
                                         std::size_t longest_side, bool mosaic) noexcept;

/// Reads the reduced copy. Throws ImageIoError, ProcessCancelled when stop becomes true (looked
/// at between bands of rows).
[[nodiscard]] Reduced read_reduced(const QString& path, std::size_t longest_side, MosaicLook look,
                                   const std::atomic<bool>& stop);

/// The reduced copy of an image already in memory (as read_reduced makes it of a file).
[[nodiscard]] Reduced reduce_image(const Image& image, std::size_t longest_side, MosaicLook look,
                                   const ImageFileInfo* file = nullptr);

/// Reads the full frame as the view shows it (see the top of this file). Throws ImageIoError,
/// ProcessError and ProcessCancelled.
[[nodiscard]] std::shared_ptr<const Image> read_full(const QString& path, MosaicLook look,
                                                     const std::atomic<bool>& stop);

/// The transfers that show a frame of these statistics, its channels linked or each by itself;
/// empty where the rule gives the identity.
[[nodiscard]] std::vector<DisplayTransfer>
review_transfers(const std::vector<ChannelStatistics>& statistics, bool linked);

/// What measure_frame finds. Values are NaN where they cannot be measured.
struct FrameNumbers {
    /// The stars the detection found, and those of the stars fitted that the medians are of.
    std::size_t stars = 0;
    std::size_t used = 0;
    /// The median FWHM in pixels of the frame, and the median eccentricity.
    double fwhm = 0.0;
    double eccentricity = 0.0;
    /// The background and the noise of a pixel, in the frame's units.
    double background = 0.0;
    double noise = 0.0;
    /// frame_star_weight; only ratios between frames mean something.
    double weight = 0.0;
    /// The file's size and time of change when it was measured.
    std::int64_t size = 0;
    std::int64_t modified = 0;
};

/// The stars fitted of a frame where more are found (see the top of this file).
inline constexpr std::size_t review_sample_stars = 500;

/// Measures the stars of the frame (see the top of this file) on at most threads threads (0:
/// every core), fitting a sample of review_sample_stars, or every star with sample 0. Throws
/// ImageIoError and ProcessCancelled.
[[nodiscard]] FrameNumbers measure_frame(const QString& path, const std::atomic<bool>& stop,
                                         unsigned threads = 0,
                                         std::size_t sample = review_sample_stars);
/// The same of a frame in memory (file gives the CFA pattern of a mosaic where the metadata does
/// not).
[[nodiscard]] FrameNumbers measure_image(Image image, const std::atomic<bool>& stop,
                                         unsigned threads = 0,
                                         std::size_t sample = review_sample_stars,
                                         const ImageFileInfo* file = nullptr);
/// About the most memory measure_frame holds for a frame of this size: the frame and the planes
/// of finding its stars.
[[nodiscard]] std::size_t measuring_memory(std::size_t width, std::size_t height,
                                           std::size_t channels) noexcept;

/// The PSF signal weight and the PSF signal to noise ratio of a frame from its header (see the
/// top of this file), the noise measured standing in for NOISE00 of a frame of one channel that
/// is no mosaic; NaN where they cannot be had.
[[nodiscard]] std::pair<double, double> psf_figures(const FrameFacts& facts,
                                                    const FrameNumbers* numbers);

/// The version of the measurement, kept with the numbers: numbers of another version are
/// measured anew.
inline constexpr int numbers_version = 3;
/// The most files whose numbers the file of the cache folder keeps.
inline constexpr std::size_t most_numbers_kept = 20000;
/// How long the file keeps a mark of Measure Anew, in milliseconds: 30 days.
inline constexpr std::int64_t forgotten_kept_for = std::int64_t{30} * 24 * 60 * 60 * 1000;

/// The numbers of a file as kept, the mark that Measure Anew forgot them, or both.
struct KeptNumbers {
    FrameNumbers numbers;
    /// When the numbers were measured, by the clock of the store (milliseconds since 1970), and
    /// the order of their use: the clock's time of the last use, or the last given plus 1 where
    /// that is later, so that it rises with every use.
    std::int64_t measured = 0;
    std::int64_t used = 0;
    /// No numbers: Measure Anew forgot them.
    bool forgotten = false;
    /// When Measure Anew last forgot the numbers of the file, by the clock; 0 for never. Numbers
    /// measured before it are forgotten wherever they come from.
    std::int64_t forgotten_at = 0;
};

/// The numbers kept of the files, in memory and in a file (see the top of this file). The
/// program has one, which the functions below use; each run of the program has its own, and
/// tests make several on one file as several runs.
class NumbersStore {
  public:
    explicit NumbersStore(QString file = {});

    /// The numbers kept, by path, if the file has not changed since; found, they count as used
    /// now.
    [[nodiscard]] std::optional<FrameNumbers> kept(const QString& path, std::int64_t size,
                                                   std::int64_t modified);
    void keep(const QString& path, const FrameNumbers& numbers);
    /// Forgets the numbers of these files, also in the file at the next save (a mark).
    void forget(const QStringList& paths);
    /// Forgets every number kept in memory and keeps none on disk.
    void clear();
    /// Where the numbers are kept between runs; empty keeps them for the session only. Setting
    /// it forgets what is kept in memory; the file is read when numbers are next asked for.
    void set_file(const QString& path);
    [[nodiscard]] const QString& file() const noexcept { return file_; }
    /// The lock file that save holds while it reads, merges and writes: the file's name with
    /// ".lock".
    [[nodiscard]] QString lock_file() const;
    /// Writes the numbers to the file, merged with what it holds now (see the top of this file),
    /// if they changed or were used since it was read or written; returns whether the file holds
    /// them then. Where it does not, problem (if given) says why, and the numbers stay to be
    /// written by the next save.
    bool save(QString* problem = nullptr);
    /// The clock of the times kept, milliseconds since 1970: the system's unless set. The times
    /// of measuring and forgetting are the clock's as it is; only the order of use rises by 1
    /// where the clock has not moved on (KeptNumbers::used).
    void set_clock(std::function<std::int64_t()> clock);
    /// How long save waits for another run that holds the lock, in milliseconds.
    void set_lock_wait(int milliseconds) noexcept { lock_wait_ = milliseconds; }

  private:
    void read();
    std::int64_t now() const;
    std::int64_t next_use();

    std::unordered_map<QString, KeptNumbers> kept_;
    QString file_;
    bool read_ = false;
    bool changed_ = false;
    std::function<std::int64_t()> clock_;
    std::int64_t last_use_ = 0;
    int lock_wait_ = 2000;
};

/// The program's store of numbers.
[[nodiscard]] NumbersStore& numbers_store();

/// The numbers kept, by path, if the file has not changed since; found, they count as used now.
[[nodiscard]] std::optional<FrameNumbers> kept_numbers(const QString& path, std::int64_t size,
                                                       std::int64_t modified);
/// The same, with the size and time of the file as it is now.
[[nodiscard]] std::optional<FrameNumbers> kept_numbers(const QString& path);
void keep_numbers(const QString& path, const FrameNumbers& numbers);
/// Forgets the numbers of these files, also in the file at the next save_numbers.
void forget_numbers(const QStringList& paths);
/// Forgets every number kept in memory and keeps none on disk (for tests).
void forget_numbers();
/// The file that keeps the numbers between runs: "frame_review_numbers.json" in the program's
/// cache folder.
[[nodiscard]] QString standard_numbers_file();
/// Where the numbers are kept between runs; empty keeps them for the session only. Setting it
/// forgets what is kept in memory; the file is read when numbers are next asked for.
void set_numbers_file(const QString& path);
[[nodiscard]] QString numbers_file();
/// Writes the numbers to the file, merged with what it holds now (see the top of this file), if
/// they changed or were used since it was read or written; returns whether the file holds them
/// then. Where it does not, problem (if given) says why.
bool save_numbers(QString* problem = nullptr);

/// The marks by hand of the session, by path.
[[nodiscard]] HandMark hand_mark(const QString& path);
void set_hand_mark(const QString& path, HandMark mark);
/// Forgets every mark (for tests).
void forget_marks();

/// Why a name cannot be the subfolder of rejected files; empty when it can.
[[nodiscard]] QString subfolder_problem(const QString& name);

/// One file moved, from where to where.
struct MovedFile {
    QString from;
    QString to;
};

/// What a move or a move back did.
struct MoveOutcome {
    std::vector<MovedFile> moved;
    /// The files not moved, each with why.
    QStringList refused;
    /// Why nothing was moved at all; empty if the move was made.
    QString problem;
    /// The subfolders made by the move.
    QStringList folders_made;
};

/// The folders the files lie in, each once, in the order of the files.
[[nodiscard]] QStringList folders_of(const QStringList& files);

/// Moves each file into the subfolder of that name beside it, making the subfolder where it is
/// not there; never writes over a file (see the top of this file).
[[nodiscard]] MoveOutcome move_into_subfolder(const QStringList& files, const QString& subfolder);

/// Moves the files back to where they came from, unless their old place is taken; removes the
/// subfolders folders_made if they are empty then.
[[nodiscard]] MoveOutcome move_back(const std::vector<MovedFile>& moved,
                                    const QStringList& folders_made);

} // namespace starbench::app::review
