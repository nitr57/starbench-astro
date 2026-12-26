// SPDX-License-Identifier: GPL-3.0-or-later

// Export as PNG (libpng) and JPEG (the libjpeg API of libjpeg-turbo); see starbench/image_export.h.
//
// Both libraries report errors by longjmp. The functions that call them (encode_png,
// encode_jpeg) therefore hold no object with a destructor: everything they need is made by their
// callers, and their callbacks finish all C++ work, catching its exceptions, before they hand an
// error to the library.
//
// Sources:
// - W3C, Portable Network Graphics (PNG) Specification (Third Edition), 2025,
//   https://www.w3.org/TR/png-3/: the chunks sRGB (11.3.2.5), gAMA (11.3.2.2) and cHRM
//   (11.3.2.1), that an encoder writing sRGB should write gAMA (and may write cHRM) with the
//   values for sRGB, for decoders that do not use sRGB, and no iCCP beside sRGB; tEXt and the
//   keyword "Software" (11.3.3.2, 11.3.3.1).
// - libpng 1.6, libpng-manual.txt (http://www.libpng.org/pub/png/libpng-manual.txt): the write
//   functions, png_set_sRGB_gAMA_and_cHRM and the error handling with png_jmpbuf.
// - ICC, ICC.1:2001-04, File Format for Color Profiles, annex B.4 "Embedding ICC profiles in
//   JFIF files": the APP2 markers "ICC_PROFILE" with sequence number and count, at most 65519
//   bytes of the profile each.
// - Independent JPEG Group, libjpeg.txt of libjpeg-turbo: the compression parameters,
//   jpeg_write_marker and custom destination and error managers.

#include "starbench/image_export.h"

#include "io/binary_file.h"
#include "io/format.h"
#include "io/icc_profile.h"
#include "io/sample_conversion.h"
#include "process/sample_range_text.h"

#include <starbench/image_io.h>
#include <starbench/version.h>

#include <algorithm>
#include <array>
#include <csetjmp>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include <jpeglib.h>
#include <png.h>

