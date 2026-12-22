// SPDX-License-Identifier: GPL-3.0-or-later

// Reading of the raw files of cameras with LibRaw (https://www.libraw.org, LGPL-2.1 or CDDL-1.0,
// used under the LGPL-2.1).
//
// An image is the mosaic as the sensor recorded it: one channel with the numbers LibRaw decodes,
// without subtraction of the black level, white balance, interpolation of colours or rotation.
// Where a camera stores its numbers through a table or a curve, they are the linear ones it stands
// for, in proportion to the light. Calibration needs exactly these numbers, and darks, flats and
// bias frames taken with the same settings have the same black level. The numbers are divided by
// 65535 like those of every other 16-bit file, whatever the bit depth of the camera, so that a raw
// file and a FITS file made from it without debayering agree. Cameras that record with 12 or 14
// bits give numbers of another scale in each: READOUTM holds the number of bits, by which frames
// and their masters are kept apart.
//
// Only the visible area of the sensor is read, without the masked pixels at its edges. The
// pattern of the filters (BAYERPAT) is that of the visible area, so that its first letter is the
// colour of the first pixel of the image. LibRaw lets the area of a Bayer sensor begin at an even
// row and column: where the file names an odd one, the image begins one later.
//
// Files without such a mosaic are refused: images the camera or a converter already developed
// (linear DNG, reduced raw files), sensors with several colours in each pixel, floating-point
// files and the diagonal sensors of early Fujifilm cameras. So are files in a compression LibRaw
// has no decoder for, by inspect_raw already.
//
// The pixels of most DNG files are decoded by dng_mosaic.cpp, which says why. The loops over the
// parts of an image that LibRaw runs with OpenMP run here on the threads of the context.

#include "io/raw_format.h"

#include "io/binary_file.h"
#include "io/dng_mosaic.h"
#include "io/format.h"
#include "io/lossless_jpeg.h"
#include "io/sample_conversion.h"
#include "process/parallel.h"
#include "text/number_text.h"

#include <libraw/libraw.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <exception>
#include <functional>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

// --- The entries of the file --------------------------------------------------------------------

/// What the Exif data of the file say about the beginning of the exposure.
struct CaptureTime {
    /// DateTimeOriginal (Exif 2.32, tag 0x9003), else DateTimeDigitized (0x9004):
    /// "2026:12:19 22:17:47", the clock of the camera.
    std::string local;
    std::string digitized;
    /// OffsetTimeOriginal (tag 0x9011): "+01:00", the offset of that clock from UTC.
    std::string offset;
    /// How many times DateTimeOriginal came: a file can hold the Exif data of its preview as well,
    /// whose offset says nothing of the first.
    int dates = 0;
};

/// What note_entry collects.
struct Entries {
    CaptureTime time;
    /// The TIFF directories by their number.
    std::map<int, TiffDirectory> directories;
};

/// The values of a TIFF entry of a whole-number type, with the stream at the first.
std::vector<std::uint32_t> whole_numbers(LibRaw_abstract_datastream& stream, int type, int count,
                                         bool little_endian) {
    constexpr int byte_type = 1;
    constexpr int short_type = 3;
    constexpr int long_type = 4;
    // More than the tiles of any image.
    constexpr int most = 1 << 20;
    const std::size_t size = type == byte_type    ? 1
                             : type == short_type ? 2
                             : type == long_type  ? 4
                                                  : 0;
    if (size == 0 || count <= 0 || count > most) {
        return {};
    }
    std::vector<unsigned char> bytes(static_cast<std::size_t>(count) * size);
    if (stream.read(bytes.data(), 1, bytes.size()) != static_cast<int>(bytes.size())) {
        return {};
    }
    std::vector<std::uint32_t> values(static_cast<std::size_t>(count));
    for (std::size_t i = 0; i < values.size(); ++i) {
        for (std::size_t j = 0; j < size; ++j) {
            const std::uint32_t byte = bytes[i * size + (little_endian ? size - 1 - j : j)];
            values[i] = values[i] << 8U | byte;
        }
    }
    return values;
}

/// LibRaw calls this for every entry of the TIFF and Exif directories with the stream at its
/// value. Its tag holds the number of the directory, counted from 1, above the lowest 20 bits; that
/// of an Exif entry is the tag alone.
void note_entry(void* context, int tag, int type, int length, unsigned order, void* stream,
                INT64 /*base*/) {
    constexpr int ascii = 2;
    constexpr int date_time_original = 0x9003;
    constexpr int date_time_digitized = 0x9004;
    constexpr int offset_time_original = 0x9011;
    constexpr unsigned intel = 0x4949;
    auto& entries = *static_cast<Entries*>(context);
    auto& data = *static_cast<LibRaw_abstract_datastream*>(stream);
    const int directory = tag >> 20;
    const unsigned plain = static_cast<unsigned>(tag) & 0xFFFFFU;
    if (directory > 0) {
        if (tiff_entry_needed(plain)) {
            auto& image = entries.directories[directory - 1];
            if (plain == 324 && length > 1) {
                image.offsets_at = static_cast<std::uint64_t>(data.tell());
            }
            note_tiff_entry(image, plain, whole_numbers(data, type, length, order == intel));
        }
        return;
    }
    if (type != ascii || length <= 0) {
        return;
    }
    const auto text = [&] {
        std::array<char, 32> buffer{};
        const auto count =
            std::min<std::size_t>(static_cast<std::size_t>(length), buffer.size() - 1);
        return data.read(buffer.data(), 1, count) > 0 ? std::string(buffer.data()) : std::string();
    };
    CaptureTime& time = entries.time;
    if (tag == date_time_original) {
        if (++time.dates == 1) {
            time.local = text();
        }
    } else if (tag == date_time_digitized && time.digitized.empty()) {
        time.digitized = text();
    } else if (tag == offset_time_original && time.dates == 1 && time.offset.empty()) {
        time.offset = text();
    }
}

