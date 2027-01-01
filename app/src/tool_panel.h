// SPDX-License-Identifier: GPL-3.0-or-later

// The tool panel: a side panel at the left of the main window from which the user finds and
// opens processes. It lists every process of the engine and the commands on channels in groups
// (process_catalogue.h), with the user's favourites and the entries used last at the top, and a
// search field that filters the list by label, identifier and summary while the user types. The
// summary of an entry is its tooltip; off the rows the tooltip says in a sentence how to use the
// list (help_tip.h).
//
// The list is quiet: small titles with room before each group, the symbols in the secondary
// grey, one left edge for the symbols and one for the names, and the current row selected with
// the accent bar of the layers and history panels (ToolPanelMeasures). A click anywhere on a
// title folds its group, Alt with the click folds all others; folded groups stay folded across
// searches, opened processes and restarts, while a search opens every group with a match. The
// title of the group at the top of the list stays there while the list scrolls. A row says at
// its right end, quiet, what it needs to: a grip under the pointer, by which it is dragged, "not
// found" for a bridge whose program is not found (the warning sign in a narrow panel), "Enter" on
// the row Enter opens while searching, and the shortcut of a process from a width on. A search
// without a match shows a state of its own with the closest name as a suggestion.
//
// Favourites ("Favourites") are a group at the top in the user's order; "Recently used" below
// lists the entries used last that are not favourites. An entry becomes a favourite through the
// context menu (the right button, the menu key or Shift+F10) or by dragging its row into the
// group; it stops being one through the context menu, and moves within the group by dragging or
// with Move Up and Move Down. Both lists and the folded groups are kept in the settings.
//
// Entries that the user hid in Edit › Settings › Tool Panel (tool_panel_settings.h) are left out
// of the groups and of both lists at the top. A search finds them all the same, so that none is
// ever out of reach. A hidden favourite keeps its place for when it is shown again, and making a
// hidden entry a favourite shows it.
//
// Enter or a double-click asks the main window to open the entry: a process window, or what the
// command does. Dragging a process onto the workspace keeps it as a process icon with its default
// parameters, and the image of the drag is that icon; dragging it onto an image opens its window
// fixed on that image. A command is dragged too: one that keeps its settings as icons becomes
// such an icon on the workspace, one that acts on the active image is opened for the image it is
// dropped on (process_catalogue.h), and the panel's explanation for the status line of the main
// window (status_line.h) says which of these the dragged row does. The panel sits in a dock widget
// of the main window (panel_dock.h), which shows it folded as a strip.

#pragma once

#include "list_rows.h"
#include "process_catalogue.h"
#include "section_title.h"

#include <starbench/process.h>

#include <QPixmap>
#include <QStringList>
#include <QWidget>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QSettings;
class QTreeWidget;
class QTreeWidgetItem;

namespace starbench::app {

class HelpTip;
class PanelHeader;
class SteadyText;
class ToolPanelDelegate;
class ToolPanelTree;

/// The measures of the tool panel's list, in pixels at a scale of 1.
struct ToolPanelMeasures {
    /// The width of the panel when it is unfolded at first, and the least width unfolded.
    static constexpr int default_width = 208;
    static constexpr int least_width = 150;
    /// The height of a row: at least this, or the font's height with the padding where the
    /// font is taller, so that symbols never set it (list_rows.h). A title's line is a section
    /// title's band (section_title.h).
    static constexpr int row_height = list_row_height;
    static constexpr int row_padding = list_row_padding;
    /// The room above the title of a group, and above the first one: those of every section
    /// title.
    static constexpr int title_air = SectionTitleMeasures::air;
    static constexpr int first_title_air = SectionTitleMeasures::first_air;
    /// The height of the title that stays at the top while the list scrolls.
    static constexpr int pinned_title_height = 22;
    /// The middle of a title's chevron, the left edges of a title, a symbol and a name, and the
    /// width of a chevron: a title's as every section title has them.
    static constexpr int chevron_centre = SectionTitleMeasures::chevron_centre;
    static constexpr int chevron_width = SectionTitleMeasures::chevron_width;
    static constexpr int title_left = SectionTitleMeasures::title_left;
    static constexpr int symbol_left = 24;
    static constexpr int name_left = 46;
    static constexpr int symbol_side = 16;
    /// The room at the right of the texts and the grip, and between the parts at the right.
    static constexpr int right_margin = 8;
    static constexpr int tag_gap = 6;
    /// Narrower than this, "not found" gives way to the warning sign and no grip is shown;
    /// from this width on, rows show the shortcuts of their processes.
    static constexpr int compact_below = 170;
    static constexpr int shortcuts_from = 240;
};

class ToolPanel : public QWidget {
    Q_OBJECT

