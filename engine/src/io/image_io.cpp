// SPDX-License-Identifier: GPL-3.0-or-later

#include "starbench/image_io.h"

#include "io/binary_file.h"
#include "io/fits_format.h"
#include "io/format.h"
#include "io/raw_format.h"
#include "io/save_progress.h"
#include "io/tiff_format.h"
#include "io/xisf_format.h"
#include "process/sample_range_text.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <memory>
#include <new>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#endif

#if !defined(STARBENCH_WITH_XISF) || !defined(STARBENCH_WITH_TIFF) || !defined(STARBENCH_WITH_RAW)
#error "The build must define STARBENCH_WITH_XISF, _TIFF and _RAW to 0 or 1."
#endif

namespace starbench {

namespace {

// --- Format table ---------------------------------------------------------------------------

bool starts_with(std::span<const std::byte> head, std::string_view prefix) {
    if (head.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (head[i] != static_cast<std::byte>(prefix[i])) {
            return false;
        }
    }
    return true;
}

// XISF 1.0 specification, section "Monolithic XISF file": the file starts with "XISF0100".
bool is_xisf_signature(std::span<const std::byte> head) { return starts_with(head, "XISF0100"); }

// TIFF 6.0 specification, section 2 "Image File Header": byte order "II" or "MM" followed by 42;
// BigTIFF uses 43 in the same place.
bool is_tiff_signature(std::span<const std::byte> head) {
    using namespace std::string_view_literals;
    return starts_with(head, "II\x2A\x00"sv) || starts_with(head, "MM\x00\x2A"sv) ||
           starts_with(head, "II\x2B\x00"sv) || starts_with(head, "MM\x00\x2B"sv);
}

// The raw files that tell themselves apart by their first bytes: Canon CR2 (a TIFF file with "CR"
// at byte 8), CR3 (an ISO media file of the brand "crx ") and CRW, Fujifilm RAF, Olympus ORF and
// Panasonic RW2. The others (DNG, NEF, ARW, PEF and more) begin like any TIFF file, and only
// their name tells them from one (detect_format).
bool is_raw_signature(std::span<const std::byte> head) {
    using namespace std::string_view_literals;
    const auto holds = [&](std::size_t at, std::string_view text) {
        return head.size() > at && starts_with(head.subspan(at), text);
    };
    // CR2: a TIFF file whose first directory begins at 16, after "CR" and the major version 2. A
    // TIFF file of another kind can hold pixels of these two letters there.
    return starts_with(head, "II\x2A\x00\x10\x00\x00\x00\x43\x52\x02"sv) ||
           holds(4, "ftypcrx "sv) || holds(6, "HEAPCCDR"sv) ||
           starts_with(head, "FUJIFILMCCD-RAW"sv) || starts_with(head, "IIRO"sv) ||
           starts_with(head, "IIRS"sv) || starts_with(head, "MMOR"sv) ||
           starts_with(head, "IIU\x00"sv);
}

// FITS and TIFF files hold one image: their handlers get index 0 only (FormatHandler::list).
// Their samples are not checked against what the file declares (FormatHandler::read): FITS and
// TIFF declare no bounds of floating-point samples.
Image read_fits_image(const std::filesystem::path& path, const LoadOptions& options,
                      std::optional<ImplausibleSamples>& /*implausible*/,
                      const ExecutionContext& context) {
    return detail::read_fits(path, options, context);
}

ImageFileInfo inspect_fits_image(const std::filesystem::path& path, std::size_t /*image*/) {
    return detail::inspect_fits(path);
}

#if STARBENCH_WITH_TIFF
Image read_tiff_image(const std::filesystem::path& path, const LoadOptions& options,
                      std::optional<ImplausibleSamples>& /*implausible*/,
                      const ExecutionContext& context) {
    return detail::read_tiff(path, options, context);
}

ImageFileInfo inspect_tiff_image(const std::filesystem::path& path, std::size_t /*image*/) {
    return detail::inspect_tiff(path);
}
#endif

#if STARBENCH_WITH_RAW
Image read_raw_image(const std::filesystem::path& path, const LoadOptions& options,
                     std::optional<ImplausibleSamples>& /*implausible*/,
                     const ExecutionContext& context) {
    return detail::read_raw(path, options.image, context);
}
#endif

constexpr std::array<std::string_view, 3> fits_extensions{".fits", ".fit", ".fts"};
constexpr std::array<std::string_view, 1> xisf_extensions{".xisf"};
constexpr std::array<std::string_view, 2> tiff_extensions{".tif", ".tiff"};
constexpr std::array<std::string_view, 17> raw_extensions{
    ".dng", ".cr2", ".cr3", ".crw", ".nef", ".nrw", ".arw", ".sr2", ".raf",
    ".orf", ".rw2", ".rwl", ".pef", ".srw", ".3fr", ".iiq", ".erf"};

const std::array<detail::FormatHandler, 4> format_table{{
    {FileFormat::fits, "FITS", fits_extensions, &detail::is_fits_signature, &inspect_fits_image,
     &read_fits_image, &detail::write_fits, &detail::open_fits_rows, nullptr, nullptr},
#if STARBENCH_WITH_XISF
    {FileFormat::xisf, "XISF", xisf_extensions, &is_xisf_signature, &detail::inspect_xisf,
     &detail::read_xisf, &detail::write_xisf, &detail::open_xisf_rows, &detail::inspect_xisf_header,
     &detail::list_xisf},
#else
    {FileFormat::xisf, "XISF", xisf_extensions, &is_xisf_signature, nullptr, nullptr, nullptr,
     nullptr, nullptr, nullptr},
#endif
// TIFF files are always decoded whole.
#if STARBENCH_WITH_TIFF
    {FileFormat::tiff, "TIFF", tiff_extensions, &is_tiff_signature, &inspect_tiff_image,
     &read_tiff_image, &detail::write_tiff, nullptr, nullptr, nullptr},
#else
    {FileFormat::tiff, "TIFF", tiff_extensions, &is_tiff_signature, nullptr, nullptr, nullptr,
     nullptr, nullptr, nullptr},
#endif
// Raw files are only read, never written, and always decoded whole.
#if STARBENCH_WITH_RAW
    {FileFormat::raw, "camera raw", raw_extensions, &is_raw_signature, &detail::inspect_raw,
     &read_raw_image, nullptr, nullptr, nullptr, &detail::list_raw},
#else
    {FileFormat::raw, "camera raw", raw_extensions, &is_raw_signature, nullptr, nullptr, nullptr,
     nullptr, nullptr, nullptr},
#endif
}};

const detail::FormatHandler& handler_for(FileFormat format) {
    for (const auto& handler : format_table) {
        if (handler.format == format) {
            return handler;
        }
    }
    throw std::logic_error("file format missing from the format table");
}

std::string not_built_in(const detail::FormatHandler& handler) {
    return "this program was built without " + std::string(handler.name) + " support";
}

// --- Errors -----------------------------------------------------------------------------------

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    std::string result;
    result.reserve(text.size());
    for (const char8_t c : text) {
        result.push_back(static_cast<char>(c));
    }
    return result;
}

// Keeps error messages on one line, whatever a library or the system put into them.
std::string single_line(std::string_view text) {
    std::string result(text);
    std::replace_if(
        result.begin(), result.end(), [](char c) { return c == '\n' || c == '\r' || c == '\t'; },
        ' ');
    const auto end = result.find_last_not_of(' ');
    result.erase(end == std::string::npos ? 0 : end + 1);
    return result;
}

// Runs function and converts every exception it throws but a cancellation into ImageIoError naming
// path.
template <typename Function>
auto with_file_context(const std::filesystem::path& path,
                       Function&& function) -> decltype(function()) {
    try {
        return function();
    } catch (const ImageIoError&) {
        throw;
    } catch (const ProcessCancelled&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw ImageIoError(path, "not enough memory");
    } catch (const std::exception& error) {
        throw ImageIoError(path, error.what());
    } catch (...) {
        throw ImageIoError(path, "unknown error");
    }
}

// --- Detection and temporary files ------------------------------------------------------------

const detail::FormatHandler* recognised_format(const std::filesystem::path& path) {
    detail::InputFile file(path);
    std::array<std::byte, detail::signature_size> buffer{};
    const auto count =
        static_cast<std::size_t>(std::min<std::uint64_t>(file.size(), buffer.size()));
    const auto head = std::span<std::byte>(buffer).first(count);
    file.read_at(0, head);
    const detail::FormatHandler& raw = handler_for(FileFormat::raw);
    if (raw.matches_signature(head)) {
        return &raw;
    }
    // A file named as a raw file that begins like a TIFF file, or like none of the formats, is
    // one: LibRaw tells whether it can read it. A TIFF file developed from a raw file names the
    // camera as well, so that only the name tells the two apart.
    const bool named_raw = format_from_extension(path) == FileFormat::raw;
    for (const auto& handler : format_table) {
        if (handler.matches_signature(head)) {
            return named_raw && handler.format == FileFormat::tiff ? &raw : &handler;
        }
    }
    return named_raw ? &raw : nullptr;
}

const detail::FormatHandler& detect_format(const std::filesystem::path& path) {
    if (const auto* handler = recognised_format(path)) {
        return *handler;
    }
    throw detail::FormatError("unknown file format (not a FITS, XISF, TIFF or camera raw file)");
}

// A format whose files hold one image has only index 0 (FormatHandler::list).
void check_single_image(const detail::FormatHandler& handler, std::size_t image) {
    if (handler.list == nullptr && image != 0) {
        throw detail::FormatError("the file holds 1 image; there is no image " +
                                  std::to_string(image));
    }
}

ImageFileInfo inspect_header(const detail::FormatHandler& handler,
                             const std::filesystem::path& path, std::size_t image) {
    if (handler.inspect == nullptr) {
        throw detail::FormatError(not_built_in(handler));
    }
    check_single_image(handler, image);
    if (handler.inspect_header != nullptr) {
        return handler.inspect_header(path, image);
    }
    ImageFileInfo info = handler.inspect(path, image);
    info.metadata.icc_profile.clear();
    return info;
}

std::filesystem::path temporary_path_for(const std::filesystem::path& target) {
    static std::atomic<std::uint64_t> counter{0};
    std::random_device device;
    for (int attempt = 0; attempt < 100; ++attempt) {
        const std::uint64_t value =
            (static_cast<std::uint64_t>(device()) << 32U) ^ static_cast<std::uint64_t>(device()) ^
            static_cast<std::uint64_t>(
                std::chrono::steady_clock::now().time_since_epoch().count()) ^
            (counter.fetch_add(1) << 48U);
        std::array<char, 16> digits{};
        const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), value, 16);
        std::filesystem::path candidate = target;
        candidate += ".";
        candidate += std::string(digits.data(), result.ptr);
        candidate += ".tmp";
        std::error_code error;
        if (!std::filesystem::exists(candidate, error) && !error) {
            return candidate;
        }
    }
    throw detail::FormatError("cannot find a name for a temporary file");
}

