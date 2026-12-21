// SPDX-License-Identifier: GPL-3.0-or-later

// The files of the File Browser (file_browser_window.h), without widgets: what it lists in a
// folder, what it reads from the header of each image file, the cache of what it has read, and
// the filters, groups, summaries and marks it makes of them.
//
// A folder is listed with the names, sizes and dates the file system gives; image files are the
// files whose extension names a format of the engine (FITS, XISF, TIFF, camera raw). The other
// files are counted, and listed too where the window asks for every file, as entries without a
// header that are never read. With subfolders, the files of the folder and of every folder below it
// are listed, each folder once however links lead to it. Which kinds of file the table shows is a
// filter of names ("*.fits", "*" for all), as the file dialogs of the system take them
// (FileKind, kinds_of_filter). The header of an image file is read without
// its pixels (inspect_image_header): nothing of a file is read beyond its header, and nothing is
// ever written into a folder the browser lists.
//
// Requests for files that are no images (curves, arrangements, process icons, texts) show what a
// file holds where that is cheap to tell (describe_file): the processes of a file of process
// icons, the kind of a JSON file of the program and its number of frames. Requests for programs
// tell the files the system can run from the others (FileEntry::program).
//
// Browsing, the program's own files that are no images are read a little further
// (read_contents): what the window can do with each (FileUse), a line of what it holds and the
// first lines or items to show in the place of the preview. The kinds of browsing (browse_kinds)
// add those files to the kinds of images.
//
// What a header gives is read as the preprocessing window reads it (preprocessing_frames.h:
// IMAGETYP, FILTER, DIT, EXPTIME or EXPOSURE, CCD-TEMP or SET-TEMP, GAIN, OFFSET, XBINNING and
// YBINNING, READOUTM, OBJECT, NCOMBINE, the night), and besides: the local time the exposure
// began (DATE-LOC, else DATE-OBS moved by the longitude of the site at 4 minutes per degree, else
// DATE-OBS as it is), the camera (INSTRUME), the telescope (TELESCOP), the focal length
// (FOCALLEN), the pixel size (XPIXSZ), the Bayer pattern (BAYERPAT, or the CFA element of an XISF
// file), whether the header holds an astrometric solution that the program reads, and when the
// file says it was written (DATE of a FITS file, XISF:CreationTime of an XISF file).
//
// Marks. Among the files of one type, filter and exposure (within 1 %), a file is marked where
// it differs from the others: a temperature more than 1 °C from their median, or a gain, offset,
// binning or size other than the one most of them share. These are the settings the frame
// windows compare (preprocessing_frames.h), so that a frame that would not fit shows before it
// is added. Groups of fewer than three files mark nothing.

#pragma once

#include "preprocessing_frames.h"

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <QString>
#include <QStringList>

class QSettings;

#include <atomic>
#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace starbench::app::browser {

/// What the browser reads from the header of an image file.
struct FileHeader {
    preprocessing::FrameHeader frame;
    /// The local time the exposure began, "2026-09-14 21:03"; empty without a date.
    QString local_time;
    /// INSTRUME, TELESCOP, as written without the spaces around them.
    QString camera;
    QString telescope;
    /// FOCALLEN in millimetres and XPIXSZ in micrometres.
    std::optional<double> focal_length;
    std::optional<double> pixel_size;
    /// BAYERPAT, or the pattern of the CFA element of an XISF file.
    QString bayer_pattern;
    /// Whether the header holds an astrometric solution that read_world_coordinates reads.
    bool solved = false;
    /// How many images the file holds (an XISF file can hold several; the rest describes the
    /// first), and whether it is a Starbench project, which opens with its layers.
    std::size_t image_count = 1;
    bool project = false;
    /// When the file says it was written (written_text of ImageFileInfo::written); empty where
    /// it does not say.
    QString written;
};

/// When a file says it was written, for the user: the text of ImageFileInfo::written (DATE of a
/// FITS file, XISF:CreationTime of an XISF file) as local time, "2026-12-19 11:17:47". A time
/// without an offset is UTC, as the FITS Standard prescribes (4.4.2.1); one with Z or an offset
/// is taken so. A text that is no date with a time (a date alone, the "dd/mm/yy" of old FITS
/// files) stays as the file gives it. Empty for an empty text.
[[nodiscard]] QString written_text(std::string_view written);

