// SPDX-License-Identifier: GPL-3.0-or-later

// linear_fit: estimate an offset a and gain b for each channel from two registered images.
// At a shared pixel position x denotes the input sample and y the reference sample. Once
// fitted, the model y = a + b x maps even those input samples excluded from the fit.
//
// The line minimises the mean absolute deviation (1/n) sum |y_i - a - b x_i| of the pairs: the
// least absolute deviation (L1) line, which pairs far from the line pull much less than they pull
// the least-squares line (P. Bloomfield and W. L. Steiger, "Least Absolute Deviations: Theory,
// Applications, and Algorithms", Birkhauser, 1983). It is found as in W. H. Press, S. A.
// Teukolsky, W. T. Vetterling and B. P. Flannery, "Numerical Recipes", 3rd ed., Cambridge
// University Press, 2007, section 15.7 ("Robust Estimation", fitting a line by minimising
// absolute deviation): for a slope b the best intercept is the median of the residuals,
// a(b) = median(y_i - b x_i), and the slope of the L1 line is the root of
//
//     f(b) = sum x_i sgn(y_i - a(b) - b x_i),
//
// minus the derivative of the absolute deviation with a(b) (f does not increase with b). The
// search starts from the least-squares line b_ls with the standard error s_b of its slope,
// steps 3 s_b in the direction f(b_ls) points to, growing each further step by 1.6 until f
// changes sign, and then bisects the bracket. The book stops at a bracket of 0.01 s_b; here the
// bisection goes on to 0.001 s_b, or until the midpoint of the bracket is one of its ends in
// double precision, so that the slope lies within a thousandth of its own statistical
// uncertainty of the L1 slope. The result is the midpoint of the last bracket with a(b) at it.
// The book is the source of the method only; none of its code is used.
//
// Every pair enters; nothing is sampled. The medians are exact (radix selection,
// radix_selection.h, over the residuals in double precision), the sums are added per block of
// a fixed size and then in block order, so the fit is the same with any number of threads.
// Residuals are computed as double(y) - b * double(x); the engine is compiled without fusing a
// product and a sum.
//
// A pair enters when both samples lie strictly between the low and the high limit (each rounded
// to the nearest float); NaN and infinities never do. At least three pairs are needed: a line
// through two points has no deviation to judge it by. The limits follow two descriptions: the
// announcement of the tool LinearFit of PixInsight by Juan Conejero (Pleiades Astrophoto), thread
// "New Tool: LinearFit" of the PixInsight Forum, 10 September 2010,
// https://pixinsight.com/forum/index.php?threads/new-tool-linearfit.2236/, which also describes
// the line of least mean absolute deviation, defines the sampling interval as open at both ends
// and shows it from 0 to 0.92 in its example; and Siril's documentation of Linear Match (Team
// free-astro, "Linear Match", Siril 1.4 documentation,
// https://siril.readthedocs.io/en/stable/processing/lmatch.html), which fits by least squares
// and gives 0.92 as the default upper limit. The default High limit, 0.92, is the value both give.
//
// The reference is another image of the same number of channels, or, for a grey image, a colour
// image whose linear luminance (BT.709) is taken; or one channel of the image itself, to which
// the other channels are fitted and which stays as it is.
//
// Applying the line computes float_result(double(v) * b + a) for every sample v, NaN staying
// NaN, which is the operation of channel_scale.comp: on a GPU device the fit stays on the CPU
// and the line is applied there, bit for bit (tolerance 0). A function with a = 0 and b = 1
// copies the channel. Clipping to 0..1, where asked for, follows on the host.

#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/channel_scale.h"
#include "radix_selection.h"
#include "text/number_text.h"

#include <starbench/channels.h>
#include <starbench/process.h>
#include <starbench/reference_fit.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <ios>
#include <limits>
#include <locale>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

