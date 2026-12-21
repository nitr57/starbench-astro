// SPDX-License-Identifier: GPL-3.0-or-later

// The kinds of sky object and the object list of a picture as text (starbench/annotation.h).

#include "annotation/text_numbers.h"
#include "text/number_text.h"

#include <starbench/annotation.h>

#include <array>
#include <cmath>
#include <string>
#include <utility>

namespace starbench {

namespace {

struct KindName {
    SkyObjectKind kind;
    std::string_view identifier;
    std::string_view label;
};

constexpr std::array<KindName, sky_object_kind_count> kind_names{{
    {SkyObjectKind::galaxy, "galaxy", "Galaxy"},
    {SkyObjectKind::galaxy_group, "galaxy_group", "Group or cluster of galaxies"},
    {SkyObjectKind::open_cluster, "open_cluster", "Open cluster"},
    {SkyObjectKind::globular_cluster, "globular_cluster", "Globular cluster"},
    {SkyObjectKind::cluster_nebula, "cluster_nebula", "Cluster with nebula"},
    {SkyObjectKind::planetary_nebula, "planetary_nebula", "Planetary nebula"},
    {SkyObjectKind::emission_nebula, "emission_nebula", "Emission nebula"},
    {SkyObjectKind::reflection_nebula, "reflection_nebula", "Reflection nebula"},
    {SkyObjectKind::nebula, "nebula", "Nebula"},
    {SkyObjectKind::dark_nebula, "dark_nebula", "Dark nebula"},
    {SkyObjectKind::supernova_remnant, "supernova_remnant", "Supernova remnant"},
    {SkyObjectKind::star, "star", "Star"},
    {SkyObjectKind::other, "other", "Other object"},
}};

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    return text;
}

std::string number_or_empty(double value, int decimals) {
    return std::isfinite(value) ? detail::fixed_text(value, decimals) : std::string();
}

} // namespace

std::string_view sky_object_kind_identifier(SkyObjectKind kind) noexcept {
    return kind_names[static_cast<std::size_t>(kind)].identifier;
}

std::optional<SkyObjectKind> sky_object_kind_of(std::string_view identifier) noexcept {
    for (const KindName& name : kind_names) {
        if (name.identifier == identifier) {
            return name.kind;
        }
    }
    return std::nullopt;
}

std::string_view sky_object_kind_label(SkyObjectKind kind) noexcept {
    return kind_names[static_cast<std::size_t>(kind)].label;
}

std::string write_sky_object_list(std::span<const SkyObject> objects) {
    std::string text;
    for (const SkyObject& object : objects) {
        std::string others;
        for (const std::string& other : object.other_designations) {
            others += (others.empty() ? "" : ", ") + other;
        }
        text += std::string(sky_object_kind_identifier(object.kind));
        for (const std::string& field :
             {object.designation, others, object.name, detail::fixed_text(object.position.ra, 5),
              detail::fixed_text(object.position.dec, 5), number_or_empty(object.major, 2),
              number_or_empty(object.minor, 2), number_or_empty(object.position_angle, 0),
              number_or_empty(object.magnitude, 2), object.constellation}) {
            text += " | " + field;
        }
        // Separators of empty fields are kept: every line has eleven fields.
        text += '\n';
    }
    return text;
}

std::vector<SkyObject> read_sky_object_list(std::string_view text) {
    std::vector<SkyObject> objects;
    std::size_t start = 0;
    std::size_t line_number = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        ++line_number;
        const std::string_view line = trimmed(text.substr(start, end - start));
        const std::size_t offset = start;
        start = end + 1;
        if (line.empty() || line.front() == '#') {
            continue;
        }
        std::vector<std::string_view> fields;
        std::size_t from = 0;
        while (true) {
            const std::size_t bar = line.find('|', from);
            fields.push_back(trimmed(line.substr(from, bar - from)));
            if (bar == std::string_view::npos) {
                break;
            }
            from = bar + 1;
        }
        const std::string where = "Line " + std::to_string(line_number) + " of the objects";
        if (fields.size() != 11) {
            throw SkyObjectListError(where + " has " + std::to_string(fields.size()) +
                                         " fields; each line has eleven, separated by '|': kind, "
                                         "designation, other designations, name, RA, Dec, "
                                         "major and minor axis, position angle, magnitude, "
                                         "constellation.",
                                     offset);
        }
        SkyObject object;
        const auto kind = sky_object_kind_of(fields[0]);
        if (!kind) {
            std::string kinds;
            for (const KindName& name : kind_names) {
                kinds += (kinds.empty() ? "" : ", ") + std::string(name.identifier);
            }
            throw SkyObjectListError(where + ": \"" + std::string(fields[0]) +
                                         "\" is not a kind; the kinds are " + kinds + ".",
                                     offset);
        }
        object.kind = *kind;
        object.designation = std::string(fields[1]);
        if (object.designation.empty()) {
            throw SkyObjectListError(where + " has no designation.", offset);
        }
        std::string_view others = fields[2];
        while (!others.empty()) {
            const std::size_t comma = others.find(',');
            const std::string_view other = trimmed(others.substr(0, comma));
            if (!other.empty()) {
                object.other_designations.emplace_back(other);
            }
            others =
                comma == std::string_view::npos ? std::string_view() : others.substr(comma + 1);
        }
        object.name = std::string(fields[3]);
        const auto number = [&](std::size_t index, std::string_view what, bool required, double low,
                                double high) {
            if (fields[index].empty() && !required) {
                return std::numeric_limits<double>::quiet_NaN();
            }
            const auto value = detail::parse_real(fields[index]);
            if (!value || *value < low || *value > high) {
                throw SkyObjectListError(
                    where + ": the " + std::string(what) + " \"" + std::string(fields[index]) +
                        "\" is not a number from " + detail::fixed_text(low, 0) + " to " +
                        detail::fixed_text(high, 0) + ".",
                    offset);
            }
            return *value;
        };
        object.position.ra = number(4, "right ascension (degrees)", true, 0.0, 360.0);
        object.position.dec = number(5, "declination (degrees)", true, -90.0, 90.0);
        object.major = number(6, "major axis (arcminutes)", false, 0.0, 10800.0);
        object.minor = number(7, "minor axis (arcminutes)", false, 0.0, 10800.0);
        object.position_angle = number(8, "position angle (degrees)", false, -360.0, 360.0);
        object.magnitude = number(9, "magnitude", false, -30.0, 40.0);
        object.constellation = std::string(fields[10]);
        objects.push_back(std::move(object));
    }
    return objects;
}

} // namespace starbench