// --- The time of the exposure -----------------------------------------------------------------

/// The number the digits of text at a position give; nothing if one is not a digit.
std::optional<int> digits(std::string_view text, std::size_t at, std::size_t count) {
    int value = 0;
    for (std::size_t i = at; i < at + count; ++i) {
        if (i >= text.size() || text[i] < '0' || text[i] > '9') {
            return std::nullopt;
        }
        value = value * 10 + (text[i] - '0');
    }
    return value;
}

using Moment = std::chrono::time_point<std::chrono::system_clock, std::chrono::seconds>;

/// A date and time, as if the clock it was read from showed UTC.
std::optional<Moment> moment(int year, int month, int day, int hour, int minute, int second) {
    const std::chrono::year_month_day date{std::chrono::year(year),
                                           std::chrono::month(static_cast<unsigned>(month)),
                                           std::chrono::day(static_cast<unsigned>(day))};
    if (!date.ok() || year < 1970 || hour > 23 || minute > 59 || second > 59) {
        return std::nullopt;
    }
    return std::chrono::sys_days(date) + std::chrono::hours(hour) + std::chrono::minutes(minute) +
           std::chrono::seconds(second);
}

/// The moment of an Exif date and time, "YYYY:MM:DD HH:MM:SS". Cameras whose clock was never set
/// write zeros or spaces, which name no date.
std::optional<Moment> exif_moment(std::string_view text) {
    const auto year = digits(text, 0, 4);
    const auto month = digits(text, 5, 2);
    const auto day = digits(text, 8, 2);
    const auto hour = digits(text, 11, 2);
    const auto minute = digits(text, 14, 2);
    const auto second = digits(text, 17, 2);
    if (!year || !month || !day || !hour || !minute || !second) {
        return std::nullopt;
    }
    return moment(*year, *month, *day, *hour, *minute, *second);
}

/// The offset of an Exif time from UTC, "+HH:MM" or "-HH:MM".
std::optional<std::chrono::minutes> exif_offset(std::string_view text) {
    if (text.size() < 6 || (text[0] != '+' && text[0] != '-') || text[3] != ':') {
        return std::nullopt;
    }
    const auto hours = digits(text, 1, 2);
    const auto minutes = digits(text, 4, 2);
    if (!hours || !minutes || *hours > 14 || *minutes > 59) {
        return std::nullopt;
    }
    const std::chrono::minutes offset(*hours * 60 + *minutes);
    return text[0] == '-' ? -offset : offset;
}

/// The time of files that hold it elsewhere than in Exif data. LibRaw reads the text of a date as
/// the local time of this computer, which is undone here. CRW files hold the seconds from 1970 on
/// the clock of the camera (counted), which LibRaw gives as they are.
std::optional<Moment> moment_of_timestamp(std::time_t timestamp, bool counted) {
    if (timestamp <= 0) {
        return std::nullopt;
    }
    if (counted) {
        return Moment(std::chrono::seconds(timestamp));
    }
    std::tm local{};
#if defined(_WIN32)
    if (localtime_s(&local, &timestamp) != 0) {
        return std::nullopt;
    }
#else
    if (localtime_r(&timestamp, &local) == nullptr) {
        return std::nullopt;
    }
#endif
    return moment(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour,
                  local.tm_min, local.tm_sec);
}

/// "2026-12-19T22:17:47", the form of the FITS Standard (4.0, section 9.1.1).
std::string moment_text(Moment value) {
    const auto day = std::chrono::floor<std::chrono::days>(value);
    const std::chrono::year_month_day date(day);
    const std::chrono::hh_mm_ss time(value - day);
    const auto padded = [](long long number, std::size_t width) {
        std::string text = std::to_string(number);
        return text.size() < width ? std::string(width - text.size(), '0') + text : text;
    };
    return padded(static_cast<int>(date.year()), 4) + "-" +
           padded(static_cast<unsigned>(date.month()), 2) + "-" +
           padded(static_cast<unsigned>(date.day()), 2) + "T" + padded(time.hours().count(), 2) +
           ":" + padded(time.minutes().count(), 2) + ":" + padded(time.seconds().count(), 2);
}

// --- The opened file ----------------------------------------------------------------------------

