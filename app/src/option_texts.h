// SPDX-License-Identifier: GPL-3.0-or-later

// The options of a window's form as texts by parameter, in the form of ParameterSet::to_text:
// how the windows of the commands that work on frame files keep their options in the program's
// settings, and how a process icon of such a command holds them (command_icons.h).

#pragma once

#include <starbench/process.h>

#include <QString>
#include <QStringList>

#include <map>

namespace starbench::app::preprocessing {

/// Adds every parameter of the set to options as text, by its identifier.
void add_option_texts(const ParameterSet& set, std::map<QString, QString>& options);

/// Sets the parameters of the set that options holds; returns "<identifier>: <problem>" for each
/// value the declaration refuses, which keeps its value.
QStringList apply_option_texts(const std::map<QString, QString>& options, ParameterSet& set);

} // namespace starbench::app::preprocessing
