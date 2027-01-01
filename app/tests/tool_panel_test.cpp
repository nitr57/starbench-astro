// SPDX-License-Identifier: GPL-3.0-or-later

// The tool panel: the groups from the table with the commands on channels in a group of their
// own and "Other" for every process the table does not name, the search, the entries used last,
// the favourites, the entries hidden in the settings and the tab that hides them, opening a
// process or a command from the panel, dragging a process out of it
// and no command, folding the panel and its groups, the measures and the look of the rows, the
// title that stays at the top, bridges whose program is not found, the search without a match,
// the keyboard, the help of a process from the menu and F1, and the width the workspace keeps at
// 1366 × 768. Settings are a test's own.

#include "app_test_support.h"
#include "command_icons.h"
#include "file_io.h"
#include "main_window.h"
#include "panel_dock.h"
#include "process_catalogue.h"
#include "process_icon_file.h"
#include "process_icon_layer.h"
#include "process_icons.h"
#include "process_window.h"
#include "settings_dialog.h"
#include "style.h"
#include "tool_panel.h"
#include "tool_panel_settings.h"

#include <starbench/external_tools.h>

#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QHoverEvent>
#include <QImage>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMdiArea>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QSplitter>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QTabWidget>
#include <QThreadPool>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using starbench::Process;
using starbench::app::CatalogueEntry;
using starbench::app::CatalogueGroup;
using starbench::app::HiddenProcesses;
using starbench::app::MainWindow;
using starbench::app::to_qstring;
using starbench::app::ToolPanel;
using starbench::app::ToolPanelMeasures;
using starbench::app::test::process;
using starbench::app::test::TestSettings;

namespace {

/// A process that the grouping table does not name.
class NewProcess final : public Process {
  public:
    NewProcess() : Process(declaration_of_new()) {}

  protected:
    starbench::Image compute(const starbench::Image& input,
                             const starbench::ParameterSet& /*parameters*/,
                             const starbench::ExecutionContext& /*context*/) const override {
        return input;
    }

