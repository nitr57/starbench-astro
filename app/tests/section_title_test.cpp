// SPDX-License-Identifier: GPL-3.0-or-later

// Titles and sections: the weight of titles and the active window's title told from an inactive
// one by its brightness and its accent line; the one section title of process windows, the
// Settings dialog and the groups of the process list; the symbol of a process before the title
// of its window, also minimised; and the height transition of folding, which leaves what lies
// above the folded part where it is and ends at once for the tests (switched off, or finished).

#include "app_test_support.h"
#include "floating_process_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_symbols.h"
#include "process_window.h"
#include "section_title.h"
#include "style.h"
#include "title_bar_contents.h"
#include "tool_panel.h"

#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QGroupBox>
#include <QImage>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QPainter>
#include <QStyleOption>
#include <QThreadPool>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include <string>

using starbench::app::FoldTransition;
using starbench::app::FoldTransitions;
using starbench::app::MainWindow;
using starbench::app::ParameterForm;
using starbench::app::SectionTitle;
using starbench::app::SectionTitleMeasures;
using starbench::app::ToolPanel;
using starbench::app::test::TestSettings;

namespace {

/// Switches the transitions of folding on or off for a test, and back off after it.
struct Transitions {
    explicit Transitions(FoldTransitions transitions) {
        starbench::app::set_fold_transitions(transitions);
    }
    ~Transitions() { starbench::app::set_fold_transitions(FoldTransitions::off); }
    Transitions(const Transitions&) = delete;
    Transitions& operator=(const Transitions&) = delete;
    Transitions(Transitions&&) = delete;
    Transitions& operator=(Transitions&&) = delete;
};

/// The highest contrast against the background of any pixel in the rectangle.
double strongest_contrast(const QImage& picture, const QRect& rect, const QColor& background) {
    double strongest = 1.0;
    const QRect inside = rect.intersected(picture.rect());
    for (int y = inside.top(); y <= inside.bottom(); ++y) {
        for (int x = inside.left(); x <= inside.right(); ++x) {
            strongest = std::max(
                strongest, starbench::app::contrast_ratio(picture.pixelColor(x, y), background));
        }
    }
    return strongest;
}

/// The left-most column of the rectangle with a pixel unlike the background; -1 for none.
int first_ink(const QImage& picture, const QRect& rect, const QColor& background) {
    const QRect inside = rect.intersected(picture.rect());
    for (int x = inside.left(); x <= inside.right(); ++x) {
        for (int y = inside.top(); y <= inside.bottom(); ++y) {
            if (picture.pixelColor(x, y) != background) {
                return x;
            }
        }
    }
    return -1;
}

/// A title bar of the style drawn into a picture, active or not, with a title.
QImage title_bar(bool active, const QString& title) {
    QWidget owner;
    owner.resize(320, 28);
    QStyleOptionTitleBar bar;
    bar.initFrom(&owner);
    bar.rect = QRect(0, 0, 320, 28);
    bar.text = title;
    bar.titleBarFlags =
        Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowMinimizeButtonHint;
    bar.subControls = QStyle::SC_TitleBarLabel;
    bar.state.setFlag(QStyle::State_Active, active);
    bar.titleBarState = active ? Qt::WindowActive : Qt::WindowNoState;
    QImage picture(bar.rect.size(), QImage::Format_RGB32);
    picture.fill(Qt::black);
    QPainter painter(&picture);
    painter.setFont(owner.font());
    QApplication::style()->drawComplexControl(QStyle::CC_TitleBar, &bar, &painter, &owner);
    painter.end();
    return picture;
}

/// A declaration with two sections, the second below the first.
starbench::ProcessDeclaration sectioned_declaration() {
    const auto real = [](std::string identifier, std::string label, std::string group) {
        return starbench::ParameterDeclaration{
            .identifier = std::move(identifier),
            .label = std::move(label),
            .help = "A number.",
            .kind = starbench::RealParameter{.default_value = 0.5,
                                             .minimum = 0.0,
                                             .maximum = 1.0,
                                             .step = 0.01,
                                             .scale = starbench::ControlScale::linear,
                                             .unit = "",
                                             .decimals = 2},
            .advanced = false,
            .group = std::move(group)};
    };
    starbench::ProcessDeclaration declaration;
    declaration.identifier = "sectioned_test";
    declaration.label = "Sectioned";
    declaration.summary = "A test.";
    declaration.description = "A test.";
    declaration.parameters = {real("plain", "Plain", ""), real("first", "First", "Shape"),
                              real("second", "Second", "Shape"), real("third", "Third", "Edges"),
                              real("fourth", "Fourth", "Edges")};
    return declaration;
}

/// The cover of a transition over the widget's area, shown or not.
QWidget* cover_of(const QWidget& parent) {
    return parent.findChild<QWidget*>(QStringLiteral("fold_transition"));
}

bool covered(const QWidget& parent) {
    const QWidget* cover = cover_of(parent);
    return cover != nullptr && cover->isVisible();
}

} // namespace

