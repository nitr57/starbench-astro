// SPDX-License-Identifier: GPL-3.0-or-later

// The history panel: a side panel of the main window, below the layers panel, that lists the
// history of the active image, one row per state, oldest at the top: the state the image was
// opened in, then the state after each step, with the step's description. Its header names the
// image at the right in the muted text colour. Each row starts with its number in the muted text
// colour (the opened state is 1) and ends with the time of day its step was made (hh:mm:ss, in
// muted digits of one width); the opened state, which is no step, and a step whose time is not
// known show no time. The current state is drawn as a selected row with an accent bar at its left
// edge and semibold text; states after it (undone, they can be redone) are dimmed and in italics.
// A mark on each row shows where its state is kept (in memory, recomputed, on disk, or no longer
// available), with the same in words in the tooltip, and a short word before the time for states
// that are not in memory.
//
// Clicking a row moves the image to that state, as one step of the session
// (ImageSession::move_to); the panel shows its progress, Cancel, and why a move was refused or
// failed. Double-clicking a process step, or its context menu, opens a process window of that
// process with the step's parameters, except for a process without parameters, which has none
// to open (direct_processes.h); the context menu also keeps the step as a process icon.
// A step with a text parameter, such as an expression, shows the text after its description,
// shortened to the width of the row, and in full in the tooltip. The panel
// sits in a dock widget of the main window (panel_dock.h), which shows it folded as a strip.
//
// On no row, the tooltip says in a sentence how to use the list (help_tip.h).

#pragma once

#include "steady_text.h"

#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/process.h>

#include <QAbstractListModel>
#include <QMetaObject>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <cstddef>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

class QLabel;
class QListView;
class QMenu;
class QProgressBar;
class QPushButton;
class QStackedWidget;

namespace starbench::app {

class HelpTip;
class ImageSession;
class PanelHeader;
struct StepResult;

/// A moment as the history panel shows it: the time of day in local time, hh:mm:ss.
[[nodiscard]] QString time_of_day_text(StepTime time);

class HistoryModel : public QAbstractListModel {
    Q_OBJECT

  public:
    enum Role {
        /// Where the state is kept: StateLocation as int.
        location_role = Qt::UserRole + 1,
        /// Whether the row is the current state.
        current_role,
        /// Whether the row's step was undone (it lies after the current state).
        undone_role,
        /// Whether a click can move the image to the row's state (reachable_states).
        reachable_role,
        /// Whether the row's step applied a process, which can be opened again.
        process_role,
        /// The short word for where the state is kept, shown at the right of the row; empty
        /// for a state in memory and for the current state.
        location_word_role,
        /// The number shown at the left of the row: 1 for the opened state, as int.
        number_role,
        /// The time of day the row's step was made, as hh:mm:ss in local time; empty for the
        /// opened state and for a step whose time is not known.
        time_role,
        /// Index into the project snapshots, invalid on history states.
        snapshot_role,
    };

    explicit HistoryModel(QObject* parent = nullptr);

    /// The session whose history is listed, or null for none. The model follows its
    /// history_changed.
    void set_session(ImageSession* session);
    [[nodiscard]] ImageSession* session() const { return session_.data(); }

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;

    /// The row of the current state.
    [[nodiscard]] int current_row() const { return visual_row(static_cast<int>(position_)); }

    /// Maps between visual rows and history rows (excluding snapshot markers).
    [[nodiscard]] int logical_row(int visual) const;
    [[nodiscard]] int visual_row(int logical) const;

    /// Reads the steps and the position again (history_changed calls it).
    void refresh();
    /// Reads again only where the states are kept: the history storage moves them between its
    /// tiers on its own, shortly after steps.
    void refresh_locations();

  signals:
    /// The rows were read again after a change of the history.
    void refreshed();

  private:
    struct Row {
        QString text;
        QString time;
        StateInfo state;
        bool reachable = false;
        bool process = false;
        int logical = -1;
        int snapshot = -1;
    };

    [[nodiscard]] std::vector<Row> read_rows() const;
    [[nodiscard]] QString explanation(int row) const;

    QPointer<ImageSession> session_;
    QMetaObject::Connection history_connection_;
    std::vector<Row> rows_;
    std::size_t position_ = 0;
};

class HistoryPanel : public QWidget {
    Q_OBJECT

  public:
    explicit HistoryPanel(QWidget* parent = nullptr);
    ~HistoryPanel() override;