[[noreturn]] void refuse(int error) {
    switch (error) {
    case LIBRAW_FILE_UNSUPPORTED:
    case LIBRAW_NOT_IMPLEMENTED:
        throw FormatError(std::string("not a camera raw file that LibRaw ") + libraw_version() +
                          " can read");
    case LIBRAW_REQUEST_FOR_NONEXISTENT_IMAGE:
        throw FormatError("the file holds no such image");
    case LIBRAW_UNSUFFICIENT_MEMORY:
        throw std::bad_alloc();
    case LIBRAW_CANCELLED_BY_CALLBACK:
        throw ProcessCancelled();
    case LIBRAW_DATA_ERROR:
    case LIBRAW_IO_ERROR:
        throw FormatError("the raw data are damaged or cut short");
    default:
        throw FormatError(std::string("LibRaw cannot read the file: ") + libraw_strerror(error));
    }
}

/// LibRaw with its loops over the parts of an image run by parallel_for, where LibRaw would take as
/// many threads as the computer has cores, and stopped when the caller cancels.
class Decoder final : public LibRaw {
  public:
    /// The context of the decoding that unpack starts; must outlive it.
    void decode_on(const ExecutionContext& context) { context_ = &context; }
    /// What stopped a loop, which LibRaw would turn into an error of the file.
    [[nodiscard]] std::exception_ptr stopped() const { return stopped_; }

    /// Where the pixels of the image selected begin in the file.
    [[nodiscard]] INT64 data_offset() const {
        return libraw_internal_data.unpacker_data.data_offset;
    }
    /// The number of the TIFF directory of an image of a DNG file.
    [[nodiscard]] int dng_directory(unsigned image) const {
        const auto& frames = libraw_internal_data.unpacker_data.dng_frames;
        return image < std::size(frames) ? static_cast<int>(frames[image] >> 8U & 0xFFU) : -1;
    }
    /// Whether a CR3 file holds a series of exposures, not the two halves of a dual-pixel sensor.
    [[nodiscard]] bool crx_series() const {
        const auto& unpacker = libraw_internal_data.unpacker_data;
        const int track = unpacker.crx_track_selected;
        return track >= 0 && track < static_cast<int>(std::size(unpacker.crx_header)) &&
               unpacker.crx_header[track].sample_count > 1;
    }

  protected:
    void fuji_decode_loop(fuji_compressed_params* common, int count, INT64* offsets,
                          unsigned* sizes, uchar* bases) override {
        const int lines = (libraw_internal_data.unpacker_data.fuji_total_lines + 0xF) & ~0xF;
        each_part(count, [&](int part) {
            fuji_decode_strip(common, part, offsets[part], sizes[part],
                              bases != nullptr ? bases + part * lines : nullptr);
        });
    }
    void crxLoadDecodeLoop(void* image, int planes) override {
        each_part(planes, [&](int plane) {
            if (crxDecodePlane(image, static_cast<std::uint32_t>(plane)) != 0) {
                throw LIBRAW_EXCEPTION_IO_CORRUPT;
            }
        });
    }
    void crxLoadFinalizeLoopE3(void* image, int rows) override {
        each_part(rows, [&](int row) { crxConvertPlaneLineDf(image, row); });
    }
#if LIBRAW_COMPILE_CHECK_VERSION_NOTLESS(0, 22)
    void pana8_decode_loop(void* data) override {
        each_part(std::min<int>(5, libraw_internal_data.unpacker_data.pana8.stripe_count),
                  [&](int strip) {
                      if (pana8_decode_strip(data, strip) != 0) {
                          throw LIBRAW_EXCEPTION_IO_CORRUPT;
                      }
                  });
    }
#endif

  private:
    void each_part(int count, const std::function<void(int part)>& decode) {
        ExecutionContext context;
        if (context_ != nullptr) {
            context.cancel = context_->cancel;
            context.thread_limit = context_->thread_limit;
        }
#if !STARBENCH_LIBRAW_OPENMP
        // LibRaw's memory and its reading of the file are guarded only in a build with OpenMP.
        context.thread_limit = 1;
#endif
        try {
            parallel_for(static_cast<std::size_t>(std::max(count, 0)), 1, context,
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t part = begin; part < end; ++part) {
                                 decode(static_cast<int>(part));
                             }
                         });
        } catch (const LibRaw_exceptions&) {
            throw;
        } catch (...) {
            stopped_ = std::current_exception();
            throw LIBRAW_EXCEPTION_CANCELLED_BY_CALLBACK;
        }
    }

    const ExecutionContext* context_ = nullptr;
    std::exception_ptr stopped_;
};