TEST_CASE("section titles: titles are medium, the active window's brighter with its accent line",
          "[app][section_title]") {
    // One weight for the titles of panels, sections and the active window in both themes.
    CHECK(starbench::app::title_weight == QFont::Medium);
    for (const auto theme : {starbench::app::Theme::dark, starbench::app::Theme::light}) {
        const starbench::app::Theme before = starbench::app::theme();
        starbench::app::set_theme(theme);
        CAPTURE(starbench::app::theme_key(theme).toStdString());
        const QImage active = title_bar(true, QStringLiteral("Statistics"));
        const QImage inactive = title_bar(false, QStringLiteral("Statistics"));
        const QColor accent = starbench::app::accent_colour();
        const QColor bar = starbench::app::title_bar_colour();
        // The accent line along the top edge: form as well as colour.
        CHECK(active.pixelColor(160, 0) == accent);
        CHECK(active.pixelColor(160, 1) == accent);
        CHECK(inactive.pixelColor(160, 1) != accent);
        // The title is brighter against the bar in the active window.
        const QRect label(10, 4, 200, 20);
        const double strong = strongest_contrast(active, label, bar);
        const double quiet = strongest_contrast(inactive, label, bar);
        CHECK(strong > quiet);
        CHECK(starbench::app::contrast_ratio(starbench::app::text_colour(), bar) >
              starbench::app::contrast_ratio(starbench::app::secondary_text_colour(), bar));
        starbench::app::set_theme(before);
    }
}

