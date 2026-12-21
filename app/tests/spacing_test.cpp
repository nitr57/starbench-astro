// SPDX-License-Identifier: GPL-3.0-or-later

// The spacing of the program (spacing.h): no layout of the sources writes a margin or a spacing
// as a bare number, a layout that sets none gets the steps from the style, and the layouts of
// the windows as they are built (every process window and the Settings dialog) have margins and
// spacings among the steps.

#include "app_test_support.h"
#include "compute_devices.h"
#include "process_window.h"
#include "settings_dialog.h"
#include "spacing.h"

#include <starbench/history.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QBoxLayout>
#include <QDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QLayout>
#include <QSpacerItem>
#include <QStringList>
#include <QWidget>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>

using starbench::app::ComputeDevices;
using starbench::app::ProcessWindow;
using starbench::app::SettingsDialog;
using starbench::app::test::TestSettings;
namespace spacing = starbench::app::spacing;

namespace {

/// The calls that give a layout or a widget a margin or a spacing; the insertions take the place
/// of the space first, an index rather than a measure.
const std::regex& layout_call() {
    static const std::regex call(
        R"(\b(setContentsMargins|setSpacing|setHorizontalSpacing|setVerticalSpacing|addSpacing|)"
        R"(setMargin|QSpacerItem|insertSpacing|insertSpacerItem)\s*\()");
    return call;
}

/// A number of its own in the arguments of a call: not part of a name, not 0 (none), and not a
/// count that multiplies a measure (2 * spacing::related), which is no measure itself.
const std::regex& bare_number() {
    static const std::regex number(R"((^|[^\w.*\s])\s*([1-9]\d*|0\d+)(\.\d*)?\s*($|[^\w.*\s]))");
    return number;
}

/// The arguments of a call that are measures: all but the index of an insertion.
std::string measures_of(const std::string& call, const std::string& arguments) {
    if (call.rfind("insert", 0) != 0) {
        return arguments;
    }
    int depth = 0;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        depth += arguments[i] == '(' ? 1 : arguments[i] == ')' ? -1 : 0;
        if (arguments[i] == ',' && depth == 0) {
            return arguments.substr(i + 1);
        }
    }
    return {};
}

/// The text of a file without its comments, line by line as it stands.
std::string code_of(const std::filesystem::path& file) {
    std::ifstream stream(file);
    std::ostringstream code;
    std::string line;
    while (std::getline(stream, line)) {
        code << line.substr(0, line.find("//")) << '\n';
    }
    return code.str();
}

/// The places in the code where a layout call has a bare number among its arguments.
QStringList bare_numbers_in(const std::string& code, const QString& name) {
    QStringList places;
    for (auto match = std::sregex_iterator(code.begin(), code.end(), layout_call());
         match != std::sregex_iterator(); ++match) {
        const auto open = static_cast<std::size_t>(match->position(0) + match->length(0));
        std::size_t end = open;
        for (int depth = 1; end < code.size() && depth > 0; ++end) {
            depth += code[end] == '(' ? 1 : code[end] == ')' ? -1 : 0;
        }
        const std::string arguments = measures_of(match->str(1), code.substr(open, end - open - 1));
        if (std::regex_search(arguments, bare_number())) {
            const auto line = std::count(code.begin(), code.begin() + match->position(0), '\n') + 1;
            places << QStringLiteral("%1:%2").arg(name).arg(line);
        }
    }
    return places;
}

/// Where the layouts under widget (its own and those of its children) have a margin, a spacing
/// or a fixed space that is not one of the steps.
QStringList off_the_steps(const QWidget& widget) {
    QStringList found;
    const auto check = [&found](const QLayout& layout, const char* what, int measure) {
        if (!spacing::is_step(measure)) {
            const QWidget* owner = layout.parentWidget();
            found << QStringLiteral("%1 %2 %3 of a layout of %4 %5")
                         .arg(QString::fromLatin1(what))
                         .arg(measure)
                         .arg(QString::fromLatin1(layout.metaObject()->className()))
                         .arg(owner != nullptr
                                  ? QString::fromLatin1(owner->metaObject()->className())
                                  : QString())
                         .arg(owner != nullptr ? owner->objectName() : QString());
        }
    };
    std::vector<const QLayout*> layouts;
    const auto collect = [&layouts](const QLayout* layout, const auto& self) -> void {
        if (layout == nullptr) {
            return;
        }
        layouts.push_back(layout);
        for (int i = 0; i < layout->count(); ++i) {
            self(layout->itemAt(i)->layout(), self);
        }
    };
    collect(widget.layout(), collect);
    for (const QWidget* child : widget.findChildren<QWidget*>()) {
        collect(child->layout(), collect);
    }
    for (const QLayout* layout : layouts) {
        const QMargins margins = layout->contentsMargins();
        for (const int margin :
             {margins.left(), margins.top(), margins.right(), margins.bottom()}) {
            check(*layout, "margin", margin);
        }
        if (const auto* grid = qobject_cast<const QGridLayout*>(layout)) {
            check(*layout, "spacing", grid->horizontalSpacing());
            check(*layout, "spacing", grid->verticalSpacing());
        } else if (const auto* form = qobject_cast<const QFormLayout*>(layout)) {
            check(*layout, "spacing", form->horizontalSpacing());
            check(*layout, "spacing", form->verticalSpacing());
        } else {
            check(*layout, "spacing", layout->spacing());
        }
        for (int i = 0; i < layout->count(); ++i) {
            if (QSpacerItem* space = layout->itemAt(i)->spacerItem()) {
                // A fixed space (addSpacing), not a stretch.
                const QSize size = space->sizeHint();
                if ((space->expandingDirections() & (Qt::Horizontal | Qt::Vertical)) == 0) {
                    check(*layout, "space", std::max(size.width(), size.height()));
                }
            }
        }
    }
    return found;
}

} // namespace

