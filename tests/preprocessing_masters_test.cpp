// SPDX-License-Identifier: GPL-3.0-or-later

// The assignment of masters of preprocessing (starbench/preprocessing_masters.h): which master
// each group gets, how it fits (fits, doubtful, missing, chosen), what is offered, and whether a
// dark fits its lights by exposure, temperature and gain. Synthetic headers only.

#include <starbench/preprocessing_masters.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

using namespace starbench;
using namespace starbench::preprocessing;

namespace {

const CalendarDate night1{2026, 11, 13};
const CalendarDate night2{2026, 11, 14};
const CalendarDate night3{2026, 12, 5};

FrameFacts facts(const char* filter, std::optional<double> exposure,
                 std::optional<CalendarDate> night, std::optional<double> temperature = -10.0) {
    FrameFacts result;
    result.width = 24;
    result.height = 16;
    result.channels = 1;
    result.sample_format = SampleFormat::uint16;
    if (filter != nullptr) {
        result.filter = {std::string(filter), ValueSource::header};
    }
    result.exposure = {exposure, exposure ? ValueSource::header : ValueSource::none};
    result.night = night;
    result.temperature = {temperature, temperature ? ValueSource::header : ValueSource::none};
    result.gain = {100.0, ValueSource::header};
    result.offset = {500.0, ValueSource::header};
    result.x_binning = {1.0, ValueSource::header};
    result.y_binning = {1.0, ValueSource::header};
    result.readout_mode = "Low Conversion Gain";
    return result;
}

FrameFacts master(FrameFacts base) {
    base.sample_format = SampleFormat::float32;
    return base;
}

Frame frame(const std::string& path, FrameKind kind, FrameFacts frame_facts) {
    Frame result;
    result.path = path;
    result.kind_choice = kind;
    result.facts = std::move(frame_facts);
    return result;
}

std::size_t group_named(const std::vector<Group>& groups, const std::vector<Frame>& frames,
                        FrameKind kind, const std::string& title) {
    for (std::size_t i = 0; i < groups.size(); ++i) {
        if (groups[i].kind == kind && group_title(groups[i], frames) == title) {
            return i;
        }
    }
    FAIL("no group " << title);
    return 0;
}

const Assignment& role(const std::vector<std::vector<Assignment>>& all, std::size_t group,
                       Role which) {
    for (const Assignment& assignment : all[group]) {
        if (assignment.role == which) {
            return assignment;
        }
    }
    FAIL("no such role");
    return all[group].front();
}

bool has(const std::vector<Remark>& remarks, RemarkKind kind) {
    return std::any_of(remarks.begin(), remarks.end(),
                       [kind](const Remark& remark) { return remark.kind == kind; });
}

/// The remarks in English, joined.
std::string said(const std::vector<Remark>& remarks, const std::vector<Group>& groups,
                 const std::vector<Frame>& frames) {
    std::string text;
    for (const Remark& remark : remarks) {
        text += (text.empty() ? "" : "; ") + remark_text(remark, groups, frames);
    }
    return text;
}

} // namespace

