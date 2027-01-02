// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of the styles of Annotation beside the quiet one, on made-up fields: Poster with its
// callouts in the margins (leaders that never cross and pass neither another marker nor another
// callout, callouts inside their margins, markers that join, the limit and its message, the
// object left out where no leader finds a way past another marker, a picture too small for the
// margins), Chart with its atlas
// symbols (one for each kind, a legend of exactly what is drawn, labels that read on a bright
// sky by their halo), and the parameter that chooses the style with the values it brings.

#include "annotation/scene.h"

#include <starbench/annotation.h>
#include <starbench/common_area.h>
#include <starbench/document.h>
#include <starbench/flux_scale.h>
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace starbench;
using namespace starbench::detail::annotation;
using Catch::Matchers::ContainsSubstring;
using Point = starbench::detail::annotation::Point;

SkyObject object(SkyObjectKind kind, const std::string& designation, double ra, double dec,
                 double major, const std::string& name = "") {
    SkyObject o;
    o.kind = kind;
    o.designation = designation;
    o.position = {ra, dec};
    o.major = major;
    o.minor = major;
    o.name = name;
    o.magnitude = 11.0;
    return o;
}

Image sky(std::size_t width, std::size_t height, double level = 0.08) {
    Image image(width, height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::fill(image.plane(c).begin(), image.plane(c).end(), static_cast<float>(level));
    }
    return image;
}

/// Whether two segments cross or touch: a point of one lies on the other.
bool cross(Point a, Point b, Point c, Point d) {
    const auto side = [](Point p, Point q, Point r) {
        return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
    };
    const auto on = [&](Point p, Point q, Point r) {
        return side(p, q, r) == 0.0 && std::min(p.x, q.x) <= r.x && r.x <= std::max(p.x, q.x) &&
               std::min(p.y, q.y) <= r.y && r.y <= std::max(p.y, q.y);
    };
    const double d1 = side(c, d, a);
    const double d2 = side(c, d, b);
    const double d3 = side(a, b, c);
    const double d4 = side(a, b, d);
    return (((d1 > 0.0 && d2 < 0.0) || (d1 < 0.0 && d2 > 0.0)) &&
            ((d3 > 0.0 && d4 < 0.0) || (d3 < 0.0 && d4 > 0.0))) ||
           on(c, d, a) || on(c, d, b) || on(a, b, c) || on(a, b, d);
}

/// A field of objects of mixed kinds at random places about the centre.
std::vector<SkyObject> random_field(const SkyPosition& centre, int count, std::uint32_t seed,
                                    double spread) {
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> offset(-spread, spread);
    std::uniform_real_distribution<double> size(0.3, 3.0);
    static constexpr std::array<SkyObjectKind, 6> kinds{
        SkyObjectKind::galaxy,           SkyObjectKind::open_cluster,
        SkyObjectKind::globular_cluster, SkyObjectKind::planetary_nebula,
        SkyObjectKind::emission_nebula,  SkyObjectKind::star};
    std::vector<SkyObject> objects;
    for (int i = 0; i < count; ++i) {
        const SkyObjectKind kind = kinds[static_cast<std::size_t>(i) % kinds.size()];
        SkyObject o =
            object(kind, (kind == SkyObjectKind::star ? "HD " : "NGC ") + std::to_string(1000 + i),
                   centre.ra + offset(random), centre.dec + offset(random) * 0.7,
                   kind == SkyObjectKind::star ? 0.0 : size(random));
        o.magnitude = kind == SkyObjectKind::star ? 4.0 + 0.1 * (i % 20) : 9.0 + 0.05 * i;
        objects.push_back(o);
    }
    return objects;
}

/// A field as random_field, denser, with large markers among the small ones: twelve nebulae and
/// galaxies of 8 to 20 arcminutes.
std::vector<SkyObject> crowded_field(const SkyPosition& centre, std::uint32_t seed) {
    std::vector<SkyObject> objects = random_field(centre, 60, seed + 100, 0.6);
    std::mt19937 random(seed + 1000);
    std::uniform_real_distribution<double> offset(-0.6, 0.6);
    std::uniform_real_distribution<double> size(8.0, 20.0);
    for (int i = 0; i < 12; ++i) {
        SkyObject o = object(i % 2 == 1 ? SkyObjectKind::galaxy : SkyObjectKind::emission_nebula,
                             "IC " + std::to_string(2000 + i), centre.ra + offset(random),
                             centre.dec + offset(random) * 0.7, size(random));
        o.magnitude = 8.0 + 0.1 * i;
        objects.push_back(o);
    }
    return objects;
}

Settings poster(Density density = Density::many) {
    Settings settings;
    settings.style = Style::poster;
    settings.density = density;
    return settings;
}

/// The distance of a point from a segment.
double distance(Point p, Point a, Point b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double squared = dx * dx + dy * dy;
    const double t =
        squared > 0.0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / squared, 0.0, 1.0) : 0.0;
    return std::hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
}

/// Whether the segment meets the box (left, top, right, bottom).
bool meets_box(Point a, Point b, const std::array<double, 4>& box) {
    const auto inside = [&](Point p) {
        return p.x >= box[0] && p.x <= box[2] && p.y >= box[1] && p.y <= box[3];
    };
    if (inside(a) || inside(b)) {
        return true;
    }
    const std::array<Point, 4> corners{
        {{box[0], box[1]}, {box[2], box[1]}, {box[2], box[3]}, {box[0], box[3]}}};
    for (std::size_t k = 0; k < 4; ++k) {
        if (cross(a, b, corners[k], corners[(k + 1) % 4])) {
            return true;
        }
    }
    return false;
}

std::array<double, 4> grown(const std::array<double, 4>& box, double by) {
    return {box[0] - by, box[1] - by, box[2] + by, box[3] + by};
}

Point middle(const std::array<double, 4>& box) {
    return {(box[0] + box[2]) / 2.0, (box[1] + box[3]) / 2.0};
}