  private:
    static starbench::ProcessDeclaration declaration_of_new() {
        starbench::ProcessDeclaration declaration;
        declaration.identifier = "star_reduction";
        declaration.label = "Star Reduction";
        declaration.summary = "Makes stars smaller.";
        declaration.description = "A process of the tests.";
        return declaration;
    }
};

std::vector<CatalogueEntry> all_of(const std::vector<CatalogueGroup>& groups) {
    std::vector<CatalogueEntry> list;
    for (const CatalogueGroup& group : groups) {
        list.insert(list.end(), group.entries.begin(), group.entries.end());
    }
    return list;
}

QStringList titles_of(const std::vector<CatalogueGroup>& groups) {
    QStringList titles;
    for (const CatalogueGroup& group : groups) {
        titles << group.title;
    }
    return titles;
}

std::vector<std::string> identifiers_of(const std::vector<CatalogueEntry>& list) {
    std::vector<std::string> identifiers;
    for (const CatalogueEntry& item : list) {
        identifiers.emplace_back(item.identifier());
    }
    return identifiers;
}

const std::vector<std::string> command_identifiers{"combine_channels", "split_channels",
                                                   "extract_luminance"};

/// The processes of the engine that are listed: all but those served by the window of another
/// (process_catalogue.h, WindowMethod: Gradient Removal by Reference, in Gradient Removal's).
std::vector<const Process*> listed_engine_processes() {
    std::vector<const Process*> listed;
    for (const Process* process : starbench::all_processes()) {
        if (starbench::app::window_process(process->declaration().identifier) ==
            process->declaration().identifier) {
            listed.push_back(process);
        }
    }
    return listed;
}

std::size_t entry_count() {
    return listed_engine_processes().size() + starbench::app::catalogue_commands().size();
}

CatalogueEntry command(std::string_view identifier) {
    const starbench::app::CatalogueCommand* found = starbench::app::find_command(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

/// The row of the entry in the group with the title, or null.
QTreeWidgetItem* row_of(const ToolPanel& panel, const QString& group, const QString& label) {
    for (QTreeWidgetItemIterator it(panel.tree()); *it != nullptr; ++it) {
        if ((*it)->parent() != nullptr && (*it)->parent()->text(0) == group &&
            (*it)->text(0) == label) {
            return *it;
        }
    }
    return nullptr;
}

void send_key(QWidget& widget, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
              const QString& text = QString()) {
    QKeyEvent press(QEvent::KeyPress, key, modifiers, text);
    QApplication::sendEvent(&widget, &press);
}

/// A click of the left button at a point of the list, with the keys held.
void click(ToolPanel& panel, QPoint at, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QWidget& viewport = *panel.tree()->viewport();
    const QPointF point(at);
    QMouseEvent press(QEvent::MouseButtonPress, point, viewport.mapToGlobal(point), Qt::LeftButton,
                      Qt::LeftButton, modifiers);
    QApplication::sendEvent(&viewport, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, point, viewport.mapToGlobal(point),
                        Qt::LeftButton, Qt::NoButton, modifiers);
    QApplication::sendEvent(&viewport, &release);
}

/// The point in the middle of the line of a title, below its room.
QPoint title_point(const ToolPanel& panel, const QTreeWidgetItem* title) {
    const QRect rect = panel.tree()->visualItemRect(title);
    return {rect.center().x(), rect.bottom() - ToolPanelMeasures::row_height / 2};
}

/// The pointer at a point of the list.
void hover_at(ToolPanel& panel, QPoint at) {
    QHoverEvent event(QEvent::HoverMove, QPointF(at), QPointF(at), QPointF(-1.0, -1.0));
    QApplication::sendEvent(panel.tree()->viewport(), &event);
}

/// The list as it is drawn, at a scale of 1.
QImage picture_of(const ToolPanel& panel) {
    return panel.tree()->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
}

/// The background of the list: what the rows lie on.
QColor surface_of(const ToolPanel& panel) {
    const QWidget& viewport = *panel.tree()->viewport();
    return viewport.palette().color(viewport.backgroundRole());
}

/// The left-most column from first on, within the rows top to bottom, where the picture differs
/// from the colour; -1 for none.
int first_ink(const QImage& picture, int top, int bottom, int first, int last,
              const QColor& background) {
    for (int x = first; x <= last; ++x) {
        for (int y = top; y <= bottom; ++y) {
            if (picture.pixelColor(x, y) != background) {
                return x;
            }
        }
    }
    return -1;
}

/// A panel of its own, shown at a size.
struct ShownPanel {
    ShownPanel(const char* name, QSize size)
        : settings(QString::fromLatin1(name)), panel(settings.store) {
        panel.resize(size);
        panel.show();
        QApplication::processEvents();
    }
    TestSettings settings;
    ToolPanel panel;
};

/// The process with an external tool whose program is set for the tests, and back unset.
struct ToolSet {
    explicit ToolSet(std::string_view tool, const QString& program) : tool_(tool) {
        starbench::set_external_tool_path(tool_, starbench::app::to_path(program));
    }
    ~ToolSet() { starbench::set_external_tool_path(tool_, {}); }
    ToolSet(const ToolSet&) = delete;
    ToolSet& operator=(const ToolSet&) = delete;
    ToolSet(ToolSet&&) = delete;
    ToolSet& operator=(ToolSet&&) = delete;

  private:
    std::string tool_;
};

} // namespace

TEST_CASE("tool panel: every process in one group, the others under Other", "[app][tool_panel]") {
    const auto processes = starbench::all_processes();
    const std::vector<CatalogueGroup> groups =
        starbench::app::catalogue_groups(processes, starbench::app::catalogue_commands());
    // Every process of the engine and every command exactly once.
    const std::vector<CatalogueEntry> listed = all_of(groups);
    CHECK(listed.size() == entry_count());
    std::vector<const Process*> listed_processes;
    for (const CatalogueEntry& entry : listed) {
        if (entry.process() != nullptr) {
            listed_processes.push_back(entry.process());
        }
    }
    // Every process but Gradient Removal by Reference, which Gradient Removal's window serves.
    const std::vector<const Process*> own_window = listed_engine_processes();
    CHECK(own_window.size() + 1 == processes.size());
    CHECK(listed_processes.size() == own_window.size());
    CHECK(std::set<const Process*>(listed_processes.begin(), listed_processes.end()) ==
          std::set<const Process*>(own_window.begin(), own_window.end()));
    CHECK(titles_of(groups) ==
          QStringList{QStringLiteral("Preprocessing"), QStringLiteral("Geometry"),
                      QStringLiteral("Background"), QStringLiteral("Channels"),
                      QStringLiteral("Astrometry"), QStringLiteral("Mosaic"),
                      QStringLiteral("Colour"), QStringLiteral("Stretch"), QStringLiteral("Tone"),
                      QStringLiteral("Noise and Detail"), QStringLiteral("Selection"),
                      QStringLiteral("Mathematics"), QStringLiteral("Information"),
                      QStringLiteral("External Tools")});
    for (const CatalogueEntry& entry : groups.back().entries) {
        REQUIRE(entry.process() != nullptr);
        CHECK_FALSE(entry.process()->declaration().external_tool.empty());
    }
    // Frame Review, Calibration, Cosmetic Correction, Debayer, Star Alignment, Local
    // Normalisation, Integration and Drizzle Integration, commands that work on frame files, in
    // the first group, in the order of the work; Line Pattern Removal, a process for an open
    // image, beside Cosmetic Correction, which removes the pattern from frame files.
    CHECK(identifiers_of(groups[0].entries) ==
          std::vector<std::string>{"frame_review", "calibration", "cosmetic_correction",
                                   "line_pattern_removal", "debayer", "star_alignment",
                                   "local_normalisation", "integration", "drizzle_integration"});
    const std::array labels{QStringLiteral("Frame Review"),
                            QStringLiteral("Calibration"),
                            QStringLiteral("Cosmetic Correction"),
                            QStringLiteral("Line Pattern Removal"),
                            QStringLiteral("Debayer"),
                            QStringLiteral("Star Alignment"),
                            QStringLiteral("Local Normalisation"),
                            QStringLiteral("Integration"),
                            QStringLiteral("Drizzle Integration")};
    for (std::size_t i = 0; i < labels.size(); ++i) {
        CAPTURE(i);
        if (i == 3) {
            REQUIRE(groups[0].entries[i].process() != nullptr);
        } else {
            REQUIRE(groups[0].entries[i].command() != nullptr);
        }
        CHECK(groups[0].entries[i].label() == labels[i]);
    }
    CHECK_FALSE(groups[0].entries[0].summary().isEmpty());
    // The commands on channels in their own group, with their labels, and the processes among
    // them: LRGB Combination and Add Narrowband beside Combine Channels, Dual-Band Separation
    // after Split Channels and Continuum Subtraction after it.
    CHECK(identifiers_of(groups[3].entries) ==
          std::vector<std::string>{"combine_channels", "lrgb_combination", "add_narrowband",
                                   "split_channels", "dual_band_separation",
                                   "continuum_subtraction", "extract_luminance"});
    for (const CatalogueEntry& entry : groups[3].entries) {
        if (entry.identifier() == "lrgb_combination" || entry.identifier() == "add_narrowband" ||
            entry.identifier() == "dual_band_separation" ||
            entry.identifier() == "continuum_subtraction") {
            REQUIRE(entry.process() != nullptr);
            CHECK(entry.command() == nullptr);
        } else {
            CHECK(entry.process() == nullptr);
            REQUIRE(entry.command() != nullptr);
        }
        CHECK_FALSE(entry.summary().isEmpty());
    }
    CHECK(groups[3].entries[0].label() == QStringLiteral("Combine Channels"));
    CHECK(groups[3].entries[1].label() == QStringLiteral("LRGB Combination"));
    CHECK(groups[3].entries[2].label() == QStringLiteral("Add Narrowband"));
    CHECK(groups[3].entries[4].label() == QStringLiteral("Dual-Band Separation"));
    CHECK(groups[3].entries[5].label() == QStringLiteral("Continuum Subtraction"));
    CHECK(groups[3].entries[6].label() == QStringLiteral("Extract Luminance"));
    // Plate Solve, a command too, and Annotation, in a group of their own before the colour.
    CHECK(identifiers_of(groups[4].entries) == std::vector<std::string>{"plate_solve", "annotate"});
    REQUIRE(groups[4].entries[0].command() != nullptr);
    CHECK(groups[4].entries[0].label() == QStringLiteral("Plate Solve"));
    CHECK_FALSE(groups[4].entries[0].summary().isEmpty());
    // The mosaic follows the solutions of its fields: onto one sky grid, matched, then joined.
    CHECK(identifiers_of(groups[5].entries) ==
          std::vector<std::string>{"sky_grid_reprojection", "field_match", "field_join"});
    // A foreign colour profile first, then the levels of channels and images matched, then the
    // calibration with the spectra of the stars, the stars' broadband colours that take its
    // white, the flux scale measured with the same curves, the adjustments after it.
    CHECK(identifiers_of(groups[6].entries) ==
          std::vector<std::string>{
              "convert_to_srgb", "linear_fit", "spectrophotometric_colour_calibration",
              "duo_narrowband_calibration", "broadband_star_colour", "flux_calibration",
              "colour_balance", "green_cast_removal", "saturation", "colour_ranges"});
    CHECK(identifiers_of(groups[7].entries) ==
          std::vector<std::string>{
              "display_stretch", "auto_stretch", "statistical_stretch", "balanced_stretch",
              "detail_preserving_stretch", "masked_stretch", "midtone_stretch", "arcsinh_stretch",
              "generalised_hyperbolic_stretch", "star_stretch", "faint_stars"});
    CHECK(identifiers_of(groups[8].entries) ==
          std::vector<std::string>{"curves", "dynamic_range_compression",
                                   "adaptive_histogram_equalisation", "invert"});
    // No command has the identifier of a process, so that an identifier names one entry.
    for (const auto& given : starbench::app::catalogue_commands()) {
        CAPTURE(std::string(given.identifier));
        CHECK(starbench::find_process(given.identifier) == nullptr);
        CHECK(starbench::app::find_entry(given.identifier) == CatalogueEntry(given));
    }
    CHECK_FALSE(starbench::app::find_entry("no_such_entry"));

    // Without commands, the processes alone, as the menu of adjustment layers lists them.
    // Of the group Channels, only LRGB Combination, Add Narrowband, Dual-Band Separation and
    // Continuum Subtraction are processes.
    const std::vector<CatalogueGroup> alone = starbench::app::catalogue_groups(processes, {});
    REQUIRE(titles_of(alone).contains(QStringLiteral("Channels")));
    for (const CatalogueGroup& group : alone) {
        if (group.title == QStringLiteral("Channels")) {
            CHECK(identifiers_of(group.entries) ==
                  std::vector<std::string>{"lrgb_combination", "add_narrowband",
                                           "dual_band_separation", "continuum_subtraction"});
        }
    }
    CHECK(all_of(alone).size() == listed_engine_processes().size());

    // A process the table does not name appears under "Other", without a change of code;
    // processes the table names but the list lacks are skipped.
    const NewProcess added;
    std::vector<const Process*> more{&added, &process("crop"), &process("auto_stretch")};
    const std::vector<CatalogueGroup> extended = starbench::app::catalogue_groups(more, {});
    CHECK(titles_of(extended) == QStringList{QStringLiteral("Geometry"), QStringLiteral("Stretch"),
                                             starbench::app::other_group_title()});
    CHECK(extended.back().entries == std::vector<CatalogueEntry>{added});
}

TEST_CASE("tool panel: the search filters by label, identifier and summary", "[app][tool_panel]") {
    using starbench::app::entry_matches;
    CHECK(entry_matches(process("midtone_stretch"), QString()));
    CHECK(entry_matches(process("midtone_stretch"), QStringLiteral("  MIDTONE ")));
    CHECK(entry_matches(process("gradient_removal"), QStringLiteral("gradient_rem")));
    CHECK(entry_matches(process("gradient_removal"), QStringLiteral("gradient removal")));
    CHECK(entry_matches(process("crop"), QStringLiteral("rectangle")));
    CHECK_FALSE(entry_matches(process("crop"), QStringLiteral("rectangle stretch")));
    CHECK(entry_matches(command("combine_channels"), QStringLiteral("narrowband")));
    CHECK(entry_matches(command("split_channels"), QStringLiteral("split channels")));
    // SCNR by its name, its long form, its former name and what it removes.
    for (const char* words : {"scnr", "chromatic noise", "green cast removal", "colour cast"}) {
        CAPTURE(words);
        CHECK(entry_matches(process("green_cast_removal"), QString::fromLatin1(words)));
    }

    const auto groups = starbench::app::catalogue_groups(starbench::all_processes(),
                                                         starbench::app::catalogue_commands());
    const auto stretches = all_of(starbench::app::filter_groups(groups, QStringLiteral("stretch")));
    CHECK(identifiers_of(stretches) ==
          std::vector<std::string>{"display_stretch", "auto_stretch", "statistical_stretch",
                                   "balanced_stretch", "detail_preserving_stretch",
                                   "masked_stretch", "midtone_stretch", "arcsinh_stretch",
                                   "generalised_hyperbolic_stretch", "star_stretch"});
    // The stretch set on the histogram is found as such, and so is the equalisation of local
    // histograms, also by its short name.
    CHECK(identifiers_of(
              all_of(starbench::app::filter_groups(groups, QStringLiteral("histogram")))) ==
          std::vector<std::string>{"midtone_stretch", "adaptive_histogram_equalisation"});
    for (const char* words : {"clahe", "CLAHE"}) {
        CAPTURE(words);
        CHECK(identifiers_of(all_of(starbench::app::filter_groups(
                  groups, QString::fromLatin1(words)))) ==
              std::vector<std::string>{"adaptive_histogram_equalisation"});
    }
    CHECK(starbench::app::filter_groups(groups, QStringLiteral("xyzzy")).empty());

    TestSettings settings(QStringLiteral("tool-panel-search"));
    ToolPanel panel(settings.store);
    CHECK(panel.listed().size() == entry_count());
    panel.set_search(QStringLiteral("background"));
    // Every listed entry matches, and the first is current, ready for Enter.
    REQUIRE_FALSE(panel.listed().empty());
    for (const CatalogueEntry& listed : panel.listed()) {
        CHECK(entry_matches(listed, QStringLiteral("background")));
    }
    CHECK(panel.current() == panel.listed().front());
    CHECK(panel.entry_text(panel.current()) == panel.listed().front().summary());

    // The commands are found by the words of their labels, in their group.
    for (const auto& [word, identifier] :
         std::vector<std::pair<const char*, const char*>>{{"combine", "combine_channels"},
                                                          {"split", "split_channels"},
                                                          {"luminance", "extract_luminance"}}) {
        CAPTURE(word);
        panel.set_search(QString::fromLatin1(word));
        const std::vector<CatalogueEntry> found = panel.listed();
        CHECK(std::count(found.begin(), found.end(), command(identifier)) == 1);
        CHECK(panel.group_titles().contains(QStringLiteral("Channels")));
    }
    panel.set_search(QStringLiteral("combine"));
    CHECK(panel.current() == command("combine_channels"));
    CHECK(panel.entry_text(panel.current()) == command("combine_channels").summary());

    panel.set_search(QStringLiteral("xyzzy"));
    CHECK(panel.listed().empty());
    // Without a match, a state of its own stands in the list's place and says what was searched;
    // nothing is one typing mistake away from it, so there is no suggestion.
    CHECK(panel.tree()->topLevelItemCount() == 0);
    CHECK(panel.tree()->isHidden());
    CHECK_FALSE(panel.no_match()->isHidden());
    const auto* said =
        panel.no_match()->findChild<QLabel*>(QStringLiteral("tool_panel_no_match_text"));
    REQUIRE(said != nullptr);
    CHECK(said->text() == QStringLiteral("No process matches \u201cxyzzy\u201d."));
    CHECK(panel.suggestion_button()->isHidden());
    // Escape in the search field clears it.
    send_key(*panel.search_field(), Qt::Key_Escape);
    CHECK(panel.search_field()->text().isEmpty());
    CHECK(panel.listed().size() == entry_count());
}

TEST_CASE("tool panel: the entries used last are listed first and kept", "[app][tool_panel]") {
    TestSettings settings(QStringLiteral("tool-panel-recent"));
    {
        ToolPanel panel(settings.store);
        CHECK_FALSE(panel.group_titles().contains(QStringLiteral("Recently used")));
        for (const char* identifier : {"crop", "auto_stretch", "colour_balance", "gradient_removal",
                                       "arcsinh_stretch", "midtone_stretch", "auto_stretch"}) {
            panel.note_used(process(identifier));
        }
        CHECK(panel.group_titles().front() == QStringLiteral("Recently used"));
        const auto listed = panel.listed();
        // At most five, most recent first, each once; then every entry in its group.
        const std::vector<std::string> identifiers = identifiers_of(listed);
        CHECK(std::vector<std::string>(identifiers.begin(), identifiers.begin() + 5) ==
              std::vector<std::string>{"auto_stretch", "midtone_stretch", "arcsinh_stretch",
                                       "gradient_removal", "colour_balance"});
        CHECK(listed.size() == 5 + entry_count());
        // While searching, the recent ones are not listed separately.
        panel.set_search(QStringLiteral("crop"));
        CHECK_FALSE(panel.group_titles().contains(QStringLiteral("Recently used")));
    }
    // Kept in the settings.
    ToolPanel again(settings.store);
    CHECK(again.group_titles().front() == QStringLiteral("Recently used"));
    CHECK(again.listed().front() == process("auto_stretch"));
}

TEST_CASE("tool panel: commands used last are kept across a restart, unknown ones skipped",
          "[app][tool_panel]") {
    TestSettings settings(QStringLiteral("tool-panel-recent-commands"));
    const QString file = settings.store.fileName();
    {
        QSettings store(file, QSettings::IniFormat);
        ToolPanel panel(store);
        panel.note_used(process("curves"));
        panel.note_used(command("split_channels"));
        panel.note_used(command("combine_channels"));
        CHECK(identifiers_of(panel.listed()).at(0) == "combine_channels");
        CHECK(panel.listed().at(1) == command("split_channels"));
        // The settings also hold identifiers that are neither a process nor a command, as from
        // another version of the program.
        QStringList stored = store.value(QStringLiteral("tool_panel/recent")).toStringList();
        stored.insert(1, QStringLiteral("star_reduction"));
        stored << QStringLiteral("extract_hue");
        store.setValue(QStringLiteral("tool_panel/recent"), stored);
        store.sync();
    }
    // The settings read again from their file, as at the next start.
    QSettings store(file, QSettings::IniFormat);
    ToolPanel panel(store);
    const std::vector<CatalogueEntry> listed = panel.listed();
    REQUIRE(listed.size() == 3 + entry_count());
    CHECK(std::vector<CatalogueEntry>(listed.begin(), listed.begin() + 3) ==
          std::vector<CatalogueEntry>{command("combine_channels"), command("split_channels"),
                                      process("curves")});
    // The row of a command used last carries its symbol and summary like the others.
    QTreeWidgetItem* row =
        row_of(panel, QStringLiteral("Recently used"), QStringLiteral("Combine Channels"));
    REQUIRE(row != nullptr);
    CHECK(row->icon(0).name() == QStringLiteral("combine_channels"));
    CHECK(row->toolTip(0) == command("combine_channels").summary());
}

TEST_CASE("tool panel: using an entry leaves the list and its current row where they were",
          "[app][tool_panel]") {
    ShownPanel shown("tool-panel-used-scroll", QSize(ToolPanelMeasures::default_width, 300));
    ToolPanel& panel = shown.panel;
    QTreeWidget& tree = *panel.tree();
    // A row far down the list, current and in view.
    const QString label = CatalogueEntry(process("crop")).label();
    QTreeWidgetItem* row = row_of(panel, QStringLiteral("Geometry"), label);
    REQUIRE(row != nullptr);
    tree.setCurrentItem(row);
    tree.scrollToItem(row, QAbstractItemView::PositionAtCenter);
    QApplication::processEvents();
    REQUIRE(tree.verticalScrollBar()->value() > 0);
    const int top = tree.visualItemRect(row).top();
    REQUIRE(top > 0);
    // Used: it is listed among the ones used last as well, at the top of the list. The current
    // row is still the one of its group, drawn where it was, and not the new one at the top.
    panel.note_used(process("crop"));
    QApplication::processEvents();
    REQUIRE(row_of(panel, QStringLiteral("Recently used"), label) != nullptr);
    QTreeWidgetItem* current = tree.currentItem();
    REQUIRE(current != nullptr);
    REQUIRE(current->parent() != nullptr);
    CHECK(current->parent()->text(0) == QStringLiteral("Geometry"));
    CHECK(current->text(0) == label);
    CHECK(tree.verticalScrollBar()->value() > 0);
    CHECK(std::abs(tree.visualItemRect(current).top() - top) <=
          tree.visualItemRect(current).height());
    // Used again, nothing comes or goes above it: it does not move at all.
    const int again = tree.visualItemRect(current).top();
    panel.note_used(process("crop"));
    QApplication::processEvents();
    REQUIRE(tree.currentItem() != nullptr);
    CHECK(tree.visualItemRect(tree.currentItem()).top() == again);
}

TEST_CASE("tool panel: opening and dragging processes", "[app][tool_panel]") {
    TestSettings settings(QStringLiteral("tool-panel-open"));
    ToolPanel panel(settings.store);
    std::vector<CatalogueEntry> opened;
    QObject::connect(&panel, &ToolPanel::open_requested,
                     [&](const CatalogueEntry& chosen) { opened.push_back(chosen); });

    // Enter in the search field opens the first match.
    panel.set_search(QStringLiteral("arcsinh"));
    send_key(*panel.search_field(), Qt::Key_Return);
    REQUIRE(opened.size() == 1);
    CHECK(opened.front() == process("arcsinh_stretch"));
    // Also a command.
    panel.set_search(QStringLiteral("split"));
    send_key(*panel.search_field(), Qt::Key_Return);
    REQUIRE(opened.size() == 2);
    CHECK(opened.back() == command("split_channels"));

    // Down goes into the list; activating a row (Enter or a double-click) opens it.
    panel.set_search(QString());
    send_key(*panel.search_field(), Qt::Key_Down);
    CHECK(panel.current() == panel.listed().front());
    QTreeWidgetItem* item = panel.tree()->currentItem();
    emit panel.tree()->itemActivated(item, 0);
    CHECK(opened.size() == 3);
    // A group's row opens nothing.
    emit panel.tree()->itemActivated(panel.tree()->topLevelItem(0), 0);
    CHECK(opened.size() == 3);

    // A drag carries the process's identifier.
    panel.tree()->setCurrentItem(
        row_of(panel, QStringLiteral("Geometry"), CatalogueEntry(process("crop")).label()));
    const QModelIndex index = panel.tree()->currentIndex();
    REQUIRE(panel.current().process() != nullptr);
    CHECK((panel.tree()->model()->flags(index) & Qt::ItemIsDragEnabled) != 0);
    const std::unique_ptr<QMimeData> data(panel.tree()->model()->mimeData({index}));
    REQUIRE(data != nullptr);
    CHECK(data->data(QString::fromLatin1(starbench::app::process_mime_type)) ==
          QByteArray::fromStdString(std::string(panel.current().identifier())));

    // A command opens from its row and is dragged as a process is: its data carries its
    // identifier, of which the place it is dropped on makes what it can.
    std::vector<std::pair<QString, std::string>> commands{
        {QStringLiteral("Preprocessing"), std::string("frame_review")},
        {QStringLiteral("Preprocessing"), std::string("calibration")},
        {QStringLiteral("Preprocessing"), std::string("cosmetic_correction")},
        {QStringLiteral("Preprocessing"), std::string("debayer")},
        {QStringLiteral("Preprocessing"), std::string("star_alignment")},
        {QStringLiteral("Preprocessing"), std::string("local_normalisation")},
        {QStringLiteral("Preprocessing"), std::string("integration")},
        {QStringLiteral("Preprocessing"), std::string("drizzle_integration")}};
    for (const std::string& identifier : command_identifiers) {
        commands.emplace_back(QStringLiteral("Channels"), identifier);
    }
    for (const auto& [group, identifier] : commands) {
        CAPTURE(identifier);
        const CatalogueEntry entry = command(identifier);
        QTreeWidgetItem* row = row_of(panel, group, entry.label());
        REQUIRE(row != nullptr);
        panel.tree()->setCurrentItem(row);
        CHECK(panel.current() == entry);
        emit panel.tree()->itemActivated(row, 0);
        CHECK(opened.back() == entry);
        const QModelIndex command_index = panel.tree()->currentIndex();
        CHECK((panel.tree()->model()->flags(command_index) & Qt::ItemIsDragEnabled) != 0);
        const std::unique_ptr<QMimeData> named(panel.tree()->model()->mimeData({command_index}));
        REQUIRE(named != nullptr);
        CHECK(named->data(QString::fromLatin1(starbench::app::process_mime_type)) ==
              QByteArray::fromStdString(identifier));
        CHECK(named->text() == entry.label());
    }

    // Folding.
    QSignalSpy folded(&panel, &ToolPanel::expanded_changed);
    panel.set_expanded(false);
    CHECK_FALSE(panel.expanded());
    panel.focus_search();
    CHECK(panel.expanded());
    CHECK(folded.size() == 2);
}

TEST_CASE("tool panel: in the main window", "[app][tool_panel][main_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("tool-panel-window"));
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    QApplication::processEvents();
    ToolPanel& panel = window.tool_panel();
    CHECK(panel.expanded());

    // Opening from the panel opens a process window and lists the process as used.
    emit panel.open_requested(process("neutral_background"));
    REQUIRE(window.process_windows().size() == 1);
    CHECK(&window.process_windows().front()->process() == &process("neutral_background"));
    CHECK(panel.group_titles().front() == QStringLiteral("Recently used"));
    CHECK(panel.listed().front() == process("neutral_background"));
    // Opening from the Process menu counts as well.
    window.process_menu()->findChild<QAction*>(QStringLiteral("crop"))->trigger();
    CHECK(panel.listed().front() == process("crop"));
    // Help opens the window of the process with its help open.
    const std::size_t before = window.process_windows().size();
    emit panel.help_requested(process("curves"));
    const std::vector<starbench::app::ProcessWindow*> windows = window.process_windows();
    REQUIRE(windows.size() == before + 1);
    const auto opened =
        std::find_if(windows.begin(), windows.end(), [](const starbench::app::ProcessWindow* each) {
            return &each->process() == &process("curves");
        });
    REQUIRE(opened != windows.end());
    CHECK((*opened)->help_shown());

    // With both side panels unfolded, the workspace keeps a usable width at 1366 × 768.
    const int with_panels = window.workspace().width();
    INFO("workspace width " << with_panels);
    CHECK(with_panels >= 900);
    // Hidden from the View menu, the panel gives the workspace its room, and gets it back.
    window.findChild<QAction*>(QStringLiteral("show_tool_panel"))->trigger();
    QApplication::processEvents();
    CHECK_FALSE(panel.isVisible());
    CHECK(window.workspace().width() > with_panels + 100);
    window.findChild<QAction*>(QStringLiteral("show_tool_panel"))->trigger();
    QApplication::processEvents();
    CHECK(panel.isVisible());
    CHECK(panel.expanded());
    CHECK(window.workspace().width() == with_panels);
    // Folded, it is a strip and the workspace gets the rest; unfolded, it has its width again.
    panel.set_expanded(false);
    QApplication::processEvents();
    CHECK(window.workspace().width() > with_panels + 100);
    panel.set_expanded(true);
    QApplication::processEvents();
    CHECK(window.workspace().width() == with_panels);

    // Find Process unfolds the panel, also a hidden one, and puts the focus into its search
    // field.
    panel.set_expanded(false);
    window.findChild<QAction*>(QStringLiteral("find_process"))->trigger();
    CHECK(panel.expanded());
    window.findChild<QAction*>(QStringLiteral("show_tool_panel"))->trigger();
    CHECK_FALSE(panel.isVisible());
    window.findChild<QAction*>(QStringLiteral("find_process"))->trigger();
    CHECK(panel.isVisible());
}

TEST_CASE("tool panel: the measures of the rows", "[app][tool_panel]") {
    // The measures of the design, in pixels at a scale of 1.
    CHECK(ToolPanelMeasures::row_height == 20);
    CHECK(ToolPanelMeasures::title_air == 8);
    CHECK(ToolPanelMeasures::first_title_air == 2);
    CHECK(ToolPanelMeasures::chevron_centre == 12);
    CHECK(ToolPanelMeasures::title_left == 22);
    CHECK(ToolPanelMeasures::symbol_left == 24);
    CHECK(ToolPanelMeasures::name_left == 46);
    CHECK(ToolPanelMeasures::pinned_title_height == 22);
    CHECK(ToolPanelMeasures::default_width == 208);
    CHECK(ToolPanelMeasures::least_width == 150);

    ShownPanel shown("tool-panel-measures", QSize(ToolPanelMeasures::default_width, 600));
    ToolPanel& panel = shown.panel;
    QTreeWidget& tree = *panel.tree();
    // A row is as high as the font needs with its padding, and at least 20 pixels, whatever its
    // symbol: the rows of processes and commands alike. A title's line is as high, after the
    // room before it: 2 pixels before the first, 8 before the others.
    const int row = std::max(ToolPanelMeasures::row_height,
                             tree.fontMetrics().height() + ToolPanelMeasures::row_padding);
    for (QTreeWidgetItemIterator it(&tree); *it != nullptr; ++it) {
        QTreeWidgetItem* item = *it;
        CAPTURE(item->text(0));
        const int height = tree.visualItemRect(item).height();
        if (item->parent() != nullptr) {
            CHECK(height == row);
        } else {
            const int air = tree.indexOfTopLevelItem(item) == 0 ? ToolPanelMeasures::first_title_air
                                                                : ToolPanelMeasures::title_air;
            CHECK(height - air >= ToolPanelMeasures::row_height);
            CHECK(height - air <= row);
        }
    }
    // The rows are drawn across the list's whole width, without an indentation.
    QTreeWidgetItem* geometry = panel.title_row(QStringLiteral("Geometry"));
    REQUIRE(geometry != nullptr);
    CHECK(tree.visualItemRect(geometry->child(0)).left() == 0);

    // Drawn: nothing left of the symbol, the symbol from x 24 within its 16 pixels, the name
    // from x 46; the room before a title is empty.
    const QColor surface = surface_of(panel);
    QImage picture = picture_of(panel);
    const QRect crop = tree.visualItemRect(geometry->child(0));
    const int symbol =
        first_ink(picture, crop.top(), crop.bottom(), 0, picture.width() - 1, surface);
    CHECK(symbol >= ToolPanelMeasures::symbol_left);
    CHECK(symbol <= ToolPanelMeasures::symbol_left + 3);
    const int name = first_ink(picture, crop.top(), crop.bottom(),
                               ToolPanelMeasures::symbol_left + ToolPanelMeasures::symbol_side,
                               picture.width() - 1, surface);
    CHECK(name >= ToolPanelMeasures::name_left);
    CHECK(name <= ToolPanelMeasures::name_left + 3);
    const QRect title = tree.visualItemRect(geometry);
    CHECK(first_ink(picture, title.top(), title.top() + ToolPanelMeasures::title_air - 1, 0,
                    picture.width() - 1, surface) == -1);
    // The chevron within its 7 pixels around x 12.
    const int chevron = first_ink(picture, title.top() + ToolPanelMeasures::title_air,
                                  title.bottom(), 0, picture.width() - 1, surface);
    // (Its line is 1.3 pixels wide, smoothed.)
    CHECK(chevron >= ToolPanelMeasures::chevron_centre - ToolPanelMeasures::chevron_width / 2 - 2);
    CHECK(chevron <= ToolPanelMeasures::chevron_centre - 2);

    // The current row is selected as in the layers and history panels: the selection fill of
    // the style and the accent bar, 3 pixels wide, at its left edge.
    tree.setCurrentItem(geometry->child(0));
    picture = picture_of(panel);
    const int middle = crop.center().y();
    for (int x = 0; x < starbench::app::current_row_bar_width; ++x) {
        CHECK(picture.pixelColor(x, middle) == starbench::app::accent_colour());
    }
    CHECK(picture.pixelColor(starbench::app::current_row_bar_width, middle) ==
          starbench::app::selection_colour(surface));
    CHECK(picture.pixelColor(crop.right() - 1, middle) ==
          starbench::app::selection_colour(surface));
    // A row under the pointer is lit with the fill of rows under the pointer; a title is not.
    const QTreeWidgetItem* other = geometry->child(1);
    hover_at(panel, tree.visualItemRect(other).center());
    picture = picture_of(panel);
    CHECK(picture.pixelColor(2, tree.visualItemRect(other).center().y()) ==
          starbench::app::row_hover_colour(surface));
    hover_at(panel, title_point(panel, geometry));
    picture = picture_of(panel);
    CHECK(picture.pixelColor(2, title_point(panel, geometry).y()) == surface);
}

TEST_CASE("tool panel: favourites", "[app][tool_panel]") {
    TestSettings settings(QStringLiteral("tool-panel-favourites"));
    const QString file = settings.store.fileName();
    const auto choose = [](ToolPanel& panel, const CatalogueEntry& entry, const char* name) {
        const std::unique_ptr<QMenu> menu = panel.context_menu(entry);
        auto* action = menu->findChild<QAction*>(QString::fromLatin1(name));
        REQUIRE(action != nullptr);
        REQUIRE(action->isEnabled());
        action->trigger();
    };
    {
        QSettings store(file, QSettings::IniFormat);
        ToolPanel panel(store);
        CHECK_FALSE(panel.group_titles().contains(QStringLiteral("Favourites")));
        // Used last: five entries.
        for (const char* identifier :
             {"crop", "auto_stretch", "colour_balance", "gradient_removal", "curves"}) {
            panel.note_used(process(identifier));
        }
        // The context menu makes an entry a favourite: Curves, then Split Channels, a command.
        choose(panel, process("curves"), "tool_panel_add_favourite");
        choose(panel, command("split_channels"), "tool_panel_add_favourite");
        CHECK(panel.group_titles().mid(0, 2) ==
              QStringList{QStringLiteral("Favourites"), QStringLiteral("Recently used")});
        CHECK(panel.favourites() ==
              std::vector<CatalogueEntry>{process("curves"), command("split_channels")});
        // Recently used leaves the favourites out; the Process menu still has them.
        const std::vector<std::string> listed = identifiers_of(panel.listed());
        CHECK(std::vector<std::string>(listed.begin(), listed.begin() + 6) ==
              std::vector<std::string>{"curves", "split_channels", "gradient_removal",
                                       "colour_balance", "auto_stretch", "crop"});
        CHECK(panel.recent().front() == process("curves"));
        // A favourite's menu: no Add, but Remove, Move Up (not for the first) and Move Down,
        // and Keep as Icon only for a process.
        {
            const std::unique_ptr<QMenu> menu = panel.context_menu(process("curves"));
            CHECK(menu->findChild<QAction*>(QStringLiteral("tool_panel_add_favourite")) == nullptr);
            CHECK_FALSE(
                menu->findChild<QAction*>(QStringLiteral("tool_panel_move_up"))->isEnabled());
            CHECK(menu->findChild<QAction*>(QStringLiteral("tool_panel_move_down"))->isEnabled());
            CHECK(menu->findChild<QAction*>(QStringLiteral("tool_panel_keep_as_icon")) != nullptr);
            const std::unique_ptr<QMenu> of_command = panel.context_menu(command("split_channels"));
            CHECK(of_command->findChild<QAction*>(QStringLiteral("tool_panel_keep_as_icon")) ==
                  nullptr);
        }
        // The order: Move Down, Move Up, and a place given.
        choose(panel, process("curves"), "tool_panel_move_down");
        CHECK(panel.favourites() ==
              std::vector<CatalogueEntry>{command("split_channels"), process("curves")});
        choose(panel, process("curves"), "tool_panel_move_up");
        CHECK(panel.favourites() ==
              std::vector<CatalogueEntry>{process("curves"), command("split_channels")});
        panel.add_favourite(process("invert"), 1);
        CHECK(panel.favourites() == std::vector<CatalogueEntry>{process("curves"),
                                                                process("invert"),
                                                                command("split_channels")});
        // Each once: adding one again moves it.
        panel.add_favourite(process("curves"));
        CHECK(panel.favourites() == std::vector<CatalogueEntry>{process("invert"),
                                                                command("split_channels"),
                                                                process("curves")});
        // While searching, the favourites are found in their groups only.
        panel.set_search(QStringLiteral("curves"));
        CHECK_FALSE(panel.group_titles().contains(QStringLiteral("Favourites")));
        panel.set_search(QString());
        // Open and Keep as Icon ask the main window.
        std::vector<CatalogueEntry> opened;
        std::vector<CatalogueEntry> kept;
        QObject::connect(&panel, &ToolPanel::open_requested,
                         [&](const CatalogueEntry& entry) { opened.push_back(entry); });
        QObject::connect(&panel, &ToolPanel::keep_as_icon_requested,
                         [&](const CatalogueEntry& entry) { kept.push_back(entry); });
        choose(panel, process("invert"), "tool_panel_open");
        choose(panel, process("invert"), "tool_panel_keep_as_icon");
        CHECK(opened == std::vector<CatalogueEntry>{process("invert")});
        CHECK(kept == std::vector<CatalogueEntry>{process("invert")});
        // Removed, it is listed among those used last again, where it was used.
        choose(panel, process("curves"), "tool_panel_remove_favourite");
        CHECK(panel.favourites() ==
              std::vector<CatalogueEntry>{process("invert"), command("split_channels")});
        CHECK(panel.listed().at(2) == process("curves"));
    }
    // Kept in the settings, as at the next start.
    QSettings store(file, QSettings::IniFormat);
    ToolPanel panel(store);
    CHECK(panel.group_titles().front() == QStringLiteral("Favourites"));
    CHECK(panel.favourites() ==
          std::vector<CatalogueEntry>{process("invert"), command("split_channels")});
    CHECK(identifiers_of(panel.listed()).at(0) == "invert");

    // Recently used lists five also when favourites were among those used last, none of them
    // a favourite.
    for (const char* identifier : {"crop", "auto_stretch", "colour_balance", "gradient_removal",
                                   "midtone_stretch", "invert"}) {
        panel.note_used(process(identifier));
    }
    const QTreeWidgetItem* recent = panel.title_row(QStringLiteral("Recently used"));
    REQUIRE(recent != nullptr);
    CHECK(recent->childCount() == starbench::app::RecentProcesses::limit);
    for (int i = 0; i < recent->childCount(); ++i) {
        CHECK(recent->child(i)->text(0) != CatalogueEntry(process("invert")).label());
    }
}

TEST_CASE("tool panel: the keyboard makes a favourite through the context menu",
          "[app][tool_panel]") {
    ShownPanel shown("tool-panel-favourite-keys", QSize(ToolPanelMeasures::default_width, 500));
    ToolPanel& panel = shown.panel;
    QTreeWidget& tree = *panel.tree();
    QTreeWidgetItem* crop =
        row_of(panel, QStringLiteral("Geometry"), CatalogueEntry(process("crop")).label());
    REQUIRE(crop != nullptr);
    tree.setFocus();
    tree.setCurrentItem(crop);
    // Shift+F10 (as the menu key) opens the context menu of the current row; its Add to
    // Favourites is chosen as the user would.
    bool menu_shown = false;
    QTimer::singleShot(0, [&menu_shown] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu == nullptr) {
            return;
        }
        menu_shown = true;
        if (auto* add = menu->findChild<QAction*>(QStringLiteral("tool_panel_add_favourite"))) {
            menu->close();
            add->trigger();
        }
    });
    send_key(tree, Qt::Key_F10, Qt::ShiftModifier);
    CHECK(menu_shown);
    CHECK(panel.favourites() == std::vector<CatalogueEntry>{process("crop")});
    // The row stays current, now among the favourites.
    CHECK(panel.current() == process("crop"));
    REQUIRE(panel.tree()->currentItem()->parent() != nullptr);
    CHECK(panel.tree()->currentItem()->parent()->text(0) == QStringLiteral("Favourites"));
}