/// Hands a cancellation to LibRaw, whose decoders look only at a flag of their own, as long as it
/// exists.
class CancelWatch {
  public:
    CancelWatch(LibRaw& raw, const ExecutionContext& context) {
        if (context.cancel == nullptr) {
            return;
        }
        try {
            thread_ = std::thread([this, &raw, cancel = context.cancel] {
                std::unique_lock lock(mutex_);
                while (!finished_) {
                    if (cancel->load(std::memory_order_relaxed)) {
                        raw.setCancelFlag();
                        return;
                    }
                    condition_.wait_for(lock, std::chrono::milliseconds(20));
                }
            });
        } catch (const std::system_error&) {
            // Without another thread the cancellation takes effect after the decoding.
            return;
        }
    }
    ~CancelWatch() {
        if (thread_.joinable()) {
            {
                const std::lock_guard lock(mutex_);
                finished_ = true;
            }
            condition_.notify_one();
            thread_.join();
        }
    }
    CancelWatch(const CancelWatch&) = delete;
    CancelWatch& operator=(const CancelWatch&) = delete;

  private:
    std::mutex mutex_;
    std::condition_variable condition_;
    bool finished_ = false;
    std::thread thread_;
};

/// A raw file opened with LibRaw: its header is read, its pixels are not.
class RawFile {
  public:
    /// Opens the file for one of its images.
    RawFile(const std::filesystem::path& path, std::size_t image) : path_(path) {
        // LibRaw's own handler writes to the standard error output.
        raw_->set_dataerror_handler([](void* damaged, const char*,
                                       auto /*offset*/) { *static_cast<bool*>(damaged) = true; },
                                    &damaged_);
        raw_->set_exifparser_handler(&note_entry, &entries_);
        // The first image tells which there are: LibRaw takes any number without a check.
        open(0);
        selectors_ = find_images();
        if (image >= images()) {
            throw FormatError("the file holds " + std::to_string(images()) +
                              (images() == 1 ? " image" : " images") + "; there is no image " +
                              std::to_string(image));
        }
        image_ = image;
        if (selectors_[image] != 0) {
            // Close the first stream while LibRaw still owns it. open_file clears its
            // ownership flag before open_datastream recycles the decoder.
            raw_->recycle();
            open(selectors_[image]);
        }
    }

    /// Throws FormatError if the image is none that can be read.
    void check() {
        check_decoder();
        check_mosaic();
    }
    /// How many exposures the file holds: several for a series, such as those of pixel shift.
    [[nodiscard]] std::size_t images() const noexcept { return selectors_.size(); }
    [[nodiscard]] ImageFileInfo info();
    /// The mosaic, the numbers of the file divided by 65535.
    [[nodiscard]] Image read(const ExecutionContext& context);

  private:
    [[nodiscard]] const libraw_data_t& data() const noexcept { return raw_->imgdata; }
    void open(unsigned selector);
    [[nodiscard]] std::vector<unsigned> find_images() const;
    void check_mosaic();
    void check_decoder();
    [[nodiscard]] const TiffDirectory* dng_directory() const;
    [[nodiscard]] std::string pattern();
    [[nodiscard]] ImageMetadata metadata();
    [[nodiscard]] std::optional<DngPixels> dng_pixels() const;
    void check_jpeg_tiles(const ExecutionContext& context) const;
    void unpack(const ExecutionContext& context);

    std::filesystem::path path_;
    // On the heap: a LibRaw object is several hundred kilobytes large.
    std::unique_ptr<Decoder> raw_ = std::make_unique<Decoder>();
    Entries entries_;
    bool damaged_ = false;
    bool jpeg_checked_ = false;
    /// LibRaw's number (shot_select) of each image, and which of them this is.
    std::vector<unsigned> selectors_;
    std::size_t image_ = 0;
};

/// The first bytes of a file.
std::array<std::byte, 16> file_head(const std::filesystem::path& path) {
    std::array<std::byte, 16> head{};
    InputFile file(path);
    file.read_at(0, std::span(head).first(static_cast<std::size_t>(
                        std::min<std::uint64_t>(file.size(), head.size()))));
    return head;
}

void RawFile::open(unsigned selector) {
    entries_ = {};
    raw_->imgdata.rawparams.shot_select = selector;
    if (const int error = raw_->open_file(path_.c_str()); error != LIBRAW_SUCCESS) {
        // LibRaw can select the Deflate decoder and then reject the bit depth during opening.
        if (error == LIBRAW_FILE_UNSUPPORTED && data().idata.dng_version != 0) {
            check_decoder();
        }
        refuse(error);
    }
}

std::vector<unsigned> RawFile::find_images() const {
    const libraw_iparams_t& camera = data().idata;
    const unsigned count = std::max(camera.raw_count, 1U);
    std::vector<unsigned> found{0};
    if (camera.dng_version != 0) {
        // The images of the size of the first; a smaller one is no other exposure.
        const auto directory = [&](unsigned image) -> const TiffDirectory* {
            const auto at = entries_.directories.find(raw_->dng_directory(image));
            return at != entries_.directories.end() ? &at->second : nullptr;
        };
        const TiffDirectory* first = directory(0);
        for (unsigned i = 1; first != nullptr && first->samples == 1 && i < count; ++i) {
            const TiffDirectory* other = directory(i);
            if (other != nullptr && other != first && other->width == first->width &&
                other->height == first->height && other->bits == first->bits &&
                other->samples == first->samples &&
                other->interpretation == first->interpretation) {
                found.push_back(i);
            }
        }
        return found;
    }
    // Other files give more than one image as well for what is not an exposure of its own: the
    // halves of the pixels of a dual-pixel sensor or the small pixels beside large ones.
    if ((camera.maker_index == LIBRAW_CAMERAMAKER_Canon && raw_->crx_series()) ||
        camera.maker_index == LIBRAW_CAMERAMAKER_Pentax) {
        for (unsigned i = 1; i < count; ++i) {
            found.push_back(i);
        }
    }
    return found;
}

