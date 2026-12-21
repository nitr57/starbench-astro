// SPDX-License-Identifier: GPL-3.0-or-later

// Reading and writing image files from the program: file names between Qt and the engine, reading
// on a worker thread, and the formats offered for saving.

#pragma once

#include "background.h"
#include "image_session.h"

#include <starbench/data_numbers.h>
#include <starbench/image_io.h>
#include <starbench/project_file.h>

#include <QSettings>
#include <QString>
#include <QStringList>
#include <QThreadPool>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::app {

/// A file name as the engine takes it: UTF-16 on Windows, the local 8-bit encoding elsewhere.
[[nodiscard]] std::filesystem::path to_path(const QString& file_name);

/// File identity, size and timestamps used to guard replacement of an existing file.
[[nodiscard]] std::optional<std::string> file_identity(const std::filesystem::path& path);

/// When the image file says it was written (ImageFileInfo::written: DATE of a FITS file,
/// XISF:CreationTime of an XISF file), read from its header; empty where the file does not say
/// or cannot be read.
[[nodiscard]] std::string file_written(const std::filesystem::path& path);

/// Text from the engine (UTF-8) as a QString.
[[nodiscard]] QString to_qstring(std::string_view text);

/// A file name or an image's name without the extension of an image file format (the last
/// suffix, when the engine's format table has it, in any case): "M31" for "M31.fits" or
/// "M31.XISF", "NGC 7000.Ha" for "NGC 7000.Ha.fits". Any other name stays as it is, such as
/// "notes.txt", "M42 copy" or ".fits" (nothing before the extension). The engine reads no
/// compressed files, so there is no double extension such as ".fits.gz". This is the one rule
/// for the name an image gets from its file (ImageSession::default_name) and for the names made
/// from an image's name ("M42_R", "M42_stars").
[[nodiscard]] QString name_without_extension(const QString& name);

/// The name of a file format as the program shows it: "FITS", "XISF", "TIFF", or "camera raw" in
/// the language of the program.
[[nodiscard]] QString format_text(FileFormat format);

/// The extensions of the image files this build reads, in lower case without the dot: FITS, XISF
/// and TIFF first, then the raw files of cameras.
[[nodiscard]] const QStringList& image_file_extensions();

/// The filter of a file dialog that chooses image files: those of image_file_extensions, or all
/// files.
[[nodiscard]] QString image_files_filter();

/// As image_files_filter, with text files (*.txt) beside the images.
[[nodiscard]] QString image_and_text_files_filter();

/// The sentence that tells that the samples of the file named were data numbers and were divided
/// by 65535 to 0 to 1 (starbench/data_numbers.h), with where to keep them as stored.
[[nodiscard]] QString data_number_notice_text(const QString& file_name,
                                              const DataNumberScaling& scaling);

/// The sentence that tells that the samples of the file named cannot be what the file declares
/// (ImplausibleSamples of starbench/image_io.h): how many, the bounds, the range of the samples,
/// and that the file may be damaged and should be written again.
[[nodiscard]] QString implausible_samples_text(const QString& file_name,
                                               const ImplausibleSamples& samples);

/// For a single-channel image whose file records the pattern of its colour filter array in a way
/// that its header alone does not give (the ColorFilterArray element of an XISF file, BAYERPAT of
/// a FITS file stored bottom up): BAYERPAT set to the pattern of the image as loaded, without
/// XBAYROFF and YBAYROFF. The header then names the pattern of the pixels as they are, as the
/// program's steps read it and as every file written of the image keeps it, and the steps that
/// move the pixels move it with them. Where the file's ColorFilterArray element names a pattern
/// that is no Bayer pattern known (and overrides any BAYERPAT of the header), BAYERPAT is set to
/// that element's pattern, without the offsets: the image has no pattern, as its file has none,
/// and is read as a mosaic of a pattern not known, as its file is. file is the description of
/// the file (inspect_image). Whether the header was changed.
bool name_cfa_pattern_as_loaded(Image& image, const ImageFileInfo& file);

