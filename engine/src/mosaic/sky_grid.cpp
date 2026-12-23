// SPDX-License-Identifier: GPL-3.0-or-later

// The sky grid of a mosaic (starbench/sky_mosaic.h): its solution, the boxes of fields on it,
// its record in the header and the automatic choice of a grid for a set of fields.
// docs/architecture.md, section "Mosaics", describes the rules.
//
// The automatic grid follows the canvas rule of the mosaic study: the tangent point at the mean
// direction of the fields' centres, the finest scale of the fields, north up or the rotation of
// the smallest box. The rotation of the smallest box is an idea of Siril 1.4 (its maximum framing,
// GPL-3.0-or-later, src/registration/astrometric.c, read for the study; no code taken), and the
// tangent point is the same as there; the finest scale and north up are Starbench's own. Siril
// finds the rotation by a one-dimensional minimisation; here the area is tabulated over a quarter
// turn and the best entry refined by a golden-section search, so that the result depends on the
// fields alone.

#include <starbench/sky_mosaic.h>

#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

namespace {

constexpr double degree = std::numbers::pi / 180.0;

/// Two grids count as the same within this: degrees of the centre and the rotation, and a share
/// of the scale.
constexpr double same_angle = 1e-9;
constexpr double same_scale = 1e-9;

/// The reference pixel of an image on a grid is a whole number within this many pixels.
constexpr double whole_pixel_tolerance = 1e-6;

/// The matrix of an image on a grid agrees with the grid's within this share of the scale.
constexpr double matrix_tolerance = 1e-9;

/// The edges of a field are followed every this many pixels into the grid.
constexpr std::size_t edge_step = 8;

/// The largest width or height of a box, in pixels.
constexpr std::size_t largest_box_side = 1'000'000;

/// The rotations tried for the smallest box, over a quarter turn, before the best is refined.
constexpr int rotation_steps = 360;

/// Fields whose scales differ by more than this share are said to.
constexpr double scale_warning = 0.01;

std::string number(double value, int decimals) {
    const double factor = std::pow(10.0, decimals);
    const double rounded = std::round(value * factor) / factor;
    return detail::shortest_real_text(rounded == 0.0 ? 0.0 : rounded);
}

double wrapped_degrees(double angle) {
    double wrapped = std::fmod(angle, 360.0);
    if (wrapped < 0.0) {
        wrapped += 360.0;
    }
    // fmod of a value just below 0 can round up to 360.
    return wrapped >= 360.0 ? 0.0 : wrapped;
}

/// The difference of two angles in degrees, -180 to 180.
double angle_difference(double a, double b) {
    double difference = std::fmod(a - b, 360.0);
    if (difference > 180.0) {
        difference -= 360.0;
    } else if (difference < -180.0) {
        difference += 360.0;
    }
    return difference;
}

/// The value of a keyword as a number: a real, an integer or text that holds one.
std::optional<double> keyword_number(const ImageMetadata& metadata, std::string_view name) {
    for (auto keyword = metadata.keywords.rbegin(); keyword != metadata.keywords.rend();
         ++keyword) {
        if (keyword->name != name) {
            continue;
        }
        if (const auto* real = std::get_if<double>(&keyword->value)) {
            return *real;
        }
        if (const auto* integer = std::get_if<std::int64_t>(&keyword->value)) {
            return static_cast<double>(*integer);
        }
        if (const auto* text = std::get_if<std::string>(&keyword->value)) {
            std::string_view trimmed = *text;
            while (!trimmed.empty() && trimmed.front() == ' ') {
                trimmed.remove_prefix(1);
            }
            while (!trimmed.empty() && trimmed.back() == ' ') {
                trimmed.remove_suffix(1);
            }
            return detail::parse_real(trimmed);
        }
        return std::nullopt;
    }
    return std::nullopt;
}

void erase_keyword(ImageMetadata& metadata, std::string_view name) {
    std::erase_if(metadata.keywords,
                  [name](const HeaderKeyword& keyword) { return keyword.name == name; });
}

/// Points along the edges of a field of the size, every edge_step pixels and at the corners, in
/// its pixel coordinates.
std::vector<PixelPosition> edge_points(std::size_t width, std::size_t height) {
    std::vector<PixelPosition> points;
    const auto w = static_cast<double>(width);
    const auto h = static_cast<double>(height);
    const auto along = [&](std::size_t length, const auto& point) {
        for (std::size_t i = 0; i < length; i += edge_step) {
            points.push_back(point(static_cast<double>(i)));
        }
    };
    along(width, [&](double t) { return PixelPosition{t, 0.0}; });
    along(height, [&](double t) { return PixelPosition{w, t}; });
    along(width, [&](double t) { return PixelPosition{w - t, h}; });
    along(height, [&](double t) { return PixelPosition{0.0, h - t}; });
    return points;
}

/// The unit vector of a direction.
std::array<double, 3> unit_vector(const SkyPosition& position) {
    const double ra = position.ra * degree;
    const double dec = position.dec * degree;
    return {std::cos(dec) * std::cos(ra), std::cos(dec) * std::sin(ra), std::sin(dec)};
}

/// The fields' edges on the sky.
std::vector<SkyPosition> sky_edges(std::span<const FieldOutline> fields) {
    std::vector<SkyPosition> sky;
    for (const FieldOutline& field : fields) {
        for (const PixelPosition& point : edge_points(field.width, field.height)) {
            sky.push_back(field.solution.pixel_to_sky(point));
        }
    }
    return sky;
}

/// The area of the box of the points (intermediate world coordinates) in pixels of the matrix.
double box_area(std::span<const std::array<double, 2>> points, const std::array<double, 4>& m) {
    const double determinant = m[0] * m[3] - m[1] * m[2];
    double low_x = std::numeric_limits<double>::infinity();
    double low_y = low_x;
    double high_x = -low_x;
    double high_y = -low_x;
    for (const auto& p : points) {
        const double x = (m[3] * p[0] - m[1] * p[1]) / determinant;
        const double y = (-m[2] * p[0] + m[0] * p[1]) / determinant;
        low_x = std::min(low_x, x);
        high_x = std::max(high_x, x);
        low_y = std::min(low_y, y);
        high_y = std::max(high_y, y);
    }
    return (high_x - low_x) * (high_y - low_y);
}

/// The rotation of the smallest box of the fields on grids at the centre with the scale, from
/// -45 up to 45 degrees (a box turned by a quarter turn has the same area), as 0 to 360.
double smallest_area_rotation(std::span<const FieldOutline> fields, const SkyPosition& centre,
                              double scale) {
    // The intermediate world coordinates of the edges are the same for every rotation; only
    // the matrix that makes pixels of them turns.
    const WorldCoordinates north = SkyGrid{centre, scale, 0.0}.solution();
    const auto& n = north.matrix;
    std::vector<std::array<double, 2>> points;
    for (const SkyPosition& position : sky_edges(fields)) {
        const auto pixel = north.sky_to_pixel(position);
        if (!pixel) {
            continue;
        }
        points.push_back({n[0] * pixel->x + n[1] * pixel->y, n[2] * pixel->x + n[3] * pixel->y});
    }
    if (points.empty()) {
        return 0.0;
    }
    const auto area = [&](double rotation) {
        return box_area(points, SkyGrid{centre, scale, rotation}.solution().matrix);
    };
    // The table: the smallest area, the rotation nearest 0 among equal ones.
    double best = 0.0;
    double best_area = area(0.0);
    for (int i = -rotation_steps / 2; i < rotation_steps / 2; ++i) {
        const double rotation = 90.0 * static_cast<double>(i) / rotation_steps;
        const double value = area(rotation);
        if (value < best_area * (1.0 - 1e-12) ||
            (value <= best_area && std::abs(rotation) < std::abs(best))) {
            best_area = value;
            best = rotation;
        }
    }
    // Refined between the neighbours of the best entry.
    const double step = 90.0 / rotation_steps;
    double low = best - step;
    double high = best + step;
    const double ratio = (std::sqrt(5.0) - 1.0) / 2.0;
    double a = high - ratio * (high - low);
    double b = low + ratio * (high - low);
    double area_a = area(a);
    double area_b = area(b);
    for (int i = 0; i < 60 && high - low > 1e-9; ++i) {
        if (area_a <= area_b) {
            high = b;
            b = a;
            area_b = area_a;
            a = high - ratio * (high - low);
            area_a = area(a);
        } else {
            low = a;
            a = b;
            area_a = area_b;
            b = low + ratio * (high - low);
            area_b = area(b);
        }
    }
    const double refined = (low + high) / 2.0;
    const double chosen = area(refined) < best_area ? refined : best;
    return wrapped_degrees(chosen);
}

/// The largest angle in degrees from the centre of the grid to a corner of the box.
double reach_of(const SkyGrid& grid, const GridBox& box) {
    const WorldCoordinates solution = grid.solution();
    double reach = 0.0;
    for (const auto& [x, y] :
         std::array<std::array<std::int64_t, 2>, 4>{{{box.left, box.top},
                                                     {box.right(), box.top},
                                                     {box.left, box.bottom()},
                                                     {box.right(), box.bottom()}}}) {
        const SkyPosition corner =
            solution.pixel_to_sky({static_cast<double>(x), static_cast<double>(y)});
        reach = std::max(reach, angular_distance(grid.centre, corner));
    }
    return reach;
}

} // namespace

