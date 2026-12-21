// SPDX-License-Identifier: GPL-3.0-or-later

#include "export_reading.h"

#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace starbench::test {

namespace {

std::FILE* open_export(const std::filesystem::path& path) {
#ifdef _MSC_VER
    std::FILE* file = nullptr;
    return _wfopen_s(&file, path.c_str(), L"rb") == 0 ? file : nullptr;
#elif defined(_WIN32)
    return _wfopen(path.c_str(), L"rb");
#else
    return std::fopen(path.c_str(), "rb");
#endif
}

// --- Reading PNG with libpng ------------------------------------------------------------------

[[noreturn]] void png_test_error(png_structp png, png_const_charp /*message*/) {
    png_longjmp(png, 1);
}

// No object with a destructor here: libpng leaves by longjmp on an error.
bool png_read_whole(std::FILE* file, png_structp png, png_infop info) {
#ifdef _MSC_VER
#pragma warning(suppress : 4611) // No destructors to bypass in this frame.
#endif
    if (setjmp(png_jmpbuf(png)) != 0) {
        return false;
    }
    png_init_io(png, file);
    png_read_png(png, info, PNG_TRANSFORM_IDENTITY, nullptr);
    return true;
}

} // namespace

PngFile read_png(const std::filesystem::path& path) {
    std::FILE* file = open_export(path);
    if (file == nullptr) {
        throw std::runtime_error("cannot open " + path.string());
    }
    png_structp png =
        png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, &png_test_error, nullptr);
    png_infop info = png_create_info_struct(png);
    const bool read = png_read_whole(file, png, info);
    std::fclose(file);
    PngFile result;
    if (read) {
        result.width = png_get_image_width(png, info);
        result.height = png_get_image_height(png, info);
        result.bits = png_get_bit_depth(png, info);
        result.colour_type = png_get_color_type(png, info);
        const std::size_t channels = png_get_channels(png, info);
        png_bytepp rows = png_get_rows(png, info);
        for (std::size_t y = 0; y < result.height; ++y) {
            for (std::size_t i = 0; i < result.width * channels; ++i) {
                if (result.bits == 16) {
                    result.samples.push_back(
                        static_cast<std::uint16_t>((rows[y][2 * i] << 8U) | rows[y][2 * i + 1]));
                } else {
                    result.samples.push_back(rows[y][i]);
                }
            }
        }
        int intent = 0;
        result.srgb = png_get_sRGB(png, info, &intent) != 0;
        result.srgb_intent = intent;
        png_get_gAMA_fixed(png, info, &result.gamma);
        result.chromaticities = png_get_valid(png, info, PNG_INFO_cHRM) != 0;
        if (result.chromaticities) {
            auto& c = result.chrm;
            png_get_cHRM_fixed(png, info, &c[0], &c[1], &c[2], &c[3], &c[4], &c[5], &c[6], &c[7]);
        }
        result.icc = png_get_valid(png, info, PNG_INFO_iCCP) != 0;
        png_textp text = nullptr;
        int count = 0;
        png_get_text(png, info, &text, &count);
        for (int i = 0; i < count; ++i) {
            result.texts.emplace_back(text[i].key, text[i].text);
        }
    }
    png_destroy_read_struct(&png, &info, nullptr);
    if (!read) {
        throw std::runtime_error("cannot read " + path.string());
    }
    return result;
}