/// Whether a callout's leader, from its marker to the frame, passes the marker of another
/// callout: through the box of its brackets grown by the clearance, or nearer its ring's centre
/// than the ring's radius and the clearance.
bool passes_marker(const Outcome::Callout& a, const Outcome::Callout& b, double clearance) {
    if (b.ring) {
        return distance(middle(b.marker), a.from, a.bend) <
               (b.marker[2] - b.marker[0]) / 2.0 + clearance;
    }
    return meets_box(a.from, a.bend, grown(b.marker, clearance));
}

/// Whether two markers touch or lie within the clearance of each other, which exempts them.
bool markers_touch(const Outcome::Callout& a, const Outcome::Callout& b, double clearance) {
    const auto radius = [](const Outcome::Callout& c) { return (c.marker[2] - c.marker[0]) / 2.0; };
    if (a.ring && b.ring) {
        const Point p = middle(a.marker);
        const Point q = middle(b.marker);
        return std::hypot(p.x - q.x, p.y - q.y) < radius(a) + radius(b) + clearance;
    }
    if (a.ring || b.ring) {
        const auto& ring = a.ring ? a : b;
        const auto box = grown((a.ring ? b : a).marker, clearance);
        const Point p = middle(ring.marker);
        return std::hypot(std::max({box[0] - p.x, 0.0, p.x - box[2]}),
                          std::max({box[1] - p.y, 0.0, p.y - box[3]})) < radius(ring);
    }
    const auto box = grown(b.marker, clearance);
    return a.marker[0] < box[2] && box[0] < a.marker[2] && a.marker[1] < box[3] &&
           box[1] < a.marker[3];
}

/// What every layout of Poster holds: each callout in its margin, its leader bending on the
/// frame; no two leaders cross; the callouts of a margin keep apart; no leader passes through
/// another callout, nor through the marker of another object (unless the two markers touch).
void check_poster_layout(const Outcome& outcome, std::size_t width) {
    const auto& frame = outcome.frame;
    const double clearance = poster_leader_clearance * outcome.em;
    CHECK(outcome.callouts.size() <= poster_capacity(Density::many));
    for (std::size_t i = 0; i < outcome.callouts.size(); ++i) {
        const auto& a = outcome.callouts[i];
        // In its margin, beside the frame, and no higher or lower than the frame.
        if (a.side == 0) {
            CHECK(a.box[0] >= 0.0);
            CHECK(a.box[2] <= frame[0]);
        } else {
            CHECK(a.box[0] >= frame[2]);
            CHECK(a.box[2] <= static_cast<double>(width));
        }
        CHECK(a.box[1] >= frame[1] - 1e-6);
        CHECK(a.box[3] <= frame[3] + 1e-6);
        // The leader bends on the frame, at the height where it meets the callout.
        CHECK(a.bend.x == (a.side == 0 ? frame[0] : frame[2]));
        CHECK(a.bend.y >= a.box[1]);
        CHECK(a.bend.y <= a.box[3]);
        CHECK(a.to.y == a.bend.y);
        for (std::size_t j = 0; j < outcome.callouts.size(); ++j) {
            if (j == i) {
                continue;
            }
            const auto& b = outcome.callouts[j];
            INFO(a.designation << " " << a.from.x << "," << a.from.y << " -> " << a.bend.x << ","
                               << a.bend.y << " / " << b.designation << " " << b.from.x << ","
                               << b.from.y << " -> " << b.bend.x << "," << b.bend.y);
            if (j > i) {
                CHECK_FALSE(cross(a.from, a.bend, b.from, b.bend));
                // Callouts of one margin keep apart.
                if (a.side == b.side) {
                    CHECK((a.box[3] <= b.box[1] || b.box[3] <= a.box[1]));
                }
            }
            // No leader through another callout.
            CHECK_FALSE(meets_box(a.from, a.bend, b.box));
            CHECK_FALSE(meets_box(a.bend, a.to, b.box));
            // No leader through another object's marker.
            if (!markers_touch(a, b, clearance)) {
                CHECK_FALSE(passes_marker(a, b, clearance));
            }
        }
    }
    // Those left out for a marker in the way have neither callout nor marker.
    for (const auto& name : outcome.blocked) {
        CHECK(std::none_of(outcome.callouts.begin(), outcome.callouts.end(),
                           [&](const auto& c) { return c.designation == name; }));
    }
    CHECK(outcome.markers.size() == outcome.callouts.size());
}

// --- Poster ---------------------------------------------------------------------------------

TEST_CASE("Poster: leaders never cross nor pass another marker, and every callout stands in its "
          "margin",
          "[annotation][annotation_styles]") {
    const SkyPosition centre{150.0, 20.0};
    for (const std::uint32_t seed : {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U}) {
        INFO("seed " << seed);
        const std::size_t width = seed % 2 == 0 ? 1800 : 1200;
        const std::size_t height = seed % 3 == 0 ? 1500 : 1000;
        const auto solution =
            WorldCoordinates::from_pointing(centre, width, height, 4.0, 0.0, false);
        Image image = sky(width, height);
        const Outcome outcome =
            draw(image, solution, random_field(centre, 80, seed, 0.9), poster());
        REQUIRE_FALSE(outcome.fell_back);
        REQUIRE(outcome.callouts.size() >= 6);
        check_poster_layout(outcome, width);
        // Markers in the way cost few callouts on such fields.
        CHECK(outcome.blocked.size() <= 3);
    }
}

TEST_CASE("Poster: on crowded fields with large markers among small ones, no leader passes "
          "another marker",
          "[annotation][annotation_styles]") {
    const SkyPosition centre{150.0, 20.0};
    std::size_t shown = 0;
    std::size_t blocked = 0;
    for (std::uint32_t seed = 1; seed <= 8; ++seed) {
        INFO("seed " << seed);
        const std::size_t width = seed % 2 == 0 ? 1800 : 1200;
        const std::size_t height = seed % 3 == 0 ? 1500 : 1000;
        const auto solution =
            WorldCoordinates::from_pointing(centre, width, height, 4.0, 0.0, false);
        Image image = sky(width, height);
        const Outcome outcome = draw(image, solution, crowded_field(centre, seed), poster());
        REQUIRE_FALSE(outcome.fell_back);
        REQUIRE(outcome.callouts.size() >= 6);
        check_poster_layout(outcome, width);
        shown += outcome.callouts.size();
        blocked += outcome.blocked.size();
    }
    // The layout finds a way for most: what the rule leaves out stays a small part.
    CHECK(blocked * 4 <= shown);
}