std::vector<std::string> field_names(std::string_view text) {
    std::vector<std::string> names;
    while (!text.empty()) {
        const std::size_t end = text.find_first_of("\r\n");
        std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) {
            line.remove_prefix(1);
        }
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) {
            line.remove_suffix(1);
        }
        if (!line.empty() && std::find(names.begin(), names.end(), line) == names.end()) {
            names.emplace_back(line);
        }
    }
    return names;
}

std::string field_names_text(std::span<const std::string> names) {
    std::string text;
    for (const std::string& name : names) {
        if (!text.empty()) {
            text += '\n';
        }
        text += name;
    }
    return text;
}

bool SkyGrid::valid() const noexcept {
    return std::isfinite(centre.ra) && std::isfinite(centre.dec) && centre.dec >= -90.0 &&
           centre.dec <= 90.0 && std::isfinite(scale) && scale > 0.0 && std::isfinite(rotation);
}

WorldCoordinates SkyGrid::solution() const {
    return WorldCoordinates::from_pointing(centre, 0, 0, scale, rotation, false);
}

bool SkyGrid::same_as(const SkyGrid& other) const noexcept {
    return angular_distance(centre, other.centre) <= same_angle &&
           std::abs(scale - other.scale) <= same_scale * std::max(scale, other.scale) &&
           std::abs(angle_difference(rotation, other.rotation)) <= same_angle;
}

