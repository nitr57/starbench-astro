// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/publication.h>
#include <starbench/sample_range.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// Image file formats. raw stands for the raw files of cameras (DNG, CR2, CR3, NEF, ARW, RAF and
/// others), which are only read: one channel with the mosaic of the sensor, as a camera for
/// astronomy writes it to a FITS file. Their samples are the numbers of the camera divided by
/// 65535, so that a camera of 14 bits reaches a quarter of the range; the black level is kept.
enum class FileFormat { fits, xisf, tiff, raw };

/// Sample formats as stored in a file.
///
/// Saving supports uint8, uint16, uint32 and float32. The others can occur when loading.
enum class SampleFormat {
    uint8,
    int8,
    uint16,
    int16,
    uint32,
    int32,
    uint64,
    int64,
    float32,
    float64,
};

/// Order of the rows in a file.
enum class RowOrder { top_down, bottom_up };

/// Display name of a file format, such as "FITS".
[[nodiscard]] std::string_view format_name(FileFormat format) noexcept;

/// Short name of a sample format, such as "u16" or "f32".
[[nodiscard]] std::string_view sample_format_name(SampleFormat format) noexcept;

/// Whether this build can read and write the format (never true for raw).
[[nodiscard]] bool format_available(FileFormat format) noexcept;

/// Whether this build can read the format.
[[nodiscard]] bool format_readable(FileFormat format) noexcept;

/// Whether files of the format are ever written: every format but raw, in any build.
[[nodiscard]] bool format_writable(FileFormat format) noexcept;

/// Whether the format holds the header keywords of an image that is saved: FITS and XISF. The
/// results of frames, which need them, are written in these two only.
[[nodiscard]] bool format_keeps_header(FileFormat format) noexcept;

/// The file name extensions of a format, in lower case with the dot, the preferred one first.
[[nodiscard]] std::span<const std::string_view> format_extensions(FileFormat format);

/// The compressions of XISF data blocks this build reads, by their names in the format ("zlib",
/// "lz4", "lz4hc", "zstd", with any number of subblocks and with or without byte shuffling);
/// none without XISF.
[[nodiscard]] std::vector<std::string_view> xisf_compressions();

/// File format belonging to the extension of a path (case-insensitive), if any.
[[nodiscard]] std::optional<FileFormat> format_from_extension(const std::filesystem::path& path);

struct LoadOptions {
    /// Row order assumed for files that do not record it (FITS files without ROWORDER keyword).
    RowOrder default_row_order = RowOrder::top_down;

    /// Which image of a file that holds several (an XISF unit with several Image elements, a raw
    /// file with a series of exposures; see list_images): its index, counted from 0 in file order.
    /// FITS and TIFF files hold one.
    std::size_t image = 0;
};

struct SaveOptions {
    /// File format; taken from the file name extension when not set.
    std::optional<FileFormat> format;

    /// Stored sample format. Integer formats map 0..1 to the full range of the integer type,
    /// rounding to the nearest value and clamping values outside 0..1; NaN is stored as 0.
    SampleFormat sample_format = SampleFormat::float32;

    /// Whether a file at the path is replaced. When false, saving fails if a file is there when
    /// the written file takes its name, also one that appeared while it was written; the name is
    /// taken in one step no other writer can come between (an exclusive rename or a hard link),
    /// and saving fails on a file system that offers neither.
    bool replace_existing = true;
    /// Whether the SHA-256 digest of the written file (as preprocessing::frame_digest gives it)
    /// is taken before before_publish is called (SaveResult::digest); its reading has its share
    /// of the progress.
    bool digest = false;
    /// Called on the closed temporary file. Throw to keep the destination unchanged.
    BeforePublish before_publish = {};
    /// Lossless compression with byte shuffling for XISF, after sample conversion.
    bool compress_xisf = false;
    /// Whether the data blocks of an XISF file (the samples, the ICC profile, the weights) carry a
    /// SHA-256 checksum of the bytes as stored (XISF 1.0, 10.5), which reading verifies.
    bool checksum_xisf = false;
};