std::string allowed_extensions() {
    std::string text;
    for (const auto& handler : format_table) {
        if (handler.format == FileFormat::raw) {
            continue;
        }
        for (const auto extension : handler.extensions) {
            text += text.empty() ? "" : ", ";
            text += extension;
        }
    }
    return text;
}

} // namespace

// --- Public interface -------------------------------------------------------------------------

ImageIoError::ImageIoError(const std::filesystem::path& file, std::string_view problem)
    : std::runtime_error(path_text(file) + ": " + single_line(problem)) {}

std::string_view format_name(FileFormat format) noexcept {
    switch (format) {
    case FileFormat::fits:
        return "FITS";
    case FileFormat::xisf:
        return "XISF";
    case FileFormat::tiff:
        return "TIFF";
    case FileFormat::raw:
        return "camera raw";
    }
    return "unknown";
}

std::string_view sample_format_name(SampleFormat format) noexcept {
    switch (format) {
    case SampleFormat::uint8:
        return "u8";
    case SampleFormat::int8:
        return "i8";
    case SampleFormat::uint16:
        return "u16";
    case SampleFormat::int16:
        return "i16";
    case SampleFormat::uint32:
        return "u32";
    case SampleFormat::int32:
        return "i32";
    case SampleFormat::uint64:
        return "u64";
    case SampleFormat::int64:
        return "i64";
    case SampleFormat::float32:
        return "f32";
    case SampleFormat::float64:
        return "f64";
    }
    return "unknown";
}