TEST_CASE("Poster: a leader finds its way past a large marker between its object and the margin",
          "[annotation][annotation_styles]") {
    // As the galaxies of Virgo: a small galaxy, and a large one between it and the right margin
    // at its height, so that a straight leader at the small galaxy's height would pass through
    // the large one's brackets.
    const SkyPosition centre{150.0, 20.0};
    const std::size_t width = 1800;
    const std::size_t height = 1200;
    const auto solution = WorldCoordinates::from_pointing(centre, width, height, 4.0, 0.0, false);
    const auto at = [&](double x, double y) { return solution.pixel_to_sky({x, y}); };
    const SkyPosition small = at(1100.0, 600.0);
    const SkyPosition large = at(1350.0, 615.0);
    const SkyPosition other = at(1250.0, 380.0);
    std::vector<SkyObject> objects{
        object(SkyObjectKind::galaxy, "NGC 4406", small.ra, small.dec, 1.2),
        object(SkyObjectKind::galaxy, "NGC 4374", large.ra, large.dec, 8.0),
        object(SkyObjectKind::galaxy, "NGC 4388", other.ra, other.dec, 1.0)};
    objects[0].magnitude = 9.0;
    Image image = sky(width, height);
    const Outcome outcome = draw(image, solution, objects, poster());
    REQUIRE(outcome.callouts.size() == 3);
    CHECK(outcome.blocked.empty());
    CHECK(outcome.dropped.empty());
    check_poster_layout(outcome, width);
    const auto find = [&](const std::string& name) {
        return *std::find_if(outcome.callouts.begin(), outcome.callouts.end(),
                             [&](const auto& c) { return c.designation == name; });
    };
    const auto& galaxy = find("NGC 4406");
    const auto& in_the_way = find("NGC 4374");
    // The case is the one meant: the large marker spans the small galaxy's height, on its way to
    // the right margin.
    REQUIRE_FALSE(in_the_way.ring);
    CHECK(in_the_way.marker[1] < galaxy.anchor.y);
    CHECK(in_the_way.marker[3] > galaxy.anchor.y);
    CHECK(in_the_way.marker[0] > galaxy.anchor.x);
    // And the leader passes it, above or below, with the clearance.
    CHECK_FALSE(passes_marker(galaxy, in_the_way, poster_leader_clearance * outcome.em));
}

TEST_CASE("Poster: an object whose every leader would pass another marker is left out, the less "
          "important of the two, and the message names it",
          "[annotation][annotation_styles]") {
    // A small faint galaxy between two tall ones that close off both margins from it.
    const SkyPosition centre{150.0, 20.0};
    const std::size_t width = 1800;
    const std::size_t height = 1400;
    const auto solution = WorldCoordinates::from_pointing(centre, width, height, 4.0, 0.0, false);
    const auto at = [&](double x, double y) { return solution.pixel_to_sky({x, y}); };
    const SkyPosition inner = at(900.0, 600.0);
    const SkyPosition west = at(780.0, 600.0);
    const SkyPosition east = at(1020.0, 600.0);
    std::vector<SkyObject> objects{
        object(SkyObjectKind::galaxy, "NGC 3002", inner.ra, inner.dec, 0.5),
        object(SkyObjectKind::galaxy, "NGC 3000", west.ra, west.dec, 50.0),
        object(SkyObjectKind::galaxy, "NGC 3001", east.ra, east.dec, 50.0)};
    for (SkyObject& o : objects) {
        if (o.major > 10.0) {
            o.minor = 6.0;
            o.position_angle = 0.0;
            o.magnitude = 9.0;
        } else {
            o.magnitude = 14.0;
        }
    }
    Image image = sky(width, height);
    const Outcome outcome = draw(image, solution, objects, poster());
    CHECK(outcome.blocked == std::vector<std::string>{"NGC 3002"});
    CHECK(outcome.callouts.size() == 2);
    check_poster_layout(outcome, width);
    for (const auto& marker : outcome.markers) {
        CHECK(marker.designation != "NGC 3002");
    }

    // Through the process, the message names it.
    const Process* process = find_process("annotate");
    REQUIRE(process != nullptr);
    Image picture = sky(width, height, 0.2);
    write_world_coordinates(picture.metadata(), solution);
    ParameterSet parameters = process->default_parameters();
    parameters.set("style", std::string("poster"));
    parameters.set("labels", std::string("many"));
    parameters.set("objects", write_sky_object_list(objects));
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    process->apply(picture, parameters, context);
    std::string all;
    for (const auto& message : messages) {
        all += message + "\n";
    }
    CHECK_THAT(all, ContainsSubstring("no way for a leader past another object's marker"));
    CHECK_THAT(all, ContainsSubstring("left out, its marker too: NGC 3002."));
}

TEST_CASE("Poster: of two objects whose leaders cannot part, the less important one is left out, "
          "and no other object",
          "[annotation][annotation_styles]") {
    // A star at the place of a planetary nebula: their leaders meet at the objects in every
    // order. A fainter star stands in the same margin or in the other one.
    const std::size_t width = 1800;
    const std::size_t height = 1400;
    const auto solution =
        WorldCoordinates::from_pointing({150.0, 20.0}, width, height, 4.0, 0.0, false);
    for (const double x : {450.0, 1400.0}) {
        for (const double other_x : {600.0, 1250.0}) {
            INFO("the two at x " << x << ", the other at x " << other_x);
            const SkyPosition shared = solution.pixel_to_sky({x, 1000.0});
            const SkyPosition other = solution.pixel_to_sky({other_x, 600.0});
            std::vector<SkyObject> objects{
                object(SkyObjectKind::star, "HD 1005", shared.ra, shared.dec, 0.0),
                object(SkyObjectKind::planetary_nebula, "NGC 1009", shared.ra, shared.dec, 0.4),
                object(SkyObjectKind::star, "HD 1011", other.ra, other.dec, 0.0)};
            objects[0].magnitude = 4.5;
            objects[1].magnitude = 9.9;
            objects[2].magnitude = 5.1;
            Image image = sky(width, height);
            const Outcome outcome = draw(image, solution, objects, poster());
            CHECK(outcome.dropped == std::vector<std::string>{"NGC 1009"});
            CHECK(outcome.blocked.empty());
            std::set<std::string> shown;
            for (const auto& callout : outcome.callouts) {
                shown.insert(callout.designation);
            }
            CHECK(shown == std::set<std::string>{"HD 1005", "HD 1011"});
            check_poster_layout(outcome, width);
        }
    }
}