/// A property of an XISF image (XISF 1.0, sections 8.4 and 11.1), as the file's header gives it.
struct FileProperty {
    /// The identifier, such as "Instrument:ExposureTime".
    std::string id;
    /// The type name, such as "Float64" or "String".
    std::string type;
    /// The value as the header writes it: the value attribute of a scalar, or the text of a
    /// String; empty for a value held in a data block (vectors, matrices, long texts), which is
    /// not read.
    std::string value;
    std::string comment;

    friend bool operator==(const FileProperty&, const FileProperty&) = default;
};

/// What a file holds beside the image that is read from it. load_image leaves it out, so saving
/// an image over such a file loses it.
enum class LeftOutKind {
    /// Further images: Image elements of an XISF file, HDUs with an image of a FITS file, pages of
    /// a TIFF file.
    images,
    /// Tables of a FITS file (TABLE and BINTABLE extensions).
    tables,
    /// Extensions of a FITS file that are neither an image nor a table.
    extensions,
    /// Header keywords of the primary HDU of a FITS file whose image is in an extension.
    primary_keywords,
    /// The astrometric solution of a FITS file stored bottom up that cannot be read, and so not
    /// turned with the rows (reverse_world_coordinate_rows).
    solution,
    /// The layers of a Starbench project.
    layers,
    /// Reduced copies of the image: pages of a TIFF file marked as such, the thumbnail of an XISF
    /// image.
    previews,
    /// Further channels of a TIFF image (ExtraSamples), such as alpha.
    channels,
    /// Properties of an XISF image that no header keyword or weight was read from.
    properties,
    /// The id, resolution, orientation and bounds of an XISF image, the last two only where they
    /// are not the default (0, and 0 to 1).
    id,
    resolution,
    orientation,
    bounds,
};

struct LeftOut {
    LeftOutKind kind = LeftOutKind::images;
    std::size_t count = 1;

    friend bool operator==(const LeftOut&, const LeftOut&) = default;
};

/// Description of an image file, read without reading the pixels.
struct ImageFileInfo {
    FileFormat format = FileFormat::fits;
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    SampleFormat sample_format = SampleFormat::float32;
    ImageMetadata metadata;
    /// The order of the rows as the file records it: ROWORDER of a FITS file, top_down for XISF
    /// (whose rows always start at the top). Empty for a FITS file without ROWORDER, which is
    /// loaded with LoadOptions::default_row_order.
    std::optional<RowOrder> row_order;
    /// The pattern attribute of the ColorFilterArray element of an XISF image (XISF 1.0,
    /// section 11.5), such as "RGGB", when the element declares a pattern of 2 x 2; empty
    /// otherwise (FITS files record theirs as the keyword BAYERPAT, kept with the metadata).
    std::string cfa_pattern;
    /// Which image of the file this describes (LoadOptions::image), and how many the file holds:
    /// the Image elements of an XISF file, the exposures of a raw file with a series, the image
    /// HDUs of a FITS file and the full-size pages of a TIFF file. Of FITS and TIFF files only
    /// the first image can be read, so list_images names one.
    std::size_t image_index = 0;
    std::size_t image_count = 1;
    /// The id attribute of an XISF image (XISF 1.0, section 11.5.2); empty without one.
    std::string image_id;
    /// The properties of an XISF image; empty for FITS and TIFF.
    std::vector<FileProperty> properties;
    /// Whether the file is a Starbench project, XISF with the layers of a document
    /// (starbench/project_file.h), of which this is the composite.
    bool project = false;
    /// When the file was written, as the file says it: the value of DATE in the header of the
    /// image of a FITS file (FITS Standard 4.0, 4.4.2.1; UTC, "2026-12-19T10:17:47", in files
    /// of before 2000 also "dd/mm/yy"), or the value of the property XISF:CreationTime of the
    /// metadata of an XISF file ("2026-12-19T10:17:47Z"). The text is not checked. Empty where
    /// the file does not say: a FITS file without DATE, an XISF file without the property, a
    /// TIFF file. It is a fact about the file, so the metadata of the image does not hold it
    /// (starbench/header_keywords.h, written_by_writers), and a save writes the time anew.
    std::string written;
    /// Bytes of decoded sensor samples, including masked pixels. Zero for other formats.
    std::uint64_t raw_bytes = 0;
    /// Whether the XISF image data block (the composite for a project) is compressed.
    bool xisf_compressed = false;
    /// Whether that data block carries a checksum.
    bool xisf_checksums = false;
    /// What the file holds beside this image and its metadata, in the order of LeftOutKind, each
    /// kind once; empty for the files Starbench writes, projects apart, and for raw files, which
    /// are never replaced.
    std::vector<LeftOut> left_out;
    /// For a FITS file stored bottom up: the distortion terms its solution was read without, as
    /// WorldCoordinatesReading::note names them; empty for none. Its keywords no longer tell,
    /// since the solution is written anew with the rows reversed (reverse_world_coordinate_rows).
    std::string solution_note;
};

