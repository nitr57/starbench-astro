// SPDX-License-Identifier: GPL-3.0-or-later

// Sources. S. Dimant (darkarchon), "EZ Soft Stretch", Cloudy Nights, 24 July 2020,
// topic 719344, first post (docs/provenance.md). The public description suggests
// fitting a line to the cumulative histogram to choose black and
// targeting a median. The fit, safeguards, channel linking and controls here are independent.
// The midtone curve and the midtone that takes a value to a target are in midtone_transfer.h.

#include <starbench/balanced_stretch.h>

#include "process/parallel.h"
#include "processes/midtone_transfer.h"
#include "statistics_range.h"

#include <starbench/data_numbers.h>

#include <algorithm>
#include <any>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <numeric>
#include <utility>
#include <vector>

namespace starbench {

namespace {

constexpr const char* label = "Balanced Stretch";

ProcessDeclaration balanced_declaration() {
    ProcessDeclaration d;
    d.identifier = "balanced_stretch";
    d.label = label;
    d.summary = "Gives a linear image a gentle first stretch with one curve for all channels "
                "and room for faint detail in the shadows.";
    d.description =
        "Fits a line to the dark end of each channel's cumulative histogram to find where "
        "the background begins. The lowest estimate sets the black point for all channels. "
        "Shadow reserve moves it down to keep more faint detail. Check the clipping figures "
        "below the plots before applying the stretch.\n\n"
        "The sky level is the mean of the channel medians. Only finite samples above zero "
        "count, so empty borders do not bias the stretch. At full strength the curve maps "
        "this level to Target median. A lower target can darken an already bright sky. "
        "The same curve acts on every channel, including any background colour cast.";
    d.credits = {Credit{.kind = CreditKind::idea,
                        .work = "EZ Soft Stretch",
                        .program = {},
                        .author = "S. Dimant",
                        .licence = {},
                        .address = "https://www.cloudynights.com/forums/topic/719344/"}};
    d.keeps_size = true;
    d.keeps_linearity = false;
    d.stretches = true;
    d.assumes_unit_range = true;
    d.reduced_preview = ReducedPreview::full;
    d.gpu = GpuImplementation{.tolerance = detail::midtone_transfer_gpu_tolerance};
    d.parameters = {
        ParameterDeclaration{
            .identifier = "target_median",
            .label = "Target median",
            .help = "Sky brightness at full strength. Start at 0.20 and raise it to reveal "
                    "fainter structure along with more background noise.",
            .kind = RealParameter{.default_value = 0.20,
                                  .minimum = 0.01,
                                  .maximum = 0.50,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false},
        ParameterDeclaration{
            .identifier = "strength",
            .label = "Strength",
            .help = "How far the black point, white point and sky level move towards their "
                    "targets. At zero, values in the range from 0 to 1 stay unchanged.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false},
        ParameterDeclaration{
            .identifier = "shadow_reserve",
            .label = "Shadow reserve",
            .help = "Extra room below the fitted black point as a fraction of its distance "
                    "from the sky. Increase it to protect faint shadows or lower it for "
                    "more contrast.",
            .kind = RealParameter{.default_value = 0.10,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false},
        ParameterDeclaration{
            .identifier = "auto_white",
            .label = "Automatic white point",
            .help = "Use the brightest finite sample as white, with a minimum of twice the "
                    "sky level. White stays at 1 if the sky is already the brightest value "
                    "or the estimate reaches 1. Switch off to keep white at 1.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = false}};
    return d;
}

// Measure relative to the median so that the resolution follows even a very dark linear sky.
constexpr std::size_t bins = 16384;
struct Tail {
    std::vector<std::size_t> counts = std::vector<std::size_t>(bins);
    float peak = 0.0F;
    std::size_t at_peak = 0;

    void include(float value, std::size_t count) {
        if (value > peak) {
            peak = value;
            at_peak = count;
        } else if (value == peak) {
            at_peak += count;
        }
    }
};

// Fit brightness against cumulative share at 0.1%, 0.2%, ..., 1%. The intercept estimates
// the foot without a single cold pixel setting black. Stay at or below the lower edge of
// the first rank's bin. A tied tail gives no slope, so leave the shadows open.
double fitted_foot(const Tail& tail, double median, std::size_t count) {
    constexpr std::size_t ranks = 10;
    std::array<double, ranks> levels{};
    std::size_t bin = 0;
    std::size_t cumulative = tail.counts[0];
    for (std::size_t i = 0; i < ranks; ++i) {
        const auto rank = static_cast<std::size_t>(static_cast<double>(count - 1) *
                                                   (static_cast<double>(i + 1) / 1000.0));
        while (cumulative <= rank && bin + 1 < bins) {
            cumulative += tail.counts[++bin];
        }
        levels[i] = median * (static_cast<double>(bin) / bins);
    }
    if (levels.front() == levels.back()) {
        return 0.0;
    }
    const double centre = (ranks + 1.0) / 2.0;
    double covariance = 0.0;
    double variance = 0.0;
    for (std::size_t i = 0; i < ranks; ++i) {
        const double x = static_cast<double>(i + 1) - centre;
        covariance += x * levels[i];
        variance += x * x;
    }
    const double mean = std::accumulate(levels.begin(), levels.end(), 0.0) / ranks;
    return std::clamp(mean - centre * covariance / variance, 0.0, levels.front());
}

Tail measure_tail(std::span<const float> samples, double median, const ExecutionContext& context) {
    constexpr std::size_t block = 65536;
    std::vector<Tail> slots(detail::parallel_slot_count(samples.size(), block, context));
    const double scale = bins / median;
    detail::parallel_for_slots(
        samples.size(), block, context, [&](std::size_t slot, std::size_t begin, std::size_t end) {
            Tail& tail = slots[slot];
            for (float v : samples.subspan(begin, end - begin)) {
                if (v > 0 && v <= median) {
                    ++tail.counts[std::min(bins - 1, static_cast<std::size_t>(v * scale))];
                }
                if (v >= tail.peak && std::isfinite(v)) {
                    tail.include(v, 1);
                }
            }
        });
    Tail& sum = slots.front();
    for (std::size_t i = 1; i < slots.size(); ++i) {
        sum.include(slots[i].peak, slots[i].at_peak);
        for (std::size_t j = 0; j < bins; ++j) {
            sum.counts[j] += slots[i].counts[j];
        }
    }
    return std::move(sum);
}

} // namespace

BalancedStretchMeasurement measure_balanced_stretch(const Image& image,
                                                    const ExecutionContext& context) {
    BalancedStretchMeasurement sky{0.0, 1.0, 0.0, 0};
    std::size_t measured = 0;
    const auto channels = static_cast<double>(image.channels());
    for (std::size_t c = 0; c < image.channels(); ++c) {
        const auto part =
            context.part(static_cast<double>(c) / channels, static_cast<double>(c + 1) / channels);
        const auto samples = image.plane(c);
        const auto stats =
            detail::range_median(samples, std::numeric_limits<float>::denorm_min(),
                                 std::numeric_limits<double>::max(), part.part(0.0, 0.7));
        if (stats.count == 0) {
            part.report_progress(1.0);
            continue;
        }
        if (stats.median >= 1.0 && context.composite) {
            context.report_progress(1.0);
            return {stats.median, 1.0, 0.0, 0};
        }
        if (stats.median >= 1.0) {
            throw ProcessError(detail::unit_range_refusal(label, "the sky", stats.median));
        }
        const Tail tail = measure_tail(samples, stats.median, part.part(0.7, 1.0));
        sky.median += stats.median;
        sky.foot = std::min(sky.foot, fitted_foot(tail, stats.median, stats.count));
        if (tail.peak > sky.peak) {
            sky.peak = tail.peak;
            sky.at_peak = tail.at_peak;
        } else if (tail.peak == sky.peak) {
            sky.at_peak += tail.at_peak;
        }
        ++measured;
    }
    if (measured == 0) {
        throw ProcessError("Balanced Stretch: the image has no finite sample above 0.");
    }
    sky.median /= static_cast<double>(measured);
    return sky;
}

BalancedStretchCurve balanced_stretch_curve(const BalancedStretchMeasurement& sky,
                                            const ParameterSet& parameters) {
    if (parameters.declaration().identifier != "balanced_stretch") {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to balanced_stretch");
    }
    const double strength = parameters.real("strength");
    const double reserve = parameters.real("shadow_reserve");
    const double black = strength * std::max(0.0, sky.foot - reserve * (sky.median - sky.foot));
    const double limit = parameters.boolean("auto_white") && sky.peak > sky.median
                             ? std::min(1.0, std::max(2.0 * sky.median, sky.peak))
                             : 1.0;
    const double white = std::lerp(1.0, limit, strength);
    const double target = std::lerp(sky.median, parameters.real("target_median"), strength);
    const double x = (sky.median - black) / (white - black);
    return {black, detail::midtone_for(x, target), white};
}

std::vector<double> BalancedStretchCurve::values(std::span<const double> xs) const {
    const detail::MidtoneTransfer transfer(black, midtone, white);
    std::vector<double> result;
    result.reserve(xs.size());
    for (double x : xs) {
        result.push_back(transfer(static_cast<float>(x)));
    }
    return result;
}

namespace processes {
namespace {

class BalancedStretch final : public Process {
  public:
    BalancedStretch() : Process(balanced_declaration()) {}

  protected:
    bool can_run_measured(const ParameterSet&, const std::any& measurement) const override {
        return std::any_cast<BalancedStretchMeasurement>(&measurement) != nullptr;
    }

    Image compute(const Image& input, const ParameterSet& parameters,
                  const ExecutionContext& context) const override {
        const auto transfers = plan(input, parameters, context.part(0.0, 0.7));
        if (transfers.empty()) {
            return input;
        }
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        detail::apply_transfers(input, transfers, output, context.part(0.7, 1.0));
        return output;
    }

    Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                         const ExecutionContext& context) const override {
        const auto transfers = plan(input, parameters, context.part(0.0, 0.7));
        if (transfers.empty()) {
            return input;
        }
        return detail::apply_transfers_on_gpu(input, transfers, context.part(0.7, 1.0));
    }

  private:
    /// The transfer of each channel; none for a composite below an adjustment layer whose sky is
    /// at or above white, which stays as it is.
    static std::vector<detail::MidtoneTransfer>
    plan(const Image& input, const ParameterSet& parameters, const ExecutionContext& context) {
        const auto* given = std::any_cast<BalancedStretchMeasurement>(&context.measured);
        const auto sky = given ? *given : measure_balanced_stretch(input, context);
        if (!given) {
            context.report_measurement(sky);
        }
        if (sky.median >= 1.0) {
            if (!context.composite) {
                throw ProcessError(detail::unit_range_refusal(label, "the sky", sky.median));
            }
            context.report_caution(std::string(label) + ": the sky is at or above white, so the "
                                                        "image is left as it is.");
            return {};
        }
        const auto curve = balanced_stretch_curve(sky, parameters);
        return std::vector<detail::MidtoneTransfer>(
            input.channels(), detail::MidtoneTransfer(curve.black, curve.midtone, curve.white));
    }
};

} // namespace

std::unique_ptr<Process> make_balanced_stretch() { return std::make_unique<BalancedStretch>(); }

} // namespace processes
} // namespace starbench