TEST_CASE("preprocessing masters: masters are assigned by few visible rules", "[preprocessing]") {
    std::vector<Frame> frames;
    frames.push_back(frame("/b/1.fits", FrameKind::bias, facts(nullptr, 0.001, {})));
    // Darks of 180 s: raw frames, and a master of another readout mode.
    frames.push_back(frame("/d/1.fits", FrameKind::dark, facts(nullptr, 180.0, {})));
    FrameFacts other_mode = master(facts(nullptr, 180.0, {}));
    other_mode.readout_mode = "High Conversion Gain";
    frames.push_back(frame("/m/hcg.fits", FrameKind::dark, other_mode));
    // A master dark of 120 s without a readout mode, and one of the flats' exposure.
    FrameFacts short_dark = master(facts(nullptr, 120.0, {}));
    short_dark.readout_mode.clear();
    frames.push_back(frame("/m/dark120.fits", FrameKind::dark, short_dark));
    frames.push_back(frame("/m/darkflat.fits", FrameKind::dark, master(facts(nullptr, 2.0, {}))));
    // Flats: L in nights 1 and 3, R of 2 s (a dark of that exposure exists) in night 1, R of 3 s
    // in night 3.
    frames.push_back(frame("/f/L1.fits", FrameKind::flat, facts("L", 1.0, night1)));
    frames.push_back(frame("/f/L3.fits", FrameKind::flat, facts("L", 1.0, night3)));
    frames.push_back(frame("/f/R1.fits", FrameKind::flat, facts("R", 2.0, night1)));
    frames.push_back(frame("/f/R3.fits", FrameKind::flat, facts("R", 3.0, night3)));
    // Lights: L of nights 1 and 2, G (no flat), R at another temperature, L of 60 s, and L of
    // another size.
    frames.push_back(frame("/l/L1.fits", FrameKind::light, facts("L", 180.0, night1)));
    frames.push_back(frame("/l/L2.fits", FrameKind::light, facts("L", 180.0, night2)));
    frames.push_back(frame("/l/G1.fits", FrameKind::light, facts("G", 180.0, night1)));
    frames.push_back(frame("/l/R1.fits", FrameKind::light, facts("R", 180.0, night1, -3.0)));
    frames.push_back(frame("/l/S1.fits", FrameKind::light, facts("L", 60.0, night1)));
    FrameFacts wide = facts("L", 180.0, night1);
    wide.width = 48;
    frames.push_back(frame("/l/W1.fits", FrameKind::light, wide));

    const std::vector<Group> groups = group_frames(frames);
    const auto id = [&](FrameKind kind, const char* title) {
        return master_id(groups[group_named(groups, frames, kind, title)], frames);
    };
    const std::string raw_dark = id(FrameKind::dark, "180 s");
    const std::string bias = id(FrameKind::bias, "Bias frames");
    const std::string flat_l1 = id(FrameKind::flat, "L · 1 s · 2026-11-13");
    const std::string flat_r1 = id(FrameKind::flat, "R · 2 s · 2026-11-13");
    CHECK(raw_dark.rfind("group:dark|", 0) == 0);
    CHECK(id(FrameKind::dark, "darkflat.fits") == "file:/m/darkflat.fits");
    const auto lights = [&](const char* title) {
        return group_named(groups, frames, FrameKind::light, title);
    };
    std::size_t l1 = groups.size();
    std::size_t w1 = groups.size();
    for (std::size_t i = 0; i < groups.size(); ++i) {
        if (groups[i].kind == FrameKind::light && groups[i].facts.night == night1 &&
            groups[i].facts.filter && *groups[i].facts.filter == "L" && groups[i].facts.exposure &&
            *groups[i].facts.exposure == 180.0) {
            (groups[i].facts.width == 48 ? w1 : l1) = i;
        }
    }
    REQUIRE(l1 < groups.size());
    REQUIRE(w1 < groups.size());
    CHECK(roles_of(groups[l1]) == std::vector<Role>{Role::dark, Role::flat, Role::bias});
    CHECK(roles_of(groups[group_named(groups, frames, FrameKind::flat, "L · 1 s · 2026-11-13")]) ==
          std::vector<Role>{Role::subtract});
    CHECK(roles_of(groups[group_named(groups, frames, FrameKind::dark, "180 s")]).empty());

    Rules rules;
    auto all = assign_masters(groups, frames, rules);

    // Flats: a dark of their exposure where there is one, else the bias.
    const std::size_t flats_r1 =
        group_named(groups, frames, FrameKind::flat, "R · 2 s · 2026-11-13");
    CHECK(role(all, flats_r1, Role::subtract).master == "file:/m/darkflat.fits");
    CHECK(role(all, group_named(groups, frames, FrameKind::flat, "L · 1 s · 2026-11-13"),
               Role::subtract)
              .master == bias);

    // Lights of night 1: the dark of their exposure and readout mode, the flat of their night,
    // no bias.
    CHECK(role(all, l1, Role::dark).master == raw_dark);
    CHECK(role(all, l1, Role::dark).fit == Fit::fits);
    CHECK_FALSE(role(all, l1, Role::dark).chosen);
    CHECK(role(all, l1, Role::flat).master == flat_l1);
    CHECK(role(all, l1, Role::flat).fit == Fit::fits);
    CHECK(role(all, l1, Role::bias).fit == Fit::unused);
    CHECK(role(all, l1, Role::bias).master.empty());

    // Night 2 has no flat: nights 1 and 3 are one and 21 nights away; the nearer is taken, with
    // a doubt.
    const std::size_t l2 = lights("L · 180 s · 2026-11-14");
    CHECK(role(all, l2, Role::flat).master == flat_l1);
    CHECK(role(all, l2, Role::flat).fit == Fit::doubtful);
    CHECK(said(role(all, l2, Role::flat).remarks, groups, frames) ==
          "from another night (2026-11-13)");
    // Without comparing nights (one master flat for all), the night is no doubt; the flats of
    // both nights then fit alike, which is.
    Rules one_flat;
    one_flat.compare_night = false;
    const auto by_any_night = assign_masters(groups, frames, one_flat);
    const auto& any_night = role(by_any_night, l2, Role::flat).remarks;
    CHECK_FALSE(has(any_night, RemarkKind::other_night));
    CHECK(has(any_night, RemarkKind::fits_as_well));

    // No flat of filter G.
    const std::size_t g1 = lights("G · 180 s · 2026-11-13");
    CHECK(role(all, g1, Role::flat).fit == Fit::missing);
    CHECK(role(all, g1, Role::flat).master.empty());
    CHECK(said(role(all, g1, Role::flat).remarks, groups, frames) == "no flat of filter G fits");

    // Another temperature is a doubt; the flat of 2 s in night 1 fits.
    const std::size_t r1 = lights("R · 180 s · 2026-11-13");
    CHECK(role(all, r1, Role::dark).fit == Fit::doubtful);
    CHECK(said(role(all, r1, Role::dark).remarks, groups, frames) ==
          "another temperature (-10.0 °C against -3.0 °C)");
    CHECK(role(all, r1, Role::flat).master == flat_r1);

    // No dark of 60 s: missing, and the darks of other exposures are named.
    const std::size_t s1 = lights("L · 60 s · 2026-11-13");
    CHECK(role(all, s1, Role::dark).fit == Fit::missing);
    const auto& no_dark = role(all, s1, Role::dark).remarks;
    REQUIRE(no_dark.size() == 2);
    CHECK(remark_text(no_dark[0], groups, frames) == "no dark of 60 s fits");
    CHECK(no_dark[1].kind == RemarkKind::darks_of_other_exposures);
    // Raw darks first, then the masters by exposure; the one of another readout mode does not
    // fit even when scaled.
    CHECK(no_dark[1].values == std::vector<double>{180.0, 2.0, 120.0});
    // Without a dark, the bias is used.
    CHECK(role(all, s1, Role::bias).master == bias);
    CHECK(role(all, s1, Role::bias).fit == Fit::fits);

    // Another size fits nothing.
    CHECK(role(all, w1, Role::dark).fit == Fit::missing);
    CHECK(role(all, w1, Role::flat).fit == Fit::missing);
    CHECK(role(all, w1, Role::bias).fit == Fit::missing);

    // Scaling: a dark of another exposure fits, and the bias is needed.
    rules.scale_dark = true;
    all = assign_masters(groups, frames, rules);
    CHECK(role(all, s1, Role::dark).fit != Fit::missing);
    CHECK(has(role(all, s1, Role::dark).remarks, RemarkKind::scaled_from));
    CHECK(role(all, s1, Role::bias).master == bias);
    CHECK(role(all, l1, Role::bias).master == bias);
    // A dark without its bias needs one too.
    rules = {};
    rules.dark_includes_bias = false;
    CHECK(role(assign_masters(groups, frames, rules), l1, Role::bias).master == bias);
    rules = {};

    // The user's choices: none, a master that does not fit, and one that is gone.
    Choices choices;
    choices[{groups[l1].key, Role::flat}] = "";
    choices[{groups[l2].key, Role::dark}] = "file:/m/hcg.fits";
    choices[{groups[g1].key, Role::flat}] = "file:/gone.fits";
    all = assign_masters(groups, frames, rules, choices);
    CHECK(role(all, l1, Role::flat).chosen);
    CHECK(role(all, l1, Role::flat).master.empty());
    CHECK(role(all, l1, Role::flat).fit == Fit::unused);
    CHECK(role(all, l2, Role::dark).master == "file:/m/hcg.fits");
    CHECK(role(all, l2, Role::dark).chosen);
    CHECK(role(all, l2, Role::dark).fit == Fit::doubtful);
    CHECK(said(role(all, l2, Role::dark).remarks, groups, frames) ==
          "another readout mode (High Conversion Gain)");
    CHECK(has(role(all, g1, Role::flat).remarks, RemarkKind::chosen_gone));
    CHECK(role(all, g1, Role::flat).fit == Fit::missing);

    // What is offered for a cell: the fitting masters first.
    const std::vector<Offer> offers = offered_masters(groups, frames, l1, Role::dark, rules);
    REQUIRE(offers.size() == 4);
    CHECK(offers.front().master == raw_dark);
    CHECK(offers.front().conflicts.empty());
    CHECK_FALSE(offers.back().conflicts.empty());
}

