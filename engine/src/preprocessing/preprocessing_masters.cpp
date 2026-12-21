// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/preprocessing_masters.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace starbench::preprocessing {

namespace {

constexpr double exposure_tolerance = 0.01;
constexpr double temperature_tolerance = 1.0;

char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool is_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

bool same_text(std::string_view a, std::string_view b) noexcept {
    a = trim(a);
    b = trim(b);
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
                                              [](char x, char y) { return lower(x) == lower(y); });
}

bool same_exposure(double a, double b) {
    return std::abs(a - b) <= exposure_tolerance * std::max(std::abs(a), std::abs(b));
}

std::string text_of(const Recognised<std::string>& value) { return value ? *value : std::string(); }

/// How a master compares with a group for a role.
struct Match {
    /// Why it does not fit.
    std::vector<Remark> conflicts;
    /// Why it fits with a doubt.
    std::vector<Remark> doubts;
    /// Values both record and agree in.
    int confirmed = 0;
    double temperature_gap = 0.0;
    double exposure_gap = 0.0;
    /// Nights between the group and a flat; large where one is unknown.
    std::int64_t night_gap = 0;
};

Remark remark(RemarkKind kind) {
    Remark made;
    made.kind = kind;
    return made;
}

Remark remark(RemarkKind kind, double value) {
    Remark made = remark(kind);
    made.value = value;
    return made;
}

Remark remark(RemarkKind kind, std::string text) {
    Remark made = remark(kind);
    made.text = std::move(text);
    return made;
}

Match compare(const Group& target, const Group& master, std::size_t master_index, Role role,
              const Rules& rules) {
    Match match;
    const FrameFacts& a = target.facts;
    const FrameFacts& b = master.facts;
    const bool corrected = master.master && rules.cropped_width != 0 &&
                           b.width == rules.cropped_width && b.height == rules.cropped_height;
    if ((!corrected && (a.width != b.width || a.height != b.height)) || a.channels != b.channels) {
        Remark size = remark(RemarkKind::other_size);
        size.group = master_index;
        match.conflicts.push_back(size);
    }
    const auto agree = [&](const Recognised<double>& x, const Recognised<double>& y,
                           RemarkKind conflict) {
        if (x && y) {
            if (*x != *y) {
                match.conflicts.push_back(remark(conflict, *y));
            } else {
                ++match.confirmed;
            }
        }
    };
    agree(a.x_binning, b.x_binning, RemarkKind::other_binning);
    agree(a.y_binning, b.y_binning, RemarkKind::other_binning);
    agree(a.gain, b.gain, RemarkKind::other_gain);
    agree(a.offset, b.offset, RemarkKind::other_offset);
    if (!a.readout_mode.empty() && !b.readout_mode.empty()) {
        if (same_text(a.readout_mode, b.readout_mode)) {
            ++match.confirmed;
        } else {
            match.conflicts.push_back(remark(RemarkKind::other_readout_mode, b.readout_mode));
        }
    }
    const bool by_exposure =
        (role == Role::dark || role == Role::subtract) && master.kind == FrameKind::dark;
    if (by_exposure) {
        const bool scaled = role == Role::dark && rules.scale_dark;
        if (a.exposure && b.exposure) {
            match.exposure_gap = std::abs(*a.exposure - *b.exposure);
            if (same_exposure(*a.exposure, *b.exposure)) {
                ++match.confirmed;
            } else if (!scaled) {
                match.conflicts.push_back(remark(RemarkKind::other_exposure, *b.exposure));
            }
        } else if (scaled || role == Role::subtract) {
            match.conflicts.push_back(remark(b.exposure ? RemarkKind::frames_record_no_exposure
                                                        : RemarkKind::records_no_exposure));
        } else {
            match.doubts.push_back(remark(b.exposure ? RemarkKind::lights_record_no_exposure
                                                     : RemarkKind::records_no_exposure));
        }
    }
    if (target.temperature && master.temperature) {
        match.temperature_gap = std::abs(*target.temperature - *master.temperature);
        if (match.temperature_gap > temperature_tolerance) {
            Remark doubt = remark(RemarkKind::other_temperature, *master.temperature);
            doubt.other_value = *target.temperature;
            match.doubts.push_back(doubt);
        } else {
            ++match.confirmed;
        }
    }
    if (role == Role::flat) {
        if (same_text(text_of(a.filter), text_of(b.filter))) {
            ++match.confirmed;
        } else {
            match.conflicts.push_back(text_of(b.filter).empty()
                                          ? remark(RemarkKind::no_filter)
                                          : remark(RemarkKind::other_filter, text_of(b.filter)));
        }
        if (!rules.compare_night) {
            match.night_gap = 0;
        } else if (a.night && b.night) {
            match.night_gap = std::abs(a.night->days() - b.night->days());
            if (match.night_gap != 0) {
                match.doubts.push_back(remark(RemarkKind::other_night, b.night->text()));
            } else {
                ++match.confirmed;
            }
        } else {
            match.night_gap = std::numeric_limits<std::int64_t>::max() / 2;
            match.doubts.push_back(remark(RemarkKind::night_unknown));
        }
    }
    return match;
}