GridBox united(const GridBox& a, const GridBox& b) noexcept {
    if (a.empty()) {
        return b;
    }
    if (b.empty()) {
        return a;
    }
    const std::int64_t left = std::min(a.left, b.left);
    const std::int64_t top = std::min(a.top, b.top);
    return GridBox{left, top, static_cast<std::size_t>(std::max(a.right(), b.right()) - left),
                   static_cast<std::size_t>(std::max(a.bottom(), b.bottom()) - top)};
}

GridBox intersected(const GridBox& a, const GridBox& b) noexcept {
    const std::int64_t left = std::max(a.left, b.left);
    const std::int64_t top = std::max(a.top, b.top);
    const std::int64_t right = std::min(a.right(), b.right());
    const std::int64_t bottom = std::min(a.bottom(), b.bottom());
    if (right <= left || bottom <= top) {
        return GridBox{left, top, 0, 0};
    }
    return GridBox{left, top, static_cast<std::size_t>(right - left),
                   static_cast<std::size_t>(bottom - top)};
}

WorldCoordinates box_solution(const SkyGrid& grid, const GridBox& box) {
    WorldCoordinates solution = grid.solution();
    solution.reference_pixel = {-static_cast<double>(box.left), -static_cast<double>(box.top)};
    return solution;
}

std::optional<SkyGrid> recorded_sky_grid(const ImageMetadata& metadata) {
    const auto ra = keyword_number(metadata, sky_grid_ra_keyword);
    const auto dec = keyword_number(metadata, sky_grid_dec_keyword);
    const auto scale = keyword_number(metadata, sky_grid_scale_keyword);
    const auto rotation = keyword_number(metadata, sky_grid_rotation_keyword);
    if (!ra || !dec || !scale || !rotation) {
        return std::nullopt;
    }
    const SkyGrid grid{{*ra, *dec}, *scale, *rotation};
    if (!grid.valid()) {
        return std::nullopt;
    }
    return grid;
}

std::optional<GridPlacement> sky_grid_placement(const ImageMetadata& metadata, std::size_t width,
                                                std::size_t height) {
    const std::optional<SkyGrid> grid = recorded_sky_grid(metadata);
    if (!grid || width == 0 || height == 0) {
        return std::nullopt;
    }
    const WorldCoordinatesReading reading = read_world_coordinates(metadata);
    if (!reading.solution || !reading.solution->distortion.empty()) {
        return std::nullopt;
    }
    const WorldCoordinates& solution = *reading.solution;
    const WorldCoordinates own = grid->solution();
    if (angular_distance(solution.reference, own.reference) > same_angle) {
        return std::nullopt;
    }
    const double size = grid->scale / 3600.0;
    for (std::size_t k = 0; k < 4; ++k) {
        if (!(std::abs(solution.matrix[k] - own.matrix[k]) <= matrix_tolerance * size)) {
            return std::nullopt;
        }
    }
    const double x = std::round(solution.reference_pixel.x);
    const double y = std::round(solution.reference_pixel.y);
    if (!(std::abs(solution.reference_pixel.x - x) <= whole_pixel_tolerance &&
          std::abs(solution.reference_pixel.y - y) <= whole_pixel_tolerance && std::abs(x) < 1e15 &&
          std::abs(y) < 1e15)) {
        return std::nullopt;
    }
    return GridPlacement{*grid, GridBox{-static_cast<std::int64_t>(x),
                                        -static_cast<std::int64_t>(y), width, height}};
}