namespace {

/// Samples per block of the parallel loops, and the unit in which sums are added before they are
/// combined in block order.
constexpr std::size_t block_size = std::size_t{1} << 16U;

/// The first step of the search, in standard errors of the least-squares slope, the growth of
/// each further step, and the width of the bracket at which the bisection stops, as above.
constexpr double first_step = 3.0;
constexpr double step_growth = 1.6;
constexpr double bracket_width = 1e-3;

/// Steps of the search for a change of sign before it gives up; 1.6^200 standard errors is far
/// beyond any slope a pair of images can have.
constexpr int most_steps = 200;

/// Share of the progress range taken by fitting; the rest applies the line.
constexpr double fitting_share = 0.9;

/// Most functions in the parameter given_functions.
constexpr std::size_t most_functions = 64;

/// A number for a message: seven significant digits are enough to recognise a value.
std::string message_number(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(7) << value;
    return stream.str();
}

/// "the red channel" and so on for the channels of an RGB image, "the image" for a mono one,
/// otherwise "channel <n>".
std::string channel_name(std::size_t channel, std::size_t channels) {
    if (channels == 3) {
        constexpr const char* colours[] = {"red", "green", "blue"};
        return std::string("the ") + colours[channel] + " channel";
    }
    if (channels == 1) {
        return "the image";
    }
    return "channel " + std::to_string(channel + 1);
}

std::string pixels_text(const Image& image) {
    return std::to_string(image.width()) + " x " + std::to_string(image.height()) + " pixels";
}

std::string channels_text(std::size_t channels) {
    return std::to_string(channels) + (channels == 1 ? " channel" : " channels");
}

/// The pairs of one channel: the samples of the image (x) and of the reference (y) at the same
/// pixels, and the limits strictly between which both must lie, rounded to the nearest float, so
/// that a sample that shows the value of a limit (0.92) counts as at the limit.
struct Pairs {
    std::span<const float> x;
    std::span<const float> y;
    float low = 0.0F;
    float high = 1.0F;