/// The kinds of master a role takes, in the order they are preferred.
std::vector<FrameKind> kinds_for(Role role) {
    switch (role) {
    case Role::subtract:
        return {FrameKind::dark, FrameKind::bias};
    case Role::dark:
        return {FrameKind::dark};
    case Role::flat:
        return {FrameKind::flat};
    case Role::bias:
        break;
    }
    return {FrameKind::bias};
}

/// Groups that give a master of the kind.
std::vector<std::size_t> master_groups(const std::vector<Group>& groups, FrameKind kind) {
    std::vector<std::size_t> found;
    for (std::size_t i = 0; i < groups.size(); ++i) {
        if (groups[i].kind == kind && groups[i].readable && !groups[i].frames.empty()) {
            found.push_back(i);
        }
    }
    return found;
}

/// The order of preference of masters that fit: what ranks first is best. Flats: the nearest
/// night first, the earlier on a tie. Others: the most values confirmed.
using Rank = std::tuple<std::int64_t, int, double, double, std::int64_t, std::string>;

Rank preference(const Match& match, const Group& master, Role role, const std::string& id) {
    const std::int64_t night_order =
        role == Role::flat && master.facts.night ? master.facts.night->days() : 0;
    return {role == Role::flat ? match.night_gap : std::int64_t{0},
            -match.confirmed,
            match.exposure_gap,
            match.temperature_gap,
            night_order,
            id};
}

Assignment choose(const std::vector<Group>& groups, const std::vector<Frame>& frames,
                  std::size_t target, Role role, const Rules& rules) {
    const Group& group = groups[target];
    Assignment assignment;
    assignment.role = role;
    for (const FrameKind kind : kinds_for(role)) {
        struct Ranked {
            Rank rank;
            std::size_t group;
            Match match;
        };
        std::vector<Ranked> fitting;
        for (const std::size_t index : master_groups(groups, kind)) {
            Match match = compare(group, groups[index], index, role, rules);
            if (match.conflicts.empty()) {
                const std::string id = master_id(groups[index], frames);
                fitting.push_back(
                    {preference(match, groups[index], role, id), index, std::move(match)});
            }
        }
        if (fitting.empty()) {
            continue;
        }
        std::sort(fitting.begin(), fitting.end(),
                  [](const Ranked& a, const Ranked& b) { return a.rank < b.rank; });
        const Ranked& best = fitting.front();
        assignment.master = master_id(groups[best.group], frames);
        assignment.remarks = best.match.doubts;
        if (role == Role::dark) {
            assignment.dark = dark_match(group, groups[best.group]);
        }
        if (fitting.size() > 1) {
            const auto equal = [](const auto& a, const auto& b) {
                return std::get<0>(a) == std::get<0>(b) && std::get<1>(a) == std::get<1>(b) &&
                       std::get<2>(a) == std::get<2>(b) && std::get<3>(a) == std::get<3>(b);
            };
            if (equal(best.rank, fitting[1].rank)) {
                Remark also = remark(RemarkKind::fits_as_well);
                also.group = fitting[1].group;
                assignment.remarks.push_back(also);
            }
        }
        assignment.fit = assignment.remarks.empty() ? Fit::fits : Fit::doubtful;
        const auto& theirs = groups[best.group].facts.exposure;
        if (role == Role::dark && rules.scale_dark && group.facts.exposure && theirs &&
            !same_exposure(*group.facts.exposure, *theirs)) {
            // Not a doubt: the user asked for scaling. Said in the remarks all the same.
            assignment.remarks.push_back(remark(RemarkKind::scaled_from, *theirs));
        }
        return assignment;
    }
    assignment.fit = Fit::missing;
    switch (role) {
    case Role::subtract:
        assignment.remarks.push_back(remark(RemarkKind::nothing_to_subtract));
        break;
    case Role::dark: {
        Remark none = remark(RemarkKind::no_dark);
        none.value = group.facts.exposure.value;
        assignment.remarks.push_back(none);
        Remark others = remark(RemarkKind::darks_of_other_exposures);
        for (const std::size_t index : master_groups(groups, FrameKind::dark)) {
            Rules scaled = rules;
            scaled.scale_dark = true;
            const auto& exposure = groups[index].facts.exposure;
            if (compare(group, groups[index], index, Role::dark, scaled).conflicts.empty() &&
                exposure) {
                // Exposures that read alike count once.
                const bool known =
                    std::any_of(others.values.begin(), others.values.end(), [&](double value) {
                        return number_text(value) == number_text(*exposure);
                    });
                if (!known) {
                    others.values.push_back(*exposure);
                }
            }
        }
        if (!others.values.empty() && !rules.scale_dark) {
            assignment.remarks.push_back(others);
        }
        break;
    }
    case Role::flat:
        assignment.remarks.push_back(remark(RemarkKind::no_flat, text_of(group.facts.filter)));
        break;
    case Role::bias:
        assignment.remarks.push_back(remark(RemarkKind::no_bias));
        break;
    }
    return assignment;
}

