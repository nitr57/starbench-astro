// SPDX-License-Identifier: GPL-3.0-or-later

// The header of an image made from other images (starbench/result_metadata.h). The keywords of
// the astrometric solution are those of the FITS WCS papers and the SIP convention, as
// world_coordinate_keywords.cpp reads them; the solutions are compared by mapping pixels through
// them (world_coordinates.cpp).

#include "io/header_text.h"

#include <starbench/result_metadata.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>

namespace starbench {

namespace {

std::string quoted_name(std::string_view name) { return "'" + std::string(name) + "'"; }

std::string size_text(std::size_t width, std::size_t height) {
    return std::to_string(width) + " x " + std::to_string(height) + " pixels";
}

/// A distance for the notes, with up to two decimals, independent of the locale.
std::string distance_text(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(value < 10.0 ? 2 : 1) << value;
    return stream.str();
}

/// Whether two values say the same: numbers as numbers (an integer 300 is the real 300.0),
/// texts without trailing blanks, which FITS does not count.
bool same_value(const HeaderValue& a, const HeaderValue& b) {
    const auto number = [](const HeaderValue& value) -> std::optional<double> {
        if (const auto* real = std::get_if<double>(&value)) {
            return *real;
        }
        if (const auto* integer = std::get_if<std::int64_t>(&value)) {
            return static_cast<double>(*integer);
        }
        return std::nullopt;
    };
    const auto x = number(a);
    const auto y = number(b);
    if (x && y) {
        return *x == *y;
    }
    const auto* s = std::get_if<std::string>(&a);
    const auto* t = std::get_if<std::string>(&b);
    if (s != nullptr && t != nullptr) {
        return detail::trim_right(*s) == detail::trim_right(*t);
    }
    return a == b;
}

bool same_name(std::string_view a, std::string_view b) {
    return detail::to_upper_ascii(a) == detail::to_upper_ascii(b);
}

/// Whether the header has the keyword with the same value (for COMMENT and HISTORY, the same
/// text as well).
bool has_same(const ImageMetadata& metadata, const HeaderKeyword& wanted, bool commentary) {
    return std::any_of(metadata.keywords.begin(), metadata.keywords.end(),
                       [&](const HeaderKeyword& keyword) {
                           if (!same_name(keyword.name, wanted.name)) {
                               return false;
                           }
                           return commentary ? keyword.comment == wanted.comment
                                             : same_value(keyword.value, wanted.value);
                       });
}

bool has_name(const ImageMetadata& metadata, std::string_view name) {
    return std::any_of(metadata.keywords.begin(), metadata.keywords.end(),
                       [&](const HeaderKeyword& keyword) { return same_name(keyword.name, name); });
}

/// The approximate pointing of approximate_pointing: a start for a plate solver.
bool is_pointing(std::string_view upper) {
    return upper == "RA" || upper == "DEC" || upper == "OBJCTRA" || upper == "OBJCTDEC";
}

std::vector<HeaderKeyword> world_coordinate_keywords(const ImageMetadata& metadata) {
    std::vector<HeaderKeyword> keywords;
    std::copy_if(
        metadata.keywords.begin(), metadata.keywords.end(), std::back_inserter(keywords),
        [](const HeaderKeyword& keyword) { return is_world_coordinate_keyword(keyword.name); });
    return keywords;
}

/// Facts of one channel that a colour image made from several does not share.
bool is_channel_fact(std::string_view upper) {
    return upper == "FILTER" || upper == "NCOMBINE" || upper == "FILTER_R" || upper == "FILTER_G" ||
           upper == "FILTER_B";
}

} // namespace

double solution_difference(const WorldCoordinates& first, const WorldCoordinates& second,
                           std::size_t width, std::size_t height) {
    const auto w = static_cast<double>(width);
    const auto h = static_cast<double>(height);
    const std::array<PixelPosition, 5> points{
        {{0.0, 0.0}, {w, 0.0}, {0.0, h}, {w, h}, {w / 2.0, h / 2.0}}};
    double largest = 0.0;
    for (const PixelPosition& point : points) {
        const auto placed = second.sky_to_pixel(first.pixel_to_sky(point));
        if (!placed) {
            return std::numeric_limits<double>::infinity();
        }
        largest = std::max(largest, std::hypot(placed->x - point.x, placed->y - point.y));
    }
    return largest;
}

CarriedSolution carried_solution(std::span<const MetadataSource> sources, std::size_t width,
                                 std::size_t height) {
    CarriedSolution carried;
    std::vector<std::size_t> solved;
    std::vector<WorldCoordinates> solutions;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        if (auto solution = read_world_coordinates(*sources[i].metadata).solution) {
            solved.push_back(i);
            solutions.push_back(std::move(*solution));
        }
    }
    if (solved.empty()) {
        return carried;
    }
    // Where only some sources are solved, every source must have the result's size; otherwise
    // every solved one must.
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const bool matters = solved.size() < sources.size() ||
                             std::find(solved.begin(), solved.end(), i) != solved.end();
        if (matters && (sources[i].width != width || sources[i].height != height)) {
            carried.notes.push_back(
                quoted_name(sources[i].name) + " is " +
                size_text(sources[i].width, sources[i].height) + " and the result " +
                size_text(width, height) + ": the astrometric solution of " +
                quoted_name(sources[solved.front()].name) +
                " does not fit the result, which has none. Plate Solve finds one.");
            return carried;
        }
    }
    // Sources that are combined pixel for pixel show the same sky at each pixel, so the first
    // solution holds for the result; solutions found one by one differ a little, most at the
    // corners. Only sources that are not registered onto each other differ by more.
    const double same_field = std::max(
        least_same_field_pixels,
        same_field_share * std::hypot(static_cast<double>(width), static_cast<double>(height)));
    std::string differences;
    double largest = 0.0;
    bool apart = false;
    for (std::size_t k = 1; k < solved.size(); ++k) {
        // The same solution agrees with itself, also where a distortion that has no inverse at a
        // corner lets it not come back to the same pixel.
        if (solutions[k] == solutions.front()) {
            continue;
        }
        const double pixels = solution_difference(solutions.front(), solutions[k], width, height);
        if (pixels <= solution_agreement_pixels) {
            continue;
        }
        apart = apart || !(pixels <= same_field);
        largest = std::max(largest, pixels);
        differences += differences.empty() ? "" : "; ";
        differences += quoted_name(sources[solved[k]].name) + " from " +
                       quoted_name(sources[solved.front()].name) + " by ";
        if (std::isfinite(pixels)) {
            differences += "up to " + distance_text(pixels) + " pixels (" +
                           distance_text(pixels * solutions.front().pixel_scale()) + " arcseconds)";
        } else {
            differences += "more than the field";
        }
    }
    if (apart) {
        carried.notes.push_back("The astrometric solutions of the sources differ by more than " +
                                distance_text(same_field) + " pixels across the image (" +
                                differences +
                                "): they are not registered onto each other, so the result has "
                                "none. Plate Solve finds one.");
        return carried;
    }
    if (!differences.empty()) {
        carried.notes.push_back("The astrometric solutions of the sources differ a little (" +
                                differences + "); the result has that of " +
                                quoted_name(sources[solved.front()].name) + ".");
    }
    carried.source = solved.front();
    return carried;
}

