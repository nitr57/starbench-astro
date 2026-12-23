// SPDX-License-Identifier: GPL-3.0-or-later

#include "frames/acquisition.h"

#include "text/number_text.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <ios>
#include <locale>
#include <sstream>
#include <variant>

namespace starbench::detail {

namespace {

bool same_name(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto upper = [](char c) {
            return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c;
        };
        if (upper(a[i]) != upper(b[i])) {
            return false;
        }
    }
    return true;
}

std::string trimmed(std::string_view text) {
    const auto begin = text.find_first_not_of(' ');
    if (begin == std::string_view::npos) {
        return {};
    }
    const auto end = text.find_last_not_of(' ');
    return std::string(text.substr(begin, end - begin + 1));
}

std::optional<double> first_of(const ImageMetadata& metadata, std::string_view first,
                               std::string_view second) {
    if (auto value = numeric_keyword(metadata, first)) {
        return value;
    }
    return numeric_keyword(metadata, second);
}

std::string with_unit(double value, std::string_view unit) {
    return number_text(value) + (unit.empty() ? "" : " ") + std::string(unit);
}

} // namespace

std::optional<NumericKeyword> find_numeric_keyword(const ImageMetadata& metadata,
                                                   std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (!same_name(keyword.name, name)) {
            continue;
        }
        std::optional<double> value;
        if (const auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
            value = static_cast<double>(*integer);
        } else if (const auto* real = std::get_if<double>(&keyword.value)) {
            value = *real;
        } else if (const auto* text = std::get_if<std::string>(&keyword.value)) {
            value = parse_real(trimmed(*text));
        }
        if (value && std::isfinite(*value)) {
            return NumericKeyword{.keyword = &keyword, .value = *value};
        }
        // An occurrence without a usable number (empty, a text, not finite) hides none after it.
    }
    return std::nullopt;
}

std::optional<double> numeric_keyword(const ImageMetadata& metadata, std::string_view name) {
    const auto found = find_numeric_keyword(metadata, name);
    return found ? std::optional(found->value) : std::nullopt;
}

std::optional<double> exposure_seconds(std::string_view text) {
    const auto seconds = parse_real(trimmed(text));
    if (seconds && std::isfinite(*seconds) && *seconds >= 0.0) {
        return seconds;
    }
    return std::nullopt;
}

AcquisitionSettings acquisition_settings(const ImageMetadata& metadata) {
    AcquisitionSettings settings;
    settings.exposure = numeric_keyword(metadata, "DIT");
    if (!settings.exposure && !numeric_keyword(metadata, "TEXPTIME")) {
        settings.exposure = first_of(metadata, "EXPTIME", "EXPOSURE");
    }
    settings.dark_time = numeric_keyword(metadata, "DARKTIME");
    settings.temperature = first_of(metadata, "CCD-TEMP", "SET-TEMP");
    settings.gain = numeric_keyword(metadata, "GAIN");
    settings.offset = numeric_keyword(metadata, "OFFSET");
    settings.x_binning = numeric_keyword(metadata, "XBINNING");
    settings.y_binning = numeric_keyword(metadata, "YBINNING");
    return settings;
}

std::optional<double> total_exposure(const ImageMetadata& metadata) {
    if (auto exposure = numeric_keyword(metadata, "TEXPTIME")) {
        return exposure;
    }
    return first_of(metadata, "EXPTIME", "EXPOSURE");
}

std::vector<std::string> compare_settings(const AcquisitionSettings& frame,
                                          const AcquisitionSettings& reference,
                                          std::string_view subject, std::string_view reference_name,
                                          const SettingsToCompare& which) {
    std::vector<std::string> remarks;
    const auto remark = [&](std::string_view setting, double value, double other,
                            std::string_view unit) {
        remarks.push_back(std::string(subject) + ": its " + std::string(setting) + " (" +
                          with_unit(value, unit) + ") differs from that of " +
                          std::string(reference_name) + " (" + with_unit(other, unit) + ")");
    };
    if (which.exposure && frame.exposure && reference.exposure) {
        const double longer = std::max(std::abs(*frame.exposure), std::abs(*reference.exposure));
        if (std::abs(*frame.exposure - *reference.exposure) > exposure_tolerance * longer) {
            remark("exposure", *frame.exposure, *reference.exposure, "s");
        }
    }
    if (which.temperature && frame.temperature && reference.temperature &&
        std::abs(*frame.temperature - *reference.temperature) > temperature_tolerance) {
        remark("temperature", *frame.temperature, *reference.temperature, "degrees C");
    }
    if (which.gain && frame.gain && reference.gain && *frame.gain != *reference.gain) {
        remark("gain", *frame.gain, *reference.gain, "");
    }
    if (which.offset && frame.offset && reference.offset && *frame.offset != *reference.offset) {
        remark("offset", *frame.offset, *reference.offset, "");
    }
    if (which.binning) {
        if (frame.x_binning && reference.x_binning && *frame.x_binning != *reference.x_binning) {
            remark("horizontal binning", *frame.x_binning, *reference.x_binning, "");
        }
        if (frame.y_binning && reference.y_binning && *frame.y_binning != *reference.y_binning) {
            remark("vertical binning", *frame.y_binning, *reference.y_binning, "");
        }
    }
    return remarks;
}

std::string number_text(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

} // namespace starbench::detail