void write_sky_grid(ImageMetadata& metadata, const SkyGrid& grid, const GridBox& box) {
    write_world_coordinates(metadata, box_solution(grid, box));
    for (const std::string_view name : {sky_grid_ra_keyword, sky_grid_dec_keyword,
                                        sky_grid_scale_keyword, sky_grid_rotation_keyword}) {
        erase_keyword(metadata, name);
    }
    metadata.keywords.push_back({std::string(sky_grid_ra_keyword), grid.centre.ra,
                                 "sky grid of a mosaic: centre right ascension, degrees"});
    metadata.keywords.push_back({std::string(sky_grid_dec_keyword), grid.centre.dec,
                                 "sky grid of a mosaic: centre declination, degrees"});
    metadata.keywords.push_back({std::string(sky_grid_scale_keyword), grid.scale,
                                 "sky grid of a mosaic: arcseconds per pixel"});
    metadata.keywords.push_back({std::string(sky_grid_rotation_keyword), grid.rotation,
                                 "sky grid of a mosaic: rotation, degrees east of north"});
}

FieldOutline field_outline(std::string_view name, const ImageMetadata& metadata, std::size_t width,
                           std::size_t height) {
    const WorldCoordinatesReading reading = read_world_coordinates(metadata);
    if (!reading.solution) {
        std::string message = std::string(name) + " has no astrometric solution";
        if (!reading.problem.empty()) {
            message += " that Starbench can use (" + reading.problem + ")";
        }
        throw ProcessError(message +
                           ". Solve it first: with Plate Solve in the program, or "
                           "'starbench-cli solve' on the command line; then choose it again.");
    }
    return FieldOutline{.name = std::string(name),
                        .solution = *reading.solution,
                        .width = width,
                        .height = height,
                        .placement = sky_grid_placement(metadata, width, height)};
}

GridBox field_box(const SkyGrid& grid, const FieldOutline& field,
                  const PlacementCorrection* correction) {
    if (field.placement && field.placement->grid.same_as(grid)) {
        return field.placement->box;
    }
    const WorldCoordinates target = grid.solution();
    double low_x = std::numeric_limits<double>::infinity();
    double low_y = low_x;
    double high_x = -low_x;
    double high_y = -low_x;
    for (const PixelPosition& point : edge_points(field.width, field.height)) {
        auto pixel = target.sky_to_pixel(field.solution.pixel_to_sky(point));
        if (!pixel) {
            throw ProcessError(field.name +
                               " lies 90 degrees or more from the centre of the sky grid, which "
                               "the projection does not reach. Choose a grid near it.");
        }
        if (correction != nullptr) {
            const PixelPosition moved = correction->displacement(pixel->x, pixel->y);
            pixel->x += moved.x;
            pixel->y += moved.y;
        }
        low_x = std::min(low_x, pixel->x);
        high_x = std::max(high_x, pixel->x);
        low_y = std::min(low_y, pixel->y);
        high_y = std::max(high_y, pixel->y);
    }
    const double left = std::floor(low_x);
    const double top = std::floor(low_y);
    const double width = std::ceil(high_x) - left;
    const double height = std::ceil(high_y) - top;
    if (!(width >= 1.0 && height >= 1.0 && width <= static_cast<double>(largest_box_side) &&
          height <= static_cast<double>(largest_box_side) && std::abs(left) < 1e15 &&
          std::abs(top) < 1e15)) {
        throw ProcessError(field.name + " would take " + number(width, 0) + " x " +
                           number(height, 0) +
                           " pixels of the sky grid, more than Starbench makes (a million on a "
                           "side). Choose a coarser scale, or a grid near the field.");
    }
    return GridBox{static_cast<std::int64_t>(left), static_cast<std::int64_t>(top),
                   static_cast<std::size_t>(width), static_cast<std::size_t>(height)};
}

