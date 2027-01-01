// SPDX-License-Identifier: GPL-3.0-or-later

// The settings that the user chooses in Edit › Settings, stored with QSettings, and how they
// apply: the folder and the budgets of the history storage (starbench/history.h), the memory
// budget of the render caches of all open images (render_cache_budget.h), the theme and
// the accent scheme of the look (style.h), the background of the workspace
// (workspace_background.h), whether the program shows its start picture (start_picture.h),
// whether opening a file scales data numbers to 0 to 1 (starbench/data_numbers.h), the
// preview resolution (preview_resolution.h), chosen in the View menu, whether process windows open
// with their preview on, and the language of the program's texts (language.h).

#pragma once

#include "language.h"
#include "preview_resolution.h"
#include "style.h"
#include "workspace_background.h"

#include <starbench/history.h>

#include <QObject>
#include <QString>

#include <cstddef>
#include <optional>

class QSettings;

namespace starbench::app {

/// Where and how much the history of all images may keep.
struct HistoryChoice {
    /// Whether older states that cannot be recomputed quickly are written to a folder.
    bool use_folder = true;
    /// The folder, as the user gave it.
    QString folder;
    /// Bytes of memory and of disk space.
    std::size_t memory_budget = 0;
    std::size_t disk_budget = 0;

    friend bool operator==(const HistoryChoice&, const HistoryChoice&) = default;
};

/// The budget of the render caches of all open images that Automatic gives: a quarter of the
/// physical memory, as the history's memory budget takes by default, so that both together leave
/// half of the memory to the images themselves and the work on them; never below the engine's
/// own limit of one image (Document::default_render_cache_limit, 2 GiB), which is also the
/// budget when the physical memory is unknown (0).
[[nodiscard]] std::size_t automatic_render_cache_budget(std::size_t physical_memory) noexcept;

/// The program's settings. Lives on the GUI thread.
class Settings : public QObject {
    Q_OBJECT

  public:
    /// Settings kept in store (the program's settings file, or a file of a test), applied to the
    /// history storage. default_history_folder is the folder until the user chooses another;
    /// folder_of_this_run is as set_folder_of_this_run takes it. The history choice applies to
    /// the storage at once, and the stored theme, accent scheme and workspace background to the
    /// look.
    Settings(QSettings& store, QString default_history_folder,
             std::optional<std::optional<QString>> folder_of_this_run = std::nullopt,
             HistoryStorage storage = HistoryStorage::shared(), QObject* parent = nullptr);

    /// The history folder of the program when the user has chosen none: "history" in the user's
    /// cache location (QStandardPaths::CacheLocation).
    [[nodiscard]] static QString standard_history_folder();

    /// The choice as stored, or the defaults where nothing is stored.
    [[nodiscard]] HistoryChoice history() const;
    /// The defaults: the default folder in use, a quarter of the physical memory, 16 GiB of disk.
    [[nodiscard]] HistoryChoice default_history() const;
    /// Stores the choice and applies it, together with the folder of this run if one is set.
    void set_history(const HistoryChoice& choice);

    /// The history folder for this run only, from the command line: a folder, or none at all
    /// (std::nullopt inside). It is applied but never stored.
    void set_folder_of_this_run(std::optional<QString> folder);
    [[nodiscard]] const std::optional<std::optional<QString>>& folder_of_this_run() const noexcept {
        return folder_of_this_run_;
    }

    /// What applies now: the stored choice, with the folder of this run if one is set.
    [[nodiscard]] HistoryChoice effective_history() const;

    /// The storage the settings apply to.
    [[nodiscard]] HistoryStorage& storage() noexcept { return storage_; }

    /// The theme as stored, or the default (dark) where nothing is stored.
    [[nodiscard]] Theme theme() const;
    /// Stores the theme and uses it: every open window shows it at once.
    void set_theme(Theme theme);