    /// Whether the pair at index i is fitted. NaN fails both comparisons; infinities fail one,
    /// the limits being finite.
    [[nodiscard]] bool used(std::size_t i) const {
        const float xi = x[i];
        const float yi = y[i];
        return xi > low && xi < high && yi > low && yi < high;
    }
};

/// Key of a finite double whose order as an unsigned integer is the order of the values:
/// positive values get the sign bit set, negative values all bits inverted.
std::uint64_t residual_key(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    constexpr std::uint64_t sign = std::uint64_t{1} << 63U;
    return (bits & sign) != 0 ? ~bits : (bits | sign);
}

double residual_from_key(std::uint64_t key) {
    constexpr std::uint64_t sign = std::uint64_t{1} << 63U;
    const std::uint64_t bits = (key & sign) != 0 ? (key & ~sign) : ~key;
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

/// Sums of values per block, added in block order whichever thread did which block.
template <typename Body>
double ordered_sum(std::size_t count, const ExecutionContext& context, const Body& body) {
    const std::size_t blocks = (count + block_size - 1) / block_size;
    std::vector<double> parts(blocks, 0.0);
    detail::parallel_for(count, block_size, context, [&](std::size_t begin, std::size_t end) {
        parts[begin / block_size] = body(begin, end);
    });
    double total = 0.0;
    for (const double part : parts) {
        total += part;
    }
    return total;
}

/// The least-squares line of the pairs, the standard error of its slope and the number of
/// pairs.
struct LeastSquares {
    std::size_t count = 0;
    double offset = 0.0;
    double scale = 0.0;
    double slope_error = 0.0;
    /// Whether the x of the pairs differ at all.
    bool x_varies = false;
};

LeastSquares least_squares(const Pairs& pairs, const ExecutionContext& context) {
    const std::size_t count = pairs.x.size();
    const std::size_t blocks = (count + block_size - 1) / block_size;
    struct Block {
        std::size_t n = 0;
        double sx = 0.0;
        double sy = 0.0;
    };
    std::vector<Block> parts(blocks);
    detail::parallel_for(count, block_size, context, [&](std::size_t begin, std::size_t end) {
        Block block;
        for (std::size_t i = begin; i < end; ++i) {
            if (pairs.used(i)) {
                ++block.n;
                block.sx += static_cast<double>(pairs.x[i]);
                block.sy += static_cast<double>(pairs.y[i]);
            }
        }
        parts[begin / block_size] = block;
    });
    LeastSquares result;
    double sx = 0.0;
    double sy = 0.0;
    for (const Block& block : parts) {
        result.count += block.n;
        sx += block.sx;
        sy += block.sy;
    }
    if (result.count < 3) {
        return result;
    }
    const double n = static_cast<double>(result.count);
    const double mean_x = sx / n;
    const double mean_y = sy / n;
    // The centred sums, which avoid the cancellation of sum(x^2) - n mean^2.
    struct Centred {
        double xx = 0.0;
        double xy = 0.0;
        double yy = 0.0;
    };
    std::vector<Centred> centred(blocks);
    detail::parallel_for(count, block_size, context, [&](std::size_t begin, std::size_t end) {
        Centred block;
        for (std::size_t i = begin; i < end; ++i) {
            if (pairs.used(i)) {
                const double dx = static_cast<double>(pairs.x[i]) - mean_x;
                const double dy = static_cast<double>(pairs.y[i]) - mean_y;
                block.xx += dx * dx;
                block.xy += dx * dy;
                block.yy += dy * dy;
            }
        }
        centred[begin / block_size] = block;
    });
    Centred total;
    for (const Centred& block : centred) {
        total.xx += block.xx;
        total.xy += block.xy;
        total.yy += block.yy;
    }
    result.x_varies = total.xx > 0.0;
    if (!result.x_varies) {
        return result;
    }
    result.scale = total.xy / total.xx;
    result.offset = mean_y - result.scale * mean_x;
    // The sum of squared residuals of the line, and from it the standard error of the slope.
    const double squares = std::max(0.0, total.yy - result.scale * total.xy);
    result.slope_error = std::sqrt(squares / ((n - 2.0) * total.xx));
    return result;
}

/// The median of the residuals y - b x of the pairs, of which there are count: the middle value,
/// or the mean of the two middle values.
double median_residual(const Pairs& pairs, std::size_t count, double scale,
                       const ExecutionContext& context) {
    const std::size_t rank = (count - 1) / 2;
    const bool even = count % 2 == 0;
    const auto key_at = [&pairs, scale](std::size_t i, std::uint64_t& key) {
        if (!pairs.used(i)) {
            return false;
        }
        key =
            residual_key(static_cast<double>(pairs.y[i]) - scale * static_cast<double>(pairs.x[i]));
        return true;
    };
    const auto keys =
        detail::select_ranks<std::uint64_t>(pairs.x.size(), count, rank, even, key_at, context);
    return even ? (residual_from_key(keys.at_rank) + residual_from_key(keys.at_next_rank)) * 0.5
                : residual_from_key(keys.at_rank);
}

/// a(b) and f(b) for a slope b.
struct Evaluation {
    double offset = 0.0;
    double balance = 0.0;
};

int sign_of(double value) { return value > 0.0 ? 1 : (value < 0.0 ? -1 : 0); }

/// The L1 line of the pairs of one channel; see the top of this file.
ChannelLinearFit fit_channel(const Pairs& pairs, std::size_t channel, std::size_t channels,
                             const ExecutionContext& context) {
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    const LeastSquares start = least_squares(pairs, quiet);
    if (start.count < 3) {
        throw ProcessError(
            "Linear Fit: " + std::to_string(start.count) + " pair" + (start.count == 1 ? "" : "s") +
            " of samples of " + channel_name(channel, channels) +
            " lie between the limits (above " + message_number(pairs.low) + " and below " +
            message_number(pairs.high) +
            " in both images); at least 3 are needed. Widen the limits, or check that the "
            "images are registered onto each other and hold the same field.");
    }
    if (!start.x_varies) {
        throw ProcessError("Linear Fit: every sample of " + channel_name(channel, channels) +
                           " that lies between the limits has the same value, so no slope can "
                           "be fitted to it. Check that the image is not empty.");
    }
    ChannelLinearFit fit;
    fit.pairs = start.count;
    fit.pixels = pairs.x.size();
    fit.least_squares_offset = start.offset;
    fit.least_squares_scale = start.scale;

    int evaluations = 0;
    const auto evaluate = [&](double scale) {
        Evaluation result;
        result.offset = median_residual(pairs, start.count, scale, quiet);
        const double offset = result.offset;
        result.balance = ordered_sum(
            pairs.x.size(), quiet, [&pairs, scale, offset](std::size_t begin, std::size_t end) {
                double sum = 0.0;
                for (std::size_t i = begin; i < end; ++i) {
                    if (!pairs.used(i)) {
                        continue;
                    }
                    const double x = pairs.x[i];
                    const double residual = static_cast<double>(pairs.y[i]) - scale * x - offset;
                    sum += residual > 0.0 ? x : (residual < 0.0 ? -x : 0.0);
                }
                return sum;
            });
        ++evaluations;
        // The number of evaluations is not known beforehand; the bar approaches its end.
        context.report_progress(1.0 - std::pow(0.85, evaluations));
        return result;
    };

    double scale = start.scale;
    double low_end = start.scale;
    Evaluation low_value = evaluate(low_end);
    if (start.slope_error > 0.0 && low_value.balance != 0.0) {
        // Steps towards the change of sign of f; low_end and high_end are the ends of the
        // bracket, not ordered by value.
        double step = first_step * start.slope_error;
        double high_end = low_end + (low_value.balance > 0.0 ? step : -step);
        Evaluation high_value = evaluate(high_end);
        int steps = 0;
        while (sign_of(high_value.balance) == sign_of(low_value.balance)) {
            if (++steps > most_steps || !std::isfinite(high_end)) {
                throw ProcessError("Linear Fit: no line could be fitted to " +
                                   channel_name(channel, channels) +
                                   ". Check that the images are registered onto each other.");
            }
            const double next = high_end + step_growth * (high_end - low_end);
            low_end = high_end;
            low_value = high_value;
            high_end = next;
            high_value = evaluate(high_end);
        }
        if (high_value.balance == 0.0) {
            scale = high_end;
        } else {
            const double tolerance = bracket_width * start.slope_error;
            bool exact = false;
            while (std::abs(high_end - low_end) > tolerance) {
                const double middle = low_end + 0.5 * (high_end - low_end);
                if (middle == low_end || middle == high_end) {
                    break;
                }
                const Evaluation value = evaluate(middle);
                if (value.balance == 0.0) {
                    scale = middle;
                    exact = true;
                    break;
                }
                if (sign_of(value.balance) == sign_of(low_value.balance)) {
                    low_end = middle;
                    low_value = value;
                } else {
                    high_end = middle;
                }
            }
            if (!exact) {
                scale = low_end + 0.5 * (high_end - low_end);
            }
        }
    }
    fit.scale = scale;
    fit.offset = median_residual(pairs, start.count, scale, quiet);
    const double offset = fit.offset;
    const double deviations = ordered_sum(
        pairs.x.size(), quiet, [&pairs, scale, offset](std::size_t begin, std::size_t end) {
            double sum = 0.0;
            for (std::size_t i = begin; i < end; ++i) {
                if (pairs.used(i)) {
                    sum += std::abs(static_cast<double>(pairs.y[i]) -
                                    scale * static_cast<double>(pairs.x[i]) - offset);
                }
            }
            return sum;
        });
    fit.deviation = deviations / static_cast<double>(start.count);
    fit.evaluations = evaluations + 1;
    context.report_progress(1.0);
    return fit;
}

/// One function a + b x.
struct LineFunction {
    double offset = 0.0;
    double scale = 1.0;
};

std::string_view trimmed(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

constexpr const char* functions_example = "0.002, 2.9; 0.001, 3.1; 0.002, 2.8";

/// The functions of the text of given_functions, or the problem with it and the byte offset in
/// the text where it lies (where).
std::vector<LineFunction> parse_functions(std::string_view text, std::string& problem,
                                          std::size_t* where = nullptr) {
    std::vector<LineFunction> functions;
    const auto at = [&](std::size_t offset) {
        if (where != nullptr) {
            *where = offset;
        }
    };
    if (trimmed(text).empty()) {
        at(0);
        problem = std::string("Given functions: write one function a, b per channel, with a "
                              "semicolon between the channels, such as ") +
                  functions_example + ".";
        return {};
    }
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find(';', start), text.size());
        const std::string_view piece = trimmed(text.substr(start, end - start));
        const std::size_t comma = piece.find(',');
        std::optional<double> offset;
        std::optional<double> scale;
        if (comma != std::string_view::npos) {
            offset = detail::parse_real(trimmed(piece.substr(0, comma)));
            scale = detail::parse_real(trimmed(piece.substr(comma + 1)));
        }
        if (!offset || !scale) {
            at(piece.empty() ? start : static_cast<std::size_t>(piece.data() - text.data()));
            problem = "Given functions: \"" + std::string(piece) +
                      "\" is not a function a, b. Write the offset a and the factor b with a "
                      "comma between them, and a semicolon between the channels, such as " +
                      functions_example + ".";
            return {};
        }
        functions.push_back(LineFunction{.offset = *offset, .scale = *scale});
        if (functions.size() > most_functions) {
            at(start);
            problem = "Given functions: at most " + std::to_string(most_functions) +
                      " functions, one per channel.";
            return {};
        }
        start = end + 1;
    }
    return functions;
}

/// The channels of an image that the parameter fit_to can name, by option.
constexpr std::array<std::pair<std::string_view, std::size_t>, 3> own_channels{
    {{"red", 0}, {"green", 1}, {"blue", 2}}};

/// The channel fit_to names, or nothing for the reference image.
std::optional<std::size_t> own_channel(const ParameterSet& parameters) {
    const std::string& choice = parameters.choice("fit_to");
    for (const auto& [identifier, channel] : own_channels) {
        if (choice == identifier) {
            return channel;
        }
    }
    return std::nullopt;
}

/// Checks the limits and the image; see fit_linear.
void check_fit(const Image& image, double low_limit, double high_limit) {
    if (!(low_limit >= 0.0 && high_limit <= 1.0 && low_limit < high_limit)) {
        throw ProcessError("Linear Fit: the limits must lie from 0 to 1 with the low limit (" +
                           message_number(low_limit) + ") below the high limit (" +
                           message_number(high_limit) + ").");
    }
    if (image.empty()) {
        throw ProcessError("Linear Fit: there is no image to fit.");
    }
}

/// Fits channel c of the image to references[c]; a channel whose reference is itself is
/// left as it is (the line 0 + 1 x, no pairs counted).
LinearFitResult fit_planes(const Image& image,
                           const std::vector<std::span<const float>>& references, double low_limit,
                           double high_limit, const ExecutionContext& context) {
    LinearFitResult result;
    result.low_limit = low_limit;
    result.high_limit = high_limit;
    const std::size_t channels = image.channels();
    for (std::size_t c = 0; c < channels; ++c) {
        const auto index = static_cast<double>(c);
        const ExecutionContext part = context.part(index / static_cast<double>(channels),
                                                   (index + 1.0) / static_cast<double>(channels));
        const std::span<const float> x = image.plane(c);
        if (references[c].data() == x.data()) {
            ChannelLinearFit same;
            same.pixels = x.size();
            same.unchanged = true;
            result.channels.push_back(same);
            part.report_progress(1.0);
            continue;
        }
        const Pairs pairs{.x = x,
                          .y = references[c],
                          .low = static_cast<float>(low_limit),
                          .high = static_cast<float>(high_limit)};
        result.channels.push_back(fit_channel(pairs, c, channels, part));
    }
    context.report_progress(1.0);
    return result;
}

/// The declaration; the texts are the user's documentation of the process.
ProcessDeclaration linear_fit_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(linear_fit_identifier);
    declaration.label = "Linear Fit";
    declaration.summary = "Gives a linear image the levels of another image of the same field, one "
                          "straight line per channel.";
    declaration.description =
        "Use it before images of the same field are combined, compared or subtracted, when their "
        "brightness differs: a stack of a second night with a brighter sky, matched to the first "
        "before the two are integrated together, or a separate luminance stack, matched to the "
        "luminance of the colour image before LRGB Combination. Both images must be linear and "
        "registered onto each other, with the same width and height.\n"
        "\n"
        "For each channel the process forms pairs of samples at the same pixel, x from the image "
        "and y from the reference, and finds the straight line y = a + b x from which the pairs "
        "deviate least on average, the deviation measured as an absolute distance. Every sample x "
        "of the image is then replaced by a + b x. Since the distances are not squared, pairs far "
        "from the line count for little: a comet that moved between the two sessions, or a few hot "
        "pixels, hardly change the result.\n"
        "\n"
        "Only pairs whose two samples both lie above Low limit and below High limit take part, "
        "which keeps out zero borders and clipped stars; every such pair is used, none is skipped. "
        "A channel needs at least three of them, and they must not all have the same image sample; "
        "otherwise the process stops with a message that says what to check.\n"
        "\n"
        "Fit to chooses what the image is matched to. With Reference image, a colour image follows "
        "a colour reference channel by channel, and a grey image follows a grey reference or the "
        "luminance of a colour one. A colour image is not matched to a grey reference, which would "
        "give its three channels the same levels and take away its colour: split it into its "
        "channels first, or match it to one of its own channels. With Own red, green or blue "
        "channel, the other two channels of the colour image follow that one, which is left "
        "unchanged.\n"
        "\n"
        "The console lists, for each channel, the line, its mean absolute deviation and how many "
        "pairs it was fitted to. A slope of 0 or less cannot come from two images of the same "
        "field; the console then asks to check the registration and the reference. The history "
        "stores the lines themselves (Recorded Lines), so that undo, redo and a step opened again "
        "work without the reference. Results outside 0 to 1 are kept unless Clip to 0..1 is on. "
        "Pixels without a value keep none.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it reads other images.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    declaration.uses_images = true;
    // The fit on the CPU, the line on the device with channel_scale.comp, bit for bit.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "fit_to",
            .label = "Fit to",
            .help = "Whose levels the image takes: those of a second image, or those of one "
                    "channel of this colour image.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = "reference_image",
                                 .label = "Reference image",
                                 .help = "Each channel follows the same channel of Reference "
                                         "image."},
                                {.identifier = "red",
                                 .label = "Own red channel",
                                 .help = "Green and blue follow red; red is left unchanged."},
                                {.identifier = "green",
                                 .label = "Own green channel",
                                 .help = "Red and blue follow green; green is left unchanged."},
                                {.identifier = "blue",
                                 .label = "Own blue channel",
                                 .help = "Red and green follow blue; blue is left unchanged."}},
                    .default_value = "reference_image"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "reference",
            .label = "Reference image",
            .help = "The image to match: in the program the name of an open image, on the command "
                    "line the path of a file. It must have the width and height of the image. A "
                    "colour image needs a colour reference; a grey image takes a grey one, or a "
                    "colour one whose luminance is used.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 1024,
                                  .examples = {"Ha"},
                                  .names_image = true},
            .advanced = false,
            .used_when = ParameterCondition{.parameter = "fit_to", .options = {"reference_image"}},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "low_limit",
            .label = "Low limit",
            .help = "Pairs in which either sample is at or under this value are left out of the "
                    "fit: zero borders after registration, or pixels without signal. From 0 to 1; "
                    "the default 0 leaves out zeros and negative values.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.001,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 6},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "high_limit",
            .label = "High limit",
            .help = "Pairs in which either sample is at or over this value are left out of the "
                    "fit, so that clipped stars do not bend the line. From 0 to 1, and above Low "
                    "limit; 0.92 by default. Lower it, to 0.8 for instance, when many large stars "
                    "reach high values.",
            .kind = RealParameter{.default_value = 0.92,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.001,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 6},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "clip",
            .label = "Clip to 0..1",
            .help = "Off (the default), results below 0 or above 1 are kept, so that nothing is "
                    "lost. On, they are cut to 0 and 1, for programs that hold no other values.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "functions",
            .label = "Functions",
            .help = "Fit computes the lines from the images, as Fit to says. Given takes them from "
                    "Given functions and opens no other image; the history stores every fit in "
                    "this form.",
            .kind = ChoiceParameter{.options = {{.identifier = "fit",
                                                 .label = "Fit",
                                                 .help = "Computes one line per channel from the "
                                                         "pairs of samples."},
                                                {.identifier = "given",
                                                 .label = "Given",
                                                 .help = "Uses the lines in Given functions; no "
                                                         "reference is needed."}},
                                    .default_value = "fit"},
            .advanced = true,
            .group = "Recorded Lines",
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "given_functions",
            .label = "Given functions",
            .help = "One line per channel, written a, b for y = a + b x, with the channels in "
                    "their order (red; green; blue) separated by semicolons, for example -0.001, "
                    "1.25; 0, 1.1; 0.0005, 1.4. A single line is used for every channel.",
            // One line each, which every image takes.
            .kind = TextParameter{.default_value = "0, 1",
                                  .maximum_length = 4000,
                                  .examples = {"0.002, 2.9", "-0.0005, 0.8"}},
            .advanced = true,
            .used_when = ParameterCondition{.parameter = "functions", .options = {"given"}},
            .group = "Recorded Lines",
            .of_image = true,
        },
    };
    return declaration;
}