TEST_CASE("Poster: overlapping markers of one kind join into one callout",
          "[annotation][annotation_styles]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 1600, 1000, 4.0, 0.0, false);
    // Two galaxies of about one size overlapping by most of their extent: one callout.
    const std::vector<SkyObject> pair{
        object(SkyObjectKind::galaxy, "NGC 2000", centre.ra, centre.dec, 3.0),
        object(SkyObjectKind::galaxy, "NGC 2001", centre.ra + 0.01, centre.dec, 3.0),
        object(SkyObjectKind::open_cluster, "NGC 2100", centre.ra - 0.6, centre.dec + 0.3, 2.0)};
    Image image = sky(1600, 1000);
    const Outcome joined = draw(image, solution, pair, poster());
    REQUIRE(joined.callouts.size() == 2);
    const auto galaxy = std::find_if(joined.callouts.begin(), joined.callouts.end(),
                                     [](const auto& c) { return !c.joined.empty(); });
    REQUIRE(galaxy != joined.callouts.end());
    CHECK(galaxy->joined.size() == 1);
    CHECK(joined.markers.size() == 2);
    // A small galaxy in a much larger one, and objects of different kinds, stay apart.
    const std::vector<SkyObject> apart{
        object(SkyObjectKind::galaxy, "NGC 2000", centre.ra, centre.dec, 12.0),
        object(SkyObjectKind::galaxy, "NGC 2001", centre.ra + 0.02, centre.dec, 1.0),
        object(SkyObjectKind::open_cluster, "NGC 2100", centre.ra - 0.6, centre.dec + 0.3, 2.0),
        object(SkyObjectKind::globular_cluster, "NGC 2101", centre.ra - 0.6, centre.dec + 0.34,
               2.0)};
    Image other = sky(1600, 1000);
    const Outcome separate = draw(other, solution, apart, poster());
    CHECK(separate.callouts.size() == 4);
    // The small galaxy's leader starts inside the large one's brackets and leaves them: the two
    // markers touch, which exempts them from each other, and neither is left out for it.
    CHECK(separate.blocked.empty());
    for (const auto& callout : separate.callouts) {
        CHECK(callout.joined.empty());
    }
}

TEST_CASE("Poster: at most 16 callouts at Normal and 24 at Many, and the message names those "
          "left out",
          "[annotation][annotation_styles]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 2400, 1600, 3.0, 0.0, false);
    std::vector<SkyObject> objects;
    for (int i = 0; i < 40; ++i) {
        SkyObject o = object(SkyObjectKind::galaxy, "NGC " + std::to_string(3000 + i),
                             centre.ra + ((i * 37) % 23 - 11) * 0.06,
                             centre.dec + ((i * 53) % 17 - 8) * 0.06, 0.8);
        o.magnitude = 10.0 + 0.1 * i;
        objects.push_back(o);
    }
    for (const auto& [density, most] :
         std::map<Density, std::size_t>{{Density::normal, 16}, {Density::many, 24}}) {
        Image image = sky(2400, 1600);
        const Outcome outcome = draw(image, solution, objects, poster(density));
        CHECK(outcome.callouts.size() <= most);
        CHECK(outcome.capacity == most);
        CHECK(outcome.limited);
        REQUIRE_FALSE(outcome.beyond.empty());
        // A marker only with its callout.
        CHECK(outcome.markers.size() == outcome.callouts.size());
        for (const auto& name : outcome.beyond) {
            CHECK(std::none_of(outcome.callouts.begin(), outcome.callouts.end(),
                               [&](const auto& c) { return c.designation == name; }));
        }
    }

    // Through the process: the message says how many of how many are shown, and names them.
    const Process* process = find_process("annotate");
    REQUIRE(process != nullptr);
    Image image = sky(2400, 1600, 0.2);
    write_world_coordinates(image.metadata(), solution);
    ParameterSet parameters = process->default_parameters();
    parameters.set("style", std::string("poster"));
    parameters.set("objects", write_sky_object_list(objects));
    std::vector<std::string> messages;
    std::vector<std::string> cautions;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    context.cautions = [&](std::string_view message) { cautions.emplace_back(message); };
    process->apply(image, parameters, context);
    CHECK(cautions.empty());
    std::string all;
    for (const auto& message : messages) {
        all += message + "\n";
    }
    CHECK_THAT(all, ContainsSubstring("more objects than Poster holds"));
    CHECK_THAT(all, ContainsSubstring("16 of 37 are shown"));
    CHECK_THAT(all, ContainsSubstring("their markers too"));
    CHECK_THAT(all, ContainsSubstring("Crop"));
    CHECK(image.width() == 2400);
    CHECK(image.height() == 1600);
}