/// The header as the browser reads it from the description of a file and its name.
[[nodiscard]] FileHeader file_header(const ImageFileInfo& info, const QString& file_name);

/// Reads the header of the file without its pixels (inspect_image_header). Throws ImageIoError.
[[nodiscard]] FileHeader read_file_header(const QString& path);

/// The settings in which a file differs from the others of its type, filter and exposure.
enum Deviation : unsigned {
    no_deviation = 0,
    temperature_deviation = 1U << 0U,
    gain_deviation = 1U << 1U,
    offset_deviation = 1U << 2U,
    binning_deviation = 1U << 3U,
    size_deviation = 1U << 4U,
};

/// What the program does with a file that is no image, as the File Browser tells it when it
/// browses: load the icons of a file of process icons, load an arrangement into Preprocessing,
/// read a registration record in Drizzle Integration, import a curve, open the process of a
/// script; texts and every other file have no use in the program.
enum class FileUse { none, process_icons, arrangement, registration_record, curve, script, text };

/// One row of a listing: a folder or an image file.
struct FileEntry {
    enum class State { unread, read, failed };

    /// The absolute path, with '/' as separator.
    QString path;
    /// The name shown: the file name, or with subfolders the path below the folder listed.
    QString name;
    bool folder = false;
    /// Whether the file is an image file of a format of the engine; others are never read.
    bool image = true;
    std::int64_t size = 0;
    /// The time of the last change, in milliseconds since 1970 (UTC).
    std::int64_t modified = 0;
    State state = State::unread;
    std::optional<FileHeader> header;
    /// Why the header cannot be read, for a failed entry; for a link that leads nowhere, that.
    QString problem;
    /// Whether the system can run it: a file marked executable (Linux, macOS), of a program's
    /// extension (Windows), or an application bundle (macOS, listed as a file); links followed.
    bool program = false;
    /// What the file holds, for files that are no images (describe_file); empty if not known.
    QString description;
    /// Browsing: what the program does with a file that is no image, and what it holds at
    /// length (read_contents); none and empty until read.
    FileUse use = FileUse::none;
    QString contents;
    /// The settings it differs in (Deviation), and the sentences that say so.
    unsigned deviations = no_deviation;
    QString deviation_text;
};

/// What listing a folder found.
struct Listing {
    /// The folder, absolute and clean, with '/' as separator.
    QString folder;
    bool subfolders = false;
    /// The folders below it first (without subfolders), then the files.
    std::vector<FileEntry> entries;
    /// Files that are no image files: left out, or listed with every_file.
    int other_files = 0;
    /// Why the folder cannot be listed; empty when it could.
    QString problem;
};

/// Lists the folder: its folders and image files, or with subfolders the image files of it and
/// of every folder below it (each once); with every_file the other files as well (image false).
/// Hidden files and folders only with hidden. Stops early, with what it has, when stop becomes
/// true.
[[nodiscard]] Listing list_folder(const QString& folder, bool subfolders, bool hidden,
                                  const std::atomic<bool>& stop, bool every_file = false);

/// A kind of file the table can show: a name ("FITS", "Curve files") and the patterns of the
/// names of its files ("*.fits", "*.fit"); "*" stands for every file. The kind of programs takes
/// the files the system can run, whatever their names.
struct FileKind {
    QString name;
    QStringList patterns;
    bool programs = false;

    /// Whether it takes every file.
    [[nodiscard]] bool every_file() const;
    /// Whether it takes only image files of the engine's formats.
    [[nodiscard]] bool images_only() const;
    /// Whether it takes image files of the engine's formats (among others, perhaps).
    [[nodiscard]] bool holds_images() const;
    /// The text a file dialog of the system shows for it: "FITS (*.fits *.fit *.fts)".
    [[nodiscard]] QString filter_text() const;
    /// The extension of its first pattern without the dot ("fits"), empty for none.
    [[nodiscard]] QString extension() const;
    /// Whether a file of this name is of the kind (the kind of programs takes none by name).
    [[nodiscard]] bool takes(const QString& file_name) const;
    /// Whether the file of the entry is of the kind.
    [[nodiscard]] bool takes(const FileEntry& entry) const;

