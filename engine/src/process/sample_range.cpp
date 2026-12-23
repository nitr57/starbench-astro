// SPDX-License-Identifier: GPL-3.0-or-later

#include "process/sample_range_text.h"

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <iomanip>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

double sample_range_scale(double highest) {
    if (!std::isfinite(highest) || highest <= 1.0) {
        return 1.0;
    }
    return std::ceil(highest);
}

} // namespace starbench

namespace starbench::detail {

namespace {

/// "1 sample", "3 samples".
std::string samples(std::size_t count) {
    return std::to_string(count) + (count == 1 ? " sample" : " samples");
}

/// The items joined as in a sentence: "a", "a and b", "a, b and c".
std::string listed(const std::vector<std::string>& items) {
    std::string text;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) {
            text += i + 1 == items.size() ? (items.size() > 2 ? ", and " : " and ") : ", ";
        }
        text += items[i];
    }
    return text;
}

/// The factor of the advice as text: a whole number, in the C locale.
std::string scale_text(double highest) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(15) << sample_range_scale(highest);
    return text.str();
}

void report(SampleRangeFindings findings, const ExecutionContext& context) {
    for (const std::string& warning : findings.warnings) {
        context.report_caution(warning);
    }
    context.report_findings(std::make_shared<const SampleRangeFindings>(std::move(findings)));
}

} // namespace

std::string range_figure(double value) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(4) << value;
    return text.str();
}

void report_limited_range(std::string_view label, std::string_view tool,
                          const SampleRangeCount& limited, const ExecutionContext& context) {
    if (limited.empty() || !reports_heard(context)) {
        return;
    }
    // The first item names the samples; the others follow it.
    std::vector<std::string> items;
    const auto item = [&items](std::size_t count, const std::string& rest) {
        items.push_back((items.empty() ? samples(count) : std::to_string(count)) + " " + rest);
    };
    if (limited.above > 0) {
        item(limited.above, "above 1 (the highest " + range_figure(limited.highest) + ") became 1");
    }
    if (limited.below > 0) {
        item(limited.below, "below 0 (the lowest " + range_figure(limited.lowest) + ") became 0");
    }
    if (limited.infinite > 0) {
        item(limited.infinite, items.empty() ? "with an infinite value became 1 or 0 by sign"
                                             : "infinite ones became 1 or 0 by sign");
    }
    if (limited.without_value > 0) {
        item(limited.without_value, "without a value became 0");
    }
    std::string text = std::string(label) + ": " + std::string(tool) +
                       " takes samples from 0 to 1 only, so Starbench limited the image to that "
                       "range before the tool saw it: " +
                       listed(items) + ".";
    // What the tool did not see; its result is its own, and a selection keeps the image as it
    // was where it does not select.
    if (limited.above > 0 || limited.below > 0) {
        text += std::string(" The tool worked on the limited image, so what lay ") +
                (limited.below == 0   ? "above 1"
                 : limited.above == 0 ? "below 0"
                                      : "above 1 or below 0") +
                " is lost to its result.";
    } else if (limited.infinite > 0) {
        text += " The tool worked on the limited image, so the infinite values are lost to its "
                "result.";
    }
    if (limited.above > 0) {
        const std::string factor = scale_text(limited.highest);
        text += " If the values above 1 matter, scale the image down before this step and back "
                "up after it, for instance with Pixel Math: v / " +
                factor + " before and v * " + factor + " after.";
    }
    SampleRangeFindings findings;
    findings.kind = SampleRangeFindings::Kind::limited;
    findings.tool = std::string(tool);
    findings.count = limited;
    findings.warnings.push_back(std::move(text));
    report(std::move(findings), context);
}

void report_lost_values(std::string_view label, std::string_view tool, const Image& input,
                        const Image& result, const ExecutionContext& context) {
    if (!reports_heard(context)) {
        return;
    }
    const auto before = input.samples();
    const auto after = result.samples();
    std::size_t lost = 0;
    for (std::size_t i = 0; i < after.size(); ++i) {
        lost += !std::isfinite(after[i]) && std::isfinite(before[i]) ? 1U : 0U;
    }
    if (lost > 0) {
        context.report_caution(std::string(label) + ": the result of " + std::string(tool) +
                               " has " + samples(lost) +
                               " without a finite value where the image had one. The result keeps "
                               "them as they are, and later steps can spread them.");
    }
}