TEST_CASE("section titles: one title for process windows, the Settings dialog and the list",
          "[app][section_title]") {
    // A section title of a process window: the bar grey below its air, the chevron around 12
    // pixels and the title from 22 on.
    SectionTitle title(QStringLiteral("Shape"));
    title.resize(240, title.sizeHint().height());
    const int band = starbench::app::section_title_height(title.font());
    CHECK(band >= SectionTitleMeasures::band_height);
    CHECK(title.sizeHint().height() == band + 4);
    CHECK(title.open());
    const QImage picture = title.grab().toImage().convertToFormat(QImage::Format_RGB32);
    const QColor bar = starbench::app::bar_colour();
    CHECK(picture.pixelColor(200, title.height() - 2) == bar);
    const QRect chevron_box(SectionTitleMeasures::chevron_centre - 5, 4, 10, band);
    const int chevron = first_ink(picture, chevron_box, bar);
    CHECK(chevron >= SectionTitleMeasures::chevron_centre - 5);
    CHECK(chevron <= SectionTitleMeasures::chevron_centre);
    const int text = first_ink(picture, QRect(17, 4, 200, band), bar);
    CHECK(text >= SectionTitleMeasures::title_left - 1);
    CHECK(text <= SectionTitleMeasures::title_left + 4);
    // Space folds it, as a click does.
    bool clicked = false;
    QObject::connect(&title, &QAbstractButton::clicked, [&] { clicked = true; });
    title.click();
    CHECK(clicked);

    // A group of the Settings dialog: the same title without a chevron, in the secondary grey.
    QWidget page;
    auto* layout = new QVBoxLayout(&page);
    auto* group = new QGroupBox(QStringLiteral("Appearance"), &page);
    auto* inner = new QVBoxLayout(group);
    inner->addWidget(new QWidget(group));
    layout->addWidget(group);
    page.resize(300, 120);
    page.show();
    QApplication::processEvents();
    const QImage settings = group->grab().toImage().convertToFormat(QImage::Format_RGB32);
    QStyleOptionGroupBox option;
    option.initFrom(group);
    option.text = group->title();
    option.subControls = QStyle::SC_GroupBoxLabel | QStyle::SC_GroupBoxFrame;
    const QRect label = group->style()->subControlRect(QStyle::CC_GroupBox, &option,
                                                       QStyle::SC_GroupBoxLabel, group);
    const QColor surface = group->palette().color(group->backgroundRole());
    const double strongest = strongest_contrast(settings, label, surface);
    CHECK(strongest > 1.5);
    CHECK(strongest <=
          starbench::app::contrast_ratio(starbench::app::secondary_text_colour(), surface) + 0.05);

    // A group of the process list: the same measures, by the same function.
    CHECK(starbench::app::ToolPanelMeasures::chevron_centre ==
          SectionTitleMeasures::chevron_centre);
    CHECK(starbench::app::ToolPanelMeasures::title_left == SectionTitleMeasures::title_left);
    CHECK(starbench::app::ToolPanelMeasures::title_air == SectionTitleMeasures::air);
    TestSettings store_settings(QStringLiteral("section-title-list"));
    ToolPanel panel(store_settings.store);
    panel.resize(starbench::app::ToolPanelMeasures::default_width, 500);
    panel.show();
    QApplication::processEvents();
    QTreeWidgetItem* first = panel.tree()->topLevelItem(0);
    REQUIRE(first != nullptr);
    const QRect row = panel.tree()->visualItemRect(first);
    CHECK(row.height() - SectionTitleMeasures::first_air ==
          starbench::app::section_title_height(panel.tree()->font()));
}

TEST_CASE("section titles: a process window's title bar shows its process's symbol",
          "[app][section_title]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("section-title-symbol"));
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    QApplication::processEvents();
    starbench::app::ProcessWindow* process =
        window.open_process_window(starbench::app::test::process("midtone_stretch"));
    REQUIRE(process != nullptr);
    CHECK(starbench::app::has_process_symbol("midtone_stretch"));
    CHECK(process->property(starbench::app::title_symbol_property).toString() ==
          QStringLiteral("midtone_stretch"));
    auto* floating = qobject_cast<starbench::app::FloatingProcessWindow*>(process->parentWidget());
    REQUIRE(floating != nullptr);
    CHECK(starbench::app::title_symbol_of(floating) == QStringLiteral("midtone_stretch"));

    // The title starts after the symbol: the label of a bar with a symbol lies 22 pixels further
    // right than one without.
    QStyleOptionTitleBar bar;
    bar.initFrom(floating);
    bar.rect = QRect(0, 0, 300, 28);
    bar.titleBarFlags = Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint;
    const QRect with = QApplication::style()->subControlRect(QStyle::CC_TitleBar, &bar,
                                                             QStyle::SC_TitleBarLabel, floating);
    QWidget plain;
    const QRect without = QApplication::style()->subControlRect(QStyle::CC_TitleBar, &bar,
                                                                QStyle::SC_TitleBarLabel, &plain);
    CHECK(with.left() == without.left() + 22);
    CHECK(with.right() == without.right());

    // Minimised, the sub window's bar shows it too, and its title keeps a few letters.
    window.minimise_process_window(process);
    QApplication::processEvents();
    auto* sub = qobject_cast<QMdiSubWindow*>(process->parentWidget());
    REQUIRE(sub != nullptr);
    CHECK(starbench::app::title_symbol_of(sub) == QStringLiteral("midtone_stretch"));
    QStyleOptionTitleBar minimised;
    minimised.initFrom(sub);
    minimised.rect = QRect(0, 0, sub->width(), 28);
    minimised.titleBarFlags = sub->windowFlags();
    minimised.titleBarState = Qt::WindowMinimized;
    const QRect label = sub->style()->subControlRect(QStyle::CC_TitleBar, &minimised,
                                                     QStyle::SC_TitleBarLabel, sub);
    QFont font = sub->font();
    font.setWeight(starbench::app::title_weight);
    CHECK(label.width() >= 6 * QFontMetrics(font).averageCharWidth());
}

