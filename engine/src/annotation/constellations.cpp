// SPDX-License-Identifier: GPL-3.0-or-later

// The constellations of Annotation (annotation/constellations.h): their names, their boundaries,
// whether a position lies inside one, and the borders as lines of the sky.
//
// A position lies inside an outline when a path from it to the north celestial pole along its
// circle of right ascension (at B1875, where the outline's edges are circles and parallels)
// crosses the outline's parallels an odd number of times; the outline that holds the pole
// (Ursa Minor, whose parallels run once around it) counts the other way.
//
// The figures: a line between two stars is the great-circle arc between them, the shorter way,
// as a chart in any projection draws it; its points come from the spherical linear
// interpolation of the two stars' unit vectors (K. Shoemake, "Animating Rotation with Quaternion
// Curves", SIGGRAPH 1985), so that a line across right ascension 0 or past a pole
// needs no case of its own. The distance of a position from such an arc is that from the arc's
// great circle where the foot of the perpendicular lies on the arc, else that from the nearer
// end.

#include "annotation/constellations.h"

#include "annotation/sky_frames.h"
#include "annotation/text_numbers.h"
#include "external/json.h"
#include "text/number_text.h"

#include <starbench/annotation.h>
#include <starbench/star_catalogue.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>

namespace starbench {

namespace {

struct ConstellationName {
    std::string_view abbreviation;
    std::string_view name;
};

/// The 88 constellations of the IAU (1922), by their abbreviations.
constexpr std::array<ConstellationName, 88> constellation_names{{
    {"And", "Andromeda"},
    {"Ant", "Antlia"},
    {"Aps", "Apus"},
    {"Aqr", "Aquarius"},
    {"Aql", "Aquila"},
    {"Ara", "Ara"},
    {"Ari", "Aries"},
    {"Aur", "Auriga"},
    {"Boo", "Boötes"},
    {"Cae", "Caelum"},
    {"Cam", "Camelopardalis"},
    {"Cnc", "Cancer"},
    {"CVn", "Canes Venatici"},
    {"CMa", "Canis Major"},
    {"CMi", "Canis Minor"},
    {"Cap", "Capricornus"},
    {"Car", "Carina"},
    {"Cas", "Cassiopeia"},
    {"Cen", "Centaurus"},
    {"Cep", "Cepheus"},
    {"Cet", "Cetus"},
    {"Cha", "Chamaeleon"},
    {"Cir", "Circinus"},
    {"Col", "Columba"},
    {"Com", "Coma Berenices"},
    {"CrA", "Corona Australis"},
    {"CrB", "Corona Borealis"},
    {"Crv", "Corvus"},
    {"Crt", "Crater"},
    {"Cru", "Crux"},
    {"Cyg", "Cygnus"},
    {"Del", "Delphinus"},
    {"Dor", "Dorado"},
    {"Dra", "Draco"},
    {"Equ", "Equuleus"},
    {"Eri", "Eridanus"},
    {"For", "Fornax"},
    {"Gem", "Gemini"},
    {"Gru", "Grus"},
    {"Her", "Hercules"},
    {"Hor", "Horologium"},
    {"Hya", "Hydra"},
    {"Hyi", "Hydrus"},
    {"Ind", "Indus"},
    {"Lac", "Lacerta"},
    {"Leo", "Leo"},
    {"LMi", "Leo Minor"},
    {"Lep", "Lepus"},
    {"Lib", "Libra"},
    {"Lup", "Lupus"},
    {"Lyn", "Lynx"},
    {"Lyr", "Lyra"},
    {"Men", "Mensa"},
    {"Mic", "Microscopium"},
    {"Mon", "Monoceros"},
    {"Mus", "Musca"},
    {"Nor", "Norma"},
    {"Oct", "Octans"},
    {"Oph", "Ophiuchus"},
    {"Ori", "Orion"},
    {"Pav", "Pavo"},
    {"Peg", "Pegasus"},
    {"Per", "Perseus"},
    {"Phe", "Phoenix"},
    {"Pic", "Pictor"},
    {"Psc", "Pisces"},
    {"PsA", "Piscis Austrinus"},
    {"Pup", "Puppis"},
    {"Pyx", "Pyxis"},
    {"Ret", "Reticulum"},
    {"Sge", "Sagitta"},
    {"Sgr", "Sagittarius"},
    {"Sco", "Scorpius"},
    {"Scl", "Sculptor"},
    {"Sct", "Scutum"},
    {"Ser", "Serpens"},
    {"Sex", "Sextans"},
    {"Tau", "Taurus"},
    {"Tel", "Telescopium"},
    {"Tri", "Triangulum"},
    {"TrA", "Triangulum Australe"},
    {"Tuc", "Tucana"},
    {"UMa", "Ursa Major"},
    {"UMi", "Ursa Minor"},
    {"Vel", "Vela"},
    {"Vir", "Virgo"},
    {"Vol", "Volans"},
    {"Vul", "Vulpecula"},
}};

std::string lower(std::string_view text) {
    std::string result;
    for (const char c : text) {
        result += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return result;
}

} // namespace

std::string constellation_name(std::string_view abbreviation) {
    std::string key = lower(detail::trimmed_text(abbreviation));
    if (key == "ser1" || key == "ser2") {
        key = "ser";
    }
    for (const ConstellationName& entry : constellation_names) {
        if (lower(entry.abbreviation) == key) {
            return std::string(entry.name);
        }
    }
    return {};
}

namespace detail::annotation {

namespace {

constexpr double pole_limit = 89.999;

/// The right ascension from a to b the short way, in degrees, -180 to 180.
double ra_step(double from, double to) {
    double d = std::fmod(to - from, 360.0);
    if (d > 180.0) {
        d -= 360.0;
    } else if (d <= -180.0) {
        d += 360.0;
    }
    return d;
}

bool parallel(const SkyPosition& a, const SkyPosition& b) { return std::abs(a.dec - b.dec) < 1e-6; }

bool meridian(const SkyPosition& a, const SkyPosition& b) {
    return std::abs(ra_step(a.ra, b.ra)) < 1e-6;
}

/// Whether the right ascension lies on the parallel edge from a to b (the start included, the
/// end not).
bool within_ra(double ra, const SkyPosition& a, const SkyPosition& b) {
    const double d = ra_step(a.ra, b.ra);
    const double start = d >= 0.0 ? a.ra : b.ra;
    double s = std::fmod(ra - start, 360.0);
    if (s < 0.0) {
        s += 360.0;
    }
    return s < std::abs(d);
}

std::string number(double value) { return shortest_real_text(std::round(value * 1e5) / 1e5); }

} // namespace

std::vector<ConstellationOutline> read_constellation_boundaries(std::string_view text) {
    std::vector<ConstellationOutline> outlines;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        const std::string_view line = text.substr(start, end - start);
        start = end + 1;
        if (line.size() < 20) {
            continue;
        }
        const auto ra = parse_real(trimmed_text(line.substr(0, 8)));
        const auto dec = parse_real(trimmed_text(line.substr(9, 9)));
        const std::string abbreviation(trimmed_text(line.substr(19, 4)));
        if (!ra || !dec || abbreviation.empty()) {
            continue;
        }
        if (outlines.empty() || outlines.back().abbreviation != abbreviation) {
            outlines.push_back({abbreviation, {}});
        }
        outlines.back().corners.push_back({*ra * 15.0, *dec});
    }
    if (outlines.empty()) {
        throw CatalogueError("The file of the constellations' boundaries holds no outline.");
    }
    return outlines;
}

std::string write_constellation_list(const std::vector<ConstellationOutline>& list) {
    std::string text;
    for (const ConstellationOutline& outline : list) {
        text += outline.abbreviation;
        for (std::size_t i = 0; i < outline.corners.size(); ++i) {
            text += (i == 0 ? " " : ", ") + number(outline.corners[i].ra / 15.0) + " " +
                    number(outline.corners[i].dec);
        }
        text += '\n';
    }
    return text;
}

std::vector<ConstellationOutline> read_constellation_list(std::string_view text) {
    std::vector<ConstellationOutline> list;
    std::size_t start = 0;
    std::size_t line_number = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        const std::string_view line = trimmed_text(text.substr(start, end - start));
        start = end + 1;
        ++line_number;
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const auto mistake = [&](const std::string& what) {
            return std::invalid_argument("Line " + std::to_string(line_number) +
                                         " of the constellations " + what + ".");
        };
        const std::size_t space = line.find(' ');
        if (space == std::string_view::npos) {
            throw mistake("has no corners");
        }
        ConstellationOutline outline{std::string(line.substr(0, space)), {}};
        if (constellation_name(outline.abbreviation).empty()) {
            throw mistake("names no constellation");
        }
        std::string_view rest = line.substr(space + 1);
        while (!rest.empty()) {
            const std::size_t comma = std::min(rest.find(','), rest.size());
            const std::string_view pair = trimmed_text(rest.substr(0, comma));
            rest = comma < rest.size() ? rest.substr(comma + 1) : std::string_view();
            const std::size_t gap = pair.find(' ');
            const auto ra =
                gap == std::string_view::npos ? std::nullopt : parse_real(pair.substr(0, gap));
            const auto dec = gap == std::string_view::npos
                                 ? std::nullopt
                                 : parse_real(trimmed_text(pair.substr(gap + 1)));
            if (!ra || !dec || *ra < 0.0 || *ra > 24.0 || std::abs(*dec) > 90.0) {
                throw mistake("has a corner that is not a right ascension in hours and a "
                              "declination in degrees");
            }
            outline.corners.push_back({*ra * 15.0, *dec});
        }
        if (outline.corners.size() < 3) {
            throw mistake("has fewer than three corners");
        }
        list.push_back(std::move(outline));
    }
    return list;
}

bool outline_contains(const ConstellationOutline& outline, const SkyPosition& position) {
    const SkyPosition p = to_besselian(position, 1875.0);
    const auto& c = outline.corners;
    bool inside = false;
    double winding = 0.0;
    double dec_sum = 0.0;
    for (std::size_t i = 0; i < c.size(); ++i) {
        const SkyPosition& a = c[i];
        const SkyPosition& b = c[(i + 1) % c.size()];
        dec_sum += a.dec;
        if (!parallel(a, b)) {
            continue;
        }
        winding += ra_step(a.ra, b.ra);
        if (a.dec > p.dec && within_ra(p.ra, a, b)) {
            inside = !inside;
        }
    }
    const bool holds_north_pole = std::abs(winding) > 180.0 && dec_sum > 0.0;
    return inside != holds_north_pole;
}

std::vector<std::vector<SkyPosition>>
border_edges(const std::vector<ConstellationOutline>& outlines, double step) {
    // Every corner, to split an edge where another outline has a corner on it, so that an edge
    // two outlines share is found once.
    std::vector<SkyPosition> corners;
    for (const ConstellationOutline& outline : outlines) {
        corners.insert(corners.end(), outline.corners.begin(), outline.corners.end());
    }
    std::set<std::tuple<long, long, long, long>> drawn;
    const auto key = [](const SkyPosition& p) {
        return std::pair{std::lround(std::fmod(p.ra + 360.0, 360.0) * 1e4) % 3600000,
                         std::lround(p.dec * 1e4)};
    };
    std::vector<std::vector<SkyPosition>> pieces;
    const auto draw = [&](const SkyPosition& a, const SkyPosition& b) {
        auto ka = key(a);
        auto kb = key(b);
        if (kb < ka) {
            std::swap(ka, kb);
        }
        if (ka == kb || !drawn.insert({ka.first, ka.second, kb.first, kb.second}).second) {
            return;
        }
        std::vector<SkyPosition> points;
        if (parallel(a, b)) {
            const double d = ra_step(a.ra, b.ra);
            const double arc = std::abs(d) * std::cos(a.dec * std::numbers::pi / 180.0);
            const int n = std::max(1, static_cast<int>(std::ceil(arc / step)));
            for (int k = 0; k <= n; ++k) {
                points.push_back(from_besselian({a.ra + d * k / n, a.dec}, 1875.0));
            }
        } else {
            const int n = std::max(1, static_cast<int>(std::ceil(std::abs(b.dec - a.dec) / step)));
            for (int k = 0; k <= n; ++k) {
                points.push_back(from_besselian({a.ra, a.dec + (b.dec - a.dec) * k / n}, 1875.0));
            }
        }
        pieces.push_back(std::move(points));
    };
    for (const ConstellationOutline& outline : outlines) {
        const auto& c = outline.corners;
        for (std::size_t i = 0; i < c.size(); ++i) {
            const SkyPosition& a = c[i];
            const SkyPosition& b = c[(i + 1) % c.size()];
            if (std::abs(a.dec) >= pole_limit || std::abs(b.dec) >= pole_limit) {
                continue;
            }
            // The corners on the edge, ordered from a to b.
            std::vector<std::pair<double, SkyPosition>> on_edge;
            for (const SkyPosition& p : corners) {
                if (parallel(a, b) && std::abs(p.dec - a.dec) < 1e-6) {
                    const double d = ra_step(a.ra, b.ra);
                    double s = ra_step(a.ra, p.ra);
                    if (d < 0.0) {
                        s = -s;
                    }
                    if (s > 1e-6 && s < std::abs(d) - 1e-6) {
                        on_edge.emplace_back(s, p);
                    }
                } else if (meridian(a, b) && std::abs(ra_step(p.ra, a.ra)) < 1e-6) {
                    const double s = (p.dec - a.dec) / (b.dec - a.dec);
                    if (s > 1e-9 && s < 1.0 - 1e-9) {
                        on_edge.emplace_back(s, p);
                    }
                }
            }
            std::sort(on_edge.begin(), on_edge.end(),
                      [](const auto& x, const auto& y) { return x.first < y.first; });
            SkyPosition from = a;
            for (const auto& [s, p] : on_edge) {
                draw(from, p);
                from = p;
            }
            draw(from, b);
        }
    }
    return pieces;
}

std::vector<ConstellationOutline> outlines_near(const std::vector<ConstellationOutline>& all,
                                                const SkyPosition& centre, double radius) {
    std::vector<ConstellationOutline> near;
    for (const ConstellationOutline& outline : all) {
        bool reaches = outline_contains(outline, centre);
        if (!reaches) {
            const std::vector<ConstellationOutline> one{outline};
            for (const auto& piece : border_edges(one, 1.0)) {
                if (std::any_of(piece.begin(), piece.end(), [&](const SkyPosition& p) {
                        return angular_distance(p, centre) <= radius + 1.0;
                    })) {
                    reaches = true;
                    break;
                }
            }
        }
        if (reaches) {
            near.push_back(outline);
        }
    }
    return near;
}

// --- Figures -----------------------------------------------------------------------------------

namespace {

using Vector = std::array<double, 3>;

Vector unit(const SkyPosition& p) {
    const double ra = p.ra * std::numbers::pi / 180.0;
    const double dec = p.dec * std::numbers::pi / 180.0;
    return {std::cos(dec) * std::cos(ra), std::cos(dec) * std::sin(ra), std::sin(dec)};
}

SkyPosition position_of(const Vector& v) {
    const double length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    double ra = std::atan2(v[1], v[0]) * 180.0 / std::numbers::pi;
    if (ra < 0.0) {
        ra += 360.0;
    }
    const double dec = std::asin(std::clamp(v[2] / length, -1.0, 1.0)) * 180.0 / std::numbers::pi;
    return {ra, dec};
}

double dot(const Vector& a, const Vector& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

Vector cross(const Vector& a, const Vector& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

/// The angle between two unit vectors in radians, exact also for small angles.
double angle_between(const Vector& a, const Vector& b) {
    const Vector c = cross(a, b);
    return std::atan2(std::sqrt(dot(c, c)), dot(a, b));
}

std::string figure_number(double value) {
    return shortest_real_text(std::round(value * 1e6) / 1e6);
}

} // namespace

std::vector<ConstellationFigure> read_constellation_lines(std::string_view text) {
    const auto refused = [](const std::string& what) {
        return CatalogueError("The file of the constellations' figure lines " + what +
                              "; it was not read.");
    };
    const std::optional<detail::JsonValue> document = detail::parse_json(text);
    if (!document) {
        throw refused("is not JSON");
    }
    const detail::JsonValue* features = document->member("features");
    if (features == nullptr || features->array() == nullptr) {
        throw refused("holds no list of features (it is no GeoJSON FeatureCollection)");
    }
    std::vector<ConstellationFigure> figures;
    std::size_t index = 0;
    for (const detail::JsonValue& feature : *features->array()) {
        ++index;
        const std::string where = "feature " + std::to_string(index);
        const detail::JsonValue* id = feature.member("id");
        const std::string* abbreviation = id != nullptr ? id->string() : nullptr;
        if (abbreviation == nullptr || constellation_name(*abbreviation).empty()) {
            throw refused("has a " + where + " whose id names no constellation");
        }
        const detail::JsonValue* geometry = feature.member("geometry");
        const detail::JsonValue* type = geometry != nullptr ? geometry->member("type") : nullptr;
        const detail::JsonValue* coordinates =
            geometry != nullptr ? geometry->member("coordinates") : nullptr;
        const std::string* type_name = type != nullptr ? type->string() : nullptr;
        if (type_name == nullptr || coordinates == nullptr || coordinates->array() == nullptr ||
            (*type_name != "MultiLineString" && *type_name != "LineString")) {
            throw refused("has a " + where + " (" + *abbreviation +
                          ") without lines (a MultiLineString or LineString)");
        }
        std::vector<const detail::JsonValue*> strings;
        if (*type_name == "LineString") {
            strings.push_back(coordinates);
        } else {
            for (const detail::JsonValue& string : *coordinates->array()) {
                strings.push_back(&string);
            }
        }
        std::vector<std::vector<SkyPosition>> lines;
        for (const detail::JsonValue* string : strings) {
            if (string->array() == nullptr || string->array()->size() < 2) {
                throw refused("has a line of fewer than two stars in " + where + " (" +
                              *abbreviation + ")");
            }
            std::vector<SkyPosition> line;
            for (const detail::JsonValue& point : *string->array()) {
                const auto* pair = point.array();
                const auto lon =
                    pair != nullptr && pair->size() >= 2 ? (*pair)[0].number() : std::nullopt;
                const auto lat =
                    pair != nullptr && pair->size() >= 2 ? (*pair)[1].number() : std::nullopt;
                if (!lon || !lat || !std::isfinite(*lon) || !std::isfinite(*lat) || *lon < -180.0 ||
                    *lon > 360.0 || std::abs(*lat) > 90.0) {
                    throw refused("has a star in " + where + " (" + *abbreviation +
                                  ") that is not a longitude and a latitude in degrees");
                }
                line.push_back({*lon < 0.0 ? *lon + 360.0 : *lon, *lat});
            }
            lines.push_back(std::move(line));
        }
        if (lines.empty()) {
            throw refused("has a " + where + " (" + *abbreviation + ") without lines");
        }
        // Serpens comes as two features, one per part: one figure.
        const auto same = std::find_if(figures.begin(), figures.end(), [&](const auto& figure) {
            return figure.abbreviation == *abbreviation;
        });
        if (same != figures.end()) {
            same->lines.insert(same->lines.end(), lines.begin(), lines.end());
        } else {
            figures.push_back({*abbreviation, std::move(lines)});
        }
    }
    if (figures.empty()) {
        throw refused("holds no figure");
    }
    return figures;
}

std::string write_figure_list(const std::vector<ConstellationFigure>& figures) {
    std::string text;
    for (const ConstellationFigure& figure : figures) {
        for (const auto& line : figure.lines) {
            text += figure.abbreviation;
            for (std::size_t i = 0; i < line.size(); ++i) {
                text += (i == 0 ? " " : ", ") + figure_number(line[i].ra / 15.0) + " " +
                        figure_number(line[i].dec);
            }
            text += '\n';
        }
    }
    return text;
}

std::vector<ConstellationFigure> read_figure_list(std::string_view text) {
    std::vector<ConstellationFigure> figures;
    std::size_t start = 0;
    std::size_t row = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        const std::string_view line = trimmed_text(text.substr(start, end - start));
        start = end + 1;
        ++row;
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const auto mistake = [&](const std::string& what) {
            return std::invalid_argument("Row " + std::to_string(row) + " of the figures " + what +
                                         ".");
        };
        const std::size_t space = line.find(' ');
        if (space == std::string_view::npos) {
            throw mistake("has no stars");
        }
        const std::string abbreviation(line.substr(0, space));
        if (constellation_name(abbreviation).empty()) {
            throw mistake("names no constellation");
        }
        std::vector<SkyPosition> stars;
        std::string_view rest = line.substr(space + 1);
        while (!rest.empty()) {
            const std::size_t comma = std::min(rest.find(','), rest.size());
            const std::string_view pair = trimmed_text(rest.substr(0, comma));
            rest = comma < rest.size() ? rest.substr(comma + 1) : std::string_view();
            const std::size_t gap = pair.find(' ');
            const auto ra =
                gap == std::string_view::npos ? std::nullopt : parse_real(pair.substr(0, gap));
            const auto dec = gap == std::string_view::npos
                                 ? std::nullopt
                                 : parse_real(trimmed_text(pair.substr(gap + 1)));
            if (!ra || !dec || *ra < 0.0 || *ra > 24.0 || std::abs(*dec) > 90.0) {
                throw mistake("has a star that is not a right ascension in hours and a "
                              "declination in degrees");
            }
            stars.push_back({*ra * 15.0, *dec});
        }
        if (stars.size() < 2) {
            throw mistake("has fewer than two stars");
        }
        if (!figures.empty() && figures.back().abbreviation == abbreviation) {
            figures.back().lines.push_back(std::move(stars));
        } else {
            figures.push_back({abbreviation, {std::move(stars)}});
        }
    }
    return figures;
}

double arc_distance(const SkyPosition& position, const SkyPosition& a, const SkyPosition& b) {
    const Vector p = unit(position);
    const Vector u = unit(a);
    const Vector v = unit(b);
    const double to_ends = std::min(angle_between(p, u), angle_between(p, v));
    Vector n = cross(u, v);
    const double length = std::sqrt(dot(n, n));
    if (length < 1e-12) {
        return to_ends * 180.0 / std::numbers::pi;
    }
    n = {n[0] / length, n[1] / length, n[2] / length};
    // The foot of the perpendicular lies on the arc where it is on the same side of both ends.
    const Vector foot = cross(n, cross(p, n));
    if (dot(cross(u, foot), n) >= 0.0 && dot(cross(foot, v), n) >= 0.0 && dot(foot, foot) > 0.0) {
        return std::asin(std::min(1.0, std::abs(dot(p, n)))) * 180.0 / std::numbers::pi;
    }
    return to_ends * 180.0 / std::numbers::pi;
}

std::vector<SkyPosition> great_circle_points(const SkyPosition& a, const SkyPosition& b,
                                             double step) {
    const Vector u = unit(a);
    const Vector v = unit(b);
    const double omega = angle_between(u, v);
    const double degrees = omega * 180.0 / std::numbers::pi;
    const int n =
        std::clamp(static_cast<int>(std::ceil(degrees / std::max(step, 1e-6))), 1, 100000);
    std::vector<SkyPosition> points{a};
    const double sine = std::sin(omega);
    for (int k = 1; k < n; ++k) {
        const double t = static_cast<double>(k) / n;
        // Spherical linear interpolation; nearly equal ends interpolate linearly.
        const double wu = sine > 1e-12 ? std::sin((1.0 - t) * omega) / sine : 1.0 - t;
        const double wv = sine > 1e-12 ? std::sin(t * omega) / sine : t;
        points.push_back(
            position_of({wu * u[0] + wv * v[0], wu * u[1] + wv * v[1], wu * u[2] + wv * v[2]}));
    }
    points.push_back(b);
    return points;
}

std::vector<ConstellationFigure> figures_near(const std::vector<ConstellationFigure>& all,
                                              const SkyPosition& centre, double radius) {
    std::vector<ConstellationFigure> near;
    for (const ConstellationFigure& figure : all) {
        ConstellationFigure kept{figure.abbreviation, {}};
        for (const auto& line : figure.lines) {
            bool reaches = false;
            for (std::size_t i = 0; i + 1 < line.size() && !reaches; ++i) {
                reaches = arc_distance(centre, line[i], line[i + 1]) <= radius;
            }
            if (reaches) {
                kept.lines.push_back(line);
            }
        }
        if (!kept.lines.empty()) {
            near.push_back(std::move(kept));
        }
    }
    return near;
}

} // namespace detail::annotation

} // namespace starbench
