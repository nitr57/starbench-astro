// SPDX-License-Identifier: GPL-3.0-or-later

// The measured white references among the built-in curves (starbench/spectral_curves.h): a solar
// spectrum and galaxy templates, sampled every step nanometres. The tables are in
// measured_spectra_data.cpp, which make_measured_spectra.py writes from the original files; they
// are licensed under CC BY 4.0 and carry their source and changes in the source note.

#pragma once

#include <span>
#include <string_view>

namespace starbench::detail {

/// One measured spectrum: F_lambda at first_wavelength + i * step nm.
struct MeasuredSpectrum {
    std::string_view identifier;
    std::string_view name;
    std::string_view source;
    double first_wavelength = 0.0;
    double step = 0.0;
    std::span<const double> values;
};

/// The measured white references, in the order of the built-in collection.
[[nodiscard]] std::span<const MeasuredSpectrum> measured_white_references();

} // namespace starbench::detail