bool format_available(FileFormat format) noexcept {
    for (const auto& handler : format_table) {
        if (handler.format == format) {
            return handler.read != nullptr && handler.write != nullptr &&
                   handler.inspect != nullptr;
        }
    }
    return false;
}

bool format_readable(FileFormat format) noexcept {
    for (const auto& handler : format_table) {
        if (handler.format == format) {
            return handler.read != nullptr && handler.inspect != nullptr;
        }
    }
    return false;
}

bool format_writable(FileFormat format) noexcept { return format != FileFormat::raw; }

bool format_keeps_header(FileFormat format) noexcept {
    return format == FileFormat::fits || format == FileFormat::xisf;
}

std::span<const std::string_view> format_extensions(FileFormat format) {
    return handler_for(format).extensions;
}

std::vector<std::string_view> xisf_compressions() {
#if STARBENCH_WITH_XISF
    return detail::xisf_compressions();
#else
    return {};
#endif
}

std::optional<FileFormat> format_from_extension(const std::filesystem::path& path) {
    const std::u8string extension = path.extension().u8string();
    std::string lower;
    lower.reserve(extension.size());
    for (const char8_t c : extension) {
        const bool upper = c >= u8'A' && c <= u8'Z';
        lower.push_back(static_cast<char>(upper ? c - u8'A' + u8'a' : c));
    }
    for (const auto& handler : format_table) {
        for (const auto candidate : handler.extensions) {
            if (lower == candidate) {
                return handler.format;
            }
        }
    }
    return std::nullopt;
}