TEST_CASE("tool panel: hidden entries are left out, a search finds them", "[app][tool_panel]") {
    TestSettings settings(QStringLiteral("tool-panel-hidden"));
    // Of a script that is not loaded now.
    settings.store.setValue(QStringLiteral("tool_panel/hidden"),
                            QStringList{QStringLiteral("script_of_yesterday")});
    HiddenProcesses hidden(settings.store);
    CHECK(hidden.entries().empty());
    ToolPanel panel(settings.store);
    const std::size_t all = panel.listed().size();
    CHECK(all == entry_count());
    panel.add_favourite(process("invert"));
    panel.add_favourite(process("curves"));
    panel.add_favourite(process("crop"));
    panel.note_used(process("rotate"));
    panel.note_used(command("split_channels"));

    // The whole group Geometry, a favourite and the command used last.
    for (const char* identifier : {"crop", "rotate", "resample", "curves"}) {
        hidden.set_hidden(process(identifier), true);
    }
    hidden.set_hidden(command("split_channels"), true);
    CHECK(hidden.contains(process("curves")));
    CHECK_FALSE(hidden.contains(process("invert")));
    panel.refresh_availability();
    CHECK_FALSE(panel.group_titles().contains(QStringLiteral("Geometry")));
    CHECK_FALSE(panel.group_titles().contains(QStringLiteral("Recently used")));
    CHECK(panel.favourites() == std::vector<CatalogueEntry>{process("invert")});
    CHECK_FALSE(panel.is_favourite(process("curves")));
    const std::vector<CatalogueEntry> listed = panel.listed();
    CHECK(listed.size() == all - 5 + 1);
    for (const CatalogueEntry& entry : hidden.entries()) {
        INFO(entry.identifier());
        CHECK(std::find(listed.begin(), listed.end(), entry) == listed.end());
    }
    // The Process menu lists the ones used last from here, hidden or not.
    CHECK(panel.recent().front() == command("split_channels"));

    // A search finds them, and Enter opens them.
    std::vector<CatalogueEntry> opened;
    QObject::connect(&panel, &ToolPanel::open_requested,
                     [&](const CatalogueEntry& chosen) { opened.push_back(chosen); });
    panel.set_search(QStringLiteral("resample"));
    CHECK(panel.current() == process("resample"));
    send_key(*panel.search_field(), Qt::Key_Return);
    CHECK(opened == std::vector<CatalogueEntry>{process("resample")});
    panel.set_search(QString());

    // Using one does not bring it back.
    panel.note_used(process("resample"));
    CHECK_FALSE(panel.group_titles().contains(QStringLiteral("Recently used")));

    // A place among the listed favourites counts without the hidden ones, which keep theirs:
    // Curves is still behind Invert once it is shown again.
    panel.add_favourite(process("neutral_background"), 0);
    hidden.set_hidden(process("curves"), false);
    panel.refresh_availability();
    CHECK(panel.favourites() == std::vector<CatalogueEntry>{process("neutral_background"),
                                                            process("invert"), process("curves")});

    // Making a hidden entry a favourite shows it again.
    panel.add_favourite(process("rotate"), 1);
    CHECK_FALSE(hidden.contains(process("rotate")));
    CHECK(panel.favourites() == std::vector<CatalogueEntry>{process("neutral_background"),
                                                            process("rotate"), process("invert"),
                                                            process("curves")});
    CHECK(row_of(panel, QStringLiteral("Geometry"), CatalogueEntry(process("rotate")).label()) !=
          nullptr);

    // Kept for the next start; what is unknown now stays kept too.
    CHECK(settings.store.value(QStringLiteral("tool_panel/hidden")).toStringList() ==
          QStringList{QStringLiteral("script_of_yesterday"), QStringLiteral("crop"),
                      QStringLiteral("resample"), QStringLiteral("split_channels")});
}