namespace {

// --- Reading JPEG with libjpeg ----------------------------------------------------------------

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // jmp_buf needs its alignment. The manager must stay first.
#endif
struct JpegTestError {
    jpeg_error_mgr manager{};
    std::jmp_buf jump{};
};
#ifdef _MSC_VER
#pragma warning(pop)
#endif

[[noreturn]] void jpeg_test_error(j_common_ptr info) {
    std::longjmp(reinterpret_cast<JpegTestError*>(info->err)->jump, 1);
}

struct JpegReader {
    JpegTestError error;
    jpeg_decompress_struct info{};
    std::FILE* file = nullptr;
};

// No object with a destructor in these two: libjpeg leaves by longjmp on an error.
bool jpeg_read_start(JpegReader& reader) {
    reader.info.err = jpeg_std_error(&reader.error.manager);
    reader.error.manager.error_exit = &jpeg_test_error;
#ifdef _MSC_VER
#pragma warning(suppress : 4611) // No destructors to bypass in this frame.
#endif
    if (setjmp(reader.error.jump) != 0) {
        return false;
    }
    jpeg_create_decompress(&reader.info);
    jpeg_stdio_src(&reader.info, reader.file);
    jpeg_save_markers(&reader.info, JPEG_APP0 + 2, 0xFFFF);
    jpeg_save_markers(&reader.info, JPEG_COM, 0xFFFF);
    jpeg_read_header(&reader.info, TRUE);
    reader.info.dct_method = JDCT_ISLOW;
    jpeg_start_decompress(&reader.info);
    return true;
}

bool jpeg_read_rows(JpegReader& reader, JSAMPARRAY rows) {
#ifdef _MSC_VER
#pragma warning(suppress : 4611) // No destructors to bypass in this frame.
#endif
    if (setjmp(reader.error.jump) != 0) {
        return false;
    }
    while (reader.info.output_scanline < reader.info.output_height) {
        jpeg_read_scanlines(&reader.info, rows + reader.info.output_scanline,
                            reader.info.output_height - reader.info.output_scanline);
    }
    jpeg_finish_decompress(&reader.info);
    return true;
}

} // namespace

JpegFile read_jpeg(const std::filesystem::path& path) {
    auto reader = std::make_unique<JpegReader>();
    reader->file = open_export(path);
    if (reader->file == nullptr) {
        throw std::runtime_error("cannot open " + path.string());
    }
    bool read = jpeg_read_start(*reader);
    JpegFile result;
    if (read) {
        result.width = reader->info.output_width;
        result.height = reader->info.output_height;
        result.components = reader->info.num_components;
        result.jfif = reader->info.saw_JFIF_marker != 0;
        for (int c = 0; c < reader->info.num_components; ++c) {
            result.sampling.push_back(
                {reader->info.comp_info[c].h_samp_factor, reader->info.comp_info[c].v_samp_factor});
        }
        // The profile's pieces in the order of their sequence numbers.
        std::vector<std::vector<std::byte>> pieces;
        for (jpeg_saved_marker_ptr marker = reader->info.marker_list; marker != nullptr;
             marker = marker->next) {
            if (marker->marker == JPEG_COM) {
                result.comments.emplace_back(reinterpret_cast<const char*>(marker->data),
                                             marker->data_length);
                continue;
            }
            const std::string_view name(reinterpret_cast<const char*>(marker->data),
                                        std::min<std::size_t>(12, marker->data_length));
            if (name != std::string_view("ICC_PROFILE\0", 12)) {
                continue;
            }
            ++result.icc_markers;
            const std::size_t sequence = marker->data[12];
            pieces.resize(std::max<std::size_t>(pieces.size(), sequence));
            for (std::size_t i = 14; i < marker->data_length; ++i) {
                pieces[sequence - 1].push_back(static_cast<std::byte>(marker->data[i]));
            }
        }
        for (const auto& piece : pieces) {
            result.icc.insert(result.icc.end(), piece.begin(), piece.end());
        }
        const std::size_t row = result.width * static_cast<std::size_t>(result.components);
        result.samples.resize(row * result.height);
        std::vector<JSAMPROW> rows(result.height);
        for (std::size_t y = 0; y < result.height; ++y) {
            rows[y] = result.samples.data() + y * row;
        }
        read = jpeg_read_rows(*reader, rows.data());
    }
    jpeg_destroy_decompress(&reader->info);
    std::fclose(reader->file);
    if (!read) {
        throw std::runtime_error("cannot read " + path.string());
    }
    return result;
}

} // namespace starbench::test
