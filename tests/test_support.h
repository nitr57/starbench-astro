// SPDX-License-Identifier: GPL-3.0-or-later

// Helpers shared by the tests.

#pragma once

#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::test {

/// A new, empty directory for one test, below the build directory. Removes what an earlier run
/// left there.
std::filesystem::path fresh_directory(std::string_view name);

/// Writes bytes to a file, replacing it.
void write_file(const std::filesystem::path& path, std::string_view bytes);

/// Reads a whole file.
std::string read_file(const std::filesystem::path& path);

/// The bytes of a FITS file with the value of its DATE record blanked. The writer sets DATE to
/// the time of the save (FITS Standard 4.4.2.1), so two files of the same image written at
/// different times differ there and nowhere else; tests that compare the bytes of files compare
/// them so. Bytes without such a record before the END of the first header stay as they are.
std::string without_written_date(std::string bytes);

/// Names of the entries of a directory, sorted.
std::vector<std::string> directory_entries(const std::filesystem::path& directory);

/// The processes of Starbench itself: every process of the list but the bridges to external
/// tools (ProcessDeclaration::external_tool), which need their program and are not repeatable,
/// the processes that need an astrometric solution (ProcessDeclaration::needs_solution) and
/// Convert to sRGB (ProcessDeclaration::every_layer), which needs a colour profile: both refuse
/// the images of the generic tests. tests/external_bridge_test.cpp covers the bridges with a
/// fake program, tests/sky_mosaic_test.cpp the solved images and tests/convert_to_srgb_test.cpp
/// the images with a profile.
std::vector<const Process*> builtin_processes();

/// The defaults of the process, for tests that run every process without the star catalogue and
/// other images: a process whose defaults ask one of them (Process::needs_catalogue, the colour
/// calibration that fits its factors; Process::needs_images, the linear fit to a reference) gets
/// the option "given" of a choice with which it asks neither (given factors, given functions), or
/// else the first option of a choice that does so.
ParameterSet defaults_without_catalogue(const Process& process);

/// An image with random samples, mostly in 0..1 but also some below 0, above 1 and NaN, and with
/// header keywords and an ICC profile. The same arguments give the same image.
Image varied_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed = 1);

/// Whether two images have the same size, bit-identical samples (so NaN equals NaN) and equal
/// metadata.
bool identical(const Image& a, const Image& b);

/// Sets some samples of an image to the special values every process must handle, at positions
/// that depend on seed: NaN (quiet, negative and signalling), both infinities, both zeros,
/// subnormal numbers of both signs, the largest float, and values far below 0 and above 1.
void add_special_values(Image& image, unsigned seed = 1);

// --- GPU devices ------------------------------------------------------------------------------
//
// Every test that needs a device runs once on each usable device, with the Khronos validation
// layer (including synchronisation validation) when it is installed, and checks at its end, after
// the device and everything created from it are gone, that the layer reported nothing.
//
// Environment variables:
// - STARBENCH_REQUIRE_GPU=1: fail instead of skipping when there is no usable device.
// - STARBENCH_REQUIRE_VALIDATION=1: fail instead of running without validation when the
//   validation layer is not installed.

/// The value of an environment variable, or an empty string.
std::string environment(const char* name);

/// Whether STARBENCH_REQUIRE_GPU=1 and STARBENCH_REQUIRE_VALIDATION=1 are set.
bool require_gpu();
bool require_validation();

/// The usable devices, listed once per test program.
const GpuDeviceList& device_list();

/// The index of the device a test runs on: one run per usable device (a Catch2 generator). Skips
/// the test if there is none, or fails it if a device is required.
std::size_t device_under_test();

/// Validation messages of one device, collected by its message handler, so that those reported
/// while the device is destroyed are seen as well.
class ValidationMessages {
  public:
    /// Options that enable validation and report into this collector.
    [[nodiscard]] GpuDeviceOptions options() const;

    /// Checks that nothing was reported. Call it when everything of the device is destroyed.
    void check_none() const;

  private:
    struct Collected {
        std::mutex mutex;
        std::vector<std::string> messages;
    };
    std::shared_ptr<Collected> collected_ = std::make_shared<Collected>();
};

/// Opens a device for a test, with validation if possible.
GpuDevice open_test_device(std::size_t index, const ValidationMessages& messages);

/// One GPU test on one device: opens the device, runs the body, destroys everything and checks
/// the validation messages.
void on_each_device(const std::function<void(GpuDevice& device)>& body);

/// One test of exact kernels on one device in every way of their 64-bit arithmetic the device
/// takes (gpu/float64_way.h): as on_each_device, the body runs once in the way the device chooses
/// for each kernel and, if that is the native way for some kernel, once more with the emulation
/// forced (force_float64_emulation of gpu/gpu_common.h).
void on_each_float64_way(const std::function<void(GpuDevice& device)>& body);

/// Builds FITS files byte by byte as the FITS Standard 4.0 describes them, independently of the
/// engine's writer: 80-character header records (4.1), the END record and space fill of the last
/// header block (4.4.1.1), big-endian data (5.2, 5.3) and zero fill of the last data block
/// (3.3.2), all in 2880-byte blocks (3.1).
class FitsBuilder {
  public:
    /// Adds one header record; text longer than 80 characters is a test error.
    FitsBuilder& record(std::string_view text);

    /// Adds the END record and fills the header block with spaces.
    FitsBuilder& end_header();

    /// Appends one big-endian value of the given size in bytes (1, 2, 4 or 8).
    FitsBuilder& big_endian(std::uint64_t bits, std::size_t size);

    FitsBuilder& u8(std::uint8_t value);
    FitsBuilder& i16(std::int16_t value);
    FitsBuilder& i32(std::int32_t value);
    FitsBuilder& i64(std::int64_t value);
    FitsBuilder& f32(float value);
    FitsBuilder& f64(double value);

    /// Fills the last data block with zero bytes.
    FitsBuilder& end_data();

    /// Appends raw bytes.
    FitsBuilder& raw(std::string_view data);

    [[nodiscard]] const std::string& bytes() const { return bytes_; }

    /// Writes the bytes to a file.
    void write(const std::filesystem::path& path) const;

  private:
    std::string bytes_;
};

} // namespace starbench::test