TEST_CASE("section titles: folding is a transition that leaves what lies above it",
          "[app][section_title]") {
    const starbench::ProcessDeclaration declaration = sectioned_declaration();
    ParameterForm form(declaration);
    form.resize(form.sizeHint());
    form.show();
    QApplication::processEvents();
    QAbstractButton* shape = form.section_header(QStringLiteral("Shape"));
    QAbstractButton* edges = form.section_header(QStringLiteral("Edges"));
    REQUIRE(shape != nullptr);
    REQUIRE(edges != nullptr);
    QWidget* first = form.findChild<QWidget*>(QStringLiteral("first"));
    REQUIRE(first != nullptr);

    SECTION("switched off for the tests, a fold ends at once") {
        CHECK_FALSE(starbench::app::fold_transitions_enabled());
        shape->click();
        CHECK_FALSE(covered(form));
        CHECK(form.section_folded(QStringLiteral("Shape")));
        CHECK_FALSE(first->isVisible());
        shape->click();
        CHECK_FALSE(form.section_folded(QStringLiteral("Shape")));
    }

    SECTION("switched on, it runs over the rows below the title and ends where it would") {
        const Transitions on(FoldTransitions::on);
        CHECK(starbench::app::fold_transitions_enabled());
        const int header_top = shape->mapTo(&form, QPoint(0, 0)).y();
        const int above = shape->mapTo(&form, QPoint(0, shape->height())).y();
        const QImage before = form.grab().toImage().convertToFormat(QImage::Format_RGB32);
        // Closing: the rows are folded at once, a cover draws them going.
        shape->click();
        CHECK(form.section_folded(QStringLiteral("Shape")));
        CHECK_FALSE(first->isVisible());
        CHECK(covered(form));
        // Nothing above the folded rows moves: the title and what lies above it are as before.
        CHECK(shape->mapTo(&form, QPoint(0, 0)).y() == header_top);
        const QImage during = form.grab().toImage().convertToFormat(QImage::Format_RGB32);
        REQUIRE(during.width() == before.width());
        CHECK(during.copy(0, 0, during.width(), above) == before.copy(0, 0, before.width(), above));
        // Finished at once, without waiting: the end state.
        FoldTransition::finish_all();
        CHECK_FALSE(covered(form));
        CHECK(form.section_folded(QStringLiteral("Shape")));
        CHECK(shape->mapTo(&form, QPoint(0, 0)).y() == header_top);
        // Opening again.
        shape->click();
        CHECK(covered(form));
        CHECK_FALSE(form.section_folded(QStringLiteral("Shape")));
        CHECK(first->isVisibleTo(&form));
        FoldTransition::finish_all();
        CHECK_FALSE(covered(form));
        CHECK(first->isVisible());
        // Switched off while one runs, it ends.
        edges->click();
        CHECK(covered(form));
        starbench::app::set_fold_transitions(FoldTransitions::off);
        CHECK_FALSE(covered(form));
        CHECK(form.section_folded(QStringLiteral("Edges")));
    }
}

