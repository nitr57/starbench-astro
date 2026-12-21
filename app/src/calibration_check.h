// SPDX-License-Identifier: GPL-3.0-or-later

// What the calibration window (calibration_window.h) checks before a run, without widgets: the
// lights in groups by what the Preprocessing window groups frames by (preprocessing_frames.h:
// filter, exposure, night, and binning, gain, offset, readout mode and size where they set
// groups apart), and for each group whether the one set of masters fits it, by the rules the
// Preprocessing plan assigns masters by (master_assignment.h: size, binning, gain, offset and
// readout mode; the dark's exposure unless the dark is scaled; the flat's filter; temperature
// beyond 1 degree as a doubt; not the flat's night), with the CFA pattern of each light compared
// as the engine compares it (the same pattern, where both record one). No tolerance of its own.
//
// Where the engine would fail a light, the check leaves it out of the run and says so: a group
// whose size differs from a master's, both taken after the overscan correction the engine applies
// to each (overscan_corrected_size, starbench/calibration.h), and, when the dark is scaled by dark
// time, a light without the time the engine scales by (dark_scaling_time; not the file name).
// What would fail every light keeps the run from starting: masters of different sizes, and a
// dark without a dark time above 0. Other differences are doubts: the lights are calibrated, and
// the engine warns about each. Each group that does not fit says so in lines that name the way
// out. The check also says which results exist in the output folder already, and keeps the run
// from starting where lights would write results of the same name or a result would be written
// over a light of the list, also one left out of the run.

#pragma once

#include "calibration_options.h"
#include "preprocessing_frames.h"

#include <starbench/process_declaration.h>

#include <QSet>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <map>
#include <optional>
#include <vector>

namespace starbench::app::calibration {

/// A light of the window: its path and, once read, its header (preprocessing::read_frame).
struct Light {
    QString path;
    /// Nothing until the header has been read.
    std::optional<preprocessing::Frame> frame;
};

/// How a group of lights stands with the masters.
enum class GroupState {
    /// Every master given fits.
    fits,
    /// A master fits with a doubt, or does not agree in a setting: calibrated with warnings.
    doubtful,
    /// Of another size than a master: left out of the run.
    left_out,
    /// Headers not read yet, or that cannot be read.
    unread,
};

/// A group of lights and how the masters fit it.
struct LightGroup {
    /// Stable while the lights and their headers stay: preprocessing::Group::key, or "unread:"
    /// and "unreadable:" for lights without a header.
    QString key;
    /// "L · 300 s · 2026-11-13", as Preprocessing names its groups.
    QString title;
    /// Indices into the lights, in their order.
    std::vector<std::size_t> lights;
    GroupState state = GroupState::fits;
    /// The masters that fit, in words: "bias", "dark", "flat".
    QStringList fitting;
    /// What does not fit and the way out, a sentence each.
    QStringList lines;
};

/// The facts the check needs about the masters: the frame read from each file given; nothing for
/// a master not given or not read yet.
struct MasterFrames {
    std::optional<preprocessing::Frame> bias;
    std::optional<preprocessing::Frame> dark;
    std::optional<preprocessing::Frame> flat;
    std::optional<preprocessing::Frame> flat_dark;
};

/// What the check found.
struct Check {
    std::vector<LightGroup> groups;
    /// Indices of the lights the run leaves out, in order.
    std::vector<std::size_t> left_out;
    /// The number of lights in groups with doubts, and in groups that fit.
    std::size_t doubtful = 0;
    std::size_t fitting = 0;
    /// Results named alike: the file name and the lights that would write it.
    std::map<QString, std::vector<std::size_t>> duplicates;
    /// The lights whose result exists in the output folder already.
    std::vector<std::size_t> existing;
    /// Lights whose result would be written over a light of the list (also one left out): the
    /// light, and the light of the list it would replace. A problem of a run that writes it.
    std::vector<std::pair<std::size_t, std::size_t>> overwrites;
    /// Among left_out, the lights left out for want of a time to scale the dark by, and those in
    /// which the overscan does not lie; the others there are of another size than the masters.
    std::vector<std::size_t> untimed;
    std::vector<std::size_t> outside;
    /// The titles of the groups with doubts.
    QStringList doubtful_groups;
    /// Problems of the masters between them, such as a flat-dark of another size than the flat,
    /// which keep every run from starting.
    QStringList problems;
};

/// Whether the dark is taken to contain the bias: the choice, or for Automatic what the dark's
/// header says, else yes (the engine may decide otherwise from the medians when it runs).
[[nodiscard]] bool dark_taken_with_bias(const ParameterSet& parameters,
                                        const std::optional<preprocessing::Frame>& dark);

/// Checks the lights with the masters and the options, and which results exist: existing holds
/// the names of the files in the output folder, as listed.
[[nodiscard]] Check check_lights(const std::vector<Light>& lights, const MasterFrames& masters,
                                 const ParameterSet& parameters, const QString& output_folder,
                                 const QString& suffix, const QSet<QString>& existing);

/// The master a file dropped among the lights is, by its header: one that says it is a master
/// (preprocessing::FrameHeader::says_master) of the kind its IMAGETYP names, else its folder
/// names or its file name (FrameHeader::recognised_kind), a flat-dark where that names a dark of
/// flats ("Master Flat Dark", a folder "flatdarks", which Preprocessing counts as a dark); nothing
/// for a light or a file whose kind is not recognised.
[[nodiscard]] std::optional<Master> dropped_master(const preprocessing::FrameHeader& header);

/// The facts of a master for the line below its field, such as "300 s · -10.0 °C · gain 100 ·
/// contains the bias"; the file's problem where it cannot be read.
[[nodiscard]] QString master_facts(Master master, const preprocessing::Frame& frame);

} // namespace starbench::app::calibration