/// One image of a file, as list_images names it.
struct FileImage {
    /// Its index (LoadOptions::image), counted from 0 in file order.
    std::size_t index = 0;
    /// The id attribute of an XISF image; empty without one.
    std::string id;
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    SampleFormat sample_format = SampleFormat::float32;
    /// Why the image cannot be read, such as "complex samples (Complex32) are not supported";
    /// empty for an image that can be read (then the size and sample format are given).
    std::string problem;
};

/// Error while reading or writing an image file. The message names the file and the problem.
class ImageIoError : public std::runtime_error {
  public:
    ImageIoError(const std::filesystem::path& file, std::string_view problem);
};

/// Floating-point samples of an XISF image that cannot be what the file declares (load_image):
/// infinite ones, and finite ones that lie more than implausible_sample_widths times the width of
/// the image's bounds (the bounds attribute, XISF 1.0, section 11.5) below or above them. No
/// honest overshoot and no unscaled data of up to 32 bits come near that, while the bytes of
/// samples read from the wrong place (a data block that begins elsewhere than its header says)
/// give such values for about a third of them. Samples without a value (NaN) do not count: they
/// mark pixels without a value, which calibrated frames hold where the flat was too low. Each
/// sample is compared as the file stores it (a Float64 sample before it becomes the image's
/// float), and an infinite one counts also where the bounds are so wide that no finite number
/// lies beyond them.
struct ImplausibleSamples {
    /// The samples that count, and all samples of the image.
    std::size_t count = 0;
    std::size_t total = 0;
    /// The lowest and the highest sample with a value, infinite ones included.
    double lowest = 0.0;
    double highest = 0.0;
    /// The bounds the image declares; 0 and 1 where it declares none that can be read (the
    /// specification asks every floating-point image for them).
    double bound_low = 0.0;
    double bound_high = 1.0;
};

/// The widths of the bounds beyond them from which a finite sample counts as implausible: 2^32.
inline constexpr double implausible_sample_widths = 4294967296.0;

/// The caution of a file whose samples cannot be what it declares, in English: file (its path or
/// name), the count and share of the implausible samples, the bounds, the range of the samples,
/// and that the file may be damaged and should be written again.
[[nodiscard]] std::string implausible_samples_caution(std::string_view file,
                                                      const ImplausibleSamples& samples);

/// Loads an image. The format is recognised from the file content, not from the name, except
/// for a file whose extension is that of a raw file (format_extensions): most raw files of cameras
/// begin like TIFF files, so that it is read as a raw file if it has the content of a TIFF file,
/// or begins like none of the formats.
///
/// Integer samples are scaled to 0..1 by the range of the stored integer type (8-bit by 255,
/// 16-bit by 65535, 32-bit by 4294967295, 64-bit by 2^64 - 1); floating-point samples are taken
/// as they are. Where an XISF image holds floating-point samples that cannot be what the file
/// declares (ImplausibleSamples, counted in the pass that reads the samples), the image is loaded
/// as it is and context hears it once: a caution (implausible_samples_caution with the path) and
/// findings, a std::shared_ptr<const ImplausibleSamples>. Throws ImageIoError.
[[nodiscard]] Image load_image(const std::filesystem::path& path, const LoadOptions& options = {},
                               const ExecutionContext& context = {});

/// What save_image wrote.
struct SaveResult {
    /// The samples outside 0 to 1 that an integer sample format limited (SaveOptions::
    /// sample_format), counted in the pass that converts them; empty for float32.
    SampleRangeCount limited;
    /// The digest of the file (SaveOptions::digest); empty if not asked for or where the written
    /// file could not be read back.
    std::optional<std::string> digest;
};

