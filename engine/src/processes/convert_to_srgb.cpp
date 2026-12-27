// SPDX-License-Identifier: GPL-3.0-or-later

// convert_to_srgb: the samples of an image whose ICC profile describes another colour space than
// sRGB become the sRGB samples of the same colours.
//
// Relative colorimetric, as the ICC defines profiles of a matrix and three tone curves
// (ICC.1:2022, annex F.3; ICC.1:2001-04, 6.3.1.2). For the encoded samples (r, g, b) of a pixel:
//
//     linear light of the profile:   l = (Tr(r), Tg(g), Tb(b)),   T the tone curves,
//     linear sRGB:                   s = N S^-1 P l,
//     encoded sRGB:                  c = srgb_encode(s) for each channel,
//
// with P the colorants of the profile and S those of sRGB as columns, both relative to the white
// D50 of the profile connection space, and N the division of each row by its sum, which takes
// out the rounding of the profile's numbers. It is made only where the profile gives white for
// (1, 1, 1) but for that rounding (io/matrix_profile.h, linear_to_srgb). Each s is computed as
// t g' + m_r (r' - g') + m_b (b' - g') with t the sum of the row: with t = 1 a pixel with three
// equal linear values gives exactly that value three times, so that greys stay grey.
//
// The tone curves outside 0..1 are described in io/matrix_profile.h. A pixel with a sample that
// is NaN or infinite in one of the three channels becomes NaN in all three, since each result
// depends on all of them, and so does one whose result is too large for a number. The channels
// after the third are copied.
//
// Colours outside sRGB have a linear value below 0 or above 1. They are moved towards the grey of
// their luminance until they fit (move_into_range in channels/lightness.h), with the luminance of
// the weights of IEC 61966-2-1, or kept as they are. Kept, they can make most samples of a channel
// lie above 1, which everywhere in Starbench means data numbers (starbench/data_numbers.h): an
// export would divide them by 65535 and write a black picture. Such a result is refused.
//
// The profile is read from the image's metadata, so the process is not pointwise by the
// declaration, and the result carries the engine's own sRGB profile (io/icc_profile.h).
//
// Sources: the two specifications named above (International Color Consortium,
// https://www.color.org) and IEC 61966-2-1:1999, Default RGB colour space - sRGB.

#include "channels/lightness.h"
#include "io/icc_profile.h"
#include "io/matrix_profile.h"
#include "process/float_result.h"
#include "process/parallel.h"

#include <starbench/colour_profile.h>
#include <starbench/data_numbers.h>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <string>

namespace starbench::processes {

namespace {

constexpr const char* process_label = "Convert to sRGB";

ProcessDeclaration convert_to_srgb_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "convert_to_srgb";
    declaration.label = process_label;
    declaration.summary = "Converts an image with another colour profile, such as Display P3 or "
                          "ProPhoto RGB, to sRGB, so that its colours are shown as they were "
                          "meant.";
    declaration.description =
        "Starbench takes the values of every colour image as sRGB. An image whose ICC colour "
        "profile describes another colour space then shows wrong colours: one in Display P3 "
        "or ProPhoto RGB looks too pale. This process reads the profile, computes the "
        "sRGB values of the same colours and gives the image an sRGB profile.\n"
        "\n"
        "It always acts on the whole image: on the pixels of every layer, hidden ones too, "
        "whichever layer is active, and whatever the selection. Otherwise a part of the image "
        "would be converted while the profile that explains the rest is gone. Masks and the "
        "selection stay as they are. It cannot be an adjustment layer.\n"
        "\n"
        "Use it before any other step, on an image that is already stretched. The tone curve of "
        "a profile does not fit linear data, such as a stack straight from the integration: "
        "converting that changes its brightness, and it is no longer linear afterwards.\n"
        "\n"
        "sRGB holds fewer colours than the others. A colour it does not hold becomes paler until "
        "it fits, unless you choose to keep its values below 0 or above 1. A message says how many "
        "pixels are concerned. An export to a file with whole numbers limits such values.\n"
        "\n"
        "The process refuses an image without a profile, with a profile that is sRGB already, and "
        "with one that it cannot read: one that converts with tables, or that describes CMYK or "
        "grey. Such an image has to be converted in the program it comes from.";
    declaration.keeps_size = true;
    // The curve of the profile and that of sRGB are no straight lines.
    declaration.keeps_linearity = false;
    declaration.assumes_unit_range = true;
    // The profile is part of the metadata; the process is no layer, so nothing is rendered with
    // it, but the samples depend on it.
    declaration.reads_metadata = true;
    declaration.every_layer = true;
    // Not pointwise by the declaration, since it reads the metadata.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "outside_colours",
            .label = "Colours outside sRGB",
            .help = "What becomes of colours that sRGB does not hold.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "desaturate",
                                         .label = "Desaturate",
                                         .help = "They move towards the grey of the same "
                                                 "luminance until they fit into 0 to 1. What is "
                                                 "brighter than white becomes white."},
                            ChoiceOption{.identifier = "keep",
                                         .label = "Keep",
                                         .help = "They get values below 0 or above 1, which a "
                                                 "later step can bring back. Refused if more than "
                                                 "half of a channel would lie above 1, because "
                                                 "Starbench takes such an image for one in data "
                                                 "numbers."},
                        },
                    .default_value = "desaturate"},
            .advanced = false,
        },
    };
    return declaration;
}