TEST_CASE("Poster: a plain border becomes the margins, and a small picture is drawn quietly",
          "[annotation][annotation_styles]") {
    const SkyPosition centre{150.0, 20.0};
    // A picture with a border of one colour all round, wider than the margins need.
    const std::size_t width = 2000;
    const std::size_t height = 1400;
    const std::size_t border = 420;
    const auto solution = WorldCoordinates::from_pointing(centre, width, height, 3.0, 0.0, false);
    Image image = sky(width, height, 0.0);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = border; y < height - border; ++y) {
            for (std::size_t x = border; x < width - border; ++x) {
                image.plane(c)[y * width + x] = 0.1F;
            }
        }
    }
    const std::vector<SkyObject> objects{
        object(SkyObjectKind::galaxy, "NGC 2000", centre.ra, centre.dec, 3.0)};
    auto fit = poster();
    fit.poster_zoom = 0;
    const auto view = measure_poster(image, solution, objects, fit);
    REQUIRE(view);
    CHECK(view->zoom == 1.0);
    const Outcome outcome = draw(image, solution, objects, poster());
    CHECK(outcome.covered == std::array<std::size_t, 4>{0, 0, 0, 0});
    CHECK(outcome.frame[0] == static_cast<double>(border));
    CHECK(outcome.frame[1] == static_cast<double>(border));

    Image small = sky(300, 200);
    const auto small_solution = WorldCoordinates::from_pointing(centre, 300, 200, 20.0, 0.0, false);
    const Outcome quiet = draw(small, small_solution, objects, poster());
    CHECK(quiet.fell_back);
    CHECK(quiet.callouts.empty());
}

// --- Chart ----------------------------------------------------------------------------------

TEST_CASE("Chart: every kind has a symbol of its own, drawn in its colour",
          "[annotation][annotation_styles]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 800, 600, 4.0, 0.0, false);
    static constexpr std::array<SkyObjectKind, 7> kinds{
        SkyObjectKind::galaxy,           SkyObjectKind::open_cluster,
        SkyObjectKind::globular_cluster, SkyObjectKind::planetary_nebula,
        SkyObjectKind::emission_nebula,  SkyObjectKind::dark_nebula,
        SkyObjectKind::supernova_remnant};
    std::set<std::vector<std::pair<long, long>>> symbols;
    for (const SkyObjectKind kind : kinds) {
        INFO(sky_object_kind_label(kind));
        Settings settings;
        settings.style = Style::chart;
        settings.caption = CaptionPlace::off;
        settings.grid = false;
        settings.compass = false;
        settings.scale_bar = false;
        Image image = sky(800, 600, 0.0);
        SkyObject o = object(kind, "NGC 4000", centre.ra, centre.dec, 6.0);
        o.minor = kind == SkyObjectKind::galaxy ? 3.0 : 6.0;
        const Outcome outcome = draw(image, solution, std::vector<SkyObject>{o}, settings);
        REQUIRE(outcome.markers.size() == 1);
        // The symbol's lines, and the pixels on them: drawn, in the kind's colour.
        std::vector<std::pair<long, long>> symbol;
        std::size_t points = 0;
        std::size_t drawn = 0;
        std::array<double, 3> sum{};
        for (const auto& line : outcome.markers[0].lines) {
            for (const Point& p : line) {
                symbol.emplace_back(std::lround(p.x), std::lround(p.y));
                const auto x = static_cast<std::size_t>(p.x);
                const auto y = static_cast<std::size_t>(p.y);
                ++points;
                if (x >= 800 || y >= 600) {
                    continue;
                }
                std::array<double, 3> pixel{};
                for (std::size_t c = 0; c < 3; ++c) {
                    pixel[c] = image.plane(c)[y * 800 + x];
                }
                if (std::max({pixel[0], pixel[1], pixel[2]}) > 0.15) {
                    ++drawn;
                    for (std::size_t c = 0; c < 3; ++c) {
                        sum[c] += pixel[c];
                    }
                }
            }
        }
        REQUIRE(points > 0);
        CHECK(static_cast<double>(drawn) >= 0.7 * static_cast<double>(points));
        std::sort(symbol.begin(), symbol.end());
        CHECK(symbols.insert(symbol).second);
        const Colour colour = chart_colour(kind);
        const double total = sum[0] + sum[1] + sum[2];
        const double colour_total = colour[0] + colour[1] + colour[2];
        REQUIRE(total > 0.0);
        CHECK(std::abs(sum[0] / total - colour[0] / colour_total) < 0.05);
        CHECK(std::abs(sum[2] / total - colour[2] / colour_total) < 0.05);
    }
    CHECK(symbols.size() == kinds.size());
}

TEST_CASE("Chart: the legend lists exactly the kinds drawn", "[annotation][annotation_styles]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 1600, 1000, 4.0, 0.0, false);
    const std::vector<SkyObject> objects{
        object(SkyObjectKind::galaxy, "NGC 2000", centre.ra + 0.4, centre.dec, 2.0),
        object(SkyObjectKind::galaxy, "NGC 2001", centre.ra - 0.4, centre.dec + 0.2, 2.0),
        object(SkyObjectKind::planetary_nebula, "NGC 2002", centre.ra, centre.dec - 0.3, 1.0),
        object(SkyObjectKind::reflection_nebula, "NGC 2003", centre.ra - 0.3, centre.dec - 0.2,
               3.0)};
    Settings settings;
    settings.style = Style::chart;
    settings.legend = true;
    Image image = sky(1600, 1000);
    const Outcome outcome = draw(image, solution, objects, settings);
    REQUIRE(outcome.markers.size() == 4);
    // The reflection nebula is drawn as a bright nebula: one entry for the two.
    CHECK(std::set<std::string>(outcome.legend.begin(), outcome.legend.end()) ==
          std::set<std::string>{"Galaxy", "Planetary nebula", "Bright nebula"});
    CHECK(outcome.legend.size() == 3);
    // Without the reflection nebula its entry goes; nothing is listed that is not drawn.
    Image fewer = sky(1600, 1000);
    const Outcome without = draw(
        fewer, solution, std::vector<SkyObject>(objects.begin(), objects.begin() + 3), settings);
    CHECK(std::set<std::string>(without.legend.begin(), without.legend.end()) ==
          std::set<std::string>{"Galaxy", "Planetary nebula"});
    CHECK(without.legend.size() == 2);
}

