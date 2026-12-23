// SPDX-License-Identifier: GPL-3.0-or-later

// The cautions about samples outside 0 to 1 (starbench/sample_range.h), in English, and their
// report through the context of a step.

#pragma once

#include <starbench/process.h>
#include <starbench/sample_range.h>

#include <filesystem>
#include <string>
#include <string_view>

namespace starbench::detail {

/// A number of a caution: four significant digits in the C locale ("45.6", "-0.02013").
[[nodiscard]] std::string range_figure(double value);

/// Whether a report to the context reaches anyone: a caller that sets none of cautions, messages
/// and findings needs no counting.
[[nodiscard]] inline bool reports_heard(const ExecutionContext& context) {
    return context.cautions || context.messages || context.findings;
}

/// Reports what a bridge limited before its tool saw the image: nothing where nothing was
/// limited or nobody hears it (reports_heard), otherwise one caution, named by the process's
/// label, and the findings (SampleRangeFindings::Kind::limited).
void report_limited_range(std::string_view label, std::string_view tool,
                          const SampleRangeCount& limited, const ExecutionContext& context);

/// Reports the samples of a bridge's result without a finite value where the image had one: one
/// caution, named by the process's label; nothing where there are none or nobody hears it.
void report_lost_values(std::string_view label, std::string_view tool, const Image& input,
                        const Image& result, const ExecutionContext& context);

/// Reports what the result of Pixel Math holds outside 0 to 1 (SampleRangeFindings::Kind::
/// computed): a caution for the finite samples outside 0 to 1 and another for the infinite
/// samples and those without a value that the expression made, each only where there are any,
/// and the findings where there is a caution; nothing where nobody hears it.
void report_computed_range(std::string_view label, const SampleRangeCount& count,
                           const ExecutionContext& context);

/// Reports what saving a file with integer samples limited (SampleRangeFindings::Kind::stored):
/// one caution (stored_range_caution) and the findings, named by the file's name without its
/// folder; nothing where nothing was limited or nobody hears it.
void report_stored_range(const std::filesystem::path& file, std::string_view sample_format,
                         const SampleRangeCount& count, const ExecutionContext& context);

} // namespace starbench::detail