void RawFile::check_mosaic() {
    const libraw_iparams_t& camera = data().idata;
    if (camera.is_foveon != 0) {
        throw FormatError("the sensor records several colours in each pixel (Foveon), which is "
                          "not supported");
    }
    if (camera.filters == 0 && camera.colors != 1) {
        throw FormatError("the file holds an image that is already developed (linear DNG or a "
                          "reduced raw format), not the mosaic of the sensor; record or convert "
                          "full raw files");
    }
    if (raw_->is_floating_point() != 0) {
        throw FormatError("raw files with floating-point samples are not supported");
    }
    // 1 stands for a pattern of 16 x 16 pixels (Leaf), 9 for X-Trans; patterns of 2 x 8 pixels
    // are above 1000.
    if (raw_->is_fuji_rotated() != 0 || (camera.filters == 1 && camera.colors != 1)) {
        throw FormatError("the arrangement of the pixels of this sensor is not supported");
    }
    // What LibRaw sets for a camera can extend beyond the ActiveArea of the file. Where it begins
    // the area at a whole pattern of the sensor, that stays.
    libraw_image_sizes_t& sizes = raw_->imgdata.sizes;
    const TiffDirectory* directory = dng_directory();
    if (directory != nullptr && directory->active.size() == 4) {
        const auto& area = directory->active;
        const auto crop = [](unsigned short& start, unsigned short& length, unsigned low,
                             unsigned high) {
            const unsigned end = std::min<unsigned>(start + length, high);
            const unsigned begin = std::max<unsigned>(start, low);
            if (begin >= end) {
                throw FormatError("the raw file gives an image area outside its sensor");
            }
            start = static_cast<unsigned short>(begin);
            length = static_cast<unsigned short>(end - begin);
        };
        crop(sizes.top_margin, sizes.height, area[0], area[2]);
        crop(sizes.left_margin, sizes.width, area[1], area[3]);
    }
    if (sizes.width == 0 || sizes.height == 0) {
        throw FormatError("the raw file gives no image size");
    }
}

JpegFrame jpeg_frame(InputFile& file, std::uint64_t at, std::uint64_t size) {
    if (at >= file.size() || size > file.size() - at) {
        refuse(LIBRAW_DATA_ERROR);
    }
    constexpr std::uint64_t headers = 1U << 18U;
    std::vector<std::byte> head(static_cast<std::size_t>(std::min(headers, size)));
    file.read_at(at, head);
    return check_libraw_jpeg(head);
}

void RawFile::check_decoder() {
    if (const auto* directory = dng_directory(); directory && !directory->raster_order) {
        throw FormatError("DNG sub-tile blocks and interleaved rows or columns are not supported");
    }
    libraw_decoder_info_t decoder{};
    if (raw_->get_decoder_info(&decoder) != LIBRAW_SUCCESS) {
        return;
    }
    const std::string_view name(decoder.decoder_name ? decoder.decoder_name : "");
    const auto& unpacker = raw_->get_internal_data_pointer()->unpacker_data;
    // The general JPEG decoder cannot follow tile offsets. Four offsets can even select the
    // Sinar decoder, which clears the colour pattern. Check this before check_mosaic.
    bool needs_sony_decoder = data().idata.maker_index == LIBRAW_CAMERAMAKER_Sony &&
                              data().idata.dng_version == 0 && unpacker.tiff_compress == 7 &&
                              unpacker.tiff_bps == 14 && unpacker.tiff_samples == 1 &&
                              name != "sony_ljpeg_load_raw()";
    if (needs_sony_decoder &&
        std::cmp_equal(unpacker.tile_length, std::numeric_limits<int>::max())) {
        // A single scan in row order is readable, but a Sony cell spans two rows.
        InputFile file(path_);
        const auto at = static_cast<std::uint64_t>(raw_->data_offset());
        const JpegFrame frame = jpeg_frame(file, at, file.size() - at);
        needs_sony_decoder = frame.sony_tile(data().sizes.raw_width, data().sizes.raw_height);
        jpeg_checked_ = true;
    }
    // LibRaw's Deflate decoder handles only floating-point samples (TIFF SampleFormat 3).
    if ((decoder.decoder_flags & LIBRAW_DECODER_UNSUPPORTED_FORMAT) != 0 || needs_sony_decoder ||
        (name == "panasonic_load_raw()" && unpacker.pana_encoding == 8) ||
        (name == "deflate_dng_load_raw()" && unpacker.tiff_sampleformat != 3)) {
        throw FormatError(std::string("LibRaw ") + libraw_version() +
                          " cannot decode the compression of this file (such as High Efficiency of "
                          "Nikon cameras or JPEG XL); record or convert with lossless compression");
    }
}