TEST_CASE("tool panel: hidden favourites keep their places among the others", "[app][tool_panel]") {
    TestSettings settings(QStringLiteral("tool-panel-hidden-favourites"));
    HiddenProcesses hidden(settings.store);
    ToolPanel panel(settings.store);
    using Entries = std::vector<CatalogueEntry>;
    const CatalogueEntry crop = process("crop");
    const CatalogueEntry curves = process("curves");
    const CatalogueEntry invert = process("invert");
    const CatalogueEntry rotate = process("rotate");
    // The favourites in this order, those of the second list hidden.
    const auto begin = [&](const Entries& favourites, const Entries& without) {
        for (const CatalogueEntry& entry : hidden.entries()) {
            hidden.set_hidden(entry, false);
        }
        settings.store.remove(QStringLiteral("tool_panel/favourites"));
        for (const CatalogueEntry& entry : favourites) {
            panel.add_favourite(entry);
        }
        for (const CatalogueEntry& entry : without) {
            hidden.set_hidden(entry, true);
        }
        panel.refresh_availability();
    };
    // All favourites, once the hidden ones are shown again.
    const auto all = [&] {
        for (const CatalogueEntry& entry : hidden.entries()) {
            hidden.set_hidden(entry, false);
        }
        return panel.favourites();
    };
    const auto choose = [&](const CatalogueEntry& entry, const char* name) {
        const std::unique_ptr<QMenu> menu = panel.context_menu(entry);
        auto* action = menu->findChild<QAction*>(QString::fromLatin1(name));
        REQUIRE(action != nullptr);
        REQUIRE(action->isEnabled());
        action->trigger();
    };
    const auto enabled = [&](const CatalogueEntry& entry, const char* name) {
        const std::unique_ptr<QMenu> menu = panel.context_menu(entry);
        const auto* action = menu->findChild<QAction*>(QString::fromLatin1(name));
        return action != nullptr && action->isEnabled();
    };

    // A place counts the listed ones, also behind a hidden one.
    begin({crop, invert, curves}, {crop});
    panel.add_favourite(rotate, 1);
    CHECK(panel.favourites() == Entries{invert, rotate, curves});
    CHECK(all() == Entries{crop, invert, rotate, curves});

    // Move Down and Move Up pass the listed neighbour, whether hidden ones lie between...
    begin({invert, curves, rotate}, {curves});
    CHECK_FALSE(enabled(invert, "tool_panel_move_up"));
    CHECK_FALSE(enabled(rotate, "tool_panel_move_down"));
    choose(invert, "tool_panel_move_down");
    CHECK(panel.favourites() == Entries{rotate, invert});
    CHECK(all() == Entries{curves, rotate, invert});
    // ... or behind it: those are not passed.
    begin({invert, curves, crop}, {crop});
    choose(invert, "tool_panel_move_down");
    CHECK(all() == Entries{curves, invert, crop});
    begin({crop, rotate, invert, curves}, {rotate});
    choose(curves, "tool_panel_move_up");
    CHECK(all() == Entries{crop, rotate, curves, invert});

    // Made a favourite again, a hidden one is shown in the place it kept.
    begin({crop, invert, curves}, {crop});
    CHECK_FALSE(enabled(crop, "tool_panel_remove_favourite"));
    choose(crop, "tool_panel_add_favourite");
    CHECK_FALSE(hidden.contains(crop));
    CHECK(panel.favourites() == Entries{crop, invert, curves});
}