TEST_CASE("preprocessing masters: doubts, ties and what is not recorded", "[preprocessing]") {
    std::vector<Frame> frames;
    // Two master darks that fit alike, and a flat without a night.
    frames.push_back(frame("/m/a.fits", FrameKind::dark, master(facts(nullptr, 300.0, {}))));
    frames.push_back(frame("/m/b.fits", FrameKind::dark, master(facts(nullptr, 300.0, {}))));
    frames.push_back(frame("/m/flat.fits", FrameKind::flat, master(facts("Ha", 2.0, {}))));
    frames.push_back(frame("/l/1.fits", FrameKind::light, facts("Ha", 300.0, night1)));
    // Lights without an exposure.
    frames.push_back(frame("/l/x.fits", FrameKind::light, facts("Ha", std::nullopt, night1)));
    const std::vector<Group> groups = group_frames(frames);
    const auto all = assign_masters(groups, frames, {});
    const std::size_t timed =
        group_named(groups, frames, FrameKind::light, "Ha · 300 s · 2026-11-13");
    const std::size_t untimed = group_named(groups, frames, FrameKind::light, "Ha · 2026-11-13");

    const Assignment& dark = role(all, timed, Role::dark);
    CHECK(dark.master == "file:/m/a.fits");
    CHECK(dark.fit == Fit::doubtful);
    CHECK(said(dark.remarks, groups, frames) == "b.fits fits as well");
    const Assignment& flat = role(all, timed, Role::flat);
    CHECK(flat.fit == Fit::doubtful);
    CHECK(has(flat.remarks, RemarkKind::night_unknown));
    // A dark for lights without an exposure: a doubt, not a conflict.
    CHECK(role(all, untimed, Role::dark).fit == Fit::doubtful);
    CHECK(has(role(all, untimed, Role::dark).remarks, RemarkKind::lights_record_no_exposure));
    // Scaled, it cannot be: none fits.
    Rules scaled;
    scaled.scale_dark = true;
    CHECK(role(assign_masters(groups, frames, scaled), untimed, Role::dark).fit == Fit::missing);
}