    HistoryPanel(const HistoryPanel&) = delete;
    HistoryPanel& operator=(const HistoryPanel&) = delete;
    HistoryPanel(HistoryPanel&&) = delete;
    HistoryPanel& operator=(HistoryPanel&&) = delete;

    /// The session of the active image, or null.
    void set_session(ImageSession* session);
    [[nodiscard]] ImageSession* session() const { return model_->session(); }

    [[nodiscard]] bool expanded() const noexcept { return expanded_; }
    /// Folds the panel or unfolds it; its dock widget shows it folded. A click on the header
    /// does the one or the other.
    void set_expanded(bool expanded);
    /// The header, which the main window makes the title bar of the panel's dock widget.
    [[nodiscard]] PanelHeader* header() const noexcept { return header_; }

    /// Moves the image to the state of the row, as a click on it does.
    void choose_row(int row);
    /// Recompute through this row from the nearest earlier snapshot, in a new image.
    void recompute_to(int row, bool branch = false);
    void branch_from(int row);
    void show_variants();
    /// Asks to open the process of the row's step with its parameters, as a double click does;
    /// does nothing for rows without a process step.
    void open_step(int row);
    /// Asks to keep the process of the row's step with its parameters as a process icon, as
    /// "Keep as Icon" in the context menu does; does nothing for rows without a process step.
    void keep_step(int row);

    // The parts of the panel, for tests and for driving it from outside.
    [[nodiscard]] HistoryModel& model() const noexcept { return *model_; }
    [[nodiscard]] QListView* list() const noexcept { return list_; }
    [[nodiscard]] QLabel* empty_label() const noexcept { return empty_label_; }
    [[nodiscard]] QLabel* title_label() const noexcept { return title_; }
    [[nodiscard]] SteadyText* message_label() const noexcept { return message_; }
    [[nodiscard]] QProgressBar* progress_bar() const noexcept { return progress_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_; }

    /// The tooltip of the places of the panel that say nothing of their own: hint_text.
    [[nodiscard]] HelpTip* help_tip() const noexcept { return help_tip_; }
    /// What the panel says, in its tooltip, when the pointer is on no row.
    [[nodiscard]] static QString hint_text();

  signals:
    void expanded_changed(bool expanded);
    void snapshot_requested(std::size_t index, std::vector<HistoryStep> steps = {});
    void workflow_requested();
    /// The user asked to open the process of a step with the step's parameters.
    void open_step_requested(const starbench::Process& process,
                             const starbench::ParameterSet& parameters,
                             starbench::ModelKept kept_model);
    /// The user asked to keep the process of a step with the step's parameters as a process
    /// icon.
    void keep_step_requested(const starbench::Process& process,
                             const starbench::ParameterSet& parameters,
                             starbench::ModelKept kept_model);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void show_message(const QString& text, bool problem);
    void create_snapshot();
    void rename_snapshot(std::size_t index);
    void snapshot_menu(QMenu& menu, std::size_t index);
    void show_context_menu(const QPoint& point);
    void update_title();
    void step_started(QObject* owner);
    void step_progress(QObject* owner, double fraction);
    void step_finished(QObject* owner, const StepResult& result);
    void step_refused(QObject* owner, const QString& reason);
    void scroll_to_current();
    /// Up and Down go one state back and forward, Home and End to the first and the last.
    /// Returns whether the key was one of them and the panel shows an image.
    bool step_by_key(int key);
    /// Moves on to the row the keys asked for, if the image is not there yet.
    void follow_keys();
    /// The process and parameters of the row's step, or a message why there are none; nothing
    /// for rows without a process step.
    [[nodiscard]] std::optional<std::variant<std::pair<const Process*, ParameterSet>, QString>>
    step_process(int row) const;
    /// What the row's step did with the model its process fits (ProcessStep::kept_model).
    [[nodiscard]] ModelKept kept_model_of(int row) const;

    HistoryModel* model_;
    PanelHeader* header_;
    QLabel* title_;
    QWidget* content_;
    QStackedWidget* pages_;
    QListView* list_;
    QLabel* empty_label_;
    SteadyText* message_;
    QProgressBar* progress_;
    QPushButton* cancel_;
    HelpTip* help_tip_ = nullptr;
    QTimer locations_timer_;
    std::vector<QMetaObject::Connection> connections_;
    bool expanded_ = true;
    bool moving_ = false;
    /// The row the arrow keys asked for and the image has not reached yet; further keys count
    /// from it, and the image goes there once the move under way has ended.
    std::optional<int> key_row_;
};

} // namespace starbench::app