GridPlan plan_on_grid(std::span<const FieldOutline> fields, const SkyGrid& grid) {
    GridPlan plan;
    plan.grid = grid;
    for (const FieldOutline& field : fields) {
        plan.boxes.push_back(field_box(grid, field));
        plan.canvas = united(plan.canvas, plan.boxes.back());
    }
    if (fields.size() > 1) {
        for (std::size_t i = 0; i < fields.size(); ++i) {
            bool overlaps = false;
            for (std::size_t j = 0; j < fields.size() && !overlaps; ++j) {
                overlaps = j != i && !intersected(plan.boxes[i], plan.boxes[j]).empty();
            }
            if (!overlaps) {
                plan.cautions.push_back(
                    fields[i].name +
                    " overlaps none of the other fields: it stands apart in the mosaic, and "
                    "nothing ties its brightness to theirs. Check that it belongs to them.");
            }
        }
    }
    for (const FieldOutline& field : fields) {
        const bool on_grid = field.placement && field.placement->grid.same_as(grid);
        if (!on_grid && field.solution.mirrored()) {
            plan.cautions.push_back(field.name +
                                    " is mirrored against the sky; the sky grid never is, so "
                                    "the field comes onto it the right way round.");
        }
    }
    double finest = std::numeric_limits<double>::infinity();
    double coarsest = 0.0;
    for (const FieldOutline& field : fields) {
        const bool on_grid = field.placement && field.placement->grid.same_as(grid);
        const double scale = on_grid ? grid.scale : field.solution.pixel_scale();
        finest = std::min(finest, scale);
        coarsest = std::max(coarsest, scale);
    }
    if (!fields.empty() && coarsest > finest * (1.0 + scale_warning)) {
        plan.cautions.push_back(
            "The fields have different pixel scales, from " + number(finest, 3) + " to " +
            number(coarsest, 3) + " arcseconds; the grid has " + number(grid.scale, 3) +
            ". A field resampled to a finer scale keeps its values (surface brightness), while "
            "its noise per pixel drops and its pixels become correlated.");
    }
    if (!plan.canvas.empty()) {
        const double reach = reach_of(grid, plan.canvas);
        if (reach > sky_grid_extent_warning) {
            const double cosine = std::cos(reach * degree);
            plan.cautions.push_back(
                "The fields reach " + number(reach, 1) +
                " degrees from the centre of the sky grid: the tangent projection makes a pixel "
                "there cover " +
                number(100.0 * (1.0 - cosine * cosine * cosine), 1) +
                " % less sky than at the centre and stretches shapes towards the edges. It "
                "suits mosaics up to about ten degrees across.");
        }
    }
    return plan;
}

GridPlan plan_sky_grid(std::span<const FieldOutline> fields, GridOrientation orientation) {
    if (fields.empty()) {
        throw ProcessError("There are no fields to place a sky grid over.");
    }
    // A field on a grid already gives its grid, so that fields added later come onto it.
    const FieldOutline* adopted = nullptr;
    for (const FieldOutline& field : fields) {
        if (!field.placement) {
            continue;
        }
        if (adopted == nullptr) {
            adopted = &field;
        } else if (!field.placement->grid.same_as(adopted->placement->grid)) {
            throw ProcessError(adopted->name + " and " + field.name +
                               " lie on different sky grids. Bring the fields onto one: choose "
                               "Given with the grid of one of them, or reproject them all from "
                               "the images before.");
        }
    }
    if (adopted != nullptr) {
        GridPlan plan = plan_on_grid(fields, adopted->placement->grid);
        plan.adopted_from = adopted->name;
        return plan;
    }
    std::array<double, 3> sum{};
    double finest = std::numeric_limits<double>::infinity();
    for (const FieldOutline& field : fields) {
        const auto vector = unit_vector(field.solution.field_centre(field.width, field.height));
        for (std::size_t k = 0; k < 3; ++k) {
            sum[k] += vector[k];
        }
        finest = std::min(finest, field.solution.pixel_scale());
    }
    const double length = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
    if (!(length > 1e-9) || !(finest > 0.0) || !std::isfinite(finest)) {
        throw ProcessError("The fields lie around the whole sky, so no sky grid holds them: "
                           "choose fields of one region.");
    }
    SkyPosition centre{wrapped_degrees(std::atan2(sum[1], sum[0]) / degree),
                       std::asin(std::clamp(sum[2] / length, -1.0, 1.0)) / degree};
    const double rotation = orientation == GridOrientation::smallest_area
                                ? smallest_area_rotation(fields, centre, finest)
                                : 0.0;
    return plan_on_grid(fields, SkyGrid{centre, finest, rotation});
}

} // namespace starbench