class LinearFit final : public Process {
  public:
    LinearFit() : Process(linear_fit_declaration()) {}

  protected:
    [[nodiscard]] std::optional<ParameterProblem>
    check_combination_problem(const ParameterSet& parameters) const override {
        const double low = parameters.real("low_limit");
        const double high = parameters.real("high_limit");
        if (!(low < high)) {
            return ParameterProblem{.message = "Low limit (" + message_number(low) +
                                               ") must be below High limit (" +
                                               message_number(high) + ").",
                                    .position = std::nullopt};
        }
        // A mistake in the given functions is shown at its place in the text.
        std::string problem;
        std::size_t where = 0;
        if (parse_functions(parameters.text("given_functions"), problem, &where).empty()) {
            return ParameterProblem{.message = std::move(problem),
                                    .position = ParameterProblem::TextPosition{
                                        .parameter = "given_functions", .offset = where}};
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override {
        if (parameters.choice("functions") == "given") {
            std::string problem;
            const std::size_t count =
                parse_functions(parameters.text("given_functions"), problem).size();
            if (count != 1 && count != size.channels) {
                return "Linear Fit: Given functions holds " + std::to_string(count) +
                       " functions, but the image has " + channels_text(size.channels) +
                       ". Give one function per channel, or one for all of them.";
            }
            return std::nullopt;
        }
        // A grey image has its one channel only, which it matches already.
        if (const auto channel = own_channel(parameters);
            channel && size.channels > 1 && *channel >= size.channels) {
            return "Linear Fit: the image has " + channels_text(size.channels) + ", so it has no " +
                   parameters.choice("fit_to") + " channel to fit to.";
        }
        return std::nullopt;
    }

    [[nodiscard]] std::vector<std::string>
    names_of_images(const ParameterSet& parameters) const override {
        if (parameters.choice("functions") == "given" || own_channel(parameters)) {
            return {};
        }
        return {parameters.text("reference")};
    }

    [[nodiscard]] Settlement settle_with_images(const Image& image, const ParameterSet& parameters,
                                                const ExecutionContext& context) const override {
        const LinearFitResult fit = fit_for(image, parameters, context);
        ParameterSet settled = parameters;
        settled.set("functions", std::string("given"));
        settled.set("given_functions", linear_functions_text(fit.channels));
        return Settlement{.parameters = std::move(settled), .metadata = std::nullopt};
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const bool fitting = parameters.choice("functions") == "fit";
        const std::vector<LineFunction> functions =
            functions_for(input, parameters, context.part(0.0, fitting ? fitting_share : 0.0));
        const std::size_t channels = input.channels();
        Image output = Image::uninitialized(input.width(), input.height(), channels);
        output.metadata() = input.metadata();
        const auto source = input.samples();
        const auto target = output.samples();
        const std::size_t plane = input.plane_size();
        const bool clip = parameters.boolean("clip");
        detail::parallel_for(
            source.size(), block_size, context.part(fitting ? fitting_share : 0.0, 1.0),
            [&](std::size_t begin, std::size_t end) {
                // A block may cross from one plane into the next.
                for (std::size_t i = begin; i < end;) {
                    const std::size_t channel = i / plane;
                    const std::size_t stop = std::min(end, (channel + 1) * plane);
                    const LineFunction& line = functions[channel];
                    if (line.offset == 0.0 && line.scale == 1.0) {
                        // Copied, so that every bit stays (-0 and the payload of NaN included).
                        std::copy(source.begin() + static_cast<std::ptrdiff_t>(i),
                                  source.begin() + static_cast<std::ptrdiff_t>(stop),
                                  target.begin() + static_cast<std::ptrdiff_t>(i));
                        i = stop;
                    } else {
                        for (; i < stop; ++i) {
                            target[i] = detail::float_result(
                                static_cast<double>(source[i]) * line.scale + line.offset);
                        }
                    }
                }
                if (clip) {
                    clip_samples(target.subspan(begin, end - begin));
                }
            });
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        const bool fitting = parameters.choice("functions") == "fit";
        const std::vector<LineFunction> functions =
            functions_for(input, parameters, context.part(0.0, fitting ? fitting_share : 0.0));
        std::vector<detail::ChannelScale> scales;
        for (const LineFunction& line : functions) {
            const bool unchanged = line.offset == 0.0 && line.scale == 1.0;
            scales.push_back({.form = unchanged ? detail::ChannelScale::Form::copy
                                                : detail::ChannelScale::Form::scale_offset,
                              .factor = line.scale,
                              .offset = line.offset});
        }
        Image output = detail::scale_channels_on_gpu(
            input, scales, context.part(fitting ? fitting_share : 0.0, 1.0));
        if (parameters.boolean("clip")) {
            clip_samples(output.samples());
        }
        return output;
    }

  private:
    /// Samples below 0 become 0 and above 1 become 1 (infinities among them); NaN stays NaN.
    static void clip_samples(std::span<float> samples) {
        for (float& sample : samples) {
            if (sample < 0.0F) {
                sample = 0.0F;
            } else if (sample > 1.0F) {
                sample = 1.0F;
            }
        }
    }

    /// The function of every channel: the given ones, or the fitted ones.
    static std::vector<LineFunction> functions_for(const Image& input,
                                                   const ParameterSet& parameters,
                                                   const ExecutionContext& context) {
        std::vector<LineFunction> functions;
        if (parameters.choice("functions") == "given") {
            std::string problem;
            functions = parse_functions(parameters.text("given_functions"), problem);
            if (functions.size() == 1) {
                functions.resize(input.channels(), functions.front());
            }
            return functions;
        }
        const LinearFitResult fit = fit_for(input, parameters, context);
        for (const ChannelLinearFit& channel : fit.channels) {
            functions.push_back(LineFunction{.offset = channel.offset, .scale = channel.scale});
        }
        return functions;
    }

    /// Fits as the parameters say: to the reference, which the context gives, or to a channel
    /// of the image; reports the lines as messages and findings.
    static LinearFitResult fit_for(const Image& input, const ParameterSet& parameters,
                                   const ExecutionContext& context) {
        const double low = parameters.real("low_limit");
        const double high = parameters.real("high_limit");
        LinearFitResult fit;
        std::string fitted_to;
        if (const auto channel = own_channel(parameters)) {
            fit = fit_linear_to_channel(input, *channel, low, high, context);
            fitted_to = input.channels() == 1
                            ? "itself: a grey image has one channel only, which stays as it is"
                            : channel_name(*channel, input.channels()) + " of the image";
        } else {
            const std::string& name = parameters.text("reference");
            if (name.empty()) {
                throw ProcessError("Linear Fit: choose the reference image, whose levels the "
                                   "image is to be matched to.");
            }
            const std::shared_ptr<const Image> reference = context.images(name);
            if (reference == nullptr) {
                throw ProcessError("Linear Fit: there is no image " + name + " to read.");
            }
            try {
                fit = fit_linear(input, *reference, low, high, context);
            } catch (const ProcessCancelled&) {
                throw;
            } catch (const ProcessError& error) {
                // The reference by its name.
                std::string message = error.what();
                const std::string generic = "the reference image";
                if (const auto at = message.find(generic); at != std::string::npos) {
                    message.replace(at, generic.size(), "the reference image " + name);
                }
                throw ProcessError(message);
            }
            fit.reference = name;
            fitted_to = fit.reference_luminance ? "the luminance of " + name : name;
        }
        context.report_message("Linear Fit: the image fitted to " + fitted_to +
                               ", with the pairs whose samples both lie above " +
                               message_number(low) + " and below " + message_number(high) + ".");
        const std::size_t channels = fit.channels.size();
        for (std::size_t c = 0; c < channels && !(channels == 1 && fit.channels[c].unchanged);
             ++c) {
            const ChannelLinearFit& line = fit.channels[c];
            std::string name_of_channel = channel_name(c, channels);
            name_of_channel.front() = static_cast<char>(
                std::toupper(static_cast<unsigned char>(name_of_channel.front())));
            if (line.unchanged) {
                context.report_message(name_of_channel +
                                       ": the channel the others are fitted to, unchanged.");
                continue;
            }
            const double share =
                100.0 * static_cast<double>(line.pairs) / static_cast<double>(line.pixels);
            std::ostringstream percent;
            percent.imbue(std::locale::classic());
            percent << std::fixed << std::setprecision(2) << share;
            context.report_message(name_of_channel + ": y = " + message_number(line.offset) +
                                   " + " + message_number(line.scale) +
                                   " x, mean absolute deviation " + message_number(line.deviation) +
                                   ", from " + std::to_string(line.pairs) + " pairs of samples (" +
                                   percent.str() + " % of the pixels).");
            if (!(line.scale > 0.0)) {
                context.report_caution(name_of_channel +
                                       ": the slope is at or below 0, which images of the same "
                                       "field do not give. Check that the images are registered "
                                       "onto each other and that the reference is the right "
                                       "one.");
            }
        }
        context.report_findings(std::make_shared<const LinearFitResult>(fit));
        return fit;
    }
};

} // namespace

LinearFitResult fit_linear(const Image& image, const Image& reference, double low_limit,
                           double high_limit, const ExecutionContext& context) {
    check_fit(image, low_limit, high_limit);
    if (reference.empty()) {
        throw ProcessError("Linear Fit: the reference image is empty.");
    }
    if (image.width() != reference.width() || image.height() != reference.height()) {
        throw ProcessError("Linear Fit: the reference image is " + pixels_text(reference) +
                           " and the image " + pixels_text(image) +
                           ". Register them onto each other first, so that they have the same "
                           "size and the same field.");
    }
    const std::size_t channels = image.channels();
    if (channels == 1 && reference.channels() == 3) {
        // A grey image to the linear luminance of a colour reference.
        const Image luminance = extract_luminance(reference, "reference", LuminanceKind::luminance,
                                                  context.part(0.0, 0.1));
        LinearFitResult result =
            fit_planes(image, {luminance.plane(0)}, low_limit, high_limit, context.part(0.1, 1.0));
        result.reference_luminance = true;
        return result;
    }
    if (channels != reference.channels()) {
        throw ProcessError(
            "Linear Fit: the reference image has " + channels_text(reference.channels()) +
            " and the image " + channels_text(channels) +
            ". Each channel is fitted to the same channel of the reference: split the colour "
            "image into its channels and fit them, or the one that matches, to the grey image, "
            "or fit the colour image to one of its own channels.");
    }
    std::vector<std::span<const float>> references;
    for (std::size_t c = 0; c < channels; ++c) {
        references.push_back(reference.plane(c));
    }
    return fit_planes(image, references, low_limit, high_limit, context);
}

LinearFitResult fit_linear_to_channel(const Image& image, std::size_t channel, double low_limit,
                                      double high_limit, const ExecutionContext& context) {
    check_fit(image, low_limit, high_limit);
    const std::size_t channels = image.channels();
    if (channels == 1) {
        channel = 0;
    } else if (channel >= channels) {
        throw ProcessError("Linear Fit: the image has " + channels_text(channels) +
                           ", so it has no channel " + std::to_string(channel + 1) + " to fit to.");
    }
    const std::vector<std::span<const float>> references(channels, image.plane(channel));
    return fit_planes(image, references, low_limit, high_limit, context);
}

std::string linear_functions_text(std::span<const ChannelLinearFit> channels) {
    std::string text;
    for (const ChannelLinearFit& channel : channels) {
        if (!text.empty()) {
            text += "; ";
        }
        text += detail::shortest_real_text(channel.offset) + ", " +
                detail::shortest_real_text(channel.scale);
    }
    return text;
}

namespace processes {

std::unique_ptr<Process> make_linear_fit() { return std::make_unique<LinearFit>(); }

} // namespace processes

} // namespace starbench
