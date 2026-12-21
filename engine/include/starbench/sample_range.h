// SPDX-License-Identifier: GPL-3.0-or-later

// What a process says about samples outside 0 to 1, for a user interface or a script that shows
// it: those that the bridge of an external tool limited to that range before the tool saw them
// (RC-Astro, StarNet2, DeepSNR), those that the result of Pixel Math holds, and those that saving
// to integer samples limited (save_image and export_image). Samples above 1 are allowed in an
// image; these findings say where a step limited them or made them.

#pragma once

#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// Counts of samples outside 0 to 1.
struct SampleRangeCount {
    /// Finite samples above 1, and the highest of them (0 where there is none).
    std::size_t above = 0;
    double highest = 0.0;
    /// Finite samples below 0, and the lowest of them (0 where there is none).
    std::size_t below = 0;
    double lowest = 0.0;
    /// Infinite samples, of either sign.
    std::size_t infinite = 0;
    /// Samples without a value (NaN).
    std::size_t without_value = 0;

    /// Whether nothing was counted.
    [[nodiscard]] bool empty() const noexcept {
        return above == 0 && below == 0 && infinite == 0 && without_value == 0;
    }

    /// Counts a sample outside 0 to 1, a sample without a value or an infinite one; a sample
    /// within 0 to 1 counts nowhere.
    void count(float sample) noexcept {
        if (sample >= 0.0F && sample <= 1.0F) {
            return;
        }
        if (std::isnan(sample)) {
            ++without_value;
        } else if (std::isinf(sample)) {
            ++infinite;
        } else if (sample > 1.0F) {
            highest = above == 0 ? sample : std::fmax(highest, sample);
            ++above;
        } else {
            lowest = below == 0 ? sample : std::fmin(lowest, sample);
            ++below;
        }
    }

    /// Adds the counts of another part of the same image: the sums do not depend on the order in
    /// which the parts are added, nor do the extremes.
    void add(const SampleRangeCount& other) noexcept {
        if (other.above > 0) {
            highest = above == 0 ? other.highest : std::fmax(highest, other.highest);
        }
        if (other.below > 0) {
            lowest = below == 0 ? other.lowest : std::fmin(lowest, other.lowest);
        }
        above += other.above;
        below += other.below;
        infinite += other.infinite;
        without_value += other.without_value;
    }
};

/// What a step reports about samples outside 0 to 1, as findings
/// (std::shared_ptr<const SampleRangeFindings>), with the sentences it reported as cautions.
struct SampleRangeFindings {
    enum class Kind {
        /// A bridge limited the image to 0 to 1 before its external tool saw it: samples above 1
        /// became 1, those below 0 became 0, infinite ones 1 or 0 by their sign, and samples
        /// without a value 0. count holds what was limited: what lay beyond 0 to 1 there, the
        /// tool did not see. What the result holds is the tool's.
        limited,
        /// Pixel Math's result as the expression gave it, over the whole image, before a
        /// selection or the mask of a layer keeps what lay below: above and below count every
        /// finite sample outside 0 to 1; infinite and without_value only those where every
        /// sample the expression names at that pixel had a finite value (a division by 0, the
        /// square root of a negative number, a value too large for a float), also a sample named
        /// in a branch of if() that the pixel does not take.
        computed,
        /// A file was written with integer samples (SaveOptions::sample_format of
        /// starbench/image_io.h other than float32, or an export to PNG or JPEG), which hold 0 to
        /// 1 only: samples above 1 were stored as the largest value, those below 0 and those
        /// without a value as 0, infinite ones as the one or the other by their sign. count
        /// holds what was limited, counted in the pass that converts the samples; the file is
        /// written all the same.
        stored
    };
    Kind kind = Kind::limited;
    /// The external tool's name for limited ("StarNet2"); empty otherwise.
    std::string tool;
    /// For stored: the name of the file written, without its folder ("M42.tif"), and the
    /// sample format it holds as sample_format_name gives it ("u16"). Empty otherwise.
    std::string file;
    std::string sample_format;
    SampleRangeCount count;
    /// The cautions reported, in English.
    std::vector<std::string> warnings;
};

/// The factor that the advice of the cautions offers for scaling an image whose highest sample
/// is highest into 0 to 1 and back: the smallest whole number at least as large as highest,
/// at least 1.
[[nodiscard]] double sample_range_scale(double highest);

/// The caution of a file written with integer samples that limited count (SampleRangeFindings::
/// Kind::stored), in English: the file, how many samples lay outside 0 to 1 with their extremes,
/// that they were limited, and that a floating-point format keeps them. file is the file's name
/// (or the names of several files that count covers), sample_format the stored sample format
/// ("u16"). Empty where count is empty.
[[nodiscard]] std::string stored_range_caution(std::string_view file,
                                               std::string_view sample_format,
                                               const SampleRangeCount& count);

} // namespace starbench