    friend bool operator==(const FileKind&, const FileKind&) = default;
};

/// The kinds of a filter as the file dialogs of Qt take it: "Images (*.fits *.xisf);;All files
/// (*)", each entry a name and its patterns in brackets; an entry without brackets is a pattern
/// list of its own. Empty for an empty filter.
[[nodiscard]] std::vector<FileKind> kinds_of_filter(const QString& filter);

/// The kinds the File Browser offers by itself: "All image files" (every extension of the
/// engine's formats), each format alone (of this build), and "All files".
[[nodiscard]] std::vector<FileKind> image_kinds();
/// The kinds of a request for a program: "Programs" and "All files".
[[nodiscard]] std::vector<FileKind> program_kinds();

/// What a request is for: image files (their headers are read, with details and a preview),
/// other files (name, size, date and what they hold), or a program to run.
enum class Content { images, files, programs };
/// Images where a kind takes image files or no kind is given, other files otherwise.
[[nodiscard]] Content content_of(const std::vector<FileKind>& kinds);

/// Whether describe_file can tell what a file of this name holds.
[[nodiscard]] bool describable(const QString& path);
/// What a file that is no image holds, in a few words, read on a thread of the browser: the
/// processes of a file of process icons ("Crop, Curves"), "Preprocessing arrangement · 240
/// frames", "Registration record · 52 frames"; empty for anything else. Reads at most a few
/// megabytes; never throws.
[[nodiscard]] QString describe_file(const QString& path);

/// What read_contents tells of a file that is no image.
struct FileContents {
    FileUse use = FileUse::none;
    /// In a few words, for the Contents column: "Crop, Curves", "Script · 40 lines",
    /// "Curve · 301 points · 400–700 nm".
    QString description;
    /// What it holds, for the details: the icons of a file of process icons, the frames of an
    /// arrangement or a registration record, the points of a curve, the first lines of a text.
    QString contents;
};

/// Whether read_contents can tell what a file of this name holds: files of process icons, JSON,
/// scripts (.py), curves and tables (.csv, .tsv, .dat) and texts (.txt, .log, .md).
[[nodiscard]] bool contents_readable(const QString& path);
/// What a file that is no image holds and what the program does with it, read on a thread of the
/// browser. JSON and files of process icons are read up to 4 MB, curves up to 1 MB, texts and
/// scripts from their first 64 KB (their lines counted up to 4 MB). A .csv, .tsv or .dat file is
/// a curve when it reads as one (read_curve_text), a .txt file one when it is not read as a text
/// otherwise; files that do not read as curves are texts. Never throws.
[[nodiscard]] FileContents read_contents(const QString& path);
/// The kind of a file of that use as the details name it: "Process icons", "Script", ...
[[nodiscard]] QString use_text(FileUse use);
/// Whether the system would run the file rather than show it when it opens it: a file that can
/// be run (FileEntry::program) or of a program's or a script's extension (.exe, .bat, .sh, ...).
/// The browser never hands such a file to the system by itself.
[[nodiscard]] bool runs_when_opened(const FileEntry& entry);

/// The kinds the File Browser offers when it browses (the tool window): those of image_kinds
/// without "All files", then the program's own files, and "All files" last.
enum class BrowseKind { images, process_icons, scripts, records, curves, texts, everything };
[[nodiscard]] std::vector<FileKind> browse_kinds();
/// The place of a kind among browse_kinds.
[[nodiscard]] int browse_kind_index(BrowseKind kind);

/// A folder the user keeps among the Favourites, with the name it is listed by.
struct Favourite {
    QString name;
    /// Absolute, with '/' as separator.
    QString path;

    friend bool operator==(const Favourite&, const Favourite&) = default;
};

/// The Favourites kept in the settings ("file_browser/favourites"), in the user's order. Folders
/// pinned by the first version of the browser ("file_browser/pinned") become favourites named
/// after their folders the first time, and the pinned list goes.
[[nodiscard]] std::vector<Favourite> read_favourites(QSettings& store);
void write_favourites(QSettings& store, const std::vector<Favourite>& favourites);
/// The name a favourite of this folder gets at first: the folder's name, or the path of a root.
[[nodiscard]] QString folder_name(const QString& folder);