TEST_CASE("section titles: a folded section says what it holds; a window may hide a section",
          "[app][section_title]") {
    const starbench::ProcessDeclaration declaration = sectioned_declaration();
    ParameterForm form(declaration);
    form.resize(form.sizeHint());
    form.show();
    QApplication::processEvents();
    CHECK(form.section_of_parameter(QStringLiteral("first")) == QStringLiteral("Shape"));
    CHECK(form.section_of_parameter(QStringLiteral("plain")).isEmpty());
    auto* shape = qobject_cast<SectionTitle*>(form.section_header(QStringLiteral("Shape")));
    REQUIRE(shape != nullptr);

    // The summary is drawn only while the section is folded; assistive technology reads it.
    form.set_section_summary(QStringLiteral("Shape"), QStringLiteral("round · 0.50"));
    CHECK(form.section_summary(QStringLiteral("Shape")) == QStringLiteral("round · 0.50"));
    CHECK(shape->accessibleDescription().contains(QStringLiteral("round · 0.50")));
    const QImage open = shape->grab().toImage();
    form.fold_section(QStringLiteral("Shape"), true);
    CHECK(shape->accessibleDescription() ==
          QStringLiteral("Folded; Space or Enter shows its settings. round · 0.50"));
    const QImage folded_with = shape->grab().toImage();
    form.set_section_summary(QStringLiteral("Shape"), QString());
    const QImage folded_without = shape->grab().toImage();
    CHECK(folded_with != folded_without);
    form.fold_section(QStringLiteral("Shape"), false);
    form.set_section_summary(QStringLiteral("Shape"), QStringLiteral("round · 0.50"));
    CHECK(shape->grab().toImage() == open);

    // Hidden, neither its title nor its rows show, folded or not; shown again, as it was.
    QWidget* third = form.findChild<QWidget*>(QStringLiteral("third"));
    REQUIRE(third != nullptr);
    CHECK(third->isVisible());
    form.hide_section(QStringLiteral("Edges"), true);
    CHECK(form.section_hidden(QStringLiteral("Edges")));
    CHECK_FALSE(form.section_header(QStringLiteral("Edges"))->isVisible());
    CHECK_FALSE(third->isVisible());
    form.fold_section(QStringLiteral("Edges"), false);
    CHECK_FALSE(third->isVisible());
    form.hide_section(QStringLiteral("Edges"), false);
    CHECK(form.section_header(QStringLiteral("Edges"))->isVisible());
    CHECK(third->isVisible());
}

TEST_CASE("section titles: a group of the process list folds in a transition too",
          "[app][section_title]") {
    TestSettings settings(QStringLiteral("section-title-fold-list"));
    ToolPanel panel(settings.store);
    panel.resize(starbench::app::ToolPanelMeasures::default_width, 700);
    panel.show();
    QApplication::processEvents();
    QTreeWidget& tree = *panel.tree();
    QTreeWidgetItem* group = tree.topLevelItem(0);
    REQUIRE(group != nullptr);
    REQUIRE(group->isExpanded());
    const QRect title = tree.visualItemRect(group);
    const QPoint point(title.center().x(), title.bottom() - 6);
    const auto click = [&] {
        QWidget& viewport = *tree.viewport();
        QMouseEvent press(QEvent::MouseButtonPress, point, viewport.mapToGlobal(point),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&viewport, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, point, viewport.mapToGlobal(point),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&viewport, &release);
    };

    const Transitions on(FoldTransitions::on);
    click();
    CHECK_FALSE(group->isExpanded());
    CHECK(covered(tree));
    // The title stays where it was.
    CHECK(tree.visualItemRect(group).top() == title.top());
    FoldTransition::finish_all();
    CHECK_FALSE(covered(tree));
    click();
    CHECK(group->isExpanded());
    CHECK(covered(tree));
    FoldTransition::finish_all();
    CHECK_FALSE(covered(tree));
    CHECK(tree.visualItemRect(group).top() == title.top());
}
