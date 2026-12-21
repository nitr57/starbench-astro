// SPDX-License-Identifier: GPL-3.0-or-later

// Selection by similarity (starbench/similarity.h) and Document::select_similar.

#include "document/document_implementation.h"
#include "document/selection_making.h"
#include "multiscale/plane_filters.h"
#include "process/parallel.h"
#include "processes/midtone_transfer.h"

#include <starbench/display.h>
#include <starbench/document.h>
#include <starbench/similarity.h>
#include <starbench/statistics.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace {

/// Pixels per block of the loop over the image.
constexpr std::size_t pixels_per_block = std::size_t{1} << 14U;

std::string number_text(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

/// The values of the pixels as they are measured: the channels a display shows, each through
/// its transfer when measured as shown stretched, and smoothed when asked to.
class Measured {
  public:
    /// The statistics of the stretched measure take statistics, the smoothing takes smoothing of
    /// the progress.
    Measured(const Image& image, SimilarityMeasure measure, double smoothing,
             const ExecutionContext& statistics, const ExecutionContext& smoothed)
        : image_(image), channels_(display_channel_count(image)) {
        if (measure == SimilarityMeasure::stretched) {
            std::vector<ChannelStatistics> channels = image_statistics(image, statistics);
            channels.resize(channels_);
            for (const DisplayTransfer& transfer : suggest_display_transfers(channels)) {
                transfers_.emplace_back(transfer.black, transfer.midtone, transfer.white);
            }
        }
        if (smoothing > 0.0) {
            smooth(smoothing, smoothed);
        }
    }

    [[nodiscard]] std::size_t channels() const noexcept { return channels_; }

    /// The value of channel c at pixel i.
    [[nodiscard]] double at(std::size_t c, std::size_t i) const {
        return smoothed_.empty() ? value(c, i) : static_cast<double>(smoothed_[c][i]);
    }

  private:
    /// The value of channel c at pixel i before smoothing.
    [[nodiscard]] double value(std::size_t c, std::size_t i) const {
        const float sample = image_.plane(c)[i];
        // One transfer for all channels when they are linked; the display has one per channel.
        return static_cast<double>(
            transfers_.empty() ? sample : transfers_[std::min(c, transfers_.size() - 1)](sample));
    }

    /// Replaces the values by their smoothed copy (see the top of starbench/similarity.h).
    void smooth(double smoothing, const ExecutionContext& context) {
        const std::size_t count = image_.plane_size();
        smoothed_.resize(channels_);
        for (detail::PlaneBuffer& plane : smoothed_) {
            plane = detail::PlaneBuffer(count);
        }
        detail::parallel_for(count, pixels_per_block, context.part(0.0, 0.1),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t c = 0; c < channels_; ++c) {
                                     float* plane = smoothed_[c].data();
                                     for (std::size_t i = begin; i < end; ++i) {
                                         // value is a float widened to double.
                                         plane[i] = static_cast<float>(value(c, i));
                                     }
                                 }
                             });
        // The pixels without a value: a NaN, or an infinity, among their measured values.
        std::vector<std::span<const float>> planes;
        for (const detail::PlaneBuffer& plane : smoothed_) {
            planes.emplace_back(plane);
        }
        const std::vector<std::uint8_t> usable = detail::finite_mask(planes, context);
        const detail::SymmetricKernel kernel = detail::gaussian_kernel(smoothing);
        const detail::PlaneSize size{.width = image_.width(), .height = image_.height()};
        std::vector<float> denominators;
        const double share = 0.85 / static_cast<double>(channels_);
        for (std::size_t c = 0; c < channels_; ++c) {
            const std::span<float> plane(smoothed_[c]);
            detail::smooth_plane(plane, plane, size, kernel, usable, denominators,
                                 context.part(0.1 + share * static_cast<double>(c),
                                              0.1 + share * static_cast<double>(c + 1)));
        }
        if (usable.empty()) {
            return;
        }
        // smooth_plane fills them in from their neighbours; they keep no value.
        detail::parallel_for(count, pixels_per_block, context.part(0.95, 1.0),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     if (usable[i] != 0) {
                                         continue;
                                     }
                                     for (detail::PlaneBuffer& plane : smoothed_) {
                                         plane[i] = std::numeric_limits<float>::quiet_NaN();
                                     }
                                 }
                             });
    }

    const Image& image_;
    std::size_t channels_;
    std::vector<detail::MidtoneTransfer> transfers_;
    /// The smoothed values by channel, or nothing without smoothing.
    std::vector<detail::PlaneBuffer> smoothed_;
};

/// The smoothstep of the soft edge.
double smooth_step(double u) { return u * u * (3.0 - 2.0 * u); }

/// The run of pixels to fill from, on the stack of the seed fill.
struct Run {
    std::size_t x = 0;
    std::size_t y = 0;
};