void report_computed_range(std::string_view label, const SampleRangeCount& count,
                           const ExecutionContext& context) {
    if (count.empty() || !reports_heard(context)) {
        return;
    }
    SampleRangeFindings findings;
    findings.kind = SampleRangeFindings::Kind::computed;
    findings.count = count;
    if (count.above > 0 || count.below > 0) {
        std::vector<std::string> items;
        if (count.above > 0) {
            items.push_back(samples(count.above) + " above 1 (the highest " +
                            range_figure(count.highest) + ")");
        }
        if (count.below > 0) {
            items.push_back((items.empty() ? samples(count.below) : std::to_string(count.below)) +
                            " below 0 (the lowest " + range_figure(count.lowest) + ")");
        }
        // Counted where the expression was computed: over the whole image, also where a
        // selection or the mask of a layer keeps what lay there.
        std::string text = std::string(label) +
                           ": the expression gave samples outside 0 to 1, counted over the whole "
                           "image before any selection or mask: " +
                           listed(items) +
                           ". Where the image takes them it keeps them, but the display and "
                           "files of integer samples show them as 1 and 0, and many processes "
                           "take samples from 0 to 1. To keep the result within 0 to 1, write "
                           "the expression inside clamp(..., 0, 1)";
        const std::string factor = scale_text(count.highest);
        if (count.above > 0 && count.below == 0) {
            text += "; to keep the brightness above 1 instead, scale it down, as (...) / " +
                    factor + " does.";
        } else if (count.above > 0) {
            // Dividing brings the samples above 1 within 0 to 1 but leaves the negative ones.
            text += ". Scaling it down, as (...) / " + factor +
                    " does, brings the samples above 1 within 0 to 1 but leaves those below 0 "
                    "below it.";
        } else {
            text += ".";
        }
        findings.warnings.push_back(std::move(text));
    }
    if (count.infinite > 0 || count.without_value > 0) {
        std::vector<std::string> items;
        if (count.infinite > 0) {
            items.push_back(std::to_string(count.infinite) +
                            (count.infinite == 1 ? " infinite sample" : " infinite samples"));
        }
        if (count.without_value > 0) {
            items.push_back(samples(count.without_value) + " without a value");
        }
        // "Names": every sample the expression names at the pixel counts, also in a branch of
        // if() that it does not take.
        findings.warnings.push_back(
            std::string(label) + ": the expression gave " + listed(items) +
            " where the samples it names had values, which is often a mistake: a division by 0 "
            "gives an infinite value (0 / 0 none), the square root or logarithm of a negative "
            "number gives none, and a value too large for the image (beyond about 3.4e38) "
            "becomes infinite when it is stored. The image keeps them where it takes them; "
            "if(finite(...), ..., 0) puts 0 in place of an infinite value or none that the "
            "expression gives, and clamp(..., -1e38, 1e38) limits one too large to store.");
    }
    if (!findings.warnings.empty()) {
        report(std::move(findings), context);
    }
}

void report_stored_range(const std::filesystem::path& file, std::string_view sample_format,
                         const SampleRangeCount& count, const ExecutionContext& context) {
    if (count.empty() || !reports_heard(context)) {
        return;
    }
    const std::u8string name = file.filename().u8string();
    SampleRangeFindings findings;
    findings.kind = SampleRangeFindings::Kind::stored;
    findings.file = std::string(name.begin(), name.end());
    findings.sample_format = std::string(sample_format);
    findings.count = count;
    findings.warnings.push_back(stored_range_caution(findings.file, sample_format, count));
    report(std::move(findings), context);
}

} // namespace starbench::detail

namespace starbench {

std::string stored_range_caution(std::string_view file, std::string_view sample_format,
                                 const SampleRangeCount& count) {
    if (count.empty()) {
        return {};
    }
    // The first item names the samples; the others follow it.
    std::vector<std::string> items;
    const auto item = [&items](std::size_t n, const std::string& first, const std::string& rest) {
        items.push_back(items.empty() ? detail::samples(n) + " " + first
                                      : std::to_string(n) + " " + rest);
    };
    if (count.above > 0) {
        const std::string text =
            "above 1 (the highest " + detail::range_figure(count.highest) + ") to 1";
        item(count.above, text, text);
    }
    if (count.below > 0) {
        const std::string text =
            "below 0 (the lowest " + detail::range_figure(count.lowest) + ") to 0";
        item(count.below, text, text);
    }
    if (count.infinite > 0) {
        if (items.empty()) {
            items.push_back(std::to_string(count.infinite) +
                            (count.infinite == 1 ? " infinite sample" : " infinite samples") +
                            " to 1 or 0 by sign");
        } else {
            items.push_back(std::to_string(count.infinite) +
                            (count.infinite == 1 ? " infinite one" : " infinite ones") +
                            " to 1 or 0 by sign");
        }
    }
    if (count.without_value > 0) {
        item(count.without_value, "without a value to 0", "without a value to 0");
    }
    return std::string(file) + ": written with integer samples (" + std::string(sample_format) +
           "), which hold 0 to 1 only, so saving limited " + detail::listed(items) +
           ". Written all the same; a floating-point format (f32) keeps such samples.";
}

} // namespace starbench