/// Pixels per block of the parallel loop.
constexpr std::size_t block_size = std::size_t{1} << 14U;

/// How far a value may lie outside 0 to 1 before its pixel is counted: a step of 16 bits, below
/// which the rounding of a profile's numbers can put a colour on the edge of both spaces.
constexpr double counted_from = 1.0 / 65535.0;

bool lies_outside(double value) { return value < -counted_from || value > 1.0 + counted_from; }
bool inside(float value) { return value >= 0.0F && value <= 1.0F; }

/// The conversion of one profile.
class Conversion {
  public:
    explicit Conversion(const detail::MatrixProfile& profile)
        : profile_(profile), matrix_(detail::linear_to_srgb(profile)) {
        for (std::size_t i = 0; i < 3; ++i) {
            sums_[i] = matrix_[i][0] + matrix_[i][1] + matrix_[i][2];
            // Where the rows were divided by their sums, what is left of 1 is rounding.
            if (std::abs(sums_[i] - 1.0) < 1e-12) {
                sums_[i] = 1.0;
            }
        }
    }

    /// Linear sRGB of encoded samples of the profile.
    [[nodiscard]] std::array<double, 3> operator()(double red, double green, double blue) const {
        const double r = profile_.curves[0](red);
        const double g = profile_.curves[1](green);
        const double b = profile_.curves[2](blue);
        std::array<double, 3> linear{};
        for (std::size_t i = 0; i < 3; ++i) {
            linear[i] = sums_[i] * g + matrix_[i][0] * (r - g) + matrix_[i][2] * (b - g);
        }
        return linear;
    }

  private:
    const detail::MatrixProfile& profile_;
    detail::ColourMatrix matrix_;
    std::array<double, 3> sums_{};
};

/// The profile of the image. Throws ProcessError where there is nothing to convert, saying what
/// to do.
detail::ProfileReading profile_to_convert(const ImageMetadata& metadata) {
    const std::string start = std::string(process_label) + ": ";
    if (metadata.icc_profile.empty()) {
        throw ProcessError(start + "the image has no colour profile, so there is nothing to "
                                   "convert. Starbench takes its colours as sRGB as they are.");
    }
    detail::ProfileReading reading = detail::read_matrix_profile(metadata.icc_profile);
    const std::string named = colour_profile_text(reading.profile);
    switch (reading.profile.kind) {
    case ColourProfileKind::srgb:
        throw ProcessError(start + "the image has " + named +
                           ", which is sRGB already. It needs no conversion.");
    case ColourProfileKind::not_convertible:
        throw ProcessError(start + "the image has " + named + ", which cannot be converted. " +
                           reading.profile.reason +
                           " Convert the image to sRGB in the program it comes from and open it "
                           "again.");
    case ColourProfileKind::convertible:
        break;
    }
    return reading;
}

/// Throws ProcessError if the converted image would be taken for one in data numbers. One
/// channel is enough, as for require_unit_range; three channels that do not meet the rule do not
/// meet it together either.
void refuse_data_numbers(const Image& output, const ExecutionContext& context) {
    constexpr std::array<const char*, 3> colours{"red", "green", "blue"};
    for (std::size_t c = 0; c < 3; ++c) {
        if (in_data_numbers(output.plane(c), context)) {
            throw ProcessError(std::string(process_label) + ": with Keep, more than half of the " +
                               colours[c] +
                               " channel would lie above 1, and Starbench would take the image "
                               "for one in data numbers. Choose Desaturate for the colours "
                               "outside sRGB (outside_colours: desaturate).");
        }
    }
}