TEST_CASE("spacing: the steps lie on a grid of 4 pixels and grow", "[app][spacing]") {
    int previous = -1;
    for (const int step : spacing::steps) {
        CHECK(step % 4 == 0);
        CHECK(step > previous);
        previous = step;
    }
    // The uses are steps, the closer the relation the smaller.
    for (const int use : {spacing::tight, spacing::list_inset, spacing::related,
                          spacing::panel_padding, spacing::form_rows, spacing::window_margin,
                          spacing::sections, spacing::blocks, spacing::option_label_indent}) {
        CHECK(spacing::is_step(use));
    }
    CHECK(spacing::tight < spacing::related);
    CHECK(spacing::related < spacing::form_rows);
    CHECK(spacing::form_rows < spacing::sections);
    CHECK(spacing::sections < spacing::blocks);
}

TEST_CASE("spacing: no layout of the sources writes a margin or a spacing as a number",
          "[app][spacing]") {
    // A number in a layout call is a step of spacing.h (or a measure named beside its use, with
    // its reason); 0, no margin, is the one number allowed. Comments do not count.
    CHECK(bare_numbers_in("layout->setContentsMargins(6, 0, 4, 2);", QStringLiteral("a")) ==
          QStringList{QStringLiteral("a:1")});
    CHECK(bare_numbers_in("row->addSpacing(\n    form_layout::row_spacing - 2);",
                          QStringLiteral("b")) == QStringList{QStringLiteral("b:1")});
    CHECK(bare_numbers_in("grid->setVerticalSpacing(spacing::step_1);\n"
                          "layout->setContentsMargins(0, 0, 0, 0);\n"
                          "row->setSpacing(spacing::related - tool_bar_item_spacing);",
                          QStringLiteral("c"))
              .isEmpty());
    // A count that multiplies a measure and the index of an insertion are no measures; the
    // measure inserted is.
    CHECK(bare_numbers_in("row->addSpacing(2 * spacing::related);\n"
                          "row->addSpacing(spacing::tight * 3);\n"
                          "row->insertSpacing(2, spacing::related);",
                          QStringLiteral("d"))
              .isEmpty());
    CHECK(bare_numbers_in("row->insertSpacing(2, 6);\nrow->addSpacing(2 + spacing::tight);",
                          QStringLiteral("e")) ==
          QStringList({QStringLiteral("e:1"), QStringLiteral("e:2")}));

    const std::filesystem::path sources =
        std::filesystem::path(STARBENCH_SOURCE_ROOT) / "app" / "src";
    REQUIRE(std::filesystem::is_directory(sources));
    std::size_t files = 0;
    QStringList places;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(sources)) {
        const std::string extension = entry.path().extension().string();
        if ((extension != ".cpp" && extension != ".h") || entry.path().filename() == "spacing.h") {
            continue;
        }
        ++files;
        places << bare_numbers_in(code_of(entry.path()),
                                  QString::fromStdString(entry.path().filename().string()));
    }
    CHECK(files > 100);
    CAPTURE(places.join(QStringLiteral(", ")).toStdString());
    CHECK(places.isEmpty());
}

TEST_CASE("spacing: a layout without margins or spacing of its own gets the steps",
          "[app][spacing]") {
    QDialog dialog;
    auto* layout = new QVBoxLayout(&dialog);
    auto* panel = new QWidget(&dialog);
    auto* form = new QFormLayout(panel);
    layout->addWidget(panel);
    CHECK(layout->contentsMargins() == QMargins(spacing::window_margin, spacing::window_margin,
                                                spacing::window_margin, spacing::window_margin));
    CHECK(layout->spacing() == spacing::related);
    CHECK(form->contentsMargins() == QMargins(spacing::panel_padding, spacing::panel_padding,
                                              spacing::panel_padding, spacing::panel_padding));
    CHECK(form->horizontalSpacing() == spacing::related);
    CHECK(form->verticalSpacing() == spacing::related);
}

TEST_CASE("spacing: the layouts of the process windows and the Settings dialog keep the steps",
          "[app][spacing]") {
    ComputeDevices devices;
    for (const starbench::Process* process : starbench::all_processes()) {
        INFO("process " << process->declaration().identifier);
        ProcessWindow window(*process, devices);
        window.show();
        QApplication::processEvents();
        const QStringList found = off_the_steps(window);
        CAPTURE(found.join(QStringLiteral("; ")).toStdString());
        CHECK(found.isEmpty());
    }

    const starbench::HistoryStorage storage{starbench::HistorySettings{}};
    TestSettings test(QStringLiteral("spacing"), std::nullopt, storage);
    SettingsDialog dialog(test.settings);
    dialog.show();
    QApplication::processEvents();
    const QStringList found = off_the_steps(dialog);
    CAPTURE(found.join(QStringLiteral("; ")).toStdString());
    CHECK(found.isEmpty());
}