  public:
    /// store keeps the processes used last, the favourites, the hidden ones and the folded groups.
    explicit ToolPanel(QSettings& store, QWidget* parent = nullptr);
    ~ToolPanel() override;

    [[nodiscard]] bool expanded() const noexcept { return expanded_; }
    /// Folds the panel or unfolds it; its dock widget shows it folded. A click on the header
    /// does the one or the other.
    void set_expanded(bool expanded);
    /// The header, which the main window makes the title bar of the panel's dock widget.
    [[nodiscard]] PanelHeader* header() const noexcept { return header_; }

    /// Unfolds the panel and puts the keyboard focus into the search field, with its text
    /// selected.
    void focus_search();
    void set_search(const QString& text);

    /// Notes that the process or command was used, so that it is listed first under "Recently
    /// used" unless it is a favourite.
    void note_used(const CatalogueEntry& entry);

    /// Lists the processes again, after the user's scripts were loaded again
    /// (script_processes.h).
    void reload_processes();

    /// The entries used last, most recent first, favourites among them, as the Process menu
    /// lists them.
    [[nodiscard]] std::vector<CatalogueEntry> recent() const { return recent_.entries(); }

    /// The favourites in their order, as listed: without the hidden ones.
    [[nodiscard]] std::vector<CatalogueEntry> favourites() const;
    [[nodiscard]] bool is_favourite(const CatalogueEntry& entry) const {
        return favourites_.contains(entry) && !hidden_.contains(entry);
    }
    /// Makes the entry a favourite at the place among those listed (the end for -1), or moves it
    /// there. A hidden entry is shown again, for -1 in the place it kept if it was a favourite.
    void add_favourite(const CatalogueEntry& entry, int place = -1);
    /// Takes the entry into the favourites where a drag dropped it: above the listed favourite of
    /// that row, below all for their number, and as the last for -1. The rows are those seen
    /// during the drag, the entry's own among them if it is a favourite.
    void drop_favourite(const CatalogueEntry& entry, int row);
    void remove_favourite(const CatalogueEntry& entry);

    /// The entries as listed now, from the top (favourites, those used last, then the groups),
    /// also those of folded groups.
    [[nodiscard]] std::vector<CatalogueEntry> listed() const;
    /// The titles of the groups listed now, from the top.
    [[nodiscard]] QStringList group_titles() const;
    /// The row of the title of a group listed now, or null.
    [[nodiscard]] QTreeWidgetItem* title_row(const QString& title) const;
    /// The entry of the current row; empty if there is none.
    [[nodiscard]] CatalogueEntry current() const;
    /// Opens the entry of the current row, or the first one listed if no row is current.
    void open_current();

    [[nodiscard]] QLineEdit* search_field() const noexcept { return search_; }
    [[nodiscard]] QTreeWidget* tree() const noexcept;

    /// The title of the group that stays at the top of the list now, because its own title is
    /// scrolled out of view; empty for none.
    [[nodiscard]] QString pinned_title() const;

    /// The state of a search without a match, shown instead of the list, and its button with
    /// the suggestion.
    [[nodiscard]] QWidget* no_match() const noexcept { return no_match_; }
    [[nodiscard]] QPushButton* suggestion_button() const noexcept { return suggestion_; }
    /// The search the panel suggests for one without a match: a word of the names one typing
    /// mistake away (a letter more, less, other or swapped) in place of a word that matches
    /// nothing, where that search finds something; empty for none.
    [[nodiscard]] static QString suggestion_for(const QString& search);

    /// Why a bridge cannot run on this computer now, as the engine says it, or nothing; known
    /// from the last look for the programs (refresh_availability).
    [[nodiscard]] std::optional<QString> unavailable_reason(const CatalogueEntry& entry) const;
    /// Looks for the programs of the bridges again, without running them, and shows what was
    /// found.
    void refresh_availability();

    /// The texts a row shows at its right end now, from the right, at the width of the list:
    /// "not found" (or "unavailable" for a program that was found but cannot run), "Enter" on
    /// the row Enter opens while searching, and the shortcut of a process. The grip and the
    /// warning sign of a narrow list are drawn, not written, and not among them.
    [[nodiscard]] QStringList row_tags(const QTreeWidgetItem* item) const;