TEST_CASE("tool panel: a favourite dropped between two rows lies between them",
          "[app][tool_panel]") {
    TestSettings settings(QStringLiteral("tool-panel-drop-favourite"));
    ToolPanel panel(settings.store);
    using Entries = std::vector<CatalogueEntry>;
    const Entries start{process("crop"), process("curves"), process("invert"), process("rotate")};
    const auto begin = [&] {
        settings.store.remove(QStringLiteral("tool_panel/favourites"));
        for (const CatalogueEntry& entry : start) {
            panel.add_favourite(entry);
        }
    };
    // Every favourite into every gap: what lay above the gap still does, without the one that
    // moves, and it follows.
    const int count = static_cast<int>(start.size());
    for (int from = 0; from < count; ++from) {
        for (int row = 0; row <= count; ++row) {
            INFO("favourite " << from << " dropped above row " << row);
            begin();
            const CatalogueEntry moved = start[static_cast<std::size_t>(from)];
            Entries expected;
            for (int i = 0; i <= count; ++i) {
                if (i == row) {
                    expected.push_back(moved);
                }
                if (i < count && i != from) {
                    expected.push_back(start[static_cast<std::size_t>(i)]);
                }
            }
            panel.drop_favourite(moved, row);
            CHECK(panel.favourites() == expected);
        }
    }
    // Onto the strip at the top: the last one.
    begin();
    panel.drop_favourite(process("crop"), -1);
    CHECK(panel.favourites() ==
          Entries{process("curves"), process("invert"), process("rotate"), process("crop")});
    // One that is none yet takes the gap as it is seen.
    begin();
    panel.drop_favourite(process("resample"), 1);
    CHECK(panel.favourites() == Entries{process("crop"), process("resample"), process("curves"),
                                        process("invert"), process("rotate")});
    // The rows are the listed ones: with Curves hidden, Crop goes below Invert, the second.
    begin();
    HiddenProcesses(settings.store).set_hidden(process("curves"), true);
    panel.refresh_availability();
    panel.drop_favourite(process("crop"), 2);
    CHECK(panel.favourites() == Entries{process("invert"), process("crop"), process("rotate")});
}

