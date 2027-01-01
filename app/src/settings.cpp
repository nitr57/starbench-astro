// SPDX-License-Identifier: GPL-3.0-or-later

#include "settings.h"

#include "file_io.h"

#include <starbench/document.h>

#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <QVariant>

#include <algorithm>
#include <utility>

namespace starbench::app {

namespace {

const QString use_folder_key = QStringLiteral("history/use_folder");
const QString folder_key = QStringLiteral("history/folder");
const QString memory_key = QStringLiteral("history/memory_budget");
const QString disk_key = QStringLiteral("history/disk_budget");
const QString theme_setting_key = QStringLiteral("appearance/theme");
const QString accent_key = QStringLiteral("appearance/accent");
const QString background_key = QStringLiteral("appearance/workspace_background");
const QString start_picture_key = QStringLiteral("appearance/start_picture");
const QString notify_long_steps_key = QStringLiteral("appearance/notify_long_steps");
const QString scale_data_numbers_key = QStringLiteral("files/scale_data_numbers");
const QString keep_process_icons_key = QStringLiteral("workspace/keep_process_icons");
// What earlier versions kept and no version reads any more: the settings each process window
// had the last time, per process below the first key, and the switch for opening with them.
const QString former_last_settings_key = QStringLiteral("process_windows/last_settings");
const QString former_last_settings_switch_key =
    QStringLiteral("process_windows/open_with_last_settings");
const QString render_cache_key = QStringLiteral("memory/render_cache_budget");
const QString preview_resolution_key = QStringLiteral("preview/resolution");
const QString preview_on_opening_key = QStringLiteral("preview/on_opening");
const QString language_setting_key = QStringLiteral("appearance/language");

} // namespace

std::size_t automatic_render_cache_budget(std::size_t physical_memory) noexcept {
    return std::max(physical_memory / 4, Document::default_render_cache_limit);
}

Settings::Settings(QSettings& store, QString default_history_folder,
                   std::optional<std::optional<QString>> folder_of_this_run, HistoryStorage storage,
                   QObject* parent)
    : QObject(parent), store_(store), default_history_folder_(std::move(default_history_folder)),
      storage_(std::move(storage)), folder_of_this_run_(std::move(folder_of_this_run)),
      physical_memory_(starbench::physical_memory()) {
    // What an earlier version kept for every process window goes; what Annotation keeps now
    // (parameter_memory.h) has other keys.
    store_.remove(former_last_settings_key);
    store_.remove(former_last_settings_switch_key);
    apply();
    app::set_theme(theme());
    set_accent_scheme(accent());
    app::set_workspace_background(workspace_background());
}

QString Settings::standard_history_folder() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
        .filePath(QStringLiteral("history"));
}

HistoryChoice Settings::default_history() const {
    HistoryChoice choice;
    choice.use_folder = true;
    choice.folder = default_history_folder_;
    choice.memory_budget = default_history_memory_budget();
    choice.disk_budget = default_history_disk_budget;
    return choice;
}

HistoryChoice Settings::history() const {
    const HistoryChoice defaults = default_history();
    HistoryChoice choice;
    choice.use_folder = store_.value(use_folder_key, defaults.use_folder).toBool();
    choice.folder = store_.value(folder_key, defaults.folder).toString();
    if (choice.folder.isEmpty()) {
        choice.folder = defaults.folder;
    }
    bool ok = false;
    choice.memory_budget =
        static_cast<std::size_t>(store_.value(memory_key, qulonglong{0}).toULongLong(&ok));
    if (!ok || choice.memory_budget == 0) {
        choice.memory_budget = defaults.memory_budget;
    }
    choice.disk_budget =
        static_cast<std::size_t>(store_.value(disk_key, qulonglong{0}).toULongLong(&ok));
    if (!ok || choice.disk_budget == 0) {
        choice.disk_budget = defaults.disk_budget;
    }
    return choice;
}

void Settings::set_history(const HistoryChoice& choice) {
    store_.setValue(use_folder_key, choice.use_folder);
    store_.setValue(folder_key, choice.folder);
    store_.setValue(memory_key, qulonglong{choice.memory_budget});
    store_.setValue(disk_key, qulonglong{choice.disk_budget});
    store_.sync();
    apply();
}

Theme Settings::theme() const {
    return theme_of_key(store_.value(theme_setting_key, app::theme_key(default_theme)).toString());
}

void Settings::set_theme(Theme theme) {
    store_.setValue(theme_setting_key, app::theme_key(theme));
    store_.sync();
    app::set_theme(theme);
}

AccentScheme Settings::accent() const {
    return accent_scheme_of_key(
        store_.value(accent_key, accent_scheme_key(default_accent_scheme)).toString());
}