TEST_CASE("Chart: labels read on a bright sky by their dark halo",
          "[annotation][annotation_styles]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 1200, 800, 4.0, 0.0, false);
    const std::vector<SkyObject> objects{object(SkyObjectKind::emission_nebula, "NGC 2000",
                                                centre.ra, centre.dec, 4.0, "Invented Nebula")};
    Settings settings;
    settings.style = Style::chart;
    settings.caption = CaptionPlace::off;
    settings.grid = false;
    // A sky as bright as the core of a nebula.
    Image image = sky(1200, 800, 0.85);
    const Outcome outcome = draw(image, solution, objects, settings);
    REQUIRE(outcome.labels.size() == 1);
    const auto& box = outcome.labels[0].box;
    // Inside the label's box: letters brighter than the sky, and the halo around them darker by
    // at least the halo's strength, so that the letters stand against it.
    float darkest = 1.0F;
    float brightest = 0.0F;
    for (auto y = static_cast<std::size_t>(box[1]); y < static_cast<std::size_t>(box[3]); ++y) {
        for (auto x = static_cast<std::size_t>(box[0]); x < static_cast<std::size_t>(box[2]); ++x) {
            const float value = image.plane(0)[y * 1200 + x];
            darkest = std::min(darkest, value);
            brightest = std::max(brightest, value);
        }
    }
    CHECK(darkest < 0.85F * (1.0F - 0.5F));
    CHECK(brightest > 0.9F);
    CHECK(brightest - darkest > 0.5F);
}

// --- The parameter ----------------------------------------------------------------------------

TEST_CASE("the style brings its legend and constellations unless they are given",
          "[annotation][annotation_styles]") {
    const Process* process = find_process("annotate");
    REQUIRE(process != nullptr);
    const ParameterDeclaration* style = nullptr;
    for (const auto& parameter : process->declaration().parameters) {
        if (parameter.identifier == "style") {
            style = &parameter;
        }
    }
    REQUIRE(style != nullptr);
    CHECK(style->default_value() == ParameterValue(std::string("quiet")));

    ParameterSet chart = process->default_parameters();
    chart.set("style", std::string("chart"));
    CHECK(chart.boolean("legend"));
    CHECK(chart.boolean("constellation_borders"));
    CHECK(chart.boolean("constellation_names"));
    // A value given wins, given before or after the style.
    ParameterSet before = process->default_parameters();
    before.set("legend", false);
    before.set("style", std::string("chart"));
    CHECK_FALSE(before.boolean("legend"));
    CHECK(before.boolean("constellation_borders"));
    ParameterSet after = process->default_parameters();
    after.set_from_text("style", "chart");
    after.set_from_text("constellation_names", "false");
    CHECK_FALSE(after.boolean("constellation_names"));
    CHECK(after.boolean("legend"));
    // Quiet and Poster leave them off.
    ParameterSet quiet = process->default_parameters();
    quiet.set("style", std::string("quiet"));
    CHECK(quiet == process->default_parameters());

    // Poster names the kind in each callout: the colours by kind, the legend and the names of
    // the constellations are unused there.
    ParameterSet poster = process->default_parameters();
    poster.set("style", std::string("poster"));
    for (const auto& parameter : process->declaration().parameters) {
        const bool unused = parameter.identifier == "colour_by_type" ||
                            parameter.identifier == "legend" ||
                            parameter.identifier == "constellation_names";
        INFO(parameter.identifier);
        if (unused) {
            CHECK_FALSE(parameter_used(parameter, poster));
            CHECK(parameter_used(parameter, chart));
        }
    }
    // The boundaries serve the borders and, where the style draws them, the names.
    const auto declared = process->declaration().parameters;
    const auto boundaries = std::find_if(declared.begin(), declared.end(), [](const auto& p) {
        return p.identifier == "constellations";
    });
    REQUIRE(boundaries != declared.end());
    CHECK_FALSE(parameter_used(*boundaries, quiet));
    CHECK(parameter_used(*boundaries, chart));
    for (const std::string look : {"quiet", "poster", "chart"}) {
        INFO(look);
        ParameterSet names = process->default_parameters();
        names.set("style", look);
        names.set("constellation_borders", false);
        names.set("constellation_names", true);
        CHECK(parameter_used(*boundaries, names) == (look != "poster"));
        names.set("constellation_borders", true);
        names.set("constellation_names", false);
        CHECK(parameter_used(*boundaries, names));
    }
    // The summary of a step names a style other than Quiet.
    CHECK(process->change_summary(poster) == "poster, normal labels");
    CHECK(process->change_summary(quiet) == "normal labels");
    // Every style keeps the picture's size, as the declaration says.
    CHECK(process->declaration().keeps_size);
}

TEST_CASE("Poster: centring and zoom move the sky, markers and astrometry together",
          "[annotation][annotation_styles]") {
    const auto solution = WorldCoordinates::from_pointing({150, 20}, 1000, 800, 3.0, 15, true);
    const PixelPosition at{95, 220};
    const auto target = solution.pixel_to_sky(at);
    const std::vector<SkyObject> objects{
        object(SkyObjectKind::galaxy, "NGC 1", target.ra, target.dec, 0.8)};
    auto image = sky(1000, 800);
    write_world_coordinates(image.metadata(), solution);
    for (std::size_t y = 210; y < 230; ++y) {
        for (std::size_t x = 85; x < 105; ++x) {
            image.plane(0)[y * 1000 + x] = 0.75F;
        }
    }
    const auto source = image;
    const auto original = draw(image, solution, objects, poster());
    CHECK(original.callouts.empty());
    auto settings = poster();
    settings.poster_x = 9.5;
    settings.poster_y = 27.5;
    settings.poster_zoom = 200.0;
    image = source;
    const auto result = draw(image, solution, objects, settings);
    REQUIRE(result.callouts.size() == 1);
    check_poster_layout(result, 1000);
    CHECK(result.frame == original.frame);
    CHECK(result.field != original.field);
    const auto centre = result.view.middle;
    CHECK(centre.y < 400.0);
    CHECK(std::abs(result.callouts.front().anchor.x - centre.x) < 1e-6);
    CHECK(std::abs(result.callouts.front().anchor.y - centre.y) < 1e-6);
    const auto middle =
        static_cast<std::size_t>(centre.y) * 1000 + static_cast<std::size_t>(centre.x);
    CHECK(image.plane(0)[middle] == 0.75F);
    const auto moved = read_world_coordinates(image.metadata());
    REQUIRE(moved.solution);
    CHECK(angular_distance(moved.solution->pixel_to_sky(centre), target) < 1e-8);
    CHECK(std::abs(moved.solution->pixel_scale() - 1.5) < 1e-8);
}

