// SPDX-License-Identifier: GPL-3.0-or-later

#include "master_assignment.h"

#include <QCoreApplication>
#include <QFileInfo>

namespace starbench::app::preprocessing {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(Preprocessing)
};

namespace engine = ::starbench::preprocessing;

/// A master for remarks: the file name of a file, or what the master is made from.
QString plain_label(const Group& group, const std::vector<Frame>& frames) {
    if (group.master) {
        return QFileInfo(frames[group.frames.front()].path).fileName();
    }
    return Texts::tr("the master of %1 %2")
        .arg(kind_name(group.kind).toLower(), group_title(group, frames));
}

QStringList remark_texts(const std::vector<engine::Remark>& remarks,
                         const std::vector<Group>& groups, const std::vector<Frame>& frames) {
    RemarkSubjects subjects;
    subjects.size = [&groups](std::size_t group) {
        return group < groups.size() ? size_text(groups[group].header) : QString();
    };
    subjects.master = [&groups, &frames](std::size_t group) {
        return group < groups.size() ? plain_label(groups[group], frames) : QString();
    };
    QStringList texts;
    for (const engine::Remark& remark : remarks) {
        texts << remark_text(remark, subjects);
    }
    return texts;
}

engine::Role engine_role(Role role) {
    switch (role) {
    case Role::subtract:
        return engine::Role::subtract;
    case Role::dark:
        return engine::Role::dark;
    case Role::flat:
        return engine::Role::flat;
    case Role::bias:
        break;
    }
    return engine::Role::bias;
}

Role role_of(engine::Role role) {
    switch (role) {
    case engine::Role::subtract:
        return Role::subtract;
    case engine::Role::dark:
        return Role::dark;
    case engine::Role::flat:
        return Role::flat;
    case engine::Role::bias:
        break;
    }
    return Role::bias;
}

Fit fit_of(engine::Fit fit) {
    switch (fit) {
    case engine::Fit::fits:
        return Fit::fits;
    case engine::Fit::doubtful:
        return Fit::doubtful;
    case engine::Fit::missing:
        return Fit::missing;
    case engine::Fit::unused:
        break;
    }
    return Fit::unused;
}

/// The group as the engine takes it for its roles and master: without its header.
engine::Group outline(const Group& group) {
    engine::Group converted;
    converted.key = group.key.toStdString();
    converted.kind = engine_kind(group.kind);
    converted.master = group.master;
    converted.readable = group.readable;
    converted.frames = group.frames;
    return converted;
}

engine::Rules engine_rules(const Rules& rules) {
    return {rules.scale_dark, rules.dark_includes_bias, rules.compare_night};
}

} // namespace