/// Keeps the weights of the pixels connected to the seed through pixels of weight above 0
/// (4-connectivity) and sets all others to 0: the scan-line seed fill of starbench/similarity.h.
void keep_connected(float* weights, std::size_t width, std::size_t height, std::size_t seed_x,
                    std::size_t seed_y, const ExecutionContext& context) {
    std::vector<std::uint8_t> filled(width * height, 0);
    const auto open = [&](std::size_t x, std::size_t y) {
        const std::size_t i = y * width + x;
        return weights[i] > 0.0F && filled[i] == 0;
    };
    std::vector<Run> stack{Run{seed_x, seed_y}};
    std::size_t runs = 0;
    while (!stack.empty()) {
        const Run run = stack.back();
        stack.pop_back();
        if (!open(run.x, run.y)) {
            // Filled by another run since it was pushed.
            continue;
        }
        if ((++runs & 0xFFFU) == 0 && context.cancel_requested()) {
            throw ProcessCancelled();
        }
        // The whole run of open pixels through the start, filled.
        std::size_t left = run.x;
        while (left > 0 && open(left - 1, run.y)) {
            --left;
        }
        std::size_t right = run.x + 1;
        while (right < width && open(right, run.y)) {
            ++right;
        }
        std::fill(filled.begin() + static_cast<std::ptrdiff_t>(run.y * width + left),
                  filled.begin() + static_cast<std::ptrdiff_t>(run.y * width + right),
                  std::uint8_t{1});
        // The start of every run of open pixels next to it in the rows above and below.
        for (const bool above : {true, false}) {
            if ((above && run.y == 0) || (!above && run.y + 1 == height)) {
                continue;
            }
            const std::size_t y = above ? run.y - 1 : run.y + 1;
            std::size_t x = left;
            while (x < right) {
                if (!open(x, y)) {
                    ++x;
                    continue;
                }
                stack.push_back(Run{x, y});
                while (x < right && open(x, y)) {
                    ++x;
                }
            }
        }
    }
    const std::size_t count = width * height;
    detail::parallel_for(count, std::size_t{1} << 16U, context.part(0.0, 1.0),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t i = begin; i < end; ++i) {
                                 if (filled[i] == 0) {
                                     weights[i] = 0.0F;
                                 }
                             }
                         });
}

/// The words of a step that made the selection from the pixels similar to a seed.
std::string similar_description(const SimilarPixels& similar, double feather,
                                SelectionCombination combination) {
    const std::string seed =
        "(" + std::to_string(static_cast<long long>(std::floor(similar.seed.x))) + ", " +
        std::to_string(static_cast<long long>(std::floor(similar.seed.y))) + ")";
    std::string text;
    switch (combination) {
    case SelectionCombination::replace:
        text = "Select similar to " + seed;
        break;
    case SelectionCombination::add:
        text = "Add similar to " + seed + " to the selection";
        break;
    case SelectionCombination::subtract:
        text = "Subtract similar to " + seed + " from the selection";
        break;
    case SelectionCombination::intersect:
        text = "Intersect the selection with similar to " + seed;
        break;
    }
    text += " (tolerance " + number_text(similar.tolerance);
    if (similar.softness > 0.0) {
        text += ", softness " + number_text(similar.softness);
    }
    if (!similar.contiguous) {
        text += ", everywhere";
    }
    if (similar.measure == SimilarityMeasure::samples) {
        text += ", sample values";
    }
    if (similar.smoothing > 0.0) {
        text += ", smoothing " + number_text(similar.smoothing) + " px";
    }
    if (feather > 0.0) {
        text += ", feather " + number_text(feather) + " px";
    }
    return text + ")";
}

} // namespace

std::optional<std::string> similar_pixels_problem(const SimilarPixels& similar, std::size_t width,
                                                  std::size_t height) {
    const double x = similar.seed.x;
    const double y = similar.seed.y;
    if (!(std::isfinite(x) && std::isfinite(y) && x >= 0.0 && y >= 0.0 &&
          x < static_cast<double>(width) && y < static_cast<double>(height))) {
        return "The point (" + number_text(x) + ", " + number_text(y) +
               ") lies outside the image of " + std::to_string(width) + " x " +
               std::to_string(height) +
               " pixels; the seed of a selection by similarity must lie "
               "in it.";
    }
    const struct {
        const char* name;
        double value;
    } ranges[] = {{"tolerance", similar.tolerance}, {"softness", similar.softness}};
    for (const auto& range : ranges) {
        if (!(range.value >= 0.0 && range.value <= largest_similarity_tolerance)) {
            return std::string("The ") + range.name + " is " + number_text(range.value) +
                   ", but it must be from 0 to " + number_text(largest_similarity_tolerance) + ".";
        }
    }
    if (!(similar.smoothing >= 0.0 && similar.smoothing <= largest_similarity_smoothing)) {
        return "The smoothing is " + number_text(similar.smoothing) +
               " px, but it must be from 0 to " + number_text(largest_similarity_smoothing) +
               " px.";
    }
    switch (similar.measure) {
    case SimilarityMeasure::stretched:
    case SimilarityMeasure::samples:
        return std::nullopt;
    }
    return std::string("The measure of the similarity is not one that the engine knows.");
}