/// The TIFF directory of the image of a DNG file; nothing where it cannot be told.
const TiffDirectory* RawFile::dng_directory() const {
    if (data().idata.dng_version == 0) {
        return nullptr;
    }
    const auto found = entries_.directories.find(raw_->dng_directory(data().rawparams.shot_select));
    if (found == entries_.directories.end() || found->second.width != data().sizes.raw_width ||
        found->second.height != data().sizes.raw_height) {
        return nullptr;
    }
    return &found->second;
}

/// The colours of the filters from the first pixel of the image on, row by row: 4 letters for a
/// pattern of 2 x 2 pixels, 36 for the 6 x 6 of X-Trans, 16 for one of 2 x 8. Empty for a sensor
/// without colour filters.
std::string RawFile::pattern() {
    const libraw_iparams_t& camera = data().idata;
    // A DNG file names the pattern itself. LibRaw knows those of 2 columns and of X-Trans, the
    // latter at a wrong place in files that name Fujifilm.
    if (const TiffDirectory* directory = dng_directory()) {
        const DngFilters filters =
            dng_filters(*directory, data().sizes.top_margin, data().sizes.left_margin);
        // The colours of CFAPattern (TIFF/EP): red, green, blue, cyan, magenta, yellow, white.
        constexpr std::string_view names = "RGBCMYW";
        std::string text;
        for (const std::uint32_t colour : filters.colours) {
            if (colour >= names.size()) {
                text.clear();
                break;
            }
            text.push_back(names[colour]);
        }
        if (!text.empty()) {
            // Filters of one colour are none.
            if (text.find_first_not_of(text.front()) == std::string::npos) {
                return {};
            }
            // Four letters alone stand for the 2 x 2 pixels of a Bayer sensor.
            if (directory->layout != 1) {
                return text + " (CFALayout " + std::to_string(directory->layout) + ")";
            }
            if (text.size() == 4 && filters.rows != 2) {
                return text + " (" + std::to_string(filters.rows) + "x" +
                       std::to_string(filters.columns) + ")";
            }
            if (text.size() < 4) {
                return text;
            }
            // Some files name the 2 x 2 pixels of a Bayer sensor several times.
            const auto at = [&](std::size_t row, std::size_t column) {
                return text[row % filters.rows * filters.columns + column % filters.columns];
            };
            bool repeated = true;
            for (std::size_t row = 0; row < filters.rows * 2; ++row) {
                for (std::size_t column = 0; column < filters.columns * 2; ++column) {
                    repeated = repeated && at(row, column) == at(row % 2, column % 2);
                }
            }
            return repeated ? std::string{at(0, 0), at(0, 1), at(1, 0), at(1, 1)} : text;
        }
    }
    if (camera.filters == 0 || camera.colors == 1) {
        return {};
    }
    const auto letters = [&](int rows, int columns) {
        std::string text;
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < columns; ++column) {
                text.push_back(camera.cdesc[raw_->COLOR(row, column) & 3]);
            }
        }
        return text;
    };
    constexpr unsigned x_trans = 9;
    if (camera.filters == x_trans) {
        return letters(6, 6);
    }
    const std::string full = letters(8, 2);
    const std::string_view first = std::string_view(full).substr(0, 4);
    for (std::size_t at = 4; at < full.size(); at += 4) {
        if (std::string_view(full).substr(at, 4) != first) {
            return full;
        }
    }
    return std::string(first);
}

/// A number LibRaw holds in single precision as the file most likely gives it: 0.01 rather than
/// 0.0099999997765.
double decimal(float value) {
    // Six significant digits are held by every float.
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(6) << value;
    return parse_real(text.str()).value_or(static_cast<double>(value));
}

std::string camera_name(const libraw_iparams_t& camera) {
    const std::string make(camera.make, strnlen(camera.make, sizeof camera.make));
    const std::string model(camera.model, strnlen(camera.model, sizeof camera.model));
    if (make.empty() || model.starts_with(make)) {
        return model;
    }
    return model.empty() ? make : make + " " + model;
}