TEST_CASE("tool panel: favourites that are unknown now stay stored in their places",
          "[app][tool_panel]") {
    TestSettings settings(QStringLiteral("tool-panel-unknown-favourites"));
    const QString key = QStringLiteral("tool_panel/favourites");
    const auto store = [&](const QString& identifiers) {
        settings.store.setValue(key, identifiers.split(u' '));
    };
    const auto stored = [&] { return settings.store.value(key).toStringList().join(u' '); };
    starbench::app::FavouriteProcesses favourites(settings.store);
    using Entries = std::vector<CatalogueEntry>;

    // As of scripts that are not loaded.
    store(QStringLiteral("first_script crop second_script curves third_script"));
    CHECK(favourites.entries() == Entries{process("crop"), process("curves")});
    favourites.add(process("invert"));
    CHECK(stored() == QStringLiteral("first_script crop second_script curves third_script invert"));
    favourites.remove(process("crop"));
    CHECK(stored() == QStringLiteral("first_script second_script curves third_script invert"));
    // A place counts the known ones; the entry passes no unknown one beyond its neighbour.
    favourites.add(process("rotate"), 1);
    CHECK(favourites.entries() == Entries{process("curves"), process("rotate"), process("invert")});
    CHECK(stored() ==
          QStringLiteral("first_script second_script curves third_script rotate invert"));
    favourites.add(process("curves"), 1);
    CHECK(stored() ==
          QStringLiteral("first_script second_script third_script rotate curves invert"));
    favourites.add(process("rotate"), 2);
    favourites.add(process("rotate"), 0);
    CHECK(stored() ==
          QStringLiteral("first_script second_script third_script rotate curves invert"));
    // Each is stored once.
    store(QStringLiteral("crop first_script crop first_script"));
    favourites.add(process("curves"));
    CHECK(stored() == QStringLiteral("crop first_script curves"));
    // The unknown ones stay without any known one too; without either the key goes.
    favourites.remove(process("crop"));
    favourites.remove(process("curves"));
    CHECK(favourites.entries().empty());
    CHECK(stored() == QStringLiteral("first_script"));
    store(QStringLiteral("crop"));
    favourites.remove(process("crop"));
    CHECK_FALSE(settings.store.contains(key));

    // The panel keeps them as well.
    store(QStringLiteral("crop first_script curves"));
    ToolPanel panel(settings.store);
    panel.add_favourite(process("invert"), 1);
    panel.remove_favourite(process("crop"));
    CHECK(panel.favourites() == Entries{process("invert"), process("curves")});
    CHECK(stored() == QStringLiteral("first_script invert curves"));
}

TEST_CASE("tool panel: with every entry hidden the panel says where to show them",
          "[app][tool_panel]") {
    ShownPanel shown("tool-panel-all-hidden", QSize(ToolPanelMeasures::default_width, 600));
    ToolPanel& panel = shown.panel;
    const auto* text = panel.findChild<QLabel*>(QStringLiteral("tool_panel_all_hidden"));
    REQUIRE(text != nullptr);
    CHECK(text->isHidden());
    HiddenProcesses hidden(shown.settings.store);
    const std::vector<CatalogueEntry> all = panel.listed();
    for (const CatalogueEntry& entry : all) {
        hidden.set_hidden(entry, true);
    }
    panel.refresh_availability();
    CHECK(panel.listed().empty());
    CHECK(text->isVisible());
    CHECK(panel.tree()->isHidden());
    CHECK(panel.no_match()->isHidden());
    // The search finds them, or says that it finds nothing.
    panel.set_search(QStringLiteral("resample"));
    CHECK(text->isHidden());
    CHECK(panel.tree()->isVisible());
    CHECK(panel.current() == process("resample"));
    panel.set_search(QStringLiteral("no such process"));
    CHECK(text->isHidden());
    CHECK(panel.no_match()->isVisible());
    panel.set_search(QString());
    CHECK(text->isVisible());
    CHECK(panel.no_match()->isHidden());
    // One shown again brings the list back.
    hidden.set_hidden(process("curves"), false);
    panel.refresh_availability();
    CHECK(text->isHidden());
    CHECK(panel.tree()->isVisible());
    CHECK(panel.listed() == std::vector<CatalogueEntry>{process("curves")});
}