TEST_CASE("preprocessing masters: whether a dark fits its lights by exposure, temperature and "
          "gain",
          "[preprocessing]") {
    std::vector<Frame> frames;
    frames.push_back(frame("/d/300.fits", FrameKind::dark, master(facts(nullptr, 300.0, {}))));
    FrameFacts warm = master(facts(nullptr, 120.0, {}, -5.0));
    frames.push_back(frame("/d/120warm.fits", FrameKind::dark, warm));
    frames.push_back(frame("/l/300.fits", FrameKind::light, facts("L", 300.0, night1)));
    frames.push_back(frame("/l/120.fits", FrameKind::light, facts("L", 120.0, night1)));
    frames.push_back(frame("/l/60.fits", FrameKind::light, facts("L", 60.0, night1)));
    const std::vector<Group> groups = group_frames(frames);
    const std::size_t l300 =
        group_named(groups, frames, FrameKind::light, "L · 300 s · 2026-11-13");
    const std::size_t l120 =
        group_named(groups, frames, FrameKind::light, "L · 120 s · 2026-11-13");
    const std::size_t l60 = group_named(groups, frames, FrameKind::light, "L · 60 s · 2026-11-13");

    // The dark of the lights' exposure and temperature fits; the warm one fits by exposure but
    // not by temperature, which is a doubt of the assignment.
    auto all = assign_masters(groups, frames, {});
    REQUIRE(role(all, l300, Role::dark).dark.has_value());
    CHECK(*role(all, l300, Role::dark).dark == DarkMatch{true, true, true});
    CHECK(role(all, l300, Role::dark).dark->fits());
    CHECK(*role(all, l120, Role::dark).dark == DarkMatch{true, false, true});
    CHECK_FALSE(role(all, l120, Role::dark).dark->fits());
    // No dark fits 60 s: nothing to say.
    CHECK_FALSE(role(all, l60, Role::dark).dark.has_value());
    // Scaled, a dark of another exposure is assigned, and does not fit by exposure.
    Rules scaled;
    scaled.scale_dark = true;
    all = assign_masters(groups, frames, scaled);
    REQUIRE(role(all, l60, Role::dark).dark.has_value());
    CHECK(role(all, l60, Role::dark).dark->exposure == false);
    CHECK_FALSE(role(all, l60, Role::dark).dark->fits());
    // Chosen by the user, it says the same.
    Choices choices;
    choices[{groups[l300].key, Role::dark}] = "file:/d/120warm.fits";
    all = assign_masters(groups, frames, scaled, choices);
    CHECK(*role(all, l300, Role::dark).dark == DarkMatch{false, false, true});
    // What is not recorded does not keep a dark from fitting, but the exposure must agree.
    CHECK(DarkMatch{true, std::nullopt, std::nullopt}.fits());
    CHECK_FALSE(DarkMatch{std::nullopt, true, true}.fits());
    CHECK_FALSE(DarkMatch{true, true, false}.fits());
    FrameFacts other_gain = facts("L", 300.0, night1);
    other_gain.gain = {200.0, ValueSource::header};
    Group lights;
    lights.facts = other_gain;
    lights.temperature = -10.0;
    Group dark;
    dark.facts = facts(nullptr, 300.0, {});
    dark.temperature = -10.4;
    CHECK(dark_match(lights, dark) == DarkMatch{true, true, false});
}