std::string seconds_text(double seconds) { return number_text(seconds) + " s"; }

std::string degrees_text(double degrees) {
    // One decimal, as temperatures are shown.
    const double rounded = std::round(degrees * 10.0) / 10.0;
    std::string text = number_text(rounded);
    if (text.find('.') == std::string::npos && text.find('e') == std::string::npos) {
        text += ".0";
    }
    return text + " °C";
}

std::string size_text(const FrameFacts& facts) {
    std::string text = std::to_string(facts.width) + " × " + std::to_string(facts.height);
    if (facts.channels > 1) {
        text += ", " + std::to_string(facts.channels) + " channels";
    }
    return text;
}

} // namespace

std::string_view role_identifier(Role role) noexcept {
    switch (role) {
    case Role::subtract:
        return "subtract";
    case Role::dark:
        return "dark";
    case Role::flat:
        return "flat";
    case Role::bias:
        break;
    }
    return "bias";
}

std::optional<Role> role_from_identifier(std::string_view identifier) {
    for (const Role role : {Role::subtract, Role::dark, Role::flat, Role::bias}) {
        if (role_identifier(role) == identifier) {
            return role;
        }
    }
    return std::nullopt;
}

std::vector<Role> roles_of(const Group& group) {
    if (!group.readable || group.master || !group.kind) {
        return {};
    }
    if (group.kind == FrameKind::flat) {
        return {Role::subtract};
    }
    if (group.kind == FrameKind::light) {
        return {Role::dark, Role::flat, Role::bias};
    }
    return {};
}

std::string master_id(const Group& group, const std::vector<Frame>& frames) {
    if (!group.readable || group.frames.empty() || !group.kind || group.kind == FrameKind::light) {
        return {};
    }
    if (group.master) {
        return "file:" + frames[group.frames.front()].path;
    }
    return "group:" + group.key;
}

bool DarkMatch::fits() const noexcept {
    return exposure == true && temperature != false && gain != false;
}

DarkMatch dark_match(const Group& lights, const Group& dark) {
    DarkMatch match;
    const FrameFacts& a = lights.facts;
    const FrameFacts& b = dark.facts;
    if (a.exposure && b.exposure) {
        match.exposure = same_exposure(*a.exposure, *b.exposure);
    }
    if (lights.temperature && dark.temperature) {
        match.temperature =
            std::abs(*lights.temperature - *dark.temperature) <= temperature_tolerance;
    }
    if (a.gain && b.gain) {
        match.gain = *a.gain == *b.gain;
    }
    return match;
}