ResultMetadata result_metadata(std::span<const MetadataSource> sources, std::size_t width,
                               std::size_t height, bool colour_from_channels) {
    if (sources.empty()) {
        throw std::invalid_argument("a result needs at least one source");
    }
    for (const MetadataSource& source : sources) {
        if (source.metadata == nullptr) {
            throw std::invalid_argument("a source without metadata");
        }
    }
    ResultMetadata result;
    CarriedSolution carried = carried_solution(sources, width, height);
    result.solution_source = carried.source;
    result.notes = std::move(carried.notes);

    const ImageMetadata& first = *sources.front().metadata;
    const auto rest = sources.subspan(1);
    // World coordinate keywords that read_world_coordinates cannot use (another projection)
    // still fit a result of the same size if every source has exactly the same ones.
    const bool same_unread_keywords =
        !carried.source && result.notes.empty() &&
        std::all_of(sources.begin(), sources.end(), [&](const MetadataSource& source) {
            return source.width == width && source.height == height &&
                   world_coordinate_keywords(*source.metadata) == world_coordinate_keywords(first);
        });
    for (const HeaderKeyword& keyword : first.keywords) {
        const std::string upper = detail::to_upper_ascii(keyword.name);
        if (is_world_coordinate_keyword(upper)) {
            if (carried.source == std::size_t{0} || same_unread_keywords) {
                result.metadata.keywords.push_back(keyword);
            }
            continue;
        }
        if (colour_from_channels && is_channel_fact(upper)) {
            continue;
        }
        const bool commentary = detail::is_commentary_name(upper);
        const bool kept =
            is_pointing(upper)
                ? std::all_of(rest.begin(), rest.end(),
                              [&](const MetadataSource& source) {
                                  return has_name(*source.metadata, upper);
                              })
                : std::all_of(rest.begin(), rest.end(), [&](const MetadataSource& source) {
                      return has_same(*source.metadata, keyword, commentary);
                  });
        if (kept) {
            result.metadata.keywords.push_back(keyword);
        }
    }
    if (carried.source && *carried.source != std::size_t{0}) {
        for (const HeaderKeyword& keyword : sources[*carried.source].metadata->keywords) {
            if (is_world_coordinate_keyword(keyword.name)) {
                result.metadata.keywords.push_back(keyword);
            }
        }
    }
    return result;
}

ImageMetadata result_metadata(const Image& source) {
    const MetadataSource only{&source.metadata(), {}, source.width(), source.height()};
    return result_metadata(std::span(&only, 1), source.width(), source.height()).metadata;
}

} // namespace starbench
