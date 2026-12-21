// SPDX-License-Identifier: GPL-3.0-or-later

// Images whose floating-point samples are data numbers (counts of 0 to 65535, as some programs
// and capture software write floating-point files) rather than the range 0 to 1 the program
// works in. One rule finds them, shared by opening a file (scale_data_numbers), by calibration
// (CalibrationOptions::detect_data_numbers) and by the processes that assume 0 to 1
// (require_unit_range).

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace starbench {

/// The full scale of data numbers: the 16-bit range. Cameras of 8 to 16 bits write their counts
/// into it, and calibration's pedestals are counted in it (pedestal_data_numbers). A fixed
/// factor keeps the zero point and the linearity of the samples, which a scale by the extremes
/// of each image would change.
inline constexpr double data_number_full_scale = 65535.0;

/// The rule: samples are data numbers when more than half of the finite ones lie above 1. An
/// image with a few samples above 1 (bright stars of an image composed for a high dynamic range,
/// overshoots of a sharpening) is not.
[[nodiscard]] constexpr bool data_numbers_by_count(std::uint64_t finite,
                                                   std::uint64_t above_one) noexcept {
    return finite > 0 && 2 * above_one > finite;
}

/// Whether the samples are data numbers by data_numbers_by_count, counted on the threads of the
/// context.
[[nodiscard]] bool in_data_numbers(std::span<const float> samples,
                                   const ExecutionContext& context = {});

/// What scale_data_numbers did.
struct DataNumberScaling {
    /// The factor every sample was multiplied by: 1 / data_number_full_scale, or 1 when the
    /// image was left as it is.
    double factor = 1.0;
    /// The median of the finite samples before; 0 when the image was left as it is.
    double median = 0.0;

    [[nodiscard]] bool scaled() const noexcept { return factor != 1.0; }
};

/// Takes an image whose samples are data numbers (in_data_numbers over all its channels) to the
/// range 0 to 1, multiplying every sample by 1 / data_number_full_scale; samples above the full
/// scale stay above 1 and negative ones stay negative. The keywords DATAMIN and DATAMAX, which
/// describe the samples, are multiplied by the same factor, and a HISTORY keyword records the
/// scaling, so that the header saved with the image stays true. Other images are left as they
/// are, bit for bit.
DataNumberScaling scale_data_numbers(Image& image, const ExecutionContext& context = {});

/// The sentence that tells what scale_data_numbers did to the image of the file named: "<name>
/// stored its samples as data numbers (median 4928); they were divided by 65535 to the range 0
/// to 1."
[[nodiscard]] std::string data_number_notice(std::string_view name,
                                             const DataNumberScaling& scaling);

/// Throws ProcessError, naming the process (as "Arcsinh Stretch") and the channel, when a
/// channel of the image is in data numbers: the processes that assume samples of 0 to 1 (the
/// stretches, Curves) would turn such an image white or leave it unchanged without a word.
void require_unit_range(const Image& image, std::string_view process_label,
                        const ExecutionContext& context = {});

namespace detail {

/// The message of require_unit_range, which Auto Stretch gives as well: subject is "the image",
/// "the red channel", "the background of the red channel", ...
[[nodiscard]] std::string unit_range_refusal(std::string_view process_label,
                                             std::string_view subject, double median);

} // namespace detail

} // namespace starbench