ImageMetadata RawFile::metadata() {
    ImageMetadata result;
    const auto add = [&](std::string name, HeaderValue value, std::string comment) {
        result.keywords.push_back({std::move(name), std::move(value), std::move(comment)});
    };
    if (std::string name = camera_name(data().idata); !name.empty()) {
        add("INSTRUME", std::move(name), "camera");
    }
    const libraw_imgother_t& other = data().other;
    if (other.shutter > 0.0F) {
        add("EXPTIME", decimal(other.shutter), "[s] exposure time");
    }
    // The Exif entry holds 16 bits; 65535 stands for a higher speed given elsewhere, which LibRaw
    // reads for some cameras only.
    if (other.iso_speed > 0.0F && other.iso_speed != 65535.0F) {
        // GAIN as well: the setting by which frames are grouped and compared with their masters.
        add("GAIN", decimal(other.iso_speed), "ISO speed");
        add("ISOSPEED", decimal(other.iso_speed), "ISO speed");
    }
    // The bits of the largest number, after any curve or table.
    if (data().color.maximum > 0) {
        add("READOUTM", std::to_string(std::bit_width(data().color.maximum)) + " bit",
            "bit depth of the raw data");
    }
    // The clock of the camera shows no time zone. Only where the file gives the offset from UTC
    // can the date of the FITS Standard, which is in UTC, be told.
    const CaptureTime& time = entries_.time;
    auto local = exif_moment(time.local);
    const auto offset = local ? exif_offset(time.offset) : std::nullopt;
    if (!local) {
        local = exif_moment(time.digitized);
    }
    // The date of a DNG file itself is that of its conversion.
    if (!local && data().idata.dng_version == 0) {
        constexpr std::string_view crw = "HEAPCCDR";
        const auto head = file_head(path_);
        local = moment_of_timestamp(other.timestamp,
                                    std::memcmp(head.data() + 6, crw.data(), crw.size()) == 0);
    }
    if (local && offset) {
        add("DATE-OBS", moment_text(*local - *offset), "start of the exposure, UTC");
    }
    if (local) {
        add("DATE-LOC", moment_text(*local), "start of the exposure, clock of the camera");
    }
    // Without an electronic lens (a telescope) cameras give no aperture, and some of them a focal
    // length that is not that of the telescope.
    if (other.aperture > 0.0F) {
        if (other.focal_len > 0.0F) {
            add("FOCALLEN", decimal(other.focal_len), "[mm] focal length of the lens");
        }
        add("FOCRATIO", decimal(other.aperture), "focal ratio of the lens");
    }
    if (std::string colours = pattern(); !colours.empty()) {
        add("BAYERPAT", std::move(colours), "colours of the sensor, top row first");
    }
    return result;
}

ImageFileInfo RawFile::info() {
    ImageFileInfo result;
    result.format = FileFormat::raw;
    result.width = data().sizes.width;
    result.height = data().sizes.height;
    result.channels = 1;
    result.sample_format = SampleFormat::uint16;
    result.raw_bytes =
        std::uint64_t{data().sizes.raw_width} * data().sizes.raw_height * sizeof(std::uint16_t);
    result.metadata = metadata();
    result.row_order = RowOrder::top_down;
    result.image_index = image_;
    result.image_count = images();
    return result;
}

/// The pixels of a DNG file that read_dng_mosaic decodes; nothing where LibRaw does.
std::optional<DngPixels> RawFile::dng_pixels() const {
    const TiffDirectory* directory = dng_directory();
    if (directory == nullptr || !dng_mosaic_readable(*directory)) {
        return std::nullopt;
    }
    constexpr unsigned intel = 0x4949;
    constexpr unsigned version_1_1 = 0x01010000;
    DngPixels pixels;
    pixels.path = path_;
    pixels.directory = *directory;
    pixels.little_endian = raw_->get_internal_data_pointer()->unpacker_data.order == intel;
    pixels.long_differences = data().idata.dng_version < version_1_1;
    return pixels;
}

/// LibRaw returns success if it cannot start a scan, even part way through a tiled image.
void RawFile::check_jpeg_tiles(const ExecutionContext& context) const {
    const std::string_view decoder(raw_->unpack_function_name());
    if (jpeg_checked_ ||
        (decoder != "lossless_jpeg_load_raw()" && decoder != "sony_ljpeg_load_raw()")) {
        return;
    }
    InputFile file(path_);
    const auto offset = static_cast<std::uint64_t>(raw_->data_offset());
    const auto check = [&](std::uint64_t at, std::uint64_t size, std::size_t columns,
                           std::size_t rows) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const JpegFrame frame = jpeg_frame(file, at, size);
        if (columns && !frame.sony_tile(columns, rows)) {
            refuse(LIBRAW_DATA_ERROR);
        }
    };
    if (decoder == "lossless_jpeg_load_raw()") {
        check(offset, file.size() - offset, 0, 0);
        return;
    }
    const auto& unpacker = raw_->get_internal_data_pointer()->unpacker_data;
    const unsigned width = data().sizes.raw_width;
    const unsigned height = data().sizes.raw_height;
    if (std::cmp_equal(unpacker.tile_length, std::numeric_limits<int>::max())) {
        check(offset, file.size() - offset, width, height);
        return;
    }
    for (const auto& [index, tile] : entries_.directories) {
        if (tile.offsets_at != offset || !tile.tiled()) {
            continue;
        }
        std::size_t i = 0;
        for (std::size_t y = 0; y < height; y += tile.tile_height) {
            for (std::size_t x = 0; x < width; x += tile.tile_width, ++i) {
                if (i >= tile.offsets.size() || i >= tile.lengths.size()) {
                    refuse(LIBRAW_DATA_ERROR);
                }
                check(tile.offsets[i], tile.lengths[i],
                      std::min<std::size_t>(tile.tile_width, width - x),
                      std::min<std::size_t>(tile.tile_height, height - y));
            }
        }
        return;
    }
    refuse(LIBRAW_DATA_ERROR);
}

