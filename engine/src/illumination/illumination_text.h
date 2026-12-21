// SPDX-License-Identifier: GPL-3.0-or-later

// The words of Field Illumination (starbench/illumination.h): the findings of a report as plain
// English sentences with their figures, and the verdict that joins them.

#pragma once

#include <starbench/illumination.h>

#include <string>

namespace starbench::detail {

/// Fills report.findings and report.verdict from the figures of the report.
void write_illumination_findings(IlluminationReport& report);

/// A number in the C locale with the decimals given.
[[nodiscard]] std::string illumination_number(double value, int decimals);

} // namespace starbench::detail