std::string implausible_samples_caution(std::string_view file, const ImplausibleSamples& samples) {
    const double share = samples.total == 0 ? 0.0
                                            : 100.0 * static_cast<double>(samples.count) /
                                                  static_cast<double>(samples.total);
    return std::string(file) + ": " + std::to_string(samples.count) + " of " +
           std::to_string(samples.total) + " samples (" + detail::range_figure(share) +
           " %) are infinite or lie far outside the bounds of the file (" +
           detail::range_figure(samples.bound_low) + " to " +
           detail::range_figure(samples.bound_high) + "), and the samples range from " +
           detail::range_figure(samples.lowest) + " to " + detail::range_figure(samples.highest) +
           "; the file may be damaged and should be written again";
}

Image load_image(const std::filesystem::path& path, const LoadOptions& options,
                 const ExecutionContext& context) {
    std::optional<ImplausibleSamples> implausible;
    Image image = with_file_context(path, [&] {
        const auto& handler = detect_format(path);
        if (handler.read == nullptr) {
            throw detail::FormatError(not_built_in(handler));
        }
        check_single_image(handler, options.image);
        return handler.read(path, options, implausible, context.part(0.0, 0.99));
    });
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    context.report_progress(1.0);
    if (implausible) {
        context.report_caution(implausible_samples_caution(path_text(path), *implausible));
        context.report_findings(std::make_shared<const ImplausibleSamples>(*implausible));
    }
    return image;
}

ImageFileInfo inspect_image(const std::filesystem::path& path, std::size_t image) {
    return with_file_context(path, [&] {
        const auto& handler = detect_format(path);
        if (handler.inspect == nullptr) {
            throw detail::FormatError(not_built_in(handler));
        }
        check_single_image(handler, image);
        return handler.inspect(path, image);
    });
}

ImageFileInfo inspect_image_header(const std::filesystem::path& path, std::size_t image) {
    return with_file_context(path, [&] {
        return inspect_header(detect_format(path), path, image);
    });
}

std::vector<FileImage> list_images(const std::filesystem::path& path) {
    return with_file_context(path, [&] {
        const auto& handler = detect_format(path);
        if (handler.inspect == nullptr) {
            throw detail::FormatError(not_built_in(handler));
        }
        if (handler.list != nullptr) {
            return handler.list(path);
        }
        const ImageFileInfo info = handler.inspect(path, 0);
        return std::vector<FileImage>{
            FileImage{0, {}, info.width, info.height, info.channels, info.sample_format, {}}};
    });
}

std::optional<std::size_t> find_image(const std::vector<FileImage>& images, std::string_view text) {
    for (const FileImage& image : images) {
        if (!image.id.empty() && image.id == text) {
            return image.index;
        }
    }
    std::size_t index = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), index);
    if (text.empty() || error != std::errc() || end != text.data() + text.size() ||
        index >= images.size()) {
        return std::nullopt;
    }
    return index;
}