/// Decodes the pixels with LibRaw.
void RawFile::unpack(const ExecutionContext& context) {
    check_jpeg_tiles(context);
    struct Progress {
        const ExecutionContext& context;
        /// What the caller's function threw: LibRaw would take it for an error of the file.
        std::exception_ptr thrown;
    } progress{context, {}};
    // LibRaw tells only the beginning and the end.
    raw_->set_progress_handler(
        [](void* data, LibRaw_progress, int iteration, int expected) {
            auto& told = *static_cast<Progress*>(data);
            try {
                if (expected > 0) {
                    told.context.report_progress(
                        std::clamp(static_cast<double>(iteration) / expected, 0.0, 1.0));
                }
            } catch (...) {
                told.thrown = std::current_exception();
                return 1;
            }
            return told.context.cancel_requested() ? 1 : 0;
        },
        &progress);
    raw_->decode_on(context);
    int error = LIBRAW_SUCCESS;
    {
        const CancelWatch watch(*raw_, context);
        error = raw_->unpack();
    }
    raw_->set_progress_handler(nullptr, nullptr);
    if (progress.thrown) {
        std::rethrow_exception(progress.thrown);
    }
    if (raw_->stopped()) {
        std::rethrow_exception(raw_->stopped());
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    if (error != LIBRAW_SUCCESS) {
        refuse(error);
    }
    if (damaged_) {
        refuse(LIBRAW_DATA_ERROR);
    }
}

Image RawFile::read(const ExecutionContext& context) {
    // Before the pixels are unpacked, so that it is what inspect_raw gives.
    ImageFileInfo info = this->info();
    // Decoding takes nearly all of the time.
    const ExecutionContext decoding = context.part(0.0, 0.9);
    const libraw_image_sizes_t& sizes = data().sizes;
    std::vector<std::uint16_t> decoded;
    const std::uint16_t* pixels = nullptr;
    std::size_t pitch = 0;
    // LibRaw shares a curve between directories. The selected image can inherit only IFD0's.
    if (const auto* directory = dng_directory()) {
        const auto first = entries_.directories.find(0);
        const auto& table = directory->curve.empty() && first != entries_.directories.end()
                                ? first->second.curve
                                : directory->curve;
        auto& curve = raw_->imgdata.color.curve;
        for (std::size_t i = 0; i < std::size(curve); ++i) {
            curve[i] = static_cast<std::uint16_t>(
                table.empty() ? i : table[std::min(i, table.size() - 1)]);
        }
    }
    if (const auto dng = dng_pixels()) {
        decoded = read_dng_mosaic(*dng, data().rawparams.max_raw_memory_mb, decoding);
        pixels = decoded.data();
        pitch = sizes.raw_width;
    } else {
        unpack(decoding);
        pixels = data().rawdata.raw_image;
        pitch = sizes.raw_pitch / sizeof(std::uint16_t);
    }
    if (pixels == nullptr) {
        throw FormatError("the file holds no mosaic of the sensor");
    }
    const std::size_t left = sizes.left_margin;
    const std::size_t top = sizes.top_margin;
    if (left + info.width > pitch || top + info.height > sizes.raw_height) {
        throw FormatError("the raw file gives an image area outside its sensor");
    }

    Image image = Image::uninitialized(info.width, info.height, 1);
    image.metadata() = std::move(info.metadata);
    const std::span<float> out = image.samples();
    constexpr std::size_t rows_per_block = 64;
    parallel_for(info.height, rows_per_block, context.part(0.9, 1.0),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t row = begin; row < end; ++row) {
                         const std::uint16_t* source = pixels + (top + row) * pitch + left;
                         const auto target = out.subspan(row * info.width, info.width);
                         std::transform(
                             source, source + info.width, target.begin(), [&](std::uint16_t value) {
                                 return normalize(decoded.empty() ? value
                                                                  : data().color.curve[value]);
                             });
                     }
                 });
    return image;
}

} // namespace

std::string raw_decoder() { return std::string("LibRaw ") + libraw_version(); }

ImageFileInfo inspect_raw(const std::filesystem::path& path, std::size_t image) {
    RawFile file(path, image);
    file.check();
    return file.info();
}

std::vector<FileImage> list_raw(const std::filesystem::path& path) {
    const std::size_t count = RawFile(path, 0).images();
    std::vector<FileImage> images;
    for (std::size_t i = 0; i < count; ++i) {
        FileImage image;
        image.index = i;
        try {
            const ImageFileInfo info = inspect_raw(path, i);
            image.width = info.width;
            image.height = info.height;
            image.channels = info.channels;
            image.sample_format = info.sample_format;
        } catch (const FormatError& error) {
            if (count == 1) {
                throw;
            }
            image.problem = error.what();
        }
        images.push_back(std::move(image));
    }
    return images;
}

Image read_raw(const std::filesystem::path& path, std::size_t image,
               const ExecutionContext& context) {
    RawFile file(path, image);
    file.check();
    return file.read(context);
}

} // namespace starbench::detail
