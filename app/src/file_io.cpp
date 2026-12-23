// SPDX-License-Identifier: GPL-3.0-or-later

#include "file_io.h"

#include "numbers.h"

#include <starbench/preprocessing_journal.h>
#include <starbench/world_coordinates.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>

#include <algorithm>
#include <any>
#include <chrono>
#include <cmath>
#include <exception>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <utility>

namespace starbench::app {

std::optional<std::string> file_identity(const std::filesystem::path& path) {
    return preprocessing::frame_identity(path);
}

std::string file_written(const std::filesystem::path& path) {
    try {
        return inspect_image_header(path).written;
    } catch (const std::exception&) {
        return {};
    }
}

std::filesystem::path to_path(const QString& file_name) {
#ifdef _WIN32
    return std::filesystem::path(file_name.toStdWString());
#else
    return std::filesystem::path(QFile::encodeName(file_name).toStdString());
#endif
}

QString to_qstring(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

namespace {

// The image file format the last suffix of a file name names, if any. Only the suffix goes to
// the engine, which has the table of extensions: it is ASCII when it names a format.
std::optional<FileFormat> format_of_suffix(const QString& name) {
    const QString suffix = QFileInfo(name).suffix();
    if (suffix.isEmpty()) {
        return std::nullopt;
    }
    return format_from_extension(
        std::filesystem::path((QStringLiteral("x.") + suffix).toStdU16String()));
}

} // namespace

QString name_without_extension(const QString& name) {
    const QFileInfo info(name);
    if (info.completeBaseName().isEmpty() || !format_of_suffix(name)) {
        return name;
    }
    return name.left(name.size() - info.suffix().size() - 1);
}

QString format_text(FileFormat format) {
    return format == FileFormat::raw
               ? QCoreApplication::translate("starbench::app::ImageFiles", "camera raw")
               : to_qstring(format_name(format));
}

const QStringList& image_file_extensions() {
    static const QStringList extensions = [] {
        QStringList all;
        for (const FileFormat format :
             {FileFormat::fits, FileFormat::xisf, FileFormat::tiff, FileFormat::raw}) {
            if (format != FileFormat::raw || format_readable(format)) {
                for (const std::string_view extension : format_extensions(format)) {
                    all << to_qstring(extension.substr(1));
                }
            }
        }
        return all;
    }();
    return extensions;
}

namespace {

QString image_patterns() {
    QStringList patterns;
    for (const QString& extension : image_file_extensions()) {
        patterns << QStringLiteral("*.") + extension;
    }
    return patterns.join(QLatin1Char(' '));
}

} // namespace

QString image_files_filter() {
    return QCoreApplication::translate("starbench::app::ImageFiles", "Images (%1);;All files (*)")
        .arg(image_patterns());
}

QString image_and_text_files_filter() {
    return QCoreApplication::translate("starbench::app::ImageFiles",
                                       "Images and texts (%1 *.txt);;All files (*)")
        .arg(image_patterns());
}

QString data_number_notice_text(const QString& file_name, const DataNumberScaling& scaling) {
    const double median = scaling.median;
    const QString median_text = std::abs(median) >= 100.0
                                    ? number_locale().toString(std::llround(median))
                                    : number_locale().toString(median, 'g', 4);
    return QCoreApplication::translate(
               "starbench::app::FileIo",
               "%1 stored its samples as data numbers (median %2); they were divided by 65535 "
               "to the range 0 to 1. Edit › Settings › Files keeps such samples as stored.")
        .arg(file_name, median_text);
}

QString implausible_samples_text(const QString& file_name, const ImplausibleSamples& samples) {
    const QLocale locale = number_locale();
    const auto figure = [&locale](double value) { return locale.toString(value, 'g', 4); };
    const double share = samples.total == 0 ? 0.0
                                            : 100.0 * static_cast<double>(samples.count) /
                                                  static_cast<double>(samples.total);
    return QCoreApplication::translate(
               "starbench::app::FileIo",
               "%1 may be damaged: %2 of %3 samples (%4 %) are infinite or lie far outside the "
               "bounds of the file (%5 to %6), and the samples range from %7 to %8. Write the "
               "file again; the samples are shown as the file holds them.")
        .arg(file_name, locale.toString(static_cast<qulonglong>(samples.count)),
             locale.toString(static_cast<qulonglong>(samples.total)), figure(share),
             figure(samples.bound_low), figure(samples.bound_high), figure(samples.lowest),
             figure(samples.highest));
}

namespace {

/// Whether the error stands for memory that ran out (read_project gives the cause with it).
bool out_of_memory(const ImageIoError& error) {
    try {
        std::rethrow_if_nested(error);
    } catch (const std::bad_alloc&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

} // namespace

void load_in_background(QThreadPool& pool, QObject* receiver, const QString& file_path,
                        std::function<void(Outcome<LoadedImage>)> done, bool scale_data_numbers,
                        OpenRequest request, std::function<void(double)> on_progress) {
    struct Loaded {
        std::optional<std::string> identity;
        std::optional<std::string> digest;
        RenderedDocument opened;
        FileFormat format;
        bool xisf_compressed = false;
        bool xisf_checksums = false;
        DataNumberScaling scaling;
        std::optional<ImplausibleSamples> implausible;
        FileContents contents = FileContents::picture;
        ProjectReading reading;
        std::string damage;
        std::string solution_note;
        std::string image_id;
        std::size_t image_count = 1;
        std::vector<FileImage> images;
        std::string written;
    };
    run_in_background<Loaded>(
        pool, receiver,
        [path = to_path(file_path), scale_data_numbers,
         request](const std::function<void(double)>& progress) {
            const auto start = std::chrono::steady_clock::now();
            Loaded loaded{};
            loaded.identity = file_identity(path);
            ExecutionContext reporting;
            reporting.progress = progress;
            if (request.image == 0 && is_project_file(path)) {
                loaded.format = FileFormat::xisf;
                loaded.contents = FileContents::project;
                std::exception_ptr damaged;
                if (request.as_picture) {
                    loaded.contents = FileContents::unread_project;
                } else {
                    // The layers, then their first render, which computes the adjustment layers.
                    try {
                        loaded.reading =
                            read_project(path, HistoryStorage::shared(), reporting.part(0.0, 0.7),
                                         SnapshotLoading::on_demand);
                    } catch (const ImageIoError& error) {
                        // Damaged layers: the picture may be sound. Without the memory for them
                        // the layers are no less whole, so that is a failure to open.
                        if (out_of_memory(error)) {
                            throw;
                        }
                        damaged = std::current_exception();
                        loaded.damage = error.what();
                    }
                }
                if (loaded.reading.document) {
                    auto document = std::make_shared<Document>(std::move(*loaded.reading.document));
                    loaded.reading.document.reset();
                    document->set_render_cache_limit(request.render_cache_limit);
                    Rendition rendition = render_document(*document, reporting.part(0.7, 1.0));
                    loaded.opened = RenderedDocument{std::move(document), std::move(rendition)};
                } else {
                    // Read the project's composite as a flat XISF image without scaling.
                    loaded.contents = FileContents::unread_project;
                    try {
                        // After a reading of the layers that stopped, the rest of the bar.
                        loaded.opened = make_rendered_document(load_image(
                            path, {}, reporting.part(request.as_picture ? 0.0 : 0.7, 1.0)));
                    } catch (const ImageIoError&) {
                        if (damaged) {
                            std::rethrow_exception(damaged);
                        }
                        throw;
                    }
                }
                const auto header = inspect_image_header(path);
                loaded.written = header.written;
                loaded.xisf_compressed = header.xisf_compressed;
                loaded.xisf_checksums = header.xisf_checksums;
            } else {
                if (request.image == 0 && !request.alone) {
                    // A file of several images opens each; the first may be one that cannot
                    // be read.
                    std::vector<FileImage> images = list_images(path);
                    if (images.size() > 1) {
                        loaded.images = std::move(images);
                        loaded.image_count = loaded.images.size();
                        if (!loaded.images.front().problem.empty()) {
                            loaded.format = format_from_extension(path).value_or(FileFormat::xisf);
                            return loaded;
                        }
                    }
                }
                const ImageFileInfo file = inspect_image(path, request.image);
                loaded.format = file.format;
                loaded.xisf_compressed = file.xisf_compressed;
                loaded.xisf_checksums = file.xisf_checksums;
                loaded.image_id = file.image_id;
                loaded.image_count = file.image_count;
                loaded.written = file.written;
                loaded.solution_note = file.solution_note;
                LoadOptions options;
                options.image = request.image;
                ExecutionContext reading;
                reading.progress = progress;
                reading.findings = [&loaded](const std::any& found) {
                    if (const auto* samples =
                            std::any_cast<std::shared_ptr<const ImplausibleSamples>>(&found)) {
                        loaded.implausible = **samples;
                    }
                };
                Image image = load_image(path, options, reading);
                name_cfa_pattern_as_loaded(image, file);
                if (request.scale_data_numbers.value_or(scale_data_numbers)) {
                    loaded.scaling = starbench::scale_data_numbers(image);
                }
                loaded.opened = make_rendered_document(std::move(image));
            }
            if (loaded.solution_note.empty()) {
                loaded.solution_note =
                    read_world_coordinates(loaded.opened.document->metadata()).note;
            }
            // Only an opened project can immediately be saved back to its original path.
            if (loaded.contents == FileContents::project && loaded.identity) {
                auto digest = preprocessing::frame_digest(path);
                if (file_identity(path) == loaded.identity)
                    loaded.digest = std::move(digest);
            }
            loaded.opened.rendition.seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            return loaded;
        },
        [file_path, request, done = std::move(done)](Outcome<Loaded> outcome) {
            if (auto* loaded = std::get_if<Loaded>(&outcome)) {
                QString notice;
                if (loaded->scaling.scaled()) {
                    notice =
                        data_number_notice_text(QFileInfo(file_path).fileName(), loaded->scaling);
                }
                LoadedImage image;
                image.file_path = file_path;
                image.identity = std::move(loaded->identity);
                image.digest = std::move(loaded->digest);
                image.opened = std::move(loaded->opened);
                image.format = loaded->format;
                image.xisf_compressed = loaded->xisf_compressed;
                image.xisf_checksums = loaded->xisf_checksums;
                image.data_numbers_scaled = loaded->scaling.scaled();
                image.written = to_qstring(loaded->written);
                image.notice = std::move(notice);
                if (loaded->implausible) {
                    image.damage = implausible_samples_text(QFileInfo(file_path).fileName(),
                                                            *loaded->implausible);
                }
                image.contents = loaded->contents;
                image.unread.problem = loaded->reading.problem;
                image.unread.process = to_qstring(loaded->reading.process);
                image.unread.parameter = to_qstring(loaded->reading.parameter);
                image.unread.damage = to_qstring(loaded->damage);
                image.unread.left_out = std::move(loaded->reading.left_out);
                image.unread.newer_format = loaded->reading.written_in_newer_format;
                image.solution_note = to_qstring(loaded->solution_note);
                image.composite_changed = loaded->reading.composite_changed;
                image.view = std::move(loaded->reading.view);
                image.image_index = request.image;
                image.image_id = to_qstring(loaded->image_id);
                image.image_count = loaded->image_count;
                image.images = std::move(loaded->images);
                done(std::move(image));
            } else {
                done(std::get<Failure>(outcome));
            }
        },
        std::move(on_progress));
}

QString file_image_name(const QString& file_path, const FileImage& image) {
    const QString base = name_without_extension(QFileInfo(file_path).fileName());
    return image.id.empty()
               ? QCoreApplication::translate("starbench::app::FileImages", "%1 (image %2)")
                     .arg(base)
                     .arg(image.index + 1)
               : QCoreApplication::translate("starbench::app::FileImages", "%1 (%2)")
                     .arg(base, to_qstring(image.id));
}

QString left_out_names(const UnreadParts& unread) {
    constexpr std::size_t most = 5;
    QStringList names;
    for (const LeftOutSnapshot& snapshot : unread.left_out) {
        if (static_cast<std::size_t>(names.size()) == most) {
            names << QStringLiteral("...");
            break;
        }
        names << to_qstring(snapshot.name);
    }
    return names.join(QStringLiteral(", "));
}

QString unread_project_text(const QString& file_path, const UnreadParts& unread) {
    const QString file = QFileInfo(file_path).fileName();
    if (!unread.damage.isEmpty()) {
        return QCoreApplication::translate(
                   "starbench::app::FileImages",
                   "The layers of the Starbench project %1 could not be read; its picture was "
                   "opened instead, as a flat picture. Saving over the file loses what might still "
                   "be recovered of the layers. The problem: %2")
            .arg(file, unread.damage);
    }
    switch (unread.problem) {
    case ProjectProblem::none:
        break;
    case ProjectProblem::newer_format:
        return QCoreApplication::translate(
                   "starbench::app::FileImages",
                   "%1 is a Starbench project written by a newer Starbench; it was opened as a "
                   "flat picture. Its layers are not kept if you save it here.")
            .arg(file);
    case ProjectProblem::unknown_process:
        return (unread.parameter.isEmpty()
                    ? QCoreApplication::translate(
                          "starbench::app::FileImages",
                          "%1 is a Starbench project with an adjustment layer of the process "
                          "\"%2\", which this Starbench does not have; it was opened as a flat "
                          "picture. Its layers are not kept if you save it here.")
                          .arg(file, unread.process)
                    : QCoreApplication::translate(
                          "starbench::app::FileImages",
                          "%1 is a Starbench project with an adjustment layer whose setting "
                          "\"%3\" of the process \"%2\" this Starbench does not know or "
                          "refuses; it was opened as a flat picture. Its layers are not kept if "
                          "you save it here.")
                          .arg(file, unread.process, unread.parameter));
    }
    QStringList texts;
    if (unread.newer_format) {
        texts << QCoreApplication::translate(
                     "starbench::app::FileImages",
                     "%1 was written by a newer Starbench. What this one does not know of it was "
                     "passed over, and is lost if you save the project here.")
                     .arg(file);
    }
    if (!unread.left_out.empty()) {
        texts << QCoreApplication::translate(
                     "starbench::app::FileImages",
                     "%1 has snapshots or variants with a process or setting that this Starbench "
                     "does not know: %2. They were left out, and are lost if you save the project "
                     "here.")
                     .arg(file, left_out_names(unread));
    }
    return texts.join(QLatin1Char(' '));
}

std::vector<SaveFormat> save_formats() {
    // The context of the translations is written out in each call, where lupdate reads it.
    std::vector<SaveFormat> all{
        {QCoreApplication::translate("starbench::app::SaveFormats",
                                     "FITS, 32-bit floating point (*.fits *.fit *.fts)"),
         FileFormat::fits, SampleFormat::float32, QStringLiteral("fits")},
        {QCoreApplication::translate("starbench::app::SaveFormats",
                                     "FITS, 16-bit integer (*.fits *.fit *.fts)"),
         FileFormat::fits, SampleFormat::uint16, QStringLiteral("fits")},
        {QCoreApplication::translate("starbench::app::SaveFormats",
                                     "XISF, 32-bit floating point (*.xisf)"),
         FileFormat::xisf, SampleFormat::float32, QStringLiteral("xisf")},
        {QCoreApplication::translate("starbench::app::SaveFormats",
                                     "XISF, 16-bit integer (*.xisf)"),
         FileFormat::xisf, SampleFormat::uint16, QStringLiteral("xisf")},
        {QCoreApplication::translate("starbench::app::SaveFormats",
                                     "XISF with layers (Starbench project) (*.xisf)"),
         FileFormat::xisf, SampleFormat::float32, QStringLiteral("xisf"), true},
        {QCoreApplication::translate("starbench::app::SaveFormats",
                                     "TIFF, 16-bit integer (*.tif *.tiff)"),
         FileFormat::tiff, SampleFormat::uint16, QStringLiteral("tif")},
        {QCoreApplication::translate("starbench::app::SaveFormats",
                                     "TIFF, 32-bit floating point (*.tif *.tiff)"),
         FileFormat::tiff, SampleFormat::float32, QStringLiteral("tif")},
    };
    std::vector<SaveFormat> available;
    for (SaveFormat& format : all) {
        if (format_available(format.format)) {
            available.push_back(std::move(format));
        }
    }
    return available;
}

SaveProposal propose_save_file(const QString& file_path, const QString& name,
                               const std::vector<SaveFormat>& formats, bool layers) {
    const auto project = std::find_if(formats.begin(), formats.end(),
                                      [](const SaveFormat& format) { return format.project; });
    if (layers && project != formats.end()) {
        const auto index = static_cast<std::size_t>(project - formats.begin());
        if (file_path.isEmpty()) {
            return {name + QLatin1Char('.') + project->extension, index};
        }
        return {with_save_extension(file_path, *project), index};
    }
    const auto with_first = [&](const QString& base) {
        return base + QLatin1Char('.') + formats.front().extension;
    };
    if (file_path.isEmpty()) {
        return {with_first(name), 0};
    }
    if (const auto format = format_of_suffix(file_path)) {
        for (std::size_t i = 0; i < formats.size(); ++i) {
            if (formats[i].format == *format && !formats[i].project) {
                return {file_path, i};
            }
        }
    }
    const QFileInfo info(file_path);
    return {info.dir().filePath(with_first(name_without_extension(info.fileName()))), 0};
}

QString with_save_extension(const QString& file_path, const SaveFormat& format) {
    const auto named = format_of_suffix(file_path);
    if (named == format.format) {
        return file_path;
    }
    // The extension of another format goes: the file would hold one format under the name of
    // another.
    const QString base = named ? name_without_extension(file_path) : file_path;
    return base + QLatin1Char('.') + format.extension;
}

namespace {

const QString file_folder_key = QStringLiteral("files/folder");

} // namespace

QString remembered_file_folder(const QSettings& store) {
    const QString folder = store.value(file_folder_key).toString();
    return !folder.isEmpty() && QFileInfo(folder).isDir() ? folder : QString();
}

void remember_file_folder(QSettings& store, const QString& file_path) {
    if (file_path.isEmpty()) {
        return;
    }
    store.setValue(file_folder_key, QFileInfo(file_path).absolutePath());
}

QString remembered_frame_folder(const QSettings* store, const QString& window) {
    if (store == nullptr) {
        return {};
    }
    const QString folder = store->value(QStringLiteral("frame_folders/") + window).toString();
    return !folder.isEmpty() && QFileInfo(folder).isDir() ? folder : QString();
}

void remember_frame_folder(QSettings* store, const QString& window, const QStringList& chosen) {
    if (store == nullptr || chosen.isEmpty() || chosen.first().isEmpty()) {
        return;
    }
    const QFileInfo first(chosen.first());
    store->setValue(QStringLiteral("frame_folders/") + window,
                    first.isDir() ? first.absoluteFilePath() : first.absolutePath());
}

QString in_remembered_folder(const QSettings& store, const QString& proposal) {
    const QString folder = remembered_file_folder(store);
    if (folder.isEmpty() || QFileInfo(proposal).isAbsolute()) {
        return proposal;
    }
    return QDir(folder).filePath(proposal);
}

} // namespace starbench::app