std::vector<LeftOut> detail::replacement_contents(const std::filesystem::path& path) {
    return with_file_context(path, [&]() -> std::vector<LeftOut> {
        if (!std::filesystem::is_regular_file(path)) {
            return {};
        }
        const auto* handler = recognised_format(path);
        if (!handler) {
            return {};
        }
        // A recognised file can hold further images or tables even when this build cannot
        // read its first image. Never treat a failed inspection as permission to replace it.
        try {
            return inspect_header(*handler, path, 0).left_out;
        } catch (const std::exception& error) {
            throw ImageIoError(path, std::string("cannot check the existing file: ") +
                                         error.what() + "; choose another file name");
        }
    });
}

bool detail::is_raw_file(const std::filesystem::path& path) {
    if (format_from_extension(path) == FileFormat::raw) {
        return true;
    }
    try {
        return detect_format(path).format == FileFormat::raw;
    } catch (const FormatError&) {
        // A planned input or the key of an open image need not be a file on disk.
        return false;
    }
}

std::string detail::file_decoder([[maybe_unused]] const std::filesystem::path& path) {
#if STARBENCH_WITH_RAW
    if (is_raw_file(path)) {
        return raw_decoder();
    }
#endif
    return {};
}

SaveResult save_image(const Image& image, const std::filesystem::path& path,
                      const SaveOptions& options, const ExecutionContext& context) {
    return detail::save_frame(options.before_publish, image, path, options, context);
}

void detail::check_destination(const std::filesystem::path& path,
                               std::optional<FileFormat> format) {
    if ((format && !format_writable(*format)) || format_from_extension(path) == FileFormat::raw) {
        throw ImageIoError(path, "camera raw files can only be read, not written; use one of "
                                 "the extensions " +
                                     allowed_extensions());
    }
    if (is_raw_file(path)) {
        throw ImageIoError(path, "this is a camera raw file under another extension, which is "
                                 "never replaced; choose another file name");
    }
}

SaveResult detail::save_frame(const BeforePublish& before_publish, const Image& image,
                              const std::filesystem::path& path, const SaveOptions& options,
                              const ExecutionContext& context) {
    const auto& handler = with_file_context(path, [&]() -> const detail::FormatHandler& {
        std::optional<FileFormat> format = options.format;
        if (!format) {
            format = format_from_extension(path);
        }
        if (!format) {
            throw detail::FormatError(
                "cannot tell the file format from the file name; use one of the extensions " +
                allowed_extensions());
        }
        check_destination(path, format);
        const auto& found = handler_for(*format);
        if (found.write == nullptr) {
            throw detail::FormatError(not_built_in(found));
        }
        if (image.empty()) {
            throw detail::FormatError("cannot save an empty image");
        }
        switch (options.sample_format) {
        case SampleFormat::uint8:
        case SampleFormat::uint16:
        case SampleFormat::uint32:
        case SampleFormat::float32:
            break;
        default:
            throw detail::FormatError("cannot save samples as " +
                                      std::string(sample_format_name(options.sample_format)) +
                                      "; use u8, u16, u32 or f32");
        }
        return found;
    });
    SaveResult result;
    detail::SaveProgress progress(context);
    detail::save_through_temporary_file(
        path,
        [&](const std::filesystem::path& temporary) {
            if (!options.digest) {
                result.limited = handler.write(image, temporary, options, context.part(0.0, 0.99));
            } else {
                // Writing and reading the file back for its digest each have their share
                // of the time (save_progress.h).
                const std::size_t sample_bytes = options.sample_format == SampleFormat::uint8 ? 1
                                                 : options.sample_format == SampleFormat::uint16
                                                     ? 2
                                                     : 4;
                const double bytes = static_cast<double>(image.sample_count() * sample_bytes);
                // A checksum hashes the stored bytes on their way.
                const bool checksums = options.checksum_xisf && handler.format == FileFormat::xisf;
                const double writing = bytes * (detail::save_cost::picture +
                                                (checksums ? detail::save_cost::digest() : 0.0));
                const double digest = bytes * detail::save_cost::digest();
                ExecutionContext part = context;
                part.progress = [&](double share) {
                    share = std::clamp(share, 0.0, 1.0);
                    progress.report(share * writing, (1.0 - share) * writing + digest);
                };
                result.limited = handler.write(image, temporary, options, part);
                std::error_code error;
                const std::uintmax_t size = std::filesystem::file_size(temporary, error);
                result.digest = detail::written_file_digest(
                    temporary, error ? static_cast<std::uint64_t>(bytes) : size, progress, writing,
                    0.0);
            }
            if (before_publish) {
                before_publish(temporary, path);
            }
        },
        options.replace_existing);
    progress.finish();
    // Once the file has its name: a save that failed limited nothing.
    detail::report_stored_range(path, sample_format_name(options.sample_format), result.limited,
                                context);
    return result;
}