namespace {

/// Whether lights need a bias beside their dark: for none (needed), for a dark without the bias
/// (needed_without_bias), for a dark scaled by the exposure time or optimised (needed), or for the
/// factor the automatic optimisation measures of a dark that fits, or for the calibration to tell
/// by the medians whether a master dark holds the bias (wanted: given where one fits).
enum class BiasNeed { none, wanted, needed, needed_without_bias };

BiasNeed bias_need(const Assignment& dark, const Rules& rules, const std::vector<Group>& groups,
                   const std::vector<Frame>& frames,
                   const std::map<std::string, std::size_t>& masters) {
    if (dark.master.empty()) {
        return BiasNeed::needed;
    }
    bool holds_bias = rules.dark_includes_bias;
    // Whether the calibration decides it by the medians of the dark and the bias.
    bool by_medians = false;
    if (const auto found = masters.find(dark.master);
        rules.detect_dark_bias && found != masters.end()) {
        const Group& group = groups[found->second];
        if (!group.master) {
            // A master the run makes of plain darks holds the bias.
            holds_bias = true;
        } else if (!group.frames.empty() && group.frames.front() < frames.size()) {
            const auto& facts = frames[group.frames.front()].facts;
            if (facts && facts->includes_bias) {
                holds_bias = *facts->includes_bias;
            } else {
                by_medians = true;
            }
        }
    }
    if (!holds_bias) {
        return BiasNeed::needed_without_bias;
    }
    if (rules.scale_dark) {
        return BiasNeed::needed;
    }
    switch (rules.dark_optimisation) {
    case DarkOptimisation::never:
        return by_medians ? BiasNeed::wanted : BiasNeed::none;
    case DarkOptimisation::always:
        return BiasNeed::needed;
    case DarkOptimisation::automatic:
        break;
    }
    return dark.dark && dark.dark->fits() ? BiasNeed::wanted : BiasNeed::needed;
}

} // namespace

std::vector<std::vector<Assignment>> assign_masters(const std::vector<Group>& groups,
                                                    const std::vector<Frame>& frames,
                                                    const Rules& rules, const Choices& choices) {
    return assign_masters_by_group(groups, frames, std::vector<Rules>(groups.size(), rules),
                                   choices);
}

std::vector<std::vector<Assignment>> assign_masters_by_group(const std::vector<Group>& groups,
                                                             const std::vector<Frame>& frames,
                                                             const std::vector<Rules>& all_rules,
                                                             const Choices& choices) {
    if (all_rules.size() != groups.size()) {
        throw std::invalid_argument("assign_masters_by_group needs the rules of every group");
    }
    std::vector<std::vector<Assignment>> all(groups.size());
    // Ids of the masters there are, and their groups.
    std::map<std::string, std::size_t> masters;
    for (std::size_t i = 0; i < groups.size(); ++i) {
        if (std::string id = master_id(groups[i], frames); !id.empty()) {
            masters.emplace(std::move(id), i);
        }
    }
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const Group& group = groups[i];
        const Rules& rules = all_rules[i];
        for (const Role role : roles_of(group)) {
            const auto choice = choices.find({group.key, role});
            if (choice != choices.end()) {
                Assignment chosen;
                chosen.role = role;
                chosen.chosen = true;
                if (choice->second.empty()) {
                    chosen.fit = Fit::unused;
                    all[i].push_back(chosen);
                    continue;
                }
                const auto found = masters.find(choice->second);
                const std::vector<FrameKind> kinds = kinds_for(role);
                if (found != masters.end() && groups[found->second].kind &&
                    std::find(kinds.begin(), kinds.end(), *groups[found->second].kind) !=
                        kinds.end()) {
                    const Match match =
                        compare(group, groups[found->second], found->second, role, rules);
                    chosen.master = choice->second;
                    chosen.remarks = match.conflicts;
                    chosen.remarks.insert(chosen.remarks.end(), match.doubts.begin(),
                                          match.doubts.end());
                    chosen.fit = chosen.remarks.empty() ? Fit::fits : Fit::doubtful;
                    if (role == Role::dark) {
                        chosen.dark = dark_match(group, groups[found->second]);
                    }
                    all[i].push_back(chosen);
                    continue;
                }
                Assignment automatic = choose(groups, frames, i, role, rules);
                automatic.remarks.insert(automatic.remarks.begin(),
                                         remark(RemarkKind::chosen_gone));
                if (automatic.fit == Fit::fits) {
                    automatic.fit = Fit::doubtful;
                }
                all[i].push_back(automatic);
                continue;
            }
            if (role == Role::bias) {
                const Assignment& dark = all[i].front();
                const BiasNeed need = bias_need(dark, rules, groups, frames, masters);
                Assignment bias;
                if (need != BiasNeed::none) {
                    bias = choose(groups, frames, i, role, rules);
                }
                if (need == BiasNeed::none ||
                    (need == BiasNeed::wanted && bias.fit == Fit::missing)) {
                    Assignment unused;
                    unused.role = role;
                    unused.fit = Fit::unused;
                    all[i].push_back(unused);
                    continue;
                }
                if (bias.fit == Fit::missing && !dark.master.empty()) {
                    bias.remarks = {remark(need == BiasNeed::needed_without_bias
                                               ? RemarkKind::dark_without_bias
                                               : RemarkKind::scaling_needs_bias)};
                }
                all[i].push_back(bias);
                continue;
            }
            all[i].push_back(choose(groups, frames, i, role, rules));
        }
    }
    return all;
}