QString remark_text(const engine::Remark& remark, const RemarkSubjects& subjects) {
    const QString value = number_text(remark.value.value_or(0.0));
    const QString text = QString::fromStdString(remark.text);
    switch (remark.kind) {
    case engine::RemarkKind::other_size:
        return Texts::tr("another size (%1)")
            .arg(remark.group && subjects.size ? subjects.size(*remark.group) : QString());
    case engine::RemarkKind::other_binning:
        return Texts::tr("another binning (%1)").arg(value);
    case engine::RemarkKind::other_gain:
        return Texts::tr("another gain (%1)").arg(value);
    case engine::RemarkKind::other_offset:
        return Texts::tr("another offset (%1)").arg(value);
    case engine::RemarkKind::other_readout_mode:
        return Texts::tr("another readout mode (%1)").arg(text);
    case engine::RemarkKind::other_exposure:
        return Texts::tr("another exposure (%1)").arg(exposure_text(remark.value.value_or(0.0)));
    case engine::RemarkKind::frames_record_no_exposure:
        return Texts::tr("the frames record no exposure time");
    case engine::RemarkKind::records_no_exposure:
        return Texts::tr("records no exposure time");
    case engine::RemarkKind::other_filter:
        return Texts::tr("another filter (%1)").arg(text);
    case engine::RemarkKind::no_filter:
        return Texts::tr("no filter");
    case engine::RemarkKind::lights_record_no_exposure:
        return Texts::tr("the lights record no exposure time");
    case engine::RemarkKind::other_temperature:
        return Texts::tr("another temperature (%1 against %2)")
            .arg(temperature_text(remark.value.value_or(0.0)),
                 temperature_text(remark.other_value.value_or(0.0)));
    case engine::RemarkKind::other_night:
        return Texts::tr("from another night (%1)").arg(text);
    case engine::RemarkKind::night_unknown:
        return Texts::tr("the night cannot be compared");
    case engine::RemarkKind::fits_as_well:
        return Texts::tr("%1 fits as well")
            .arg(remark.group && subjects.master ? subjects.master(*remark.group)
                                                 : Texts::tr("another master"));
    case engine::RemarkKind::scaled_from:
        return Texts::tr("scaled from %1").arg(exposure_text(remark.value.value_or(0.0)));
    case engine::RemarkKind::chosen_gone:
        return Texts::tr("the master chosen before is no longer in the list");
    case engine::RemarkKind::nothing_to_subtract:
        return Texts::tr("no bias or dark fits: the flats are combined without "
                         "subtracting one, so their master keeps the bias");
    case engine::RemarkKind::no_dark:
        return remark.value ? Texts::tr("no dark of %1 fits").arg(exposure_text(*remark.value))
                            : Texts::tr("no dark fits");
    case engine::RemarkKind::darks_of_other_exposures: {
        QStringList others;
        for (const double each : remark.values) {
            others << exposure_text(each);
        }
        return Texts::tr("there are darks of %1: switch on Scale by dark time, or "
                         "add a dark of the lights' exposure")
            .arg(others.join(QStringLiteral(", ")));
    }
    case engine::RemarkKind::no_flat:
        return text.isEmpty() ? Texts::tr("no flat fits")
                              : Texts::tr("no flat of filter %1 fits").arg(text);
    case engine::RemarkKind::no_bias:
        return Texts::tr("no bias fits");
    case engine::RemarkKind::scaling_needs_bias:
        return Texts::tr("scaling the dark needs a master bias, and none fits");
    case engine::RemarkKind::dark_without_bias:
        break;
    }
    return Texts::tr("the dark holds no bias, and no master bias fits");
}

std::vector<Role> roles_of(const Group& group) {
    std::vector<Role> roles;
    for (const engine::Role role : engine::roles_of(outline(group))) {
        roles.push_back(role_of(role));
    }
    return roles;
}

QString master_id(const Group& group, const std::vector<Frame>& frames) {
    if (group.frames.empty()) {
        return {};
    }
    // The engine reads the path of the group's first frame only.
    engine::Group one = outline(group);
    one.frames = {0};
    engine::Frame first;
    first.path = frames[group.frames.front()].path.toStdString();
    return QString::fromStdString(engine::master_id(one, {first}));
}

std::vector<std::vector<Assignment>> assign_masters(const std::vector<Group>& groups,
                                                    const std::vector<Frame>& frames,
                                                    const Rules& rules, const Choices& choices) {
    engine::Choices engine_choices;
    for (const auto& [key, master] : choices) {
        engine_choices[{key.first.toStdString(), engine_role(key.second)}] = master.toStdString();
    }
    const auto found = engine::assign_masters(engine_groups(groups), engine_frames(frames, false),
                                              engine_rules(rules), engine_choices);
    std::vector<std::vector<Assignment>> all(found.size());
    for (std::size_t g = 0; g < found.size(); ++g) {
        for (const engine::Assignment& each : found[g]) {
            Assignment assignment;
            assignment.role = role_of(each.role);
            assignment.master = QString::fromStdString(each.master);
            assignment.fit = fit_of(each.fit);
            assignment.chosen = each.chosen;
            assignment.remarks = remark_texts(each.remarks, groups, frames);
            assignment.dark = each.dark;
            all[g].push_back(std::move(assignment));
        }
    }
    return all;
}

std::vector<Offer> offered_masters(const std::vector<Group>& groups,
                                   const std::vector<Frame>& frames, std::size_t group, Role role,
                                   const Rules& rules) {
    std::vector<Offer> offers;
    for (const engine::Offer& each :
         engine::offered_masters(engine_groups(groups), engine_frames(frames, false), group,
                                 engine_role(role), engine_rules(rules))) {
        offers.push_back(
            {QString::fromStdString(each.master), remark_texts(each.conflicts, groups, frames)});
    }
    return offers;
}

} // namespace starbench::app::preprocessing
