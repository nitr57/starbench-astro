// SPDX-License-Identifier: GPL-3.0-or-later

#include "calibration_check.h"

#include "file_io.h"
#include "master_assignment.h"

#include <starbench/calibration.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <array>
#include <exception>
#include <filesystem>
#include <utility>

namespace starbench::app::calibration {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(Calibration)
};

using preprocessing::FrameKind;
using preprocessing::Role;

/// A master of the set, as the check takes it.
struct Given {
    Master master;
    Role role;
    const std::optional<preprocessing::Frame>* frame;
};

bool same_size(const preprocessing::FrameHeader& a, const preprocessing::FrameHeader& b) {
    return a.width == b.width && a.height == b.height && a.channels == b.channels;
}

/// The master's word in the group's summary: "bias", "dark", "flat".
QString role_word(Role role) {
    switch (role) {
    case Role::dark:
        return Texts::tr("dark");
    case Role::flat:
        return Texts::tr("flat");
    case Role::subtract:
    case Role::bias:
        break;
    }
    return Texts::tr("bias");
}

/// The overscan of the options as the engine reads it; nothing for none or for text the form
/// refuses (it says so itself).
std::optional<Overscan> overscan_of(const ParameterSet& parameters) {
    try {
        return parse_overscan(parameters.text("overscan"));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

/// The header with the size the engine gives the frame once it has applied the overscan
/// correction (overscan_corrected_size); false where the overscan does not lie in the frame.
bool correct_size(preprocessing::FrameHeader& header, const std::optional<Overscan>& overscan) {
    if (!overscan) {
        return true;
    }
    const auto size = overscan_corrected_size(*overscan, header.width, header.height,
                                              header.format == FileFormat::raw);
    if (!size) {
        return false;
    }
    header.width = (*size)[0];
    header.height = (*size)[1];
    return true;
}

/// The CFA pattern of the frame once the engine has applied the overscan correction to it
/// (overscan_corrected_pattern): shifted where the frame is cut out.
QString corrected_pattern(const preprocessing::FrameHeader& header,
                          const std::optional<Overscan>& overscan) {
    if (!overscan || header.cfa_pattern.isEmpty()) {
        return header.cfa_pattern;
    }
    const auto pattern = parse_cfa_pattern(header.cfa_pattern.toStdString());
    if (!pattern) {
        return header.cfa_pattern;
    }
    return QString::fromStdString(overscan_corrected_pattern(*overscan, header.width, header.height,
                                                             *pattern,
                                                             header.format == FileFormat::raw)
                                      .text());
}

/// A master's name in the lines: "master bias".
QString master_word(Master master) {
    switch (master) {
    case Master::dark:
        return Texts::tr("master dark");
    case Master::flat:
        return Texts::tr("master flat");
    case Master::flat_dark:
        return Texts::tr("master flat-dark");
    case Master::bias:
    case Master::defect_map:
    case Master::defect_list:
        break;
    }
    return Texts::tr("master bias");
}

/// What does not fit, and the way out.
QString fit_line(Role role, const QStringList& reasons, bool scaled) {
    const QString why = reasons.join(QStringLiteral("; "));
    switch (role) {
    case Role::dark:
        return scaled ? Texts::tr("Master dark: %1. Choose a dark that fits.").arg(why)
                      : Texts::tr("Master dark: %1. Choose a dark that fits, or scale the dark by "
                                  "dark time.")
                            .arg(why);
    case Role::flat:
        return Texts::tr("Master flat: %1. Choose a flat that fits, or open the group in "
                         "Preprocessing, which gives each group its own.")
            .arg(why);
    case Role::subtract:
    case Role::bias:
        break;
    }
    return Texts::tr("Master bias: %1. Choose a bias that fits.").arg(why);
}

} // namespace

bool dark_taken_with_bias(const ParameterSet& parameters,
                          const std::optional<preprocessing::Frame>& dark) {
    const std::string& choice = parameters.choice("dark_includes_bias");
    if (choice != "automatic") {
        return choice != "no";
    }
    if (dark && dark->header && dark->header->includes_bias) {
        return *dark->header->includes_bias;
    }
    return true;
}

std::optional<Master> dropped_master(const preprocessing::FrameHeader& header) {
    if (!header.says_master()) {
        return std::nullopt;
    }
    // IMAGETYP, else the folder names, else the file name (preprocessing::frame_header); a
    // header made otherwise by its IMAGETYP alone.
    const auto kind = header.recognised_kind
                          ? header.recognised_kind
                          : preprocessing::kind_from_image_type(header.image_type);
    if (!kind) {
        return std::nullopt;
    }
    switch (*kind) {
    case FrameKind::bias:
        return Master::bias;
    case FrameKind::flat:
        return Master::flat;
    case FrameKind::dark:
        // Preprocessing counts a flat-dark as a dark; here it has a field of its own.
        return header.flat_dark || ::starbench::preprocessing::image_type_names_flat_dark(
                                       header.image_type.toStdString())
                   ? Master::flat_dark
                   : Master::dark;
    case FrameKind::light:
        break;
    }
    return std::nullopt;
}

Check check_lights(const std::vector<Light>& lights, const MasterFrames& masters,
                   const ParameterSet& parameters, const QString& output_folder,
                   const QString& suffix, const QSet<QString>& existing) {
    Check check;
    std::vector<preprocessing::Frame> frames;
    std::vector<std::size_t> light_of;
    LightGroup unread{QStringLiteral("unread:"),
                      Texts::tr("Reading the headers..."),
                      {},
                      GroupState::unread,
                      {},
                      {}};
    for (std::size_t i = 0; i < lights.size(); ++i) {
        if (!lights[i].frame) {
            unread.lights.push_back(i);
            continue;
        }
        frames.push_back(*lights[i].frame);
        frames.back().kind = FrameKind::light;
        light_of.push_back(i);
    }
    const std::size_t light_frames = frames.size();
    const std::optional<Overscan> overscan = overscan_of(parameters);

    // The masters among the frames, each a group of its own.
    const std::array<Given, 3> given{{{Master::dark, Role::dark, &masters.dark},
                                      {Master::flat, Role::flat, &masters.flat},
                                      {Master::bias, Role::bias, &masters.bias}}};
    std::map<Role, std::size_t> master_frame;
    for (const Given& each : given) {
        if (*each.frame && (*each.frame)->header) {
            preprocessing::Frame frame = **each.frame;
            frame.kind = each.role == Role::dark   ? FrameKind::dark
                         : each.role == Role::flat ? FrameKind::flat
                                                   : FrameKind::bias;
            frame.master_choice = true;
            master_frame[each.role] = frames.size();
            frames.push_back(std::move(frame));
        }
    }
    // The masters between them, as the engine loads them: each corrected for the overscan, all
    // of the size of the first.
    {
        const std::array<std::pair<Master, const std::optional<preprocessing::Frame>*>, 4> loaded{
            {{Master::bias, &masters.bias},
             {Master::dark, &masters.dark},
             {Master::flat, &masters.flat},
             {Master::flat_dark, &masters.flat_dark}}};
        std::optional<std::pair<Master, preprocessing::FrameHeader>> first;
        for (const auto& [master, frame] : loaded) {
            if (!*frame || !(*frame)->header) {
                continue;
            }
            preprocessing::FrameHeader header = *(*frame)->header;
            if (!correct_size(header, overscan)) {
                check.problems << Texts::tr("The overscan does not lie in the %1, of %2 pixels.")
                                      .arg(master_word(master), preprocessing::size_text(header));
                continue;
            }
            if (!first) {
                first.emplace(master, header);
            } else if (!same_size(header, first->second)) {
                check.problems << Texts::tr("The %1 is %2, the %3 %4: the masters must have one "
                                            "size.")
                                      .arg(master_word(master), preprocessing::size_text(header),
                                           master_word(first->first),
                                           preprocessing::size_text(first->second));
            }
        }
    }

    const std::vector<preprocessing::Group> groups = preprocessing::group_frames(frames);
    std::map<Role, QString> ids;
    std::map<Role, std::size_t> master_groups;
    for (std::size_t g = 0; g < groups.size(); ++g) {
        for (const auto& [role, index] : master_frame) {
            const auto& members = groups[g].frames;
            if (std::find(members.begin(), members.end(), index) != members.end()) {
                ids[role] = preprocessing::master_id(groups[g], frames);
                master_groups[role] = g;
            }
        }
    }
    const bool with_bias = dark_taken_with_bias(parameters, masters.dark);
    const std::string& optimisation = parameters.choice("dark_optimisation");
    const bool by_time = optimisation == "never" && parameters.boolean("scale_dark");
    const bool given_bias = master_frame.count(Role::bias) > 0 || masters.bias.has_value();
    // Automatic optimises a dark that does not fit, so it is as scalable as Always.
    const bool scaled = by_time || (optimisation != "never" && (!with_bias || given_bias));
    // Scaled by dark time, the engine scales by the time dark_scaling_time reads from each
    // header (not from the file name); a dark without one above 0 fails every light.
    const bool dark_scaled_by_time = by_time && master_frame.count(Role::dark) > 0;
    if (dark_scaled_by_time) {
        const auto& time = frames[master_frame.at(Role::dark)].header->dark_time;
        if (!time || !(*time > 0.0)) {
            check.problems << Texts::tr("The master dark records no exposure time above 0 to "
                                        "scale it by (DARKTIME, else DIT, else EXPTIME or "
                                        "EXPOSURE where no TEXPTIME is given). Turn Scale by "
                                        "dark time off, or choose a dark that records one.");
        }
    }

    // The groups as the masters are compared with them: of the size the overscan correction
    // gives; scaled by dark time, the exposures are the engine's matter (above and below), not
    // Preprocessing's.
    std::vector<preprocessing::Group> compared = groups;
    std::vector<char> fits_in(compared.size(), 1);
    for (std::size_t g = 0; g < compared.size(); ++g) {
        preprocessing::Group& group = compared[g];
        if (!group.readable) {
            continue;
        }
        fits_in[g] = correct_size(group.header, overscan) ? 1 : 0;
        if (dark_scaled_by_time &&
            (group.kind == FrameKind::light || group.kind == FrameKind::dark)) {
            group.header.exposure = 0.0;
        }
    }
    preprocessing::Rules rules;
    rules.scale_dark = scaled;
    rules.dark_includes_bias = with_bias;
    // One master flat for every group: its night is no reason for doubt.
    rules.compare_night = false;
    preprocessing::Choices choices;
    for (const preprocessing::Group& group : compared) {
        if (group.kind != FrameKind::light || !group.readable) {
            continue;
        }
        for (const Role role : {Role::dark, Role::flat, Role::bias}) {
            const auto id = ids.find(role);
            choices[{group.key, role}] = id != ids.end() ? id->second : QString();
        }
    }
    const auto assignments = preprocessing::assign_masters(compared, frames, rules, choices);

    for (std::size_t g = 0; g < groups.size(); ++g) {
        const preprocessing::Group& group = groups[g];
        if (group.kind != FrameKind::light) {
            continue;
        }
        LightGroup light_group;
        light_group.key = group.key;
        for (const std::size_t frame : group.frames) {
            if (frame < light_frames) {
                light_group.lights.push_back(light_of[frame]);
            }
        }
        std::sort(light_group.lights.begin(), light_group.lights.end());
        if (light_group.lights.empty()) {
            continue;
        }
        if (!group.readable) {
            light_group.key = QStringLiteral("unreadable:");
            light_group.title = preprocessing::group_title(group, frames);
            light_group.state = GroupState::unread;
            const preprocessing::Frame& first = frames[group.frames.front()];
            light_group.lines << Texts::tr("The header cannot be read: %1").arg(first.problem);
            check.groups.push_back(std::move(light_group));
            continue;
        }
        light_group.title = preprocessing::group_title(group, frames);
        const auto leave_out = [&](const QString& line) {
            light_group.state = GroupState::left_out;
            light_group.lines << line;
            check.left_out.insert(check.left_out.end(), light_group.lights.begin(),
                                  light_group.lights.end());
            check.groups.push_back(std::move(light_group));
        };
        // Another size, after the overscan correction: the engine would fail each light.
        if (fits_in[g] == 0) {
            check.outside.insert(check.outside.end(), light_group.lights.begin(),
                                 light_group.lights.end());
            leave_out(Texts::tr("Left out: the overscan does not lie in its %1 pixels. Remove "
                                "the group, or correct the overscan.")
                          .arg(preprocessing::size_text(group.header)));
            continue;
        }
        const preprocessing::FrameHeader& size = compared[g].header;
        QStringList sizes;
        for (const auto& [role, master] : master_groups) {
            const preprocessing::FrameHeader& theirs = compared[master].header;
            if (fits_in[master] != 0 && !same_size(size, theirs)) {
                sizes << Texts::tr("the master %1 %2")
                             .arg(role_word(role), preprocessing::size_text(theirs));
            }
        }
        if (!sizes.isEmpty()) {
            leave_out((overscan ? Texts::tr("Left out: %1 pixels after the overscan correction, "
                                            "but %2. Remove the group, or choose masters of its "
                                            "size.")
                                : Texts::tr("Left out: %1 pixels, but %2. Remove the group, or "
                                            "choose masters of its size."))
                          .arg(preprocessing::size_text(size), sizes.join(QStringLiteral(", "))));
            continue;
        }
        // Scaled by dark time: a light without a time to scale by would fail.
        std::vector<std::size_t> untimed;
        if (dark_scaled_by_time) {
            for (const std::size_t light : light_group.lights) {
                const auto& header = lights[light].frame->header;
                if (!header || !header->dark_time) {
                    untimed.push_back(light);
                }
            }
        }
        if (!untimed.empty()) {
            const QString line = Texts::tr("Left out: %n light(s) without an exposure time to "
                                           "scale the dark by (DARKTIME, else DIT, else EXPTIME or "
                                           "EXPOSURE where no TEXPTIME is given). Turn Scale by "
                                           "dark time off, or remove them.",
                                           nullptr, static_cast<int>(untimed.size()));
            check.untimed.insert(check.untimed.end(), untimed.begin(), untimed.end());
            if (untimed.size() == light_group.lights.size()) {
                leave_out(line);
                continue;
            }
            light_group.lines << line;
            check.left_out.insert(check.left_out.end(), untimed.begin(), untimed.end());
        }
        QStringList doubts;
        for (const preprocessing::Assignment& assignment : assignments[g]) {
            if (assignment.master.isEmpty()) {
                continue;
            }
            const auto master = master_groups.find(assignment.role);
            if (master == master_groups.end()) {
                continue;
            }
            QStringList conflicts;
            for (const preprocessing::Offer& offer :
                 preprocessing::offered_masters(compared, frames, g, assignment.role, rules)) {
                if (offer.master == assignment.master) {
                    conflicts = offer.conflicts;
                }
            }
            QStringList reasons = conflicts;
            for (const QString& remark : assignment.remarks) {
                if (!reasons.contains(remark)) {
                    reasons << remark;
                }
            }
            // The CFA pattern, as the engine compares it: that of each light, whatever the order,
            // each after its own overscan correction.
            const QString theirs = corrected_pattern(groups[master->second].header, overscan);
            if (!theirs.isEmpty()) {
                QStringList patterns;
                int differing = 0;
                for (const std::size_t light : light_group.lights) {
                    const auto& header = lights[light].frame->header;
                    const QString pattern =
                        header ? corrected_pattern(*header, overscan) : QString();
                    if (!pattern.isEmpty() && pattern != theirs) {
                        ++differing;
                        if (!patterns.contains(pattern)) {
                            patterns << pattern;
                        }
                    }
                }
                if (differing == static_cast<int>(light_group.lights.size())) {
                    reasons << Texts::tr("another CFA pattern (%1 against %2)")
                                   .arg(theirs, patterns.join(QStringLiteral(", ")));
                } else if (differing > 0) {
                    reasons << Texts::tr("another CFA pattern than %n light(s) of the group (%1 "
                                         "against %2)",
                                         nullptr, differing)
                                   .arg(theirs, patterns.join(QStringLiteral(", ")));
                }
            }
            if (reasons.isEmpty()) {
                light_group.fitting << role_word(assignment.role);
            } else {
                doubts << fit_line(assignment.role, reasons, scaled);
            }
        }
        light_group.lines << doubts;
        light_group.state = doubts.isEmpty() ? GroupState::fits : GroupState::doubtful;
        const std::size_t calibrated = light_group.lights.size() - untimed.size();
        if (light_group.state == GroupState::doubtful) {
            check.doubtful += calibrated;
            check.doubtful_groups << light_group.title;
        } else {
            check.fitting += calibrated;
        }
        check.groups.push_back(std::move(light_group));
    }
    if (!unread.lights.empty()) {
        check.groups.push_back(std::move(unread));
    }
    std::sort(check.left_out.begin(), check.left_out.end());
    std::sort(check.untimed.begin(), check.untimed.end());
    std::sort(check.outside.begin(), check.outside.end());

    // The results: alike names, those in the output folder already, and none over a light of
    // the list (also one left out of the run).
    const QString folder = output_folder.trimmed();
    if (!folder.isEmpty()) {
        CalibrationOutput output = engine_output(parameters, folder, suffix);
        std::map<QString, std::size_t> listed;
        for (std::size_t i = 0; i < lights.size(); ++i) {
            listed.emplace(QDir::cleanPath(lights[i].path), i);
        }
        std::map<QString, std::vector<std::size_t>> by_name;
        for (std::size_t i = 0; i < lights.size(); ++i) {
            if (std::binary_search(check.left_out.begin(), check.left_out.end(), i)) {
                continue;
            }
            const std::filesystem::path result =
                calibration_result_path(to_path(lights[i].path), output);
            const QString name = QString::fromStdU16String(result.filename().u16string());
            by_name[name].push_back(i);
            if (existing.contains(name)) {
                check.existing.push_back(i);
            }
            const auto over = listed.find(QDir::cleanPath(
                QFileInfo(QString::fromStdU16String(result.u16string())).absoluteFilePath()));
            if (over != listed.end()) {
                check.overwrites.emplace_back(i, over->second);
            }
        }
        for (auto& [name, writers] : by_name) {
            if (writers.size() > 1) {
                check.duplicates[name] = std::move(writers);
            }
        }
    }
    return check;
}

QString master_facts(Master master, const preprocessing::Frame& frame) {
    if (!frame.header) {
        return frame.problem.isEmpty() ? Texts::tr("Reading the header...")
                                       : Texts::tr("Cannot be read: %1").arg(frame.problem);
    }
    const preprocessing::FrameHeader& header = *frame.header;
    QStringList parts;
    const bool exposed = master == Master::dark || master == Master::flat_dark;
    if (master == Master::flat) {
        parts << (header.filter.isEmpty() ? Texts::tr("no filter") : header.filter);
        if (header.night) {
            parts << preprocessing::night_text(*header.night);
        }
    }
    if (exposed && header.exposure) {
        parts << preprocessing::exposure_text(*header.exposure);
    }
    if (exposed && header.temperature) {
        parts << preprocessing::temperature_text(*header.temperature);
    }
    if (master != Master::flat && header.gain) {
        parts << Texts::tr("gain %1").arg(preprocessing::number_text(*header.gain));
    }
    if (master == Master::bias || master == Master::flat_dark) {
        parts << preprocessing::size_text(header);
    }
    if (header.combined && *header.combined > 1.0) {
        parts << Texts::tr("%n frame(s)", nullptr, static_cast<int>(*header.combined));
    }
    if (header.includes_bias && !*header.includes_bias) {
        parts << (master == Master::flat ? Texts::tr("bias subtracted") : Texts::tr("no bias"));
    }
    if (!header.cfa_pattern.isEmpty()) {
        parts << header.cfa_pattern;
    }
    return parts.join(QStringLiteral(" · "));
}

} // namespace starbench::app::calibration