namespace starbench {

namespace {

// --- Options ------------------------------------------------------------------------------------

std::string number(std::size_t value) { return std::to_string(value); }

std::string software_text() { return "Starbench " + std::string(version()); }

// --- Samples as integers ------------------------------------------------------------------------

// The pixels as rows of interleaved integers, as both formats take them: 1 byte per sample, or
// 2 in big-endian order (PNG's) for 16 bits. limited counts the samples the integers limit.
std::vector<unsigned char> interleaved(const Image& pixels, int bits, SampleRangeCount& limited) {
    const std::size_t width = pixels.width();
    const std::size_t height = pixels.height();
    const std::size_t channels = pixels.channels();
    const std::size_t bytes = bits == 16 ? 2 : 1;
    std::vector<unsigned char> rows(width * height * channels * bytes);
    for (std::size_t c = 0; c < channels; ++c) {
        const auto plane = pixels.plane(c);
        for (std::size_t i = 0; i < width * height; ++i) {
            unsigned char* out = rows.data() + (i * channels + c) * bytes;
            if (bits == 16) {
                const std::uint16_t value =
                    detail::quantize_counted<std::uint16_t>(plane[i], limited);
                out[0] = static_cast<unsigned char>(value >> 8U);
                out[1] = static_cast<unsigned char>(value & 0xFFU);
            } else {
                out[0] = detail::quantize_counted<std::uint8_t>(plane[i], limited);
            }
        }
    }
    return rows;
}

// --- PNG ----------------------------------------------------------------------------------------

struct PngSink {
    std::vector<unsigned char>* bytes = nullptr;
    std::array<char, 200> message{};
};

void png_write_bytes(png_structp png, png_bytep data, size_t length) {
    auto* sink = static_cast<PngSink*>(png_get_io_ptr(png));
    bool failed = false;
    try {
        sink->bytes->insert(sink->bytes->end(), data, data + length);
    } catch (...) {
        failed = true;
    }
    if (failed) {
        png_error(png, "not enough memory");
    }
}

void png_flush_bytes(png_structp /*png*/) {}

[[noreturn]] void png_fail(png_structp png, png_const_charp message) {
    auto* sink = static_cast<PngSink*>(png_get_error_ptr(png));
    std::snprintf(sink->message.data(), sink->message.size(), "%s", message);
    png_longjmp(png, 1);
}

void png_ignore_warning(png_structp /*png*/, png_const_charp /*message*/) {}

struct PngJob {
    png_bytepp rows = nullptr;
    png_uint_32 width = 0;
    png_uint_32 height = 0;
    int colour_type = PNG_COLOR_TYPE_GRAY;
    int bits = 8;
    png_textp text = nullptr;
};

// Holds no object with a destructor: libpng leaves it by longjmp on an error.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4611)
#endif
bool encode_png(PngSink& sink, const PngJob& job) {
    png_structp png =
        png_create_write_struct(PNG_LIBPNG_VER_STRING, &sink, &png_fail, &png_ignore_warning);
    if (png == nullptr) {
        std::snprintf(sink.message.data(), sink.message.size(), "%s",
                      "libpng could not be initialised");
        return false;
    }
    png_infop info = png_create_info_struct(png);
    if (info == nullptr) {
        png_destroy_write_struct(&png, nullptr);
        std::snprintf(sink.message.data(), sink.message.size(), "%s", "not enough memory");
        return false;
    }
    if (setjmp(png_jmpbuf(png)) != 0) {
        png_destroy_write_struct(&png, &info);
        return false;
    }
    png_set_write_fn(png, &sink, &png_write_bytes, &png_flush_bytes);
    png_set_IHDR(png, info, job.width, job.height, job.bits, job.colour_type, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    if (job.colour_type == PNG_COLOR_TYPE_RGB) {
        // sRGB with gAMA and cHRM of the values the specification gives for it.
        png_set_sRGB_gAMA_and_cHRM(png, info, PNG_sRGB_INTENT_PERCEPTUAL);
    } else {
        // Chromaticities say nothing about grey: sRGB and gAMA only.
        png_set_sRGB(png, info, PNG_sRGB_INTENT_PERCEPTUAL);
        png_set_gAMA_fixed(png, info, 45455);
    }
    png_set_text(png, info, job.text, 1);
    png_write_info(png, info);
    png_write_image(png, job.rows);
    png_write_end(png, info);
    png_destroy_write_struct(&png, &info);
    return true;
}
#ifdef _MSC_VER
#pragma warning(pop)
#endif

std::vector<unsigned char> png_bytes(const Image& pixels, int bits, SampleRangeCount& limited) {
    std::vector<unsigned char> samples = interleaved(pixels, bits, limited);
    const std::size_t row_bytes = pixels.width() * pixels.channels() * (bits == 16 ? 2 : 1);
    std::vector<png_bytep> rows(pixels.height());
    for (std::size_t y = 0; y < rows.size(); ++y) {
        rows[y] = samples.data() + y * row_bytes;
    }
    std::string key = "Software";
    std::string value = software_text();
    png_text text{};
    text.compression = PNG_TEXT_COMPRESSION_NONE;
    text.key = key.data();
    text.text = value.data();
    text.text_length = value.size();

    std::vector<unsigned char> bytes;
    PngSink sink;
    sink.bytes = &bytes;
    PngJob job;
    job.rows = rows.data();
    job.width = static_cast<png_uint_32>(pixels.width());
    job.height = static_cast<png_uint_32>(pixels.height());
    job.colour_type = pixels.channels() == 3 ? PNG_COLOR_TYPE_RGB : PNG_COLOR_TYPE_GRAY;
    job.bits = bits;
    job.text = &text;
    if (!encode_png(sink, job)) {
        throw detail::FormatError(std::string("cannot write the PNG file: ") + sink.message.data());
    }
    return bytes;
}

// --- JPEG ---------------------------------------------------------------------------------------

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // jmp_buf needs its alignment. The manager must stay first.
#endif
struct JpegError {
    jpeg_error_mgr manager{};
    std::jmp_buf jump{};
    std::array<char, JMSG_LENGTH_MAX> message{};
    bool out_of_memory = false;
};
#ifdef _MSC_VER
#pragma warning(pop)
#endif

[[noreturn]] void jpeg_fail(j_common_ptr info) {
    auto* error = reinterpret_cast<JpegError*>(info->err);
    if (error->out_of_memory) {
        std::snprintf(error->message.data(), error->message.size(), "%s", "not enough memory");
    } else {
        (*info->err->format_message)(info, error->message.data());
    }
    std::longjmp(error->jump, 1);
}

void jpeg_ignore_message(j_common_ptr /*info*/) {}

// A destination that collects the file in memory, in chunks of a fixed buffer.
struct JpegSink {
    jpeg_destination_mgr manager{};
    std::vector<unsigned char>* bytes = nullptr;
    std::array<JOCTET, 65536> buffer{};
};

void jpeg_start_sink(j_compress_ptr info) {
    auto* sink = reinterpret_cast<JpegSink*>(info->dest);
    sink->manager.next_output_byte = sink->buffer.data();
    sink->manager.free_in_buffer = sink->buffer.size();
}

// Keeps count bytes of the buffer; false when memory ran out.
bool keep(JpegSink& sink, std::size_t count) {
    try {
        sink.bytes->insert(sink.bytes->end(), sink.buffer.begin(),
                           sink.buffer.begin() + static_cast<std::ptrdiff_t>(count));
        return true;
    } catch (...) {
        return false;
    }
}

boolean jpeg_flush_sink(j_compress_ptr info) {
    auto* sink = reinterpret_cast<JpegSink*>(info->dest);
    if (!keep(*sink, sink->buffer.size())) {
        reinterpret_cast<JpegError*>(info->err)->out_of_memory = true;
        (*info->err->error_exit)(reinterpret_cast<j_common_ptr>(info));
    }
    jpeg_start_sink(info);
    return TRUE;
}

void jpeg_finish_sink(j_compress_ptr info) {
    auto* sink = reinterpret_cast<JpegSink*>(info->dest);
    if (!keep(*sink, sink->buffer.size() - sink->manager.free_in_buffer)) {
        reinterpret_cast<JpegError*>(info->err)->out_of_memory = true;
        (*info->err->error_exit)(reinterpret_cast<j_common_ptr>(info));
    }
}

struct JpegMarker {
    int code = 0;
    const unsigned char* data = nullptr;
    unsigned int length = 0;
};

struct JpegJob {
    JSAMPARRAY rows = nullptr;
    JDIMENSION width = 0;
    JDIMENSION height = 0;
    int components = 1;
    int quality = default_jpeg_quality;
    bool full_chroma = true;
    const JpegMarker* markers = nullptr;
    std::size_t marker_count = 0;
};

// What libjpeg works on, made by the caller, so that nothing changed after setjmp lives in
// encode_jpeg's own frame.
struct JpegState {
    JpegError error;
    JpegSink sink;
    jpeg_compress_struct info{};
};

// Holds no object with a destructor: libjpeg leaves it by longjmp on an error.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4611)
#endif
bool encode_jpeg(JpegState& state, const JpegJob& job) {
    JpegError& error = state.error;
    JpegSink& sink = state.sink;
    jpeg_compress_struct& info = state.info;
    info.err = jpeg_std_error(&error.manager);
    error.manager.error_exit = &jpeg_fail;
    error.manager.output_message = &jpeg_ignore_message;
    if (setjmp(error.jump) != 0) {
        jpeg_destroy_compress(&info);
        return false;
    }
    jpeg_create_compress(&info);
    sink.manager.init_destination = &jpeg_start_sink;
    sink.manager.empty_output_buffer = &jpeg_flush_sink;
    sink.manager.term_destination = &jpeg_finish_sink;
    info.dest = &sink.manager;
    info.image_width = job.width;
    info.image_height = job.height;
    info.input_components = job.components;
    info.in_color_space = job.components == 3 ? JCS_RGB : JCS_GRAYSCALE;
    jpeg_set_defaults(&info);
    jpeg_set_quality(&info, job.quality, TRUE);
    info.optimize_coding = TRUE;
    info.dct_method = JDCT_ISLOW;
    if (job.components == 3) {
        // The defaults halve chroma in both directions (4:2:0); full chroma samples luma at the
        // rate of the chroma components.
        const int factor = job.full_chroma ? 1 : 2;
        info.comp_info[0].h_samp_factor = factor;
        info.comp_info[0].v_samp_factor = factor;
        info.comp_info[1].h_samp_factor = 1;
        info.comp_info[1].v_samp_factor = 1;
        info.comp_info[2].h_samp_factor = 1;
        info.comp_info[2].v_samp_factor = 1;
    }
    jpeg_start_compress(&info, TRUE);
    for (std::size_t i = 0; i < job.marker_count; ++i) {
        jpeg_write_marker(&info, job.markers[i].code, job.markers[i].data, job.markers[i].length);
    }
    while (info.next_scanline < info.image_height) {
        jpeg_write_scanlines(&info, job.rows + info.next_scanline,
                             info.image_height - info.next_scanline);
    }
    jpeg_finish_compress(&info);
    jpeg_destroy_compress(&info);
    return true;
}
#ifdef _MSC_VER
#pragma warning(pop)
#endif

// The APP2 markers that carry an ICC profile (ICC.1:2001-04, annex B.4).
std::vector<std::vector<unsigned char>> icc_markers(const std::vector<std::byte>& profile) {
    constexpr std::size_t per_marker = 65519;
    constexpr std::string_view name("ICC_PROFILE\0", 12);
    const std::size_t count = (profile.size() + per_marker - 1) / per_marker;
    std::vector<std::vector<unsigned char>> markers;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t begin = i * per_marker;
        const std::size_t end = std::min(profile.size(), begin + per_marker);
        std::vector<unsigned char> marker(name.begin(), name.end());
        marker.push_back(static_cast<unsigned char>(i + 1));
        marker.push_back(static_cast<unsigned char>(count));
        for (std::size_t j = begin; j < end; ++j) {
            marker.push_back(static_cast<unsigned char>(profile[j]));
        }
        markers.push_back(std::move(marker));
    }
    return markers;
}

std::vector<unsigned char> jpeg_bytes(const Image& pixels, int quality, SampleRangeCount& limited) {
    std::vector<unsigned char> samples = interleaved(pixels, 8, limited);
    const std::size_t row_bytes = pixels.width() * pixels.channels();
    std::vector<JSAMPROW> rows(pixels.height());
    for (std::size_t y = 0; y < rows.size(); ++y) {
        rows[y] = samples.data() + y * row_bytes;
    }
    const bool grey = pixels.channels() == 1;
    const auto profile = icc_markers(
        detail::icc_profile(grey ? detail::IccProfileKind::grey : detail::IccProfileKind::srgb));
    const std::string comment = software_text();
    std::vector<JpegMarker> markers;
    for (const auto& marker : profile) {
        markers.push_back(
            JpegMarker{JPEG_APP0 + 2, marker.data(), static_cast<unsigned int>(marker.size())});
    }
    markers.push_back(JpegMarker{JPEG_COM, reinterpret_cast<const unsigned char*>(comment.data()),
                                 static_cast<unsigned int>(comment.size())});

    std::vector<unsigned char> bytes;
    auto state = std::make_unique<JpegState>();
    state->sink.bytes = &bytes;
    JpegJob job;
    job.rows = rows.data();
    job.width = static_cast<JDIMENSION>(pixels.width());
    job.height = static_cast<JDIMENSION>(pixels.height());
    job.components = static_cast<int>(pixels.channels());
    job.quality = quality;
    job.full_chroma = jpeg_full_chroma(quality);
    job.markers = markers.data();
    job.marker_count = markers.size();
    if (!encode_jpeg(*state, job)) {
        throw detail::FormatError(std::string("cannot write the JPEG file: ") +
                                  state->error.message.data());
    }
    return bytes;
}

} // namespace

std::string_view export_format_name(ExportFormat format) noexcept {
    return format == ExportFormat::png ? "PNG" : "JPEG";
}

std::optional<ExportFormat> export_format_from_extension(const std::filesystem::path& path) {
    const std::u8string extension = path.extension().u8string();
    std::string lower;
    for (const char8_t c : extension) {
        const bool upper = c >= u8'A' && c <= u8'Z';
        lower.push_back(static_cast<char>(upper ? c - u8'A' + u8'a' : c));
    }
    if (lower == ".png") {
        return ExportFormat::png;
    }
    if (lower == ".jpg" || lower == ".jpeg") {
        return ExportFormat::jpeg;
    }
    return std::nullopt;
}

std::string export_problem(const Image& image, ExportFormat format, const ExportOptions& options) {
    if (image.empty()) {
        return "An empty image cannot be exported.";
    }
    if (format == ExportFormat::png && options.png_bits != 8 && options.png_bits != 16) {
        return "A PNG file has 8 or 16 bits per sample, not " + std::to_string(options.png_bits) +
               ".";
    }
    if (format == ExportFormat::jpeg && (options.jpeg_quality < 1 || options.jpeg_quality > 100)) {
        return "The quality of a JPEG file is from 1 to 100, not " +
               std::to_string(options.jpeg_quality) + ".";
    }
    if (options.longest_side &&
        (*options.longest_side < 1 || *options.longest_side > largest_export_side)) {
        return "The longest side is from 1 to " + number(largest_export_side) + " pixels, not " +
               number(*options.longest_side) + ".";
    }
    const std::size_t shown = display_channel_count(image);
    if (!options.transfers.empty()) {
        if (options.transfers.size() != shown) {
            return "The display stretch has " + number(options.transfers.size()) +
                   " transfer(s), but the image shows " + number(shown) + " channel(s).";
        }
        for (const DisplayTransfer& transfer : options.transfers) {
            if (!transfer.valid()) {
                return "A transfer of the display stretch is not valid.";
            }
        }
    }
    // Without resampling the file has the image's size, which both formats must hold.
    const std::size_t longest = std::max(image.width(), image.height());
    const std::size_t limit = format == ExportFormat::jpeg ? 65500 : 0x7FFFFFFF;
    if (!options.longest_side && longest > limit) {
        return std::string(format == ExportFormat::jpeg ? "A JPEG" : "A PNG") +
               " file holds at most " + number(limit) + " pixels per side; this image has " +
               number(longest) + ". Give a longest side.";
    }
    if (options.longest_side && format == ExportFormat::jpeg && *options.longest_side > limit) {
        return "A JPEG file holds at most " + number(limit) + " pixels per side.";
    }
    return {};
}

Image export_pixels(const Image& image, const ExportOptions& options,
                    const ExecutionContext& context, DataNumberScaling* scaling) {
    const ExportFormat format = options.format.value_or(ExportFormat::png);
    if (const std::string problem = export_problem(image, format, options); !problem.empty()) {
        throw std::invalid_argument(problem);
    }
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    const std::size_t shown = display_channel_count(image);
    Image pixels = Image::uninitialized(width, height, shown);
    for (std::size_t c = 0; c < shown; ++c) {
        const auto from = image.plane(c);
        std::copy(from.begin(), from.end(), pixels.plane(c).begin());
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    if (options.transfers.empty()) {
        const DataNumberScaling scaled = scale_data_numbers(pixels, context.part(0.0, 0.2));
        if (scaling != nullptr) {
            *scaling = scaled;
        }
        // scale_data_numbers records what it did in the header, which an export does not write.
        pixels.metadata() = {};
    } else {
        for (std::size_t c = 0; c < shown; ++c) {
            display_values(options.transfers[c], pixels.plane(c), pixels.plane(c));
        }
    }
    context.report_progress(0.2);
    if (options.longest_side && *options.longest_side != std::max(width, height)) {
        const Process* resample = find_process("resample");
        if (resample == nullptr) {
            throw std::logic_error("the process list lacks resample");
        }
        ParameterSet parameters = resample->default_parameters();
        parameters.set("size_by", std::string(width >= height ? "width" : "height"));
        parameters.set(width >= height ? "width" : "height",
                       static_cast<std::int64_t>(*options.longest_side));
        parameters.set("interpolation", std::string("auto"));
        resample->apply(pixels, parameters, context.part(0.2, 1.0));
        pixels.metadata() = {};
    }
    context.report_progress(1.0);
    return pixels;
}

ExportResult export_image(const Image& image, const std::filesystem::path& path,
                          const ExportOptions& options, const ExecutionContext& context) {
    detail::check_destination(path);
    std::optional<ExportFormat> format = options.format;
    if (!format) {
        format = export_format_from_extension(path);
    }
    if (!format) {
        throw ImageIoError(path, "cannot tell the export format from the file name; use the "
                                 "extension .png, .jpg or .jpeg");
    }
    if (const std::string problem = export_problem(image, *format, options); !problem.empty()) {
        throw ImageIoError(path, problem);
    }
    ExportOptions chosen = options;
    chosen.format = format;
    ExportResult result;
    result.format = *format;
    const Image pixels = export_pixels(image, chosen, context, &result.data_numbers);
    result.width = pixels.width();
    result.height = pixels.height();
    result.channels = pixels.channels();
    result.bits = *format == ExportFormat::png ? options.png_bits : 8;
    result.quality = *format == ExportFormat::jpeg ? options.jpeg_quality : 0;
    result.full_chroma = *format == ExportFormat::jpeg && pixels.channels() == 3 &&
                         jpeg_full_chroma(options.jpeg_quality);
    detail::save_through_temporary_file(
        path,
        [&](const std::filesystem::path& temporary) {
            result.limited = {};
            const std::vector<unsigned char> bytes =
                *format == ExportFormat::png
                    ? png_bytes(pixels, options.png_bits, result.limited)
                    : jpeg_bytes(pixels, options.jpeg_quality, result.limited);
            detail::OutputFile file(temporary);
            file.write(std::as_bytes(std::span(bytes)));
            file.close();
        },
        options.replace_existing);
    if (std::optional<ColourProfile> profile = image_colour_profile(image);
        profile && profile->kind != ColourProfileKind::srgb) {
        result.foreign_profile = std::move(profile);
    }
    // Once the file has its name: an export that failed limited nothing.
    detail::report_stored_range(path, result.bits == 16 ? "u16" : "u8", result.limited, context);
    return result;
}

std::string export_profile_warning(const ColourProfile& profile) {
    if (profile.kind == ColourProfileKind::srgb) {
        return {};
    }
    const std::string start = "The image has " + colour_profile_text(profile) +
                              ", but the exported file says sRGB, so its colours look wrong. ";
    if (profile.kind == ColourProfileKind::convertible) {
        return start + "Once the image is stretched, apply Convert to sRGB (convert_to_srgb) and "
                       "export it again.";
    }
    return start + "Convert to sRGB cannot convert it: " + profile.reason;
}

std::vector<std::byte> export_icc_profile(bool grey) {
    return detail::icc_profile(grey ? detail::IccProfileKind::grey : detail::IccProfileKind::srgb);
}

} // namespace starbench