    /// The accent scheme as stored, or the default where nothing is stored.
    [[nodiscard]] AccentScheme accent() const;
    /// Stores the scheme and uses it: every open window shows it at once.
    void set_accent(AccentScheme scheme);

    /// The background of the workspace as stored, or the default (the logo).
    [[nodiscard]] WorkspaceBackground workspace_background() const;
    /// Stores the choice and uses it: every workspace shows it at once.
    void set_workspace_background(WorkspaceBackground background);

    /// Whether the program shows its start picture while it starts (on unless switched off).
    [[nodiscard]] bool start_picture() const;
    void set_start_picture(bool shown);

    /// Whether the end of a long step while the program is in the background asks for attention
    /// and says how it ended in a notification of the system (step_activity.h; on unless
    /// switched off).
    [[nodiscard]] bool notify_long_steps() const;
    void set_notify_long_steps(bool notify);

    /// Whether opening a file divides floating-point samples stored as data numbers by 65535 to
    /// the range 0 to 1 (starbench/data_numbers.h; on unless switched off).
    [[nodiscard]] bool scale_data_numbers() const;
    void set_scale_data_numbers(bool scaled);

    /// Whether the process icons on the workspace are kept between runs (off unless switched
    /// on: icons are saved and loaded with the File menu).
    [[nodiscard]] bool keep_process_icons() const;
    void set_keep_process_icons(bool kept);

    /// The preview resolution as stored, or Automatic where nothing (or something unknown) is
    /// stored.
    [[nodiscard]] PreviewResolution preview_resolution() const;
    /// Stores the resolution; every open image and process window follows it at once
    /// (preview_resolution_changed).
    void set_preview_resolution(PreviewResolution resolution);

    /// Whether a process window that the user opens starts with its preview on (on unless
    /// switched off; MainWindow::start_preview). Read each time a window opens.
    [[nodiscard]] bool preview_on_opening() const;
    void set_preview_on_opening(bool on);

    /// The least render cache budget that can be chosen: 0.5 GiB.
    static constexpr std::size_t least_render_cache_budget = std::size_t{1} << 29U;

    /// The budget of the render caches of all open images as stored: nothing for Automatic,
    /// which is also what a refused value gives (not a number of bytes, below
    /// least_render_cache_budget, or above the physical memory where that is known).
    [[nodiscard]] std::optional<std::size_t> render_cache_choice() const;
    /// Stores the budget (nothing for Automatic, anything else as render_cache_choice would take
    /// it) and applies it to the open images at once (render_cache_changed).
    void set_render_cache_choice(std::optional<std::size_t> bytes);
    /// The budget that applies: the stored one, or automatic_render_cache_budget.
    [[nodiscard]] std::size_t render_cache_budget() const;

    /// The physical memory that Automatic takes its share of and that a chosen budget may not
    /// exceed: the machine's (starbench::physical_memory) unless set; tests set another.
    [[nodiscard]] std::size_t physical_memory() const noexcept { return physical_memory_; }
    void set_physical_memory(std::size_t bytes);

    /// The language as stored, or the default (the system's) where nothing is stored. It is
    /// read at the start (install_translations); a change applies at the next start.
    [[nodiscard]] Language language() const;
    void set_language(Language language);
    /// The language as stored in a store, for the start, before the settings exist.
    [[nodiscard]] static Language stored_language(const QSettings& store);

    /// The store, for settings of other parts of the program (such as mcp_settings.h).
    [[nodiscard]] QSettings& store() const noexcept { return store_; }

  signals:
    void history_changed();
    /// The render cache budget that applies has changed.
    void render_cache_changed();
    void preview_resolution_changed(starbench::app::PreviewResolution resolution);
    void keep_process_icons_changed(bool kept);

  private:
    void apply();

    QSettings& store_;
    QString default_history_folder_;
    HistoryStorage storage_;
    std::optional<std::optional<QString>> folder_of_this_run_;
    std::size_t physical_memory_;
};

} // namespace starbench::app