Image similar_pixel_weights(const Image& image, const SimilarPixels& similar,
                            const ExecutionContext& context) {
    if (image.empty()) {
        throw std::invalid_argument("A selection by similarity needs an image of at least one "
                                    "pixel.");
    }
    if (const auto problem = similar_pixels_problem(similar, image.width(), image.height())) {
        throw std::invalid_argument(*problem);
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const bool stretched = similar.measure == SimilarityMeasure::stretched;
    const bool smoothed = similar.smoothing > 0.0;
    // The parts of the progress: statistics, smoothing, weights and the fill.
    double stretch_share = stretched ? 0.4 : 0.0;
    double smooth_share = stretch_share;
    if (smoothed) {
        stretch_share = stretched ? 0.1 : 0.0;
        smooth_share = 0.7;
    }
    const double weigh_share = similar.contiguous ? smooth_share + (1.0 - smooth_share) * 0.6 : 1.0;
    const Measured measured(image, similar.measure, similar.smoothing,
                            context.part(0.0, stretch_share),
                            context.part(stretch_share, smooth_share));
    const std::size_t width = image.width();
    const auto seed_x = static_cast<std::size_t>(similar.seed.x);
    const auto seed_y = static_cast<std::size_t>(similar.seed.y);
    const std::size_t seed = seed_y * width + seed_x;
    const std::size_t channels = measured.channels();
    std::vector<double> reference(channels);
    for (std::size_t c = 0; c < channels; ++c) {
        reference[c] = measured.at(c, seed);
        if (!std::isfinite(reference[c])) {
            throw std::domain_error(
                "The pixel at (" + std::to_string(seed_x) + ", " + std::to_string(seed_y) +
                ") has no value to compare with (it is " + number_text(reference[c]) + ").");
        }
    }

    const double tolerance = similar.tolerance;
    const double softness = similar.softness;
    Image weights = Image::uninitialized(width, image.height(), 1);
    float* out = weights.samples().data();
    detail::parallel_for(
        image.plane_size(), pixels_per_block, context.part(smooth_share, weigh_share),
        [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                double sum = 0.0;
                for (std::size_t c = 0; c < channels; ++c) {
                    const double difference = measured.at(c, i) - reference[c];
                    sum += difference * difference;
                }
                // NaN (and an infinite difference) fails every comparison below: weight 0.
                const double distance =
                    channels == 1 ? std::sqrt(sum) : std::sqrt(sum / static_cast<double>(channels));
                double weight = 0.0;
                if (distance <= tolerance) {
                    weight = 1.0;
                } else if (softness > 0.0 && distance < tolerance + softness) {
                    weight = smooth_step(1.0 - (distance - tolerance) / softness);
                }
                out[i] = static_cast<float>(weight);
            }
        });
    // The seed is at distance 0 from itself, whatever rounding does.
    out[seed] = 1.0F;
    if (similar.contiguous) {
        keep_connected(out, width, image.height(), seed_x, seed_y, context.part(weigh_share, 1.0));
    }
    context.report_progress(1.0);
    return weights;
}

void Document::select_similar(const SimilarPixels& similar, double feather,
                              SelectionCombination combination, const ExecutionContext& context) {
    Implementation& self = implementation();
    detail::DocumentState state = self.current();
    if (const auto problem = similar_pixels_problem(similar, state.width, state.height)) {
        throw DocumentError(*problem);
    }
    detail::check_feather(feather);
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const std::shared_ptr<const Image> composite = self.render(context.part(0.0, 0.2));
    Image made;
    try {
        made = similar_pixel_weights(*composite, similar, context.part(0.2, 0.7));
    } catch (const std::domain_error& error) {
        throw DocumentError(std::string(error.what()) +
                            " Choose a pixel of the image that has a value.");
    }
    Selection selection = detail::combine_selection(state.selection, std::move(made), feather,
                                                    combination, context.part(0.7, 1.0));
    self.check_weights(*selection.image(), "The selection");
    state.selection = std::move(selection);
    self.record(std::move(state),
                HistoryStep{.kind = StepKind::set_selection,
                            .description = similar_description(similar, feather, combination),
                            .target = std::nullopt,
                            .process = std::nullopt,
                            .replayable = false},
                context);
}

} // namespace starbench