class ConvertToSrgb final : public Process {
  public:
    ConvertToSrgb() : Process(convert_to_srgb_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& /*parameters*/,
                                                        const ImageSize& size) const override {
        if (size.channels >= 3) {
            return std::nullopt;
        }
        return std::string(process_label) +
               ": the image has no colour channels to convert. The process needs an image with "
               "red, green and blue.";
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const detail::ProfileReading reading = profile_to_convert(input.metadata());
        const Conversion convert(*reading.matrix);
        const bool desaturate = parameters.choice("outside_colours") == "desaturate";

        // Every sample is written below.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        output.metadata().icc_profile = detail::icc_profile(detail::IccProfileKind::srgb);
        const std::array source{input.plane(0), input.plane(1), input.plane(2)};
        const std::array target{output.plane(0), output.plane(1), output.plane(2)};
        std::atomic<std::size_t> outside{0};
        detail::parallel_for(
            input.plane_size(), block_size, context, [&](std::size_t begin, std::size_t end) {
                std::size_t count = 0;
                for (std::size_t i = begin; i < end; ++i) {
                    const float red = source[0][i];
                    const float green = source[1][i];
                    const float blue = source[2][i];
                    if (!std::isfinite(red) || !std::isfinite(green) || !std::isfinite(blue)) {
                        for (const auto& plane : target) {
                            plane[i] = std::numeric_limits<float>::quiet_NaN();
                        }
                        continue;
                    }
                    std::array<double, 3> linear =
                        convert(static_cast<double>(red), static_cast<double>(green),
                                static_cast<double>(blue));
                    std::array<double, 3> encoded{};
                    for (std::size_t c = 0; c < 3; ++c) {
                        encoded[c] = detail::srgb_encode(linear[c]);
                    }
                    const bool leaves = std::any_of(encoded.begin(), encoded.end(), lies_outside);
                    if (desaturate && std::all_of(linear.begin(), linear.end(),
                                                  [](double v) { return std::isfinite(v); })) {
                        const double luminance = detail::through_green(
                            detail::srgb_to_xyz[1], linear[0], linear[1], linear[2]);
                        const std::array<double, 3> before = linear;
                        detail::move_into_range(linear, luminance, 0.0, 1.0);
                        if (linear != before) {
                            for (std::size_t c = 0; c < 3; ++c) {
                                encoded[c] = std::clamp(detail::srgb_encode(linear[c]), 0.0, 1.0);
                            }
                        }
                    }
                    std::array<float, 3> result{};
                    for (std::size_t c = 0; c < 3; ++c) {
                        result[c] = detail::float_result(encoded[c]);
                    }
                    if (!std::all_of(result.begin(), result.end(),
                                     [](float v) { return std::isfinite(v); })) {
                        result.fill(std::numeric_limits<float>::quiet_NaN());
                    } else if (leaves &&
                               (desaturate || (inside(red) && inside(green) && inside(blue)))) {
                        // Desaturate changes every such pixel. Keep changes none, so only those
                        // count that the conversion took out of the range: what lay outside
                        // before is no colour that sRGB lacks.
                        ++count;
                    }
                    for (std::size_t c = 0; c < 3; ++c) {
                        target[c][i] = result[c];
                    }
                }
                outside.fetch_add(count, std::memory_order_relaxed);
            });
        for (std::size_t c = 3; c < input.channels(); ++c) {
            const auto from = input.plane(c);
            std::copy(from.begin(), from.end(), output.plane(c).begin());
        }

        if (!desaturate) {
            refuse_data_numbers(output, context);
        }

        const std::size_t count = outside.load();
        std::string message = std::string(process_label) + ": converted from " +
                              colour_profile_text(reading.profile) + ". ";
        const std::string pixels = std::to_string(count) + (count == 1 ? " pixel" : " pixels");
        if (desaturate) {
            message += count == 0 ? "No pixel lay outside 0 to 1 by more than 1/65535."
                                  : pixels + " lay outside 0 to 1 in sRGB and " +
                                        (count == 1 ? "was" : "were") + " changed to fit.";
        } else {
            message += count == 0 ? "No pixel left the range 0 to 1 by more than 1/65535."
                                  : pixels + (count == 1 ? " has a colour" : " have colours") +
                                        " that sRGB does not hold: values below 0 or above 1 were "
                                        "kept.";
        }
        context.report_message(message);
        return output;
    }
};

} // namespace

std::unique_ptr<Process> make_convert_to_srgb() { return std::make_unique<ConvertToSrgb>(); }

} // namespace starbench::processes