/// load_image for an image that is worked on or saved without its file: a single-channel image
/// names the colour pattern of its pixels in its header (name_cfa_pattern_as_loaded). Do not
/// give read_cfa_pattern the description of the file for such an image: the row order would be
/// applied twice. Throws ImageIoError.
[[nodiscard]] Image load_image_with_pattern(const std::filesystem::path& path,
                                            const LoadOptions& options = {},
                                            const ExecutionContext& context = {});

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

/// The same for the header alone of an image of that many channels and rows as loaded, or of the
/// part of it that begins at column x and row y: metadata is the header as the file gives it. Of
/// a part, an element's pattern that is no Bayer pattern known is not moved.
bool name_cfa_pattern_as_loaded(ImageMetadata& metadata, std::size_t channels, std::size_t height,
                                const ImageFileInfo& file, std::size_t x = 0, std::size_t y = 0);

/// A part of an image that a file format does not hold as the image has it.
enum class LostPart {
    /// Not written at all: the header keywords, the astrometric solution and the channel weights
    /// among them, the display function (one that is not the identity), the ICC profile.
    keywords,
    solution,
    weights,
    display_function,
    icc_profile,
    /// Cut to what a FITS record has room for: values and comments of keywords.
    cut_values,
    cut_comments,
    /// Held by no format: keywords whose name is not valid are not written, numbers that are not
    /// finite are written without a value, other characters than printable ASCII as '?'.
    invalid_names,
    numbers,
    characters,
};

struct FormatLoss {
    LostPart part = LostPart::keywords;
    /// How many keywords it concerns; 1 for a part that is there once.
    std::size_t count = 1;
    /// The names of the keywords, for the parts from cut_values on.
    std::vector<std::string> names;
    /// The formats this build writes that hold the part; empty where none does.
    std::vector<FileFormat> kept_by;

    friend bool operator==(const FormatLoss&, const FormatLoss&) = default;
};

/// What saving the image in the format loses of its metadata, in the order of LostPart; empty
/// when the format holds all of it. The samples are not looked at (SaveResult::limited).
[[nodiscard]] std::vector<FormatLoss> format_losses(const Image& image, FileFormat format);

/// The losses as English sentences, each with the formats that hold the part or what to do.
[[nodiscard]] std::vector<std::string> format_loss_notes(FileFormat format,
                                                         std::span<const FormatLoss> losses);

/// What a file that is to be replaced holds beside its image (ImageFileInfo::left_out); empty
/// for a path without a file or with one that cannot be read as an image.
[[nodiscard]] std::vector<LeftOut> held_beside_image(const std::filesystem::path& path);

/// The parts as an English list, such as "2 tables, a preview and 3 properties".
[[nodiscard]] std::string left_out_list(std::span<const LeftOut> parts);

/// The notes of a save, to be asked for before it (it looks at the file that is replaced) and
/// shown after it: format_loss_notes for the format, and a sentence on what the replaced file
/// held beside its image. Each begins with the name of the file. Empty when nothing is lost.
[[nodiscard]] std::vector<std::string> saving_notes(const Image& image,
                                                    const std::filesystem::path& path,
                                                    const SaveOptions& options = {});

/// For programs that replace a file without asking: throws ImageIoError if the file at the path
/// holds several images, or tables beside its image, which one image would replace, or if it is a
/// Starbench project, unless projects is false (held_beside_image names its layers). The message
/// says so and asks for another name. A recognised file whose contents cannot be checked is
/// refused too. A missing file or one with no recognised image format passes.
void check_replaces_one_image(const std::filesystem::path& path, bool projects = true);

/// Saves an image. The file is written under a temporary name in the target directory and renamed
/// over the target at the end, so that a failed save leaves an existing file untouched. Where an
/// integer sample format limited samples (SaveResult::limited), the file is written all the same
/// and context hears it once: a caution (stored_range_caution, starbench/sample_range.h) and
/// findings, a std::shared_ptr<const SampleRangeFindings> of Kind::stored. Throws ImageIoError.
SaveResult save_image(const Image& image, const std::filesystem::path& path,
                      const SaveOptions& options = {}, const ExecutionContext& context = {});