TEST_CASE("Poster: the entire picture fits in the frame and the measured view matches the render",
          "[annotation][annotation_styles]") {
    const auto* process = find_process("annotate");
    REQUIRE(process);
    for (const bool portrait : {true, false}) {
        auto image = portrait ? sky(800, 1200) : sky(1200, 800);
        const auto w = static_cast<double>(image.width());
        const auto h = static_cast<double>(image.height());
        const auto solution = WorldCoordinates::from_pointing({150, 20}, image.width(),
                                                              image.height(), 2.0, 5, false);
        write_world_coordinates(image.metadata(), solution);
        const auto target = solution.pixel_to_sky({0.08 * w, 0.45 * h});
        const std::vector<SkyObject> objects{
            object(SkyObjectKind::galaxy, "NGC 1", target.ra, target.dec, 0.8)};
        auto parameters = process->default_parameters();
        parameters.set("style", std::string("poster"));
        parameters.set("objects", write_sky_object_list(objects));
        parameters.set("poster_x", 10.0);
        parameters.set("poster_y", 85.0);
        parameters.set("poster_zoom", 0.0);
        const auto view = poster_view(image, image.metadata(), parameters);
        REQUIRE(view);
        CHECK(view->zoom < 1.0);
        CHECK(view->centre == PixelPosition{w / 2.0, h / 2.0});
        CHECK(view->zoom * w <= view->width + 1e-6);
        CHECK(view->zoom * h <= view->height + 1e-6);
        std::string messages;
        ExecutionContext context;
        context.messages = [&](std::string_view text) { messages += text; };
        process->apply(image, parameters, context);
        const auto moved = read_world_coordinates(image.metadata());
        REQUIRE(moved.solution);
        CHECK(angular_distance(moved.solution->pixel_to_sky(view->middle), solution.reference) <
              1e-8);
        CHECK(std::abs(moved.solution->pixel_scale() * view->zoom - 2.0) < 1e-8);
        CHECK(messages.find("Crop") == std::string::npos);
    }
}

TEST_CASE("Poster: a white source border stays outside the fitted photograph",
          "[annotation][annotation_styles]") {
    auto picture = sky(1000, 800, 1);
    for (auto y = 40U; y < 760U; ++y) {
        for (auto x = 40U; x < 960U; ++x) {
            for (std::size_t channel = 0; channel < 3; ++channel) {
                picture.at(x, y, channel) = 0.3F;
            }
        }
    }
    auto settings = poster();
    settings.poster_zoom = 0;
    const auto solution = WorldCoordinates::from_pointing({150, 20}, 1000, 800, 3, 0, false);
    const auto result = draw(picture, solution, {}, settings);
    const auto& view = result.view;
    const auto y = static_cast<std::size_t>(view.middle.y - 380 * view.zoom);
    REQUIRE(static_cast<double>(y) > result.frame[1]);
    CHECK(picture.at(500, y, 0) < 0.1F);
}

TEST_CASE("Poster: field excludes the mount and a wider caption gets another row",
          "[annotation][annotation_styles]") {
    auto settings = poster();
    settings.poster_zoom = 0;
    auto image = sky(1000, 800);
    const auto solution = WorldCoordinates::from_pointing({150, 20}, 1000, 800, 3, 0, false);
    const auto fitted = draw(image, solution, {}, settings);
    CHECK_THAT(fitted.field, ContainsSubstring("50′ × 40′"));
    auto small = sky(720, 520);
    settings.poster_zoom = 25.0;
    settings.credit_line = false;
    const auto narrow = WorldCoordinates::from_pointing({150, 20}, 720, 520, 1, 15, false);
    const auto view = measure_poster(small, narrow, {}, settings);
    REQUIRE(view);
    const auto drawn = draw(small, narrow, {}, settings);
    settings.poster_zoom = 100.0;
    auto original = sky(720, 520);
    const auto normal = draw(original, narrow, {}, settings);
    CHECK(drawn.margins[3] >= normal.margins[3] + static_cast<std::size_t>(4.1 * drawn.em));
    CHECK(drawn.view.middle == view->middle);
    CHECK(drawn.view.height == view->height);
}