/// An image read from a file: the document made from it, with its render and the render's
/// statistics.
struct LoadedImage {
    QString file_path;
    std::optional<std::string> identity;
    std::optional<std::string> digest;
    RenderedDocument opened;
    FileFormat format = FileFormat::fits;
    /// When the file says it was written (file_written); empty where it does not say.
    QString written;
    /// What opening changed in the samples, for the console and the status line: that they were
    /// data numbers and were divided by 65535 (starbench/data_numbers.h); empty otherwise.
    QString notice;
    /// That the file's samples cannot be what the file declares (implausible_samples_text), for
    /// the console and the status line; empty otherwise. The samples are as the file holds them.
    QString damage;
    /// What the file holds: a picture, or a Starbench project read with its layers or opened as
    /// its composite (problem says why).
    FileContents contents = FileContents::picture;
    /// For a project opened as its composite: why its layers were not read, with the process
    /// and parameter this build does not know.
    ProjectProblem problem = ProjectProblem::none;
    QString process;
    QString parameter;
    /// For a project read with its layers: whether another program changed its picture (see
    /// ProjectReading::composite_changed); the layers are as saved.
    bool composite_changed = false;
    bool xisf_compressed = false;
    /// The reader divided the stored samples by the data number full scale.
    bool data_numbers_scaled = false;
    /// The view settings the project keeps (ProjectViewSettings).
    ProjectViewSettings view;
    /// Which image of the file this is, counted from 0, its id (XISF; empty for none), and how
    /// many images the file holds.
    std::size_t image_index = 0;
    QString image_id;
    std::size_t image_count = 1;
    /// For the first image of a file that holds several (XISF units): every image of the file,
    /// with the problem of each that cannot be read; empty for a file of one image. Where the
    /// first image cannot be read, opened holds no document.
    std::vector<FileImage> images;
};

/// What load_in_background reads of a file.
struct OpenRequest {
    /// The image of the file, counted from 0 (LoadOptions::image).
    std::size_t image = 0;
    /// Whether a Starbench project opens as its composite, a picture, instead of with its
    /// layers.
    bool as_picture = false;
    /// Whether the image opens alone; otherwise the first image of a file of several lists the
    /// others (LoadedImage::images), which Open then opens as well.
    bool alone = false;
    /// A workspace can restore the scaling of an unchanged file independently of Settings.
    std::optional<bool> scale_data_numbers = {};
    /// The limit of the opened document's render cache (Document::set_render_cache_limit),
    /// set before its first render: the limit the image will have once it is open (the whole
    /// budget of render_cache_budget.h, since an image just opened comes first), so that the
    /// first render keeps the composites of a project's layers that the budget holds.
    std::size_t render_cache_limit = Document::default_render_cache_limit;
};

/// Reads the image file on a thread of pool, makes a document from it and measures the
/// statistics of its render (see make_rendered_document); calls done on the thread of receiver,
/// unless receiver is gone by then. With scale_data_numbers, floating-point samples stored as
/// data numbers are divided by 65535 to the range 0 to 1 first (scale_data_numbers of
/// starbench/data_numbers.h), and LoadedImage::notice says so. A Starbench project
/// (starbench/project_file.h) opens with its layers unless request.as_picture asks for its
/// composite, and as its composite where this build cannot read its layers (LoadedImage::
/// problem); its samples are never scaled. on_progress, if given, receives the share of the
/// file read (for a project: its layers read, then its first render) on receiver's thread.
void load_in_background(QThreadPool& pool, QObject* receiver, const QString& file_path,
                        std::function<void(Outcome<LoadedImage>)> done,
                        bool scale_data_numbers = true, OpenRequest request = {},
                        std::function<void(double)> on_progress = {});