    /// The image of a drag of the entry, at the panel's device pixel ratio: the process icon it
    /// becomes on the workspace, or for a command that becomes none a chip of the same look
    /// with its symbol and label. Null for no entry.
    [[nodiscard]] QPixmap drag_picture(const CatalogueEntry& entry) const;

    /// The context menu of the entry: Open, Help for a process with a window, Add to Favourites
    /// or Remove from Favourites, Move Up and Move Down among the favourites, and Keep as Icon
    /// for a process. F1 in the list asks for the help of the current entry as Help does.
    [[nodiscard]] std::unique_ptr<QMenu> context_menu(const CatalogueEntry& entry);

    /// What letting go does while a row is dragged, empty otherwise. The main window shows it
    /// in its status line, as no tooltip shows during a drag.
    [[nodiscard]] const QString& explanation() const noexcept { return explanation_; }
    /// The tooltip of the places of the panel that say nothing of their own: hint_text.
    [[nodiscard]] HelpTip* help_tip() const noexcept { return help_tip_; }
    /// How the list is used: what the panel's tooltip says off the rows.
    [[nodiscard]] static QString hint_text();
    /// The summary of an entry with why it cannot run, where it cannot: its tooltip.
    [[nodiscard]] QString entry_text(const CatalogueEntry& entry) const;

  signals:
    /// An entry is to be opened: a process window for a process, what the command does for a
    /// command (MainWindow::open_entry).
    void open_requested(const starbench::app::CatalogueEntry& entry);
    /// The window of a process is to be opened with its help view open (ProcessWindow::show_help).
    void help_requested(const starbench::app::CatalogueEntry& entry);
    /// A process is to be kept as a process icon on the workspace with its default parameters.
    void keep_as_icon_requested(const starbench::app::CatalogueEntry& entry);
    void expanded_changed(bool expanded);
    void explanation_changed(const QString& text);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    friend class ToolPanelDelegate;
    friend class ToolPanelTree;

    void rebuild();
    /// Shows the state of a search without a match, or hides it for an empty text.
    void show_no_match(const QString& search);
    void update_explanation();
    /// Says what letting go of a dragged entry does (empty: the drag ended).
    void set_drag_explanation(const QString& text);
    /// Folds or unfolds the group of the title; with Alt, unfolds it and folds all others.
    void toggle_group(QTreeWidgetItem* title, Qt::KeyboardModifiers modifiers);
    /// Keeps which groups are folded, unless a search is typed.
    void store_folded();
    /// The tags of row_tags for a row of the entry, and whether it is the row Enter opens.
    [[nodiscard]] QStringList tags(const CatalogueEntry& entry, bool enter_row) const;
    /// Begins a search with text typed in the list.
    void start_search(const QString& text);
    [[nodiscard]] bool searching() const;
    [[nodiscard]] static CatalogueEntry entry_of(const QTreeWidgetItem* item);

    QSettings& store_;
    RecentProcesses recent_;
    FavouriteProcesses favourites_;
    HiddenProcesses hidden_;
    std::vector<CatalogueGroup> groups_;
    /// The keys of the folded groups (CatalogueGroup::key, "Favourites", "Recently used").
    QStringList folded_;
    /// Why each bridge that cannot run cannot, by identifier, and whether its program was not
    /// found.
    struct Unavailable {
        QString reason;
        bool not_found = true;
    };
    std::map<std::string, Unavailable, std::less<>> unavailable_;
    QWidget* content_;
    PanelHeader* header_;
    QLineEdit* search_;
    ToolPanelTree* tree_;
    /// The height transition of a group that the user folds or unfolds.
    FoldTransition* transition_ = nullptr;
    QWidget* no_match_;
    SteadyText* no_match_text_;
    /// What the panel says in place of the list while every entry is hidden.
    QLabel* all_hidden_;
    QPushButton* suggestion_;
    /// What the panel says for the status line, and its tooltip off the rows.
    QString explanation_;
    HelpTip* help_tip_ = nullptr;
    /// What letting go of the dragged row does, while one is dragged.
    QString drag_explanation_;
    bool expanded_ = true;
    /// While the rows are made anew, folding them is not the user's.
    bool rebuilding_ = false;
};

} // namespace starbench::app