/// Reads format, dimensions, stored sample format and header keywords of an image of a file
/// (LoadOptions::image; 0, the first, by default) without reading the pixels. Throws
/// ImageIoError, also for an index the file has no image at.
[[nodiscard]] ImageFileInfo inspect_image(const std::filesystem::path& path, std::size_t image = 0);

/// What inspect_image reads, without the ICC profile (metadata.icc_profile stays empty), from the
/// header alone: for listing the headers of many files. No data block of an XISF file is read,
/// so that properties attached to it or compressed in its header (a stacked image can carry many
/// megabytes of them) are neither read nor decoded. Throws ImageIoError.
[[nodiscard]] ImageFileInfo inspect_image_header(const std::filesystem::path& path,
                                                 std::size_t image = 0);

/// The images of a file that can be read, in file order: one for FITS and TIFF, every Image element
/// of an XISF unit (XISF 1.0, section 5.2). An image that cannot be read (complex samples, a data
/// block in another file) is listed with its problem; the others stay readable. A Starbench project
/// file holds one image, its composite (starbench/project_file.h). Throws ImageIoError if the
/// file cannot be read at all.
[[nodiscard]] std::vector<FileImage> list_images(const std::filesystem::path& path);

/// The index of the image of a file that text names: the image whose id is the text, or else
/// the index the text gives as a plain decimal number (counted from 0). Nothing if no image is
/// named so; images that cannot be read count, so that their problem can be told.
[[nodiscard]] std::optional<std::size_t> find_image(const std::vector<FileImage>& images,
                                                    std::string_view text);

namespace detail {
class RowAccess;
} // namespace detail

/// Reads ranges of rows of an image file, so that a program can work through many large files a
/// strip of rows at a time instead of holding whole images.
///
/// The rows are those of load_image with the same options, top row first, with every sample
/// converted exactly as load_image converts it: a range read here equals the same rows of the
/// loaded image bit for bit. Rows are read where they lie in the file, without reading the other
/// rows, for FITS files (whose image arrays are never compressed) and for XISF files whose image
/// data are attached to the file without compression. For any other file (compressed or inline
/// XISF data, TIFF) direct() is false and every read decodes the whole image and copies the rows:
/// correct, but as slow as load_image and with its memory. Callers that read such a file many
/// times decode it once themselves.
///
/// The header is read when the reader is made; each read opens the file anew, so one reader may
/// be used by several threads at once. A file that changed meanwhile can make a read fail with
/// ImageIoError.
class ImageRowReader {
  public:
    /// Opens a file: reads its description (as inspect_image does) and prepares the access to its
    /// rows. Throws ImageIoError.
    explicit ImageRowReader(std::filesystem::path path, const LoadOptions& options = {});
    ImageRowReader(ImageRowReader&& other) noexcept;
    ImageRowReader& operator=(ImageRowReader&& other) noexcept;
    ImageRowReader(const ImageRowReader&) = delete;
    ImageRowReader& operator=(const ImageRowReader&) = delete;
    ~ImageRowReader();

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    /// Format, size, stored sample format and header keywords of the file.
    [[nodiscard]] const ImageFileInfo& info() const noexcept { return info_; }

    /// Whether rows are read from the file without decoding the whole image.
    [[nodiscard]] bool direct() const noexcept { return access_ != nullptr; }

    /// Reads the rows first_row to first_row + row_count - 1 of every channel into out, which must
    /// hold channels x row_count x width samples: channel after channel, each row_count rows of
    /// width samples, as in Image. Throws std::out_of_range if the rows are not inside the image,
    /// std::invalid_argument if out has another size, and ImageIoError if the file cannot be read
    /// or no longer holds the image it held when the reader was made.
    void read_rows(std::size_t first_row, std::size_t row_count, std::span<float> out) const;

    /// The same rows as an image of width x row_count pixels with the file's metadata.
    [[nodiscard]] Image read_rows(std::size_t first_row, std::size_t row_count) const;

  private:
    friend struct FrameIO;
    ImageRowReader(std::filesystem::path key, ImageFileInfo info,
                   std::unique_ptr<detail::RowAccess> access);
    std::filesystem::path path_;
    LoadOptions options_;
    ImageFileInfo info_;
    std::unique_ptr<detail::RowAccess> access_;
};

} // namespace starbench