void Settings::set_accent(AccentScheme scheme) {
    store_.setValue(accent_key, accent_scheme_key(scheme));
    store_.sync();
    set_accent_scheme(scheme);
}

WorkspaceBackground Settings::workspace_background() const {
    return workspace_background_of_key(
        store_.value(background_key, workspace_background_key(default_workspace_background))
            .toString());
}

void Settings::set_workspace_background(WorkspaceBackground background) {
    store_.setValue(background_key, workspace_background_key(background));
    store_.sync();
    app::set_workspace_background(background);
}

bool Settings::start_picture() const { return store_.value(start_picture_key, true).toBool(); }

void Settings::set_start_picture(bool shown) {
    store_.setValue(start_picture_key, shown);
    store_.sync();
}

bool Settings::notify_long_steps() const {
    return store_.value(notify_long_steps_key, true).toBool();
}

void Settings::set_notify_long_steps(bool notify) {
    store_.setValue(notify_long_steps_key, notify);
    store_.sync();
}

bool Settings::scale_data_numbers() const {
    return store_.value(scale_data_numbers_key, true).toBool();
}

bool Settings::keep_process_icons() const {
    return store_.value(keep_process_icons_key, false).toBool();
}

void Settings::set_keep_process_icons(bool kept) {
    if (kept != keep_process_icons()) {
        store_.setValue(keep_process_icons_key, kept);
        emit keep_process_icons_changed(kept);
    }
}

void Settings::set_scale_data_numbers(bool scaled) {
    store_.setValue(scale_data_numbers_key, scaled);
    store_.sync();
}

PreviewResolution Settings::preview_resolution() const {
    return resolution_of_key(store_.value(preview_resolution_key).toString())
        .value_or(PreviewResolution::automatic);
}

void Settings::set_preview_resolution(PreviewResolution resolution) {
    if (resolution == preview_resolution()) {
        return;
    }
    store_.setValue(preview_resolution_key, resolution_key(resolution));
    store_.sync();
    emit preview_resolution_changed(resolution);
}

bool Settings::preview_on_opening() const {
    return store_.value(preview_on_opening_key, true).toBool();
}

void Settings::set_preview_on_opening(bool on) {
    store_.setValue(preview_on_opening_key, on);
    store_.sync();
}

std::optional<std::size_t> Settings::render_cache_choice() const {
    const QVariant stored = store_.value(render_cache_key);
    if (!stored.isValid()) {
        return std::nullopt;
    }
    bool ok = false;
    const qulonglong bytes = stored.toULongLong(&ok);
    if (!ok || bytes < least_render_cache_budget ||
        (physical_memory_ > 0 && bytes > physical_memory_)) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(bytes);
}

void Settings::set_render_cache_choice(std::optional<std::size_t> bytes) {
    if (bytes) {
        store_.setValue(render_cache_key, qulonglong{*bytes});
    } else {
        store_.remove(render_cache_key);
    }
    store_.sync();
    emit render_cache_changed();
}

std::size_t Settings::render_cache_budget() const {
    return render_cache_choice().value_or(automatic_render_cache_budget(physical_memory_));
}

void Settings::set_physical_memory(std::size_t bytes) {
    physical_memory_ = bytes;
    emit render_cache_changed();
}

Language Settings::language() const { return stored_language(store_); }

Language Settings::stored_language(const QSettings& store) {
    return language_of_key(
        store.value(language_setting_key, language_key(default_language)).toString());
}

void Settings::set_language(Language language) {
    store_.setValue(language_setting_key, language_key(language));
    store_.sync();
}

void Settings::set_folder_of_this_run(std::optional<QString> folder) {
    folder_of_this_run_ = std::move(folder);
    apply();
}

HistoryChoice Settings::effective_history() const {
    HistoryChoice choice = history();
    if (folder_of_this_run_) {
        choice.use_folder = folder_of_this_run_->has_value();
        if (*folder_of_this_run_) {
            choice.folder = **folder_of_this_run_;
        }
    }
    return choice;
}

void Settings::apply() {
    const HistoryChoice choice = effective_history();
    HistorySettings settings = storage_.settings();
    settings.memory_budget = choice.memory_budget;
    settings.disk_budget = choice.disk_budget;
    settings.directory = choice.use_folder && !choice.folder.isEmpty()
                             ? to_path(QDir::cleanPath(choice.folder))
                             : std::filesystem::path();
    // Also when nothing changed: setting the settings lets a storage that stopped using its
    // folder after a failure try it again.
    storage_.set_settings(settings);
    emit history_changed();
}

} // namespace starbench::app