/// The headers read so far, by path; a file whose size or time of change differs from the one
/// kept is read again.
class HeaderCache {
  public:
    struct Kept {
        std::optional<FileHeader> header;
        QString problem;
        /// What a file that is no image holds (describe_file, or read_contents when browsing).
        QString description;
        /// Browsing: what read_contents found besides.
        FileUse use = FileUse::none;
        QString contents = QString();
    };

    /// What was read of the file, if it has not changed since.
    [[nodiscard]] const Kept* find(const QString& path, std::int64_t size,
                                   std::int64_t modified) const;
    void keep(const QString& path, std::int64_t size, std::int64_t modified, Kept kept);
    [[nodiscard]] std::size_t size() const noexcept { return kept_.size(); }

  private:
    struct Entry {
        std::int64_t size = 0;
        std::int64_t modified = 0;
        Kept kept;
    };
    std::unordered_map<QString, Entry> kept_;
};

/// The header fields the filter row chooses by.
enum class Field { type, filter, exposure, night };
inline constexpr int field_count = 4;

/// The fields of the header as the columns show them.
/// "Light", "Dark", "Flat", "Bias", "Master Dark" ...: IMAGETYP as the preprocessing window reads
/// it, or IMAGETYP as written where it names no kind.
[[nodiscard]] QString type_text(const FileHeader& header);
/// "100 / 50", "100", "/ 50", or empty.
[[nodiscard]] QString gain_offset_text(const FileHeader& header);
/// "6248 × 4176 u16", with the channels when there are several.
[[nodiscard]] QString size_text(const FileHeader& header);
/// "16-bit unsigned integers", "32-bit floating point".
[[nodiscard]] QString sample_format_text(SampleFormat format);
/// "7 h 0 min", "5 min", "45 s".
[[nodiscard]] QString duration_text(double seconds);

/// The value of a field for the filter row and the groups: a text, empty where the header has
/// none (an entry without a header has none of any field).
[[nodiscard]] QString field_value(const FileEntry& entry, Field field);

/// The choices of the filter row: for each field the value chosen, or nothing for all; a part
/// of the name; and the kind of file (every file without one).
struct Filters {
    std::optional<QString> values[field_count];
    QString name;
    std::optional<FileKind> kind;

    /// Whether anything but the kind is chosen.
    [[nodiscard]] bool any() const;
};

/// Whether the entry is shown with the filters: a folder or a file whose header is not read is
/// shown only while no field is chosen; a file only when it is of the kind (folders always).
[[nodiscard]] bool passes(const FileEntry& entry, const Filters& filters);

/// The values of the field among the image files that have been read, each with its count, in
/// the order the choice lists them (exposures and nights by their order, others naturally).
[[nodiscard]] std::vector<std::pair<QString, int>>
field_values(const std::vector<FileEntry>& entries, Field field);

/// How the files are grouped.
enum class Grouping { none, night, filter, exposure, type, object, folder };

/// The group of the entry: the value of the field it is grouped by ("2026-09-14", "Ha",
/// "300 s", "Light", "NGC 6888", or the folder below the one listed), or empty where it has none.
[[nodiscard]] QString group_value(const FileEntry& entry, Grouping grouping);
/// The title of a group of that value: the value, or "No filter", "No night" ... for none.
[[nodiscard]] QString group_title(const QString& value, Grouping grouping);

/// What the files have in common, for the summary line and the rows of groups: the total
/// exposure, the filters with their counts, the nights, the temperature, gain and offset (their
/// range where they differ) and the size on disk, such as
/// "7 h 0 min · Ha 28, OIII 28, SII 28 · 2026-09-14 · −10.0 °C · gain 100 / offset 50 · 4.1 GB".
/// Files whose header has not been read count with their size only.
[[nodiscard]] QString files_summary(const std::vector<const FileEntry*>& files,
                                    bool with_size = true);

/// Marks the deviations of the files that have been read (see the top of this file).
void mark_deviations(std::vector<FileEntry>& entries);

/// The paths as the program shows them: native separators.
[[nodiscard]] QString shown_path(const QString& path);

} // namespace starbench::app::browser