/// The most images of one file that Open opens without asking: a file with more asks whether
/// to open all of them or only the first. Eight covers a unit of a colour image's channels (a
/// luminance, red, green and blue, and three narrowband channels) and its composite; a file
/// with more is more likely a set of frames, of which a window each is rarely meant and costs
/// the memory of every frame at once.
inline constexpr std::size_t images_opened_without_asking = 8;

/// The name of an image of a file that holds several: the file's name (name_without_extension)
/// with the image's id, or with its position counted from 1 where it has none, as "M42 (stars)"
/// or "M42 (image 2)".
[[nodiscard]] QString file_image_name(const QString& file_path, const FileImage& image);

/// The sentence for the console and the message of a project opened as its composite, as
/// LoadedImage says why; empty when its layers were read.
[[nodiscard]] QString unread_project_text(const LoadedImage& loaded);

/// A format offered by Save As: a file format with a sample format.
struct SaveFormat {
    /// The entry of the file dialog, such as "FITS, 32-bit floating point (*.fits *.fit)".
    QString filter;
    FileFormat format;
    SampleFormat samples;
    /// The extension added to a file name without one, such as "fits".
    QString extension;
    /// Whether the file is a Starbench project, XISF with the layers (starbench/project_file.h),
    /// rather than an image file that holds the composite.
    bool project = false;
    bool compress_xisf = false;
};

/// The formats this build can write.
[[nodiscard]] std::vector<SaveFormat> save_formats();

/// What Save As offers for an image: the file name and the format chosen at first.
struct SaveProposal {
    QString file_path;
    /// Index into the formats given.
    std::size_t format = 0;
};

/// What Save As proposes for an image with this file (empty for none) and name. With a file of
/// a format among formats: that file, in the first of formats of its file format, so that saving
/// over it keeps its name and format. With a file of another format: the file without its
/// extension, in the same folder, with the extension of the first of formats. Without a file:
/// the image's name with that extension ("M31 copy.fits"); the name is not cut at a dot, so
/// "NGC 7000.Ha" gets "NGC 7000.Ha.fits". Formats must not be empty. With layers (the image
/// has more than an image file holds, or its file is a project), the format proposed is the
/// project among formats, with an XISF file kept and any other file's name given its extension;
/// without layers, a project format is never the one proposed for a file of another kind.
[[nodiscard]] SaveProposal propose_save_file(const QString& file_path, const QString& name,
                                             const std::vector<SaveFormat>& formats,
                                             bool layers = false);

/// The folder the Open and Save dialogs start in: the folder of the image file opened or saved
/// last through them, kept in the settings for the next start. Empty, which leaves the choice to
/// the dialog, when none is kept or the folder is gone.
[[nodiscard]] QString remembered_file_folder(const QSettings& store);

/// Keeps the folder of this file for remembered_file_folder.
void remember_file_folder(QSettings& store, const QString& file_path);

/// The folder Add Files and Add Folder of a window that works on frames start in: the folder of
/// what was added through them in that window last, kept in the settings under
/// "frame_folders/<window>" for the next start. Empty, which leaves the choice to the dialog,
/// without settings, when none is kept or the folder is gone.
[[nodiscard]] QString remembered_frame_folder(const QSettings* store, const QString& window);

/// Keeps for remembered_frame_folder the folder a dialog of the window chose: the folder itself,
/// or the folder of the first file. Nothing without settings or choices.
void remember_frame_folder(QSettings* store, const QString& window, const QStringList& chosen);

/// A proposal of Save As for the dialog: one without a folder (an image that has no file) is
/// put into the remembered folder, so that the dialog opens where the user worked last.
[[nodiscard]] QString in_remembered_folder(const QSettings& store, const QString& proposal);

/// A file name chosen in the Save dialog, made to end in an extension of format: one it has
/// stays ("M31.fit" for FITS), one of another format is replaced ("M31.xisf" becomes "M31.fits"),
/// and without one the format's is added ("M31" and "NGC 7000.Ha" get ".fits").
[[nodiscard]] QString with_save_extension(const QString& file_path, const SaveFormat& format);

} // namespace starbench::app