ImageRowReader::ImageRowReader(std::filesystem::path path, const LoadOptions& options)
    : path_(std::move(path)), options_(options) {
    with_file_context(path_, [&] {
        const auto& handler = detect_format(path_);
        if (handler.inspect == nullptr) {
            throw detail::FormatError(not_built_in(handler));
        }
        check_single_image(handler, options_.image);
        info_ = handler.inspect(path_, options_.image);
        if (handler.open_rows != nullptr) {
            access_ = handler.open_rows(path_, options_);
        }
    });
}

ImageRowReader::ImageRowReader(ImageRowReader&& other) noexcept = default;
ImageRowReader& ImageRowReader::operator=(ImageRowReader&& other) noexcept = default;
ImageRowReader::~ImageRowReader() = default;

namespace {

void check_row_range(const ImageFileInfo& info, std::size_t first_row, std::size_t row_count) {
    if (first_row > info.height || row_count > info.height - first_row) {
        throw std::out_of_range("ImageRowReader::read_rows: " + std::to_string(row_count) +
                                " rows from row " + std::to_string(first_row) +
                                " are not inside an image of " + std::to_string(info.height) +
                                " rows");
    }
}

} // namespace

void ImageRowReader::read_rows(std::size_t first_row, std::size_t row_count,
                               std::span<float> out) const {
    check_row_range(info_, first_row, row_count);
    if (out.size() != info_.channels * row_count * info_.width) {
        throw std::invalid_argument("ImageRowReader::read_rows: the buffer does not have the "
                                    "size of the rows");
    }
    if (row_count == 0) {
        return;
    }
    with_file_context(path_, [&] {
        if (access_) {
            access_->read(first_row, row_count, out);
            return;
        }
        const auto& handler = detect_format(path_);
        if (handler.read == nullptr) {
            throw detail::FormatError(not_built_in(handler));
        }
        // Rows tell nothing about the samples of the file: load_image does.
        std::optional<ImplausibleSamples> implausible;
        const Image image = handler.read(path_, options_, implausible, {});
        if (image.width() != info_.width || image.height() != info_.height ||
            image.channels() != info_.channels) {
            throw detail::FormatError("the file no longer holds the image it held when it was "
                                      "opened");
        }
        const std::size_t width = info_.width;
        for (std::size_t channel = 0; channel < info_.channels; ++channel) {
            const auto rows = image.plane(channel).subspan(first_row * width, row_count * width);
            std::copy(rows.begin(), rows.end(),
                      out.begin() + static_cast<std::ptrdiff_t>(channel * row_count * width));
        }
    });
}

Image ImageRowReader::read_rows(std::size_t first_row, std::size_t row_count) const {
    if (row_count == 0) {
        throw std::invalid_argument("ImageRowReader::read_rows: an image needs at least one row");
    }
    check_row_range(info_, first_row, row_count);
    Image image = Image::uninitialized(info_.width, row_count, info_.channels);
    read_rows(first_row, row_count, image.samples());
    image.metadata() = info_.metadata;
    return image;
}

void write_new_file(const std::filesystem::path& path, std::string_view contents) {
    detail::save_through_temporary_file(
        path,
        [&](const std::filesystem::path& temporary) {
            detail::OutputFile file(temporary);
            file.write(std::as_bytes(std::span(contents)));
            file.close();
        },
        false);
}