TEST_CASE("tool panel: the tab of Edit > Settings hides entries",
          "[app][tool_panel][settings][main_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("tool-panel-settings"));
    MainWindow window(pool, settings.settings);
    window.show();
    ToolPanel& panel = window.tool_panel();
    const std::size_t all = panel.listed().size();
    const HiddenProcesses hidden(settings.store);

    QPointer<starbench::app::SettingsDialog> dialog;
    QTreeWidget* list = nullptr;
    const auto open = [&] {
        dialog = window.open_settings();
        REQUIRE(dialog != nullptr);
        auto* part = dialog->findChild<starbench::app::ToolPanelSettings*>();
        REQUIRE(part != nullptr);
        list = part->findChild<QTreeWidget*>(QStringLiteral("tool_panel_shown"));
        REQUIRE(list != nullptr);
    };
    const auto close = [&](QDialogButtonBox::StandardButton button) {
        dialog->findChild<QDialogButtonBox*>()->button(button)->click();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        REQUIRE(dialog == nullptr);
    };
    const auto row = [&](const QString& label) {
        const QList<QTreeWidgetItem*> found =
            list->findItems(label, Qt::MatchExactly | Qt::MatchRecursive);
        REQUIRE(found.size() == 1);
        return found.front();
    };
    const QString crop = CatalogueEntry(process("crop")).label();

    // Every entry of the panel in its groups, all with a tick.
    open();
    QStringList titles;
    int rows = 0;
    for (int i = 0; i < list->topLevelItemCount(); ++i) {
        titles << list->topLevelItem(i)->text(0);
        rows += list->topLevelItem(i)->childCount();
        CHECK(list->topLevelItem(i)->checkState(0) == Qt::Checked);
    }
    CHECK(titles == panel.group_titles());
    CHECK(static_cast<std::size_t>(rows) == all);

    // Cancel drops the choice.
    row(crop)->setCheckState(0, Qt::Unchecked);
    CHECK(row(QStringLiteral("Geometry"))->checkState(0) == Qt::PartiallyChecked);
    close(QDialogButtonBox::Cancel);
    CHECK(hidden.entries().empty());
    CHECK(panel.listed().size() == all);

    // OK hides the entry; the title of a group hides all of it.
    open();
    CHECK(row(crop)->checkState(0) == Qt::Checked);
    row(crop)->setCheckState(0, Qt::Unchecked);
    QTreeWidgetItem* external = row(QStringLiteral("External Tools"));
    const auto bridges = static_cast<std::size_t>(external->childCount());
    external->setCheckState(0, Qt::Unchecked);
    close(QDialogButtonBox::Ok);
    CHECK(hidden.contains(process("crop")));
    CHECK(panel.listed().size() == all - bridges - 1);
    CHECK_FALSE(panel.group_titles().contains(QStringLiteral("External Tools")));
    CHECK(row_of(panel, QStringLiteral("Geometry"), crop) == nullptr);
    // The Process menu keeps it.
    CHECK(window.process_menu()->findChild<QAction*>(QStringLiteral("crop")) != nullptr);

    // The user's click and the space bar on a box, of an entry and of a title; a command too.
    open();
    const QString split = command("split_channels").label();
    auto* tabs = dialog->findChild<QTabWidget*>();
    REQUIRE(tabs != nullptr);
    for (int i = 0; i < tabs->count(); ++i) {
        if (tabs->widget(i)->isAncestorOf(list)) {
            tabs->setCurrentIndex(i);
        }
    }
    QApplication::processEvents();
    const auto click_box = [&](QTreeWidgetItem* item) {
        list->scrollToItem(item);
        QStyleOptionViewItem option;
        option.initFrom(list);
        option.rect = list->visualItemRect(item);
        option.features = QStyleOptionViewItem::HasCheckIndicator;
        const QPointF at =
            list->style()
                ->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &option, list)
                .center();
        QWidget& viewport = *list->viewport();
        for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent event(type, at, viewport.mapToGlobal(at), Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                              Qt::NoModifier);
            QApplication::sendEvent(&viewport, &event);
        }
    };
    click_box(row(split));
    CHECK(row(split)->checkState(0) == Qt::Unchecked);
    QTreeWidgetItem* geometry = row(QStringLiteral("Geometry"));
    CHECK(geometry->checkState(0) == Qt::PartiallyChecked);
    click_box(geometry);
    CHECK(geometry->checkState(0) == Qt::Checked);
    CHECK(row(crop)->checkState(0) == Qt::Checked);
    list->setCurrentItem(geometry);
    send_key(*list, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK(row(crop)->checkState(0) == Qt::Unchecked);
    list->setCurrentItem(row(crop));
    send_key(*list, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK(row(crop)->checkState(0) == Qt::Checked);
    close(QDialogButtonBox::Ok);
    CHECK(hidden.contains(command("split_channels")));
    CHECK(hidden.contains(process("resample")));
    CHECK_FALSE(hidden.contains(process("crop")));

    // Show All ticks every entry again, also one stored twice.
    settings.store.setValue(QStringLiteral("tool_panel/hidden"),
                            settings.store.value(QStringLiteral("tool_panel/hidden")).toStringList()
                                << QStringLiteral("crop") << QStringLiteral("crop"));
    open();
    CHECK(row(crop)->checkState(0) == Qt::Unchecked);
    CHECK(row(QStringLiteral("External Tools"))->checkState(0) == Qt::Unchecked);
    dialog->findChild<QPushButton*>(QStringLiteral("tool_panel_show_all"))->click();
    close(QDialogButtonBox::Ok);
    CHECK(hidden.entries().empty());
    CHECK(panel.listed().size() == all);
}

TEST_CASE("tool panel: folded groups stay folded", "[app][tool_panel]") {
    TestSettings settings(QStringLiteral("tool-panel-folded"));
    const QString file = settings.store.fileName();
    {
        QSettings store(file, QSettings::IniFormat);
        ToolPanel panel(store);
        panel.resize(ToolPanelMeasures::default_width, 600);
        panel.show();
        QApplication::processEvents();
        QTreeWidgetItem* geometry = panel.title_row(QStringLiteral("Geometry"));
        REQUIRE(geometry != nullptr);
        REQUIRE(geometry->isExpanded());
        // A click anywhere on the title folds the group; the title is no choice.
        click(panel, title_point(panel, geometry));
        CHECK_FALSE(geometry->isExpanded());
        CHECK_FALSE(panel.current());
        click(panel, title_point(panel, geometry));
        CHECK(geometry->isExpanded());
        // A double-click does not fold it back.
        click(panel, title_point(panel, geometry));
        const QPointF point(title_point(panel, geometry));
        QMouseEvent twice(QEvent::MouseButtonDblClick, point,
                          panel.tree()->viewport()->mapToGlobal(point), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(panel.tree()->viewport(), &twice);
        CHECK_FALSE(geometry->isExpanded());

        // A search opens every group with a match, and leaves the folding as it was after.
        panel.set_search(QStringLiteral("crop"));
        REQUIRE(panel.title_row(QStringLiteral("Geometry")) != nullptr);
        CHECK(panel.title_row(QStringLiteral("Geometry"))->isExpanded());
        panel.set_search(QString());
        CHECK_FALSE(panel.title_row(QStringLiteral("Geometry"))->isExpanded());
        // As after a process was opened.
        panel.note_used(process("crop"));
        CHECK_FALSE(panel.title_row(QStringLiteral("Geometry"))->isExpanded());
        CHECK(panel.title_row(QStringLiteral("Recently used"))->isExpanded());
        // Alt with the click folds all other groups and opens this one.
        QTreeWidgetItem* colour = panel.title_row(QStringLiteral("Colour"));
        REQUIRE(colour != nullptr);
        click(panel, title_point(panel, colour), Qt::AltModifier);
        for (int i = 0; i < panel.tree()->topLevelItemCount(); ++i) {
            const QTreeWidgetItem* group = panel.tree()->topLevelItem(i);
            CAPTURE(group->text(0));
            CHECK(group->isExpanded() == (group == colour));
        }
        // The entries of folded groups are still listed and searched.
        CHECK(panel.listed().size() == 1 + entry_count());
    }
    // Kept for the next start.
    QSettings store(file, QSettings::IniFormat);
    ToolPanel panel(store);
    for (int i = 0; i < panel.tree()->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* group = panel.tree()->topLevelItem(i);
        CAPTURE(group->text(0));
        CHECK(group->isExpanded() == (group->text(0) == QStringLiteral("Colour")));
    }
}

TEST_CASE("tool panel: the title of the group at the top stays there", "[app][tool_panel]") {
    ShownPanel shown("tool-panel-pinned", QSize(ToolPanelMeasures::default_width, 360));
    ToolPanel& panel = shown.panel;
    QTreeWidget& tree = *panel.tree();
    // At the top, every title is in view.
    CHECK(panel.pinned_title().isEmpty());
    // Scrolled into the group Colour, its title stays at the top, in the grey of bars.
    QTreeWidgetItem* colour = panel.title_row(QStringLiteral("Colour"));
    REQUIRE(colour != nullptr);
    tree.scrollToItem(colour->child(2), QAbstractItemView::PositionAtTop);
    QApplication::processEvents();
    REQUIRE(tree.visualItemRect(colour).bottom() < 0);
    CHECK(panel.pinned_title() == QStringLiteral("Colour"));
    const QImage picture = picture_of(panel);
    CHECK(picture.pixelColor(2, 2) == starbench::app::bar_colour());
    CHECK(picture.pixelColor(2, ToolPanelMeasures::pinned_title_height - 1) ==
          starbench::app::bar_colour());
    CHECK(picture.pixelColor(2, ToolPanelMeasures::pinned_title_height + 1) !=
          starbench::app::bar_colour());
    // It moves with the list: scrolled on into the next group, that group's title stays.
    QTreeWidgetItem* stretch = panel.title_row(QStringLiteral("Stretch"));
    REQUIRE(stretch != nullptr);
    tree.scrollToItem(stretch->child(1), QAbstractItemView::PositionAtTop);
    QApplication::processEvents();
    CHECK(panel.pinned_title() == QStringLiteral("Stretch"));
    // With a title itself at the top, none stays.
    tree.scrollToItem(stretch, QAbstractItemView::PositionAtTop);
    QApplication::processEvents();
    CHECK(panel.pinned_title().isEmpty());
    // A click on the title at the top folds its group, which then shows its own title.
    tree.scrollToItem(stretch->child(2), QAbstractItemView::PositionAtTop);
    QApplication::processEvents();
    REQUIRE(panel.pinned_title() == QStringLiteral("Stretch"));
    click(panel, QPoint(60, ToolPanelMeasures::pinned_title_height / 2));
    CHECK_FALSE(stretch->isExpanded());
    CHECK(panel.pinned_title().isEmpty());
    CHECK(tree.visualItemRect(stretch).top() >= 0);
}

TEST_CASE("tool panel: bridges whose program is not found say so", "[app][tool_panel]") {
    // The tests find no external program by themselves.
    const starbench::Process* bridge = nullptr;
    for (const starbench::Process* given : starbench::all_processes()) {
        if (given->declaration().external_tool == "graxpert") {
            bridge = given;
            break;
        }
    }
    REQUIRE(bridge != nullptr);
    ShownPanel shown("tool-panel-not-found", QSize(ToolPanelMeasures::default_width, 600));
    ToolPanel& panel = shown.panel;
    const QString label = CatalogueEntry(*bridge).label();
    QTreeWidgetItem* row = row_of(panel, QStringLiteral("External Tools"), label);
    REQUIRE(row != nullptr);
    const std::optional<QString> reason = panel.unavailable_reason(*bridge);
    REQUIRE(reason);
    CHECK(reason->contains(QStringLiteral("was not found")));
    CHECK(panel.row_tags(row) == QStringList{QStringLiteral("not found")});
    // Its tooltip says why and where to set the program; it still opens.
    CHECK(row->toolTip(0) == CatalogueEntry(*bridge).summary() + QLatin1Char(' ') + *reason);
    CHECK((row->flags() & Qt::ItemIsSelectable) != 0);
    CHECK((row->flags() & Qt::ItemIsEnabled) != 0);
    panel.tree()->setCurrentItem(row);
    CHECK(panel.entry_text(panel.current()) == row->toolTip(0));
    // Its name is drawn in the grey of disabled text.
    panel.tree()->setCurrentItem(nullptr);
    panel.tree()->scrollToItem(row);
    QApplication::processEvents();
    const QImage picture = picture_of(panel);
    const QRect rect = panel.tree()->visualItemRect(row);
    REQUIRE(rect.top() >= 0);
    // The ink of the name: the pixel that differs most from the surface.
    const QColor surface = surface_of(panel);
    QColor ink = surface;
    const auto difference = [](const QColor& a, const QColor& b) {
        return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) +
               std::abs(a.blue() - b.blue());
    };
    for (int x = ToolPanelMeasures::name_left; x < rect.width() / 2; ++x) {
        for (int y = rect.top(); y <= rect.bottom(); ++y) {
            if (difference(picture.pixelColor(x, y), surface) > difference(ink, surface)) {
                ink = picture.pixelColor(x, y);
            }
        }
    }
    CHECK(difference(ink, starbench::app::disabled_text_colour()) <= 12);
    // A narrow list shows the warning sign in its place, and says it in the tooltip only.
    panel.resize(160, 600);
    QApplication::processEvents();
    CHECK(panel.row_tags(row).isEmpty());
    CHECK(row->toolTip(0).contains(*reason));
    panel.resize(ToolPanelMeasures::default_width, 600);
    QApplication::processEvents();

    // A program set up is found at the next look (the settings dialog closing, a process
    // opened), without running it.
    {
        const ToolSet set("graxpert", QString::fromStdString(STARBENCH_FAKE_TOOL_PATH));
        CHECK(panel.unavailable_reason(*bridge));
        panel.refresh_availability();
        CHECK_FALSE(panel.unavailable_reason(*bridge));
        row = row_of(panel, QStringLiteral("External Tools"), label);
        REQUIRE(row != nullptr);
        CHECK(panel.row_tags(row).isEmpty());
        CHECK(row->toolTip(0) == CatalogueEntry(*bridge).summary());
    }
    panel.refresh_availability();
    CHECK(panel.unavailable_reason(*bridge));
    // The processes of Starbench itself are never unavailable.
    CHECK_FALSE(panel.unavailable_reason(process("crop")));
}

TEST_CASE("tool panel: the tags at the right end of a row", "[app][tool_panel]") {
    ShownPanel shown("tool-panel-tags", QSize(ToolPanelMeasures::default_width, 600));
    ToolPanel& panel = shown.panel;
    const auto invert = [&panel] {
        return row_of(panel, QStringLiteral("Tone"), CatalogueEntry(process("invert")).label());
    };
    REQUIRE(invert() != nullptr);
    // At the default width, no shortcut; from 240 pixels on, the shortcut of Invert.
    CHECK(panel.row_tags(invert()).isEmpty());
    panel.resize(260, 600);
    QApplication::processEvents();
    CHECK(panel.row_tags(invert()) ==
          QStringList{QKeySequence(Qt::CTRL | Qt::Key_I).toString(QKeySequence::NativeText)});
    // While searching, the row Enter opens says so, and no other.
    panel.resize(ToolPanelMeasures::default_width, 600);
    QApplication::processEvents();
    panel.set_search(QStringLiteral("stretch"));
    QTreeWidgetItem* first = panel.tree()->currentItem();
    REQUIRE(first != nullptr);
    CHECK(panel.row_tags(first) == QStringList{QStringLiteral("Enter")});
    QTreeWidgetItem* second = panel.tree()->itemBelow(first);
    REQUIRE(second != nullptr);
    CHECK(panel.row_tags(second).isEmpty());
    // Not without a search.
    panel.set_search(QString());
    panel.tree()->setCurrentItem(invert());
    CHECK(panel.row_tags(invert()).isEmpty());
}

TEST_CASE("tool panel: a search without a match suggests the closest name", "[app][tool_panel]") {
    // A letter left out, one too many, two swapped; a word that matches stays.
    CHECK(ToolPanel::suggestion_for(QStringLiteral("wavlet")) == QStringLiteral("wavelet"));
    CHECK(ToolPanel::suggestion_for(QStringLiteral("Strecth")) == QStringLiteral("stretch"));
    CHECK(ToolPanel::suggestion_for(QStringLiteral("cropp")) == QStringLiteral("crop"));
    CHECK(ToolPanel::suggestion_for(QStringLiteral("noise wavlet")) ==
          QStringLiteral("noise wavelet"));
    // A search with a match, or one with nothing one mistake away, has no suggestion.
    CHECK(ToolPanel::suggestion_for(QStringLiteral("stretch")).isEmpty());
    CHECK(ToolPanel::suggestion_for(QStringLiteral("xyzzy")).isEmpty());
    CHECK(ToolPanel::suggestion_for(QString()).isEmpty());

    ShownPanel shown("tool-panel-no-match", QSize(ToolPanelMeasures::default_width, 400));
    ToolPanel& panel = shown.panel;
    panel.focus_search();
    panel.set_search(QStringLiteral("wavlet"));
    QApplication::processEvents();
    CHECK(panel.tree()->isHidden());
    CHECK(panel.no_match()->isVisible());
    QPushButton& suggestion = *panel.suggestion_button();
    CHECK(suggestion.isVisible());
    CHECK(suggestion.text() == QStringLiteral("Search “wavelet”"));
    // What the state says keeps its place whatever was searched.
    const auto* said =
        panel.no_match()->findChild<QLabel*>(QStringLiteral("tool_panel_no_match_text"));
    REQUIRE(said != nullptr);
    const QRect place = said->geometry();
    panel.set_search(QStringLiteral("a much longer search that matches no process at all wavlet"));
    QApplication::processEvents();
    CHECK(said->geometry() == place);
    panel.set_search(QStringLiteral("wavlet"));
    // The suggestion searches for it.
    suggestion.click();
    CHECK(panel.search_field()->text() == QStringLiteral("wavelet"));
    CHECK(panel.no_match()->isHidden());
    CHECK(panel.tree()->isVisible());
    CHECK_FALSE(panel.listed().empty());
    // Esc clears.
    panel.set_search(QStringLiteral("wavlet"));
    send_key(*panel.search_field(), Qt::Key_Escape);
    CHECK(panel.no_match()->isHidden());
    CHECK(panel.listed().size() == entry_count());
}

TEST_CASE("tool panel: a dragged row shows the process icon it becomes", "[app][tool_panel]") {
    TestSettings settings(QStringLiteral("tool-panel-drag-picture"));
    ToolPanel panel(settings.store);
    const QPixmap picture = panel.drag_picture(process("crop"));
    REQUIRE_FALSE(picture.isNull());
    // The icon of the workspace, of its size, with the process's default name.
    CHECK(picture.deviceIndependentSize().toSize() == starbench::app::ProcessIcons::icon_size);
    const QPixmap icon = starbench::app::process_icon_picture(
        starbench::app::ProcessIcon::with_defaults(process("crop")), panel.font(),
        picture.devicePixelRatio());
    CHECK(picture.toImage() == icon.toImage());
    // A command that keeps its settings as icons shows that icon; another command a chip of
    // the same size with its symbol and label.
    const starbench::app::IconCommand* solve = starbench::app::find_icon_command("plate_solve");
    REQUIRE(solve != nullptr);
    CHECK(panel.drag_picture(command("plate_solve")).toImage() ==
          starbench::app::process_icon_picture(starbench::app::ProcessIcon::with_defaults(*solve),
                                               panel.font(), picture.devicePixelRatio())
              .toImage());
    const QPixmap split = panel.drag_picture(command("split_channels"));
    REQUIRE_FALSE(split.isNull());
    CHECK(split.deviceIndependentSize().toSize() == starbench::app::ProcessIcons::icon_size);
    CHECK(split.toImage() != picture.toImage());
    CHECK(panel.drag_picture(CatalogueEntry()).isNull());
}

TEST_CASE("tool panel: the keyboard in the list", "[app][tool_panel]") {
    ShownPanel shown("tool-panel-keys", QSize(ToolPanelMeasures::default_width, 600));
    ToolPanel& panel = shown.panel;
    QTreeWidget& tree = *panel.tree();
    send_key(*panel.search_field(), Qt::Key_Down);
    REQUIRE(panel.current() == panel.listed().front());
    QTreeWidgetItem* group = tree.currentItem()->parent();
    REQUIRE(group != nullptr);
    // Left folds the group of the current row, which goes to its title; Right opens it again.
    send_key(tree, Qt::Key_Left);
    CHECK_FALSE(group->isExpanded());
    CHECK(tree.currentItem() == group);
    CHECK_FALSE(panel.current());
    send_key(tree, Qt::Key_Right);
    CHECK(group->isExpanded());
    // Enter on a title folds and opens it too, and opens nothing.
    std::vector<CatalogueEntry> opened;
    QObject::connect(&panel, &ToolPanel::open_requested,
                     [&](const CatalogueEntry& chosen) { opened.push_back(chosen); });
    send_key(tree, Qt::Key_Return);
    CHECK_FALSE(group->isExpanded());
    send_key(tree, Qt::Key_Return);
    CHECK(group->isExpanded());
    CHECK(opened.empty());
    // Down goes on to the rows; Enter opens one.
    send_key(tree, Qt::Key_Down);
    REQUIRE(panel.current());
    const CatalogueEntry row = panel.current();
    send_key(tree, Qt::Key_Return);
    CHECK(opened == std::vector<CatalogueEntry>{row});
    // A letter typed in the list begins a search with it, in the search field.
    send_key(tree, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    CHECK(panel.search_field()->text() == QStringLiteral("c"));
    CHECK(panel.search_field()->hasFocus());
}

TEST_CASE("tool panel: Help in the menu and F1 ask for the help of a process",
          "[app][tool_panel]") {
    ShownPanel shown("tool-panel-help", QSize(ToolPanelMeasures::default_width, 600));
    ToolPanel& panel = shown.panel;
    std::vector<CatalogueEntry> asked;
    QObject::connect(&panel, &ToolPanel::help_requested,
                     [&](const CatalogueEntry& entry) { asked.push_back(entry); });
    // A process with a window has Help in its menu; one applied at once and a command have not.
    {
        const std::unique_ptr<QMenu> menu = panel.context_menu(process("curves"));
        auto* help = menu->findChild<QAction*>(QStringLiteral("tool_panel_help"));
        REQUIRE(help != nullptr);
        CHECK(help->shortcut() == QKeySequence(QKeySequence::HelpContents));
        help->trigger();
        CHECK(asked == std::vector<CatalogueEntry>{process("curves")});
    }
    CHECK(panel.context_menu(process("invert"))
              ->findChild<QAction*>(QStringLiteral("tool_panel_help")) == nullptr);
    CHECK(panel.context_menu(command("split_channels"))
              ->findChild<QAction*>(QStringLiteral("tool_panel_help")) == nullptr);
    // F1 on the current row asks as Help does, and opens nothing else.
    std::vector<CatalogueEntry> opened;
    QObject::connect(&panel, &ToolPanel::open_requested,
                     [&](const CatalogueEntry& chosen) { opened.push_back(chosen); });
    for (QTreeWidgetItemIterator it(panel.tree()); *it != nullptr; ++it) {
        panel.tree()->setCurrentItem(*it);
        if (panel.current() == process("curves")) {
            break;
        }
    }
    REQUIRE(panel.current() == process("curves"));
    send_key(*panel.tree(), Qt::Key_F1);
    CHECK(asked == std::vector<CatalogueEntry>{process("curves"), process("curves")});
    CHECK(opened.empty());
}

TEST_CASE("tool panel: the default width, and a width chosen is kept",
          "[app][tool_panel][main_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("tool-panel-width"));
    const auto settle = [] {
        for (int round = 0; round < 3; ++round) {
            QApplication::processEvents();
        }
    };
    {
        MainWindow window(pool, settings.settings);
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        settle();
        starbench::app::PanelDock& tools =
            *window.arrangement().dock(QStringLiteral("tool_panel_dock"));
        // 208 pixels by default, so that only the longest names are cut.
        CHECK(tools.width() == ToolPanelMeasures::default_width);
        window.resizeDocks({&tools}, {251}, Qt::Horizontal);
        settle();
        REQUIRE(tools.width() == 251);
        window.close();
    }
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    REQUIRE(window.restore_arrangement());
    window.show();
    settle();
    CHECK(window.arrangement().dock(QStringLiteral("tool_panel_dock"))->width() == 251);
}