TEST_CASE("preprocessing masters: the bias is given where the dark optimisation or the dark's "
          "header needs it",
          "[preprocessing]") {
    std::vector<Frame> frames;
    frames.push_back(frame("/b/bias.fits", FrameKind::bias, master(facts(nullptr, 0.001, {}))));
    frames.push_back(frame("/d/300.fits", FrameKind::dark, master(facts(nullptr, 300.0, {}))));
    frames.push_back(
        frame("/d/120warm.fits", FrameKind::dark, master(facts(nullptr, 120.0, {}, -5.0))));
    // A dark whose HISTORY says the bias was subtracted from it.
    FrameFacts without = master(facts(nullptr, 60.0, {}));
    without.includes_bias = false;
    frames.push_back(frame("/d/60.fits", FrameKind::dark, without));
    frames.push_back(frame("/l/300.fits", FrameKind::light, facts("L", 300.0, night1)));
    frames.push_back(frame("/l/120.fits", FrameKind::light, facts("L", 120.0, night1)));
    frames.push_back(frame("/l/60.fits", FrameKind::light, facts("L", 60.0, night1)));
    const std::vector<Group> groups = group_frames(frames);
    const std::size_t l300 =
        group_named(groups, frames, FrameKind::light, "L · 300 s · 2026-11-13");
    const std::size_t l120 =
        group_named(groups, frames, FrameKind::light, "L · 120 s · 2026-11-13");
    const std::size_t l60 = group_named(groups, frames, FrameKind::light, "L · 60 s · 2026-11-13");
    const std::string bias = "file:/b/bias.fits";

    // Never: a dark that contains the bias is subtracted as it is, without the bias.
    Rules rules;
    auto all = assign_masters(groups, frames, rules);
    CHECK(role(all, l300, Role::bias).fit == Fit::unused);
    CHECK(role(all, l120, Role::bias).fit == Fit::unused);
    // Automatic: the warm dark is optimised, which takes the bias; the dark that fits has its
    // factor measured, with the bias as well.
    rules.dark_optimisation = DarkOptimisation::automatic;
    all = assign_masters(groups, frames, rules);
    CHECK(role(all, l120, Role::bias).master == bias);
    CHECK(role(all, l120, Role::bias).fit == Fit::fits);
    CHECK(role(all, l300, Role::bias).master == bias);
    // Always: every dark is optimised.
    rules.dark_optimisation = DarkOptimisation::always;
    all = assign_masters(groups, frames, rules);
    CHECK(role(all, l300, Role::bias).master == bias);
    CHECK(role(all, l120, Role::bias).master == bias);

    // Without a bias that fits: the optimisation of the warm dark misses it; the measure of the
    // dark that fits goes without.
    std::vector<Frame> no_bias(frames.begin() + 1, frames.end());
    const std::vector<Group> other_groups = group_frames(no_bias);
    const std::size_t o300 =
        group_named(other_groups, no_bias, FrameKind::light, "L · 300 s · 2026-11-13");
    const std::size_t o120 =
        group_named(other_groups, no_bias, FrameKind::light, "L · 120 s · 2026-11-13");
    rules.dark_optimisation = DarkOptimisation::automatic;
    all = assign_masters(other_groups, no_bias, rules);
    CHECK(role(all, o300, Role::bias).fit == Fit::unused);
    CHECK(role(all, o300, Role::bias).remarks.empty());
    CHECK(role(all, o120, Role::bias).fit == Fit::missing);
    CHECK(has(role(all, o120, Role::bias).remarks, RemarkKind::scaling_needs_bias));

    // The dark's header decides whether it holds the bias where the calibration decides it;
    // where it says nothing, the calibration compares the medians of the dark and the bias, and
    // the bias is given for it also where the dark is not optimised.
    rules = {};
    all = assign_masters(groups, frames, rules);
    CHECK(role(all, l60, Role::dark).master == "file:/d/60.fits");
    CHECK(role(all, l60, Role::bias).fit == Fit::unused);
    CHECK(role(all, l300, Role::bias).fit == Fit::unused);
    rules.detect_dark_bias = true;
    all = assign_masters(groups, frames, rules);
    CHECK(role(all, l60, Role::bias).master == bias);
    CHECK(role(all, l300, Role::bias).master == bias);
    CHECK(role(all, l300, Role::bias).fit == Fit::fits);
    // Without a bias that fits, the calibration takes such a dark as holding the bias: no remark.
    all = assign_masters(other_groups, no_bias, rules);
    CHECK(role(all, o300, Role::bias).fit == Fit::unused);
    CHECK(role(all, o300, Role::bias).remarks.empty());
    // A master the run makes of plain darks holds the bias: none is given for it.
    {
        std::vector<Frame> plain = frames;
        for (int k = 0; k < 3; ++k) {
            plain.push_back(frame("/r/dark90_" + std::to_string(k) + ".fits", FrameKind::dark,
                                  facts(nullptr, 90.0, {})));
        }
        plain.push_back(frame("/l/90.fits", FrameKind::light, facts("L", 90.0, night1)));
        const std::vector<Group> plain_groups = group_frames(plain);
        const std::size_t l90 =
            group_named(plain_groups, plain, FrameKind::light, "L · 90 s · 2026-11-13");
        const auto made = assign_masters(plain_groups, plain, rules);
        REQUIRE(role(made, l90, Role::dark).master.rfind("group:", 0) == 0);
        CHECK(role(made, l90, Role::bias).fit == Fit::unused);
    }

    // Each group by its own rules.
    std::vector<Rules> own(groups.size());
    own[l120].dark_optimisation = DarkOptimisation::automatic;
    own[l300].scale_dark = true;
    all = assign_masters_by_group(groups, frames, own);
    CHECK(role(all, l120, Role::bias).master == bias);
    CHECK(role(all, l300, Role::bias).master == bias);
    CHECK(role(all, l60, Role::bias).fit == Fit::unused);
    CHECK_THROWS_AS(assign_masters_by_group(groups, frames, std::vector<Rules>(1)),
                    std::invalid_argument);
}

TEST_CASE("preprocessing masters: roles and remarks in English", "[preprocessing]") {
    CHECK(role_identifier(Role::subtract) == "subtract");
    CHECK(role_from_identifier("flat") == Role::flat);
    CHECK_FALSE(role_from_identifier("Flat").has_value());
    const std::vector<Group> none;
    const std::vector<Frame> no_frames;
    Remark exposures;
    exposures.kind = RemarkKind::darks_of_other_exposures;
    exposures.values = {120.0, 300.0};
    CHECK(remark_text(exposures, none, no_frames) ==
          "there are darks of 120 s, 300 s: scale the dark, or add a dark of the lights' exposure");
    Remark gain;
    gain.kind = RemarkKind::other_gain;
    gain.value = 200.0;
    CHECK(remark_text(gain, none, no_frames) == "another gain (200)");
    // A group of unknown kind or of lights gives no master.
    Group unknown;
    unknown.frames = {0};
    CHECK(master_id(unknown, {frame("/x.fits", FrameKind::light, {})}).empty());
    CHECK(roles_of(unknown).empty());
}