std::vector<Offer> offered_masters(const std::vector<Group>& groups,
                                   const std::vector<Frame>& frames, std::size_t group, Role role,
                                   const Rules& rules) {
    std::vector<Offer> fitting;
    std::vector<Offer> others;
    for (const FrameKind kind : kinds_for(role)) {
        for (const std::size_t index : master_groups(groups, kind)) {
            Match match = compare(groups[group], groups[index], index, role, rules);
            Offer offer{master_id(groups[index], frames), std::move(match.conflicts)};
            (offer.conflicts.empty() ? fitting : others).push_back(std::move(offer));
        }
    }
    fitting.insert(fitting.end(), others.begin(), others.end());
    return fitting;
}

std::string remark_text(const Remark& remark, const std::vector<Group>& groups,
                        const std::vector<Frame>& frames) {
    const std::string value = remark.value ? number_text(*remark.value) : std::string();
    const auto group_text = [&]() {
        if (!remark.group || *remark.group >= groups.size()) {
            return std::string("another master");
        }
        const Group& group = groups[*remark.group];
        if (group.master) {
            return group_title(group, frames);
        }
        return "the master of " +
               std::string(group.kind ? frame_kind_identifier(*group.kind) : "unknown") +
               " frames " + group_title(group, frames);
    };
    switch (remark.kind) {
    case RemarkKind::other_size:
        return "another size (" +
               (remark.group && *remark.group < groups.size()
                    ? size_text(groups[*remark.group].facts)
                    : std::string("?")) +
               ")";
    case RemarkKind::other_binning:
        return "another binning (" + value + ")";
    case RemarkKind::other_gain:
        return "another gain (" + value + ")";
    case RemarkKind::other_offset:
        return "another offset (" + value + ")";
    case RemarkKind::other_readout_mode:
        return "another readout mode (" + remark.text + ")";
    case RemarkKind::other_exposure:
        return "another exposure (" + value + " s)";
    case RemarkKind::frames_record_no_exposure:
        return "the frames record no exposure time";
    case RemarkKind::records_no_exposure:
        return "records no exposure time";
    case RemarkKind::other_filter:
        return "another filter (" + remark.text + ")";
    case RemarkKind::no_filter:
        return "no filter";
    case RemarkKind::lights_record_no_exposure:
        return "the lights record no exposure time";
    case RemarkKind::other_temperature:
        return "another temperature (" + degrees_text(remark.value.value_or(0.0)) + " against " +
               degrees_text(remark.other_value.value_or(0.0)) + ")";
    case RemarkKind::other_night:
        return "from another night (" + remark.text + ")";
    case RemarkKind::night_unknown:
        return "the night cannot be compared";
    case RemarkKind::fits_as_well:
        return group_text() + " fits as well";
    case RemarkKind::scaled_from:
        return "scaled from " + seconds_text(remark.value.value_or(0.0));
    case RemarkKind::chosen_gone:
        return "the master chosen before is no longer in the list";
    case RemarkKind::nothing_to_subtract:
        return "no bias or dark fits: the flats are combined without subtracting one, so their "
               "master keeps the bias";
    case RemarkKind::no_dark:
        return remark.value ? "no dark of " + seconds_text(*remark.value) + " fits"
                            : std::string("no dark fits");
    case RemarkKind::darks_of_other_exposures: {
        std::string list;
        for (const double each : remark.values) {
            list += (list.empty() ? "" : ", ") + seconds_text(each);
        }
        return "there are darks of " + list +
               ": scale the dark, or add a dark of the lights' exposure";
    }
    case RemarkKind::no_flat:
        return remark.text.empty() ? std::string("no flat fits")
                                   : "no flat of filter " + remark.text + " fits";
    case RemarkKind::no_bias:
        return "no bias fits";
    case RemarkKind::scaling_needs_bias:
        return "scaling the dark needs a master bias, and none fits";
    case RemarkKind::dark_without_bias:
        break;
    }
    return "the dark holds no bias, and no master bias fits";
}

} // namespace starbench::preprocessing