TEST_CASE("Poster: the sky grid follows the visible layer through caching and flattening",
          "[annotation][document][poster]") {
    const auto& process = *find_process("annotate");
    auto parameters = process.default_parameters();
    parameters.set("style", std::string("poster"));
    parameters.set("objects", std::string("galaxy | NGC 1 | | | 150 | 20 | | | | |"));
    parameters.set("poster_zoom", 200.0);
    auto image = sky(1000, 800);
    write_world_coordinates(image.metadata(),
                            WorldCoordinates::from_pointing({150, 20}, 1000, 800, 3, 0, false));
    Document doc(image);
    const auto scale = [](const ImageMetadata& metadata) {
        const auto coordinates = read_world_coordinates(metadata);
        REQUIRE(coordinates.solution);
        return coordinates.solution->pixel_scale();
    };
    const auto check = [&](double expected) {
        CHECK(std::abs(scale(doc.flattened_image().metadata()) - expected) < 1e-8);
    };
    SECTION("the common area follows the same transform as direct application") {
        CommonArea area;
        area.width = 1000;
        area.height = 800;
        area.rectangle = PixelRectangle{350, 240, 260, 200};
        area.frames = 12;
        area.share = 0.9;
        area.required = 11;
        write_common_area(image.metadata(), area);
        doc.set_metadata(image.metadata(), "Common area");
        process.apply(image, parameters);
        doc.add_adjustment_layer(process, parameters, "Poster", doc.layer_count());
        const auto expected = read_common_area(image.metadata(), 1000, 800);
        const auto actual = read_common_area(doc.flattened_image().metadata(), 1000, 800);
        REQUIRE(expected);
        REQUIRE(actual);
        CHECK(actual->rectangle == expected->rectangle);
        CHECK(actual->rectangle != area.rectangle);
    }
    SECTION("merge only the contributing sky grid") {
        for (const bool show_copy : {true, false}) {
            Document stack(image);
            const auto base = stack.active_layer();
            const auto copy = stack.duplicate_layer(base);
            stack.set_active_layer(copy);
            stack.apply(process, parameters);
            stack.set_layer_opacity(base, show_copy ? 0.0 : 0.5);
            stack.set_layer_opacity(copy, show_copy ? 0.5 : 0.0);
            const double before = scale(stack.flattened_image().metadata());
            stack.merge_down(copy);
            CHECK(std::abs(scale(stack.flattened_image().metadata()) - before) < 1e-8);
        }
    }
    SECTION("merging several layers leaves the sky grid with the pixels it describes") {
        const auto base = doc.active_layer();
        const auto copy = doc.duplicate_layer(base);
        doc.apply(process, parameters);
        const auto blur = doc.add_adjustment_layer(
            *find_process("gaussian_blur"), find_process("gaussian_blur")->default_parameters(),
            "Blur", 2);
        check(1.5);
        // The only pixel layer left: its grid is the document's.
        doc.merge_layers(std::vector{base, copy, blur});
        check(1.5);
        CHECK(std::abs(scale(doc.metadata()) - 1.5) < 1e-8);
        CHECK(doc.layer(base).pixels()->metadata().keywords.empty());
        doc.undo();
        check(1.5);
        CHECK(std::abs(scale(doc.metadata()) - 3.0) < 1e-8);
        // Another pixel layer stays, which the header describes.
        const auto below = doc.add_pixel_layer(sky(1000, 800), "Below", 0);
        doc.merge_layers(std::vector{base, copy, blur});
        check(1.5);
        CHECK(std::abs(scale(doc.metadata()) - 3.0) < 1e-8);
        CHECK_FALSE(doc.layer(base).pixels()->metadata().keywords.empty());
        CHECK(doc.contains(below));
    }
    SECTION("editable adjustment and second adjustment") {
        const auto layer =
            doc.add_adjustment_layer(process, parameters, "Poster", doc.layer_count());
        check(1.5);
        check(1.5);
        CHECK(doc.metadata() == image.metadata());
        doc.set_layer_visible(layer, false);
        check(3.0);
        doc.set_layer_visible(layer, true);
        check(1.5);
        doc.add_adjustment_layer(process, parameters, "Second", doc.layer_count());
        check(0.75);
        doc.flatten_image();
        check(0.75);
        CHECK(std::abs(scale(doc.metadata()) - 0.75) < 1e-8);
    }
    SECTION("a new plate solution describes the rendered field exactly once") {
        ImageMetadata solved;
        const auto truth = WorldCoordinates::from_pointing({151, 21}, 1000, 800, 1.6, 4, false);
        write_world_coordinates(solved, truth);
        for (const bool editable : {true, false}) {
            Document stack(image);
            if (editable) {
                stack.add_adjustment_layer(process, parameters, "Framed", stack.layer_count());
            } else {
                stack.set_active_layer(stack.duplicate_layer(stack.active_layer()));
                stack.apply(process, parameters);
            }
            stack.set_rendered_solution(*stack.render(), solved);
            const auto actual = read_world_coordinates(stack.flattened_image().metadata()).solution;
            REQUIRE(actual);
            CHECK(std::abs(actual->pixel_scale() - 1.6) < 1e-8);
            CHECK(angular_distance(actual->pixel_to_sky({200, 250}),
                                   truth.pixel_to_sky({200, 250})) < 1e-8);
            CHECK(std::abs(scale(stack.metadata()) - (editable ? 3.2 : 3.0)) < 1e-8);
            stack.undo();
            CHECK(std::abs(scale(stack.flattened_image().metadata()) - 1.5) < 1e-8);
        }
    }
    SECTION("flatten an adjustment") {
        const auto layer =
            doc.add_adjustment_layer(process, parameters, "Poster", doc.layer_count());
        doc.flatten_adjustment_layer(layer);
        check(1.5);
        CHECK(std::abs(scale(doc.metadata()) - 1.5) < 1e-8);
    }
    SECTION("a transformed duplicate no longer carries the source flux calibration") {
        FluxScale calibration;
        calibration.channels.resize(3);
        for (auto& channel : calibration.channels) {
            channel.zero_point = 22.0;
            channel.zero_point_error = 0.02;
            channel.pivot_wavelength = 600;
            channel.passband = "test";
        }
        calibration.pixel_scale = 3.0;
        calibration.catalogue = "test";
        write_flux_scale(image.metadata(), calibration);
        doc.set_metadata(image.metadata(), "Calibrate");
        REQUIRE(holds_flux_scale(doc.metadata()));
        const auto copy = doc.duplicate_layer(doc.active_layer());
        doc.set_active_layer(copy);
        doc.apply(process, parameters);
        CHECK_FALSE(holds_flux_scale(doc.flattened_image().metadata()));
        check(1.5);
    }
    SECTION("only the duplicate moves") {
        const auto copy = doc.duplicate_layer(doc.active_layer());
        doc.set_active_layer(copy);
        doc.apply(process, parameters);
        check(1.5);
        CHECK(doc.metadata() == image.metadata());
        doc.set_layer_visible(copy, false);
        check(3.0);
        doc.set_layer_visible(copy, true);
        doc.set_layer_opacity(copy, 0.5);
        CHECK_FALSE(read_world_coordinates(doc.flattened_image().metadata()).solution);
    }
    SECTION("an empty selection leaves the original grid intact") {
        doc.set_selection(Image(1000, 800, 1));
        doc.apply(process, parameters);
        CHECK(doc.metadata() == image.metadata());
        check(3.0);
    }
    SECTION("a partial selection mixes grids") {
        Image mask(1000, 800, 1);
        mask.samples().front() = 1.F;
        doc.set_selection(std::move(mask));
        doc.apply(process, parameters);
        CHECK_FALSE(read_world_coordinates(doc.flattened_image().metadata()).solution);
    }
}

} // namespace
