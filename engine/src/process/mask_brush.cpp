// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/mask_brush.h>

#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace starbench {

ParameterDeclaration mask_strokes_parameter(std::string group) {
    // Produced by the brush, never entered as an expression. A fresh window must not
    // pick up spatial edits from the last image.
    return {.identifier = mask_strokes_key,
            .label = "Mask brush",
            .help = "Local corrections painted on the automatic mask in image coordinates.",
            .kind = TextParameter{.default_value = {},
                                  .maximum_length = mask_text_limit,
                                  .examples = {},
                                  .settled = true},
            .group = std::move(group),
            .of_image = true};
}

std::string mask_strokes_text(std::span<const MaskStroke> strokes) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(std::numeric_limits<double>::max_digits10);
    for (const auto& edit : strokes) {
        if (const auto problem = brush_stroke_problem(edit.stroke)) {
            throw std::invalid_argument(*problem);
        }
        const auto& brush = edit.stroke.brush;
        const char mode = edit.action == MaskAction::add      ? '+'
                          : edit.action == MaskAction::remove ? '-'
                                                              : '=';
        stream << mode << ' ' << brush.diameter << ' ' << brush.hardness << ' ' << brush.opacity
               << ' ' << brush.flow << ' ' << edit.stroke.points.size();
        for (const auto& point : edit.stroke.points) {
            stream << ' ' << point.x << ' ' << point.y;
        }
        stream << '\n';
        if (stream.view().size() > mask_text_limit) {
            throw std::length_error("The mask brush has reached its stroke storage limit.");
        }
    }
    return stream.str();
}

std::vector<MaskStroke> read_mask_strokes(std::string_view text) {
    if (text.size() > mask_text_limit) {
        throw std::invalid_argument("Mask brush data is too long.");
    }
    std::istringstream stream{std::string(text)};
    stream.imbue(std::locale::classic());
    std::vector<MaskStroke> strokes;
    char mode = 0;
    while (stream >> mode) {
        MaskStroke edit;
        auto& brush = edit.stroke.brush;
        std::size_t count = 0;
        if ((mode != '+' && mode != '-' && mode != '=') ||
            !(stream >> brush.diameter >> brush.hardness >> brush.opacity >> brush.flow >> count) ||
            count == 0 || count > largest_stroke_point_count) {
            throw std::invalid_argument("Invalid mask brush stroke.");
        }
        edit.action = mode == '+' ? MaskAction::add
                      : mode == '-' ? MaskAction::remove
                                    : MaskAction::restore;
        for (std::size_t i = 0; i < count; ++i) {
            ShapePoint point;
            if (!(stream >> point.x >> point.y)) {
                throw std::invalid_argument("Missing mask brush point.");
            }
            edit.stroke.points.push_back(point);
        }
        if (const auto problem = brush_stroke_problem(edit.stroke)) {
            throw std::invalid_argument(*problem);
        }
        strokes.push_back(std::move(edit));
    }
    return strokes;
}

std::optional<std::string> mask_strokes_problem(std::string_view text) {
    if (!text.empty()) {
        try {
            (void)read_mask_strokes(text);
        } catch (const std::invalid_argument& error) {
            return error.what();
        }
    }
    return std::nullopt;
}

} // namespace starbench