namespace detail {

std::span<const FormatHandler> format_handlers() noexcept { return format_table; }

void rename_without_replacing(const std::filesystem::path& temporary,
                              const std::filesystem::path& target, bool exclusive_steps) {
    const auto exists = [] { throw FormatError("the file exists and is not to be replaced"); };
    const auto no_step = [] {
        throw FormatError("the file system offers no way to add the file without the risk of "
                          "replacing one of that name that another program writes meanwhile; "
                          "choose a folder on another file system, or allow replacing");
    };
    if (!exclusive_steps) {
        std::error_code error;
        if (std::filesystem::exists(target, error)) {
            exists();
        }
        no_step();
    }
#if defined(_WIN32)
    // Without MOVEFILE_REPLACE_EXISTING the move fails if target exists.
    if (MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH) != 0) {
        return;
    }
    const DWORD failure = GetLastError();
    if (failure == ERROR_ALREADY_EXISTS || failure == ERROR_FILE_EXISTS) {
        exists();
    }
    throw FormatError("cannot rename the written file: " +
                      std::system_category().message(static_cast<int>(failure)));
#else
#if defined(__linux__) && defined(RENAME_NOREPLACE)
    if (::renameat2(AT_FDCWD, temporary.c_str(), AT_FDCWD, target.c_str(), RENAME_NOREPLACE) == 0) {
        return;
    }
    if (errno == EEXIST) {
        exists();
    }
    // A file system without an exclusive rename: the hard link below.
#elif defined(__APPLE__) && defined(RENAME_EXCL)
    if (::renamex_np(temporary.c_str(), target.c_str(), RENAME_EXCL) == 0) {
        return;
    }
    if (errno == EEXIST) {
        exists();
    }
    // A file system without an exclusive rename: the hard link below.
#endif
    // A hard link fails if target exists; the temporary name goes afterwards.
    if (::link(temporary.c_str(), target.c_str()) == 0) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return;
    }
    const int failure = errno;
    if (failure == EEXIST) {
        exists();
    }
    // A file system without hard links either (FAT): no check-then-rename, which another writer
    // could come between.
    if (failure == EPERM || failure == ENOTSUP || failure == EOPNOTSUPP || failure == ENOSYS ||
        failure == EMLINK) {
        no_step();
    }
    throw FormatError("cannot rename the written file: " + std::system_category().message(failure));
#endif
}

#if defined(_WIN32)
// A deferred project still reads the old file through a handle opened with FILE_SHARE_DELETE.
// The ordinary Windows rename can refuse to replace it even then. POSIX rename semantics
// keep that handle on the old contents while new readers see the completed temporary file.
static bool replace_open_file(const std::filesystem::path& temporary,
                              const std::filesystem::path& target) {
#if defined(FILE_RENAME_FLAG_POSIX_SEMANTICS)
    auto destination = std::filesystem::absolute(target);
    destination.make_preferred();
    const std::size_t bytes = destination.native().size() * sizeof(wchar_t);
    const std::size_t size = sizeof(FILE_RENAME_INFO) + bytes;
    auto storage = std::make_unique<std::byte[]>(size);
    auto* info = new (storage.get()) FILE_RENAME_INFO{};
    info->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
    info->FileNameLength = static_cast<DWORD>(bytes);
    std::memcpy(info->FileName, destination.c_str(), bytes);
    HANDLE file = CreateFileW(temporary.c_str(), DELETE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    const BOOL replaced =
        SetFileInformationByHandle(file, FileRenameInfoEx, info, static_cast<DWORD>(size));
    CloseHandle(file);
    if (replaced) {
        return true;
    }
#endif
    // Older systems and Wine may not implement FileRenameInfoEx. Ask for a backup:
    // without one, a failed ReplaceFile can leave neither file at the original path.
    const auto backup = temporary_path_for(target);
    if (ReplaceFileW(target.c_str(), temporary.c_str(), backup.c_str(), 0, nullptr, nullptr)) {
        DeleteFileW(backup.c_str());
        return true;
    }
    if (GetLastError() == ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 &&
        !MoveFileW(backup.c_str(), target.c_str())) {
        throw FormatError("cannot replace the file; the original is at " + path_text(backup));
    }
    return false;
}
#endif

void save_through_temporary_file(const std::filesystem::path& target,
                                 const std::function<void(const std::filesystem::path&)>& write,
                                 bool replace) {
    check_destination(target);
    with_file_context(target, [&] {
        const std::filesystem::path temporary = temporary_path_for(target);
        try {
            write(temporary);
            if (!replace) {
                rename_without_replacing(temporary, target);
                return;
            }
            std::error_code error;
            std::filesystem::rename(temporary, target, error);
#if defined(_WIN32)
            if ((error == std::errc::permission_denied ||
                 error.value() == ERROR_SHARING_VIOLATION) &&
                replace_open_file(temporary, target)) {
                return;
            }
#endif
            if (error) {
                throw FormatError("cannot replace the file: " + error.message());
            }
        } catch (...) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            throw;
        }
    });
}

} // namespace detail

} // namespace starbench
