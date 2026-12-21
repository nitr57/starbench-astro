// SPDX-License-Identifier: GPL-3.0-or-later

// The parameter controls generated from the declarations, for every process of the engine.

#include "app_test_support.h"
#include "curve_editor.h"
#include "expression_editor.h"
#include "file_io.h"
#include "icons.h"
#include "matrix_editor.h"
#include "parameter_form.h"
#include "section_memory.h"
#include "section_title.h"
#include "small_widgets.h"
#include "stretch_editor.h"

#include <starbench/process.h>
#include <starbench/sky_mosaic.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QTest>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using starbench::app::ParameterForm;
using starbench::app::StretchEditor;
using starbench::app::to_qstring;

namespace {

/// A value of the parameter other than its default, which the control can show exactly.
starbench::ParameterValue other_value(const starbench::ParameterDeclaration& parameter) {
    return std::visit(
        [](const auto& kind) -> starbench::ParameterValue {
            using Kind = std::decay_t<decltype(kind)>;
            if constexpr (std::is_same_v<Kind, starbench::BooleanParameter>) {
                return !kind.default_value;
            } else if constexpr (std::is_same_v<Kind, starbench::ChoiceParameter>) {
                // Fixed, or listed where the program runs (the spectral curves).
                const auto options = starbench::choice_options(kind);
                return options.back().identifier == kind.default_value ? options.front().identifier
                                                                       : options.back().identifier;
            } else if constexpr (std::is_same_v<Kind, starbench::IntegerParameter>) {
                return kind.default_value == kind.maximum ? kind.minimum : kind.maximum;
            } else if constexpr (std::is_same_v<Kind, starbench::PointListParameter> ||
                                 std::is_same_v<Kind, starbench::TextParameter>) {
                // A text the process settles itself (the kept curves of Dual-Band Separation)
                // has no examples and no other value.
                return kind.examples.empty() ? starbench::ParameterValue(kind.default_value)
                                             : starbench::ParameterValue(kind.examples.front());
            } else {
                // A value a little above the minimum, rounded to the decimals shown.
                const double factor = std::pow(10.0, kind.decimals);
                double value =
                    std::round((kind.minimum + (kind.maximum - kind.minimum) * 0.37) * factor) /
                    factor;
                if (value == kind.default_value) {
                    value = kind.maximum;
                }
                return value;
            }
        },
        parameter.kind);
}

} // namespace

TEST_CASE("parameter form: one control per parameter, as declared", "[app][form]") {
    for (const starbench::Process* process : starbench::all_processes()) {
        const auto& declaration = process->declaration();
        INFO("process " << declaration.identifier);
        ParameterForm form(declaration);
        for (const starbench::ParameterDeclaration& parameter : declaration.parameters) {
            INFO("parameter " << parameter.identifier);
            const QString name = to_qstring(parameter.identifier);
            // The choice that names the target of the curves has no control: the form writes
            // its default and moves the points of an older set to their target. Nor has a text
            // the process settles itself, which the form keeps as it is given.
            if (starbench::app::test::has_no_control(declaration, parameter)) {
                CHECK(form.findChild<QWidget*>(name) == nullptr);
                continue;
            }
            std::visit(
                [&](const auto& kind) {
                    using Kind = std::decay_t<decltype(kind)>;
                    if constexpr (std::is_same_v<Kind, starbench::RealParameter>) {
                        auto* spin = form.findChild<QDoubleSpinBox*>(name);
                        REQUIRE(spin != nullptr);
                        const bool percent = form.multiscale_editor() &&
                                             parameter.identifier.ends_with("_reduction");
                        const double factor = percent ? 100.0 : 1.0;
                        CHECK(spin->minimum() == kind.minimum * factor);
                        CHECK(spin->maximum() == kind.maximum * factor);
                        CHECK(spin->singleStep() == kind.step * factor);
                        CHECK(spin->decimals() == (percent ? 0 : kind.decimals));
                        CHECK(spin->value() == kind.default_value * factor);
                        CHECK(spin->suffix() ==
                              (percent             ? QStringLiteral(" %")
                               : kind.unit.empty() ? QString()
                                                   : QStringLiteral(" ") + to_qstring(kind.unit)));
                        auto* slider = form.findChild<QSlider*>(name + QStringLiteral("_slider"));
                        REQUIRE(slider != nullptr);
                        CHECK(slider->maximum() > slider->minimum());
                        // The ends of the slider are the ends of the range.
                        slider->setValue(slider->maximum());
                        CHECK(spin->value() == kind.maximum * factor);
                        slider->setValue(slider->minimum());
                        CHECK(spin->value() == kind.minimum * factor);
                        spin->setValue(kind.default_value * factor);
                    } else if constexpr (std::is_same_v<Kind, starbench::IntegerParameter>) {
                        auto* spin = form.findChild<QSpinBox*>(name);
                        REQUIRE(spin != nullptr);
                        CHECK(spin->minimum() == kind.minimum);
                        CHECK(spin->maximum() == kind.maximum);
                        CHECK(spin->singleStep() == kind.step);
                        CHECK(spin->value() == kind.default_value);
                        CHECK(form.findChild<QSlider*>(name + QStringLiteral("_slider")) !=
                              nullptr);
                    } else if constexpr (std::is_same_v<Kind, starbench::BooleanParameter>) {
                        auto* box = form.findChild<QCheckBox*>(name);
                        REQUIRE(box != nullptr);
                        CHECK(box->isChecked() == kind.default_value);
                        CHECK(box->text() == to_qstring(parameter.label));
                    } else if constexpr (std::is_same_v<Kind, starbench::PointListParameter>) {
                        auto* editor = form.findChild<starbench::app::CurveEditor*>(name);
                        if (kind.stage) {
                            // A target of the curves: the shared editor, with its button chosen.
                            editor = form.target_editor();
                            REQUIRE(editor != nullptr);
                            auto* button =
                                qobject_cast<QToolButton*>(starbench::app::test::parameter_widget(
                                    form, declaration, parameter));
                            REQUIRE(button != nullptr);
                            button->click();
                        }
                        REQUIRE(editor != nullptr);
                        CHECK(editor->value() == kind.default_value);
                        CHECK(editor->x_box()->decimals() == kind.decimals);
                        CHECK(editor->y_box()->decimals() == kind.decimals);
                        CHECK(editor->examples_button()->menu()->actions().size() ==
                              static_cast<qsizetype>(kind.examples.size()));
                        CHECK(editor->plot()->focusPolicy() == Qt::StrongFocus);
                    } else if constexpr (std::is_same_v<Kind, starbench::TextParameter>) {
                        if (kind.names_image) {
                            // The name of another image: a list of the open images, "None"
                            // while none is chosen.
                            auto* combo = form.findChild<QComboBox*>(name);
                            REQUIRE(combo != nullptr);
                            CHECK(combo->currentData().toString() ==
                                  to_qstring(kind.default_value));
                            CHECK(combo->currentText() == QStringLiteral("None"));
                            return;
                        }
                        if (kind.names_images) {
                            // A list of images: the open images to tick, none ticked.
                            auto* list = form.findChild<QListWidget*>(name);
                            REQUIRE(list != nullptr);
                            for (int i = 0; i < list->count(); ++i) {
                                CHECK(list->item(i)->checkState() == Qt::Unchecked);
                            }
                            return;
                        }
                        if (kind.holds_matrix) {
                            // A matrix: a grid of number fields, the examples as templates.
                            auto* matrix = form.findChild<starbench::app::MatrixEditor*>(name);
                            REQUIRE(matrix != nullptr);
                            CHECK(matrix->text() == kind.default_value);
                            CHECK(matrix->templates_button()->menu()->actions().size() ==
                                  static_cast<qsizetype>(kind.examples.size()));
                            return;
                        }
                        auto* editor = form.findChild<starbench::app::ExpressionEditor*>(name);
                        REQUIRE(editor != nullptr);
                        CHECK(editor->text() == kind.default_value);
                        CHECK(editor->text_edit()->tabChangesFocus());
                        // The system's fixed-pitch font. Whether it is one depends on the fonts
                        // the system has (the offscreen platform on Windows has none but the
                        // program's), so that is checked only where the system's own is one.
                        const QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
                        CHECK(editor->text_edit()->font().family() == fixed.family());
                        if (QFontInfo(fixed).fixedPitch()) {
                            CHECK(QFontInfo(editor->text_edit()->font()).fixedPitch());
                        }
                        CHECK(editor->examples_button()->menu()->actions().size() ==
                              static_cast<qsizetype>(kind.examples.size()));
                        CHECK((editor->reference_button() != nullptr) == !kind.reference.empty());
                    } else if (auto* maker =
                                   form.findChild<QComboBox*>(name + QStringLiteral("_maker"))) {
                        // In two steps: every offered option is in the second list of one
                        // entry of the first, once; the default is chosen.
                        auto* model = form.findChild<QComboBox*>(name);
                        REQUIRE(model != nullptr);
                        CHECK(model->currentData().toString() == to_qstring(kind.default_value));
                        QStringList offered;
                        for (const auto& option : starbench::choice_options(kind)) {
                            if (starbench::option_offered(option)) {
                                offered << to_qstring(option.identifier);
                            }
                        }
                        QStringList listed;
                        for (int i = 0; i < maker->count(); ++i) {
                            maker->setCurrentIndex(i);
                            for (int k = 0; k < model->count(); ++k) {
                                if (model->itemData(k).isValid()) {
                                    listed << model->itemData(k).toString();
                                }
                            }
                        }
                        listed.sort();
                        offered.sort();
                        CHECK(listed == offered);
                        form.reset();
                    } else {
                        auto* combo = form.findChild<QComboBox*>(name);
                        REQUIRE(combo != nullptr);
                        // Fixed, or listed where the program runs (the spectral curves); the
                        // options of groups under the groups' titles, which have no value.
                        const auto options = starbench::choice_options(kind);
                        std::vector<int> items;
                        QStringList titles;
                        for (int i = 0; i < combo->count(); ++i) {
                            if (combo->itemData(i).isValid()) {
                                items.push_back(i);
                            } else {
                                titles << combo->itemText(i);
                            }
                        }
                        REQUIRE(items.size() == options.size());
                        QStringList groups;
                        for (std::size_t k = 0; k < items.size(); ++k) {
                            const auto& option = options[k];
                            CHECK(combo->itemText(items[k]) == to_qstring(option.label));
                            CHECK(combo->itemData(items[k]).toString() ==
                                  to_qstring(option.identifier));
                            if (!option.group.empty() &&
                                (groups.isEmpty() || groups.back() != to_qstring(option.group))) {
                                groups << to_qstring(option.group);
                            }
                        }
                        CHECK(titles == groups);
                        CHECK(combo->currentData().toString() == to_qstring(kind.default_value));
                    }
                },
                parameter.kind);
            if (const auto* points = std::get_if<starbench::PointListParameter>(&parameter.kind);
                points != nullptr && points->stage) {
                // Named by its button, in full for the tooltip and the screen reader.
                QWidget* button =
                    starbench::app::test::parameter_widget(form, declaration, parameter);
                REQUIRE(button != nullptr);
                CHECK(button->accessibleName() == to_qstring(parameter.label));
            } else if (form.multiscale_editor() &&
                       parameter.type() == starbench::ParameterType::real) {
                const auto* field = form.findChild<QDoubleSpinBox*>(name);
                CHECK(field->accessibleName().contains(to_qstring(parameter.group)));
                CHECK(field->accessibleName().contains(to_qstring(parameter.label)));
            } else if (parameter.type() != starbench::ParameterType::boolean) {
                auto* label = form.findChild<QLabel*>(name + QStringLiteral("_label"));
                REQUIRE(label != nullptr);
                // A single channel's stretch is labelled as that of all channels in its place,
                // and named in full to a screen reader.
                const starbench::ParameterDeclaration& shown = form.shown_parameter(parameter);
                CHECK(label->text() == to_qstring(shown.label));
                if (&shown != &parameter) {
                    CHECK(label->accessibleName() == to_qstring(parameter.label));
                }
            }
        }
        CHECK(form.parameters() == process->default_parameters());
        CHECK(form.problems().isEmpty());
    }
}

TEST_CASE("parameter form: values round-trip into a parameter set", "[app][form]") {
    for (const starbench::Process* process : starbench::all_processes()) {
        const auto& declaration = process->declaration();
        INFO("process " << declaration.identifier);
        ParameterForm form(declaration);
        // The open images a parameter that names one lists: its examples.
        form.set_image_names([&declaration] {
            QStringList names;
            for (const starbench::ParameterDeclaration& parameter : declaration.parameters) {
                if (const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind);
                    text != nullptr && text->names_image) {
                    for (const std::string& example : text->examples) {
                        names << to_qstring(example);
                    }
                } else if (text != nullptr && text->names_images) {
                    // A list of images: every name of its examples, one per line.
                    for (const std::string& example : text->examples) {
                        for (const std::string& listed : starbench::field_names(example)) {
                            names << to_qstring(listed);
                        }
                    }
                }
            }
            // Open images have names of their own: a name in two examples is one image.
            names.removeDuplicates();
            return names;
        });
        QSignalSpy changed(&form, &ParameterForm::changed);

        // Through the controls, as a user sets them. Choosing the maker of a choice in two
        // steps notifies too, where it changes the value.
        starbench::ParameterSet expected = process->default_parameters();
        starbench::ParameterSet with_shown = process->default_parameters();
        int editable = 0;
        int makers = 0;
        // Values that an option chosen earlier set already (ChoiceOption::also_sets): their
        // controls do not notify again.
        int preset = 0;
        for (const starbench::ParameterDeclaration& parameter : declaration.parameters) {
            const starbench::ParameterValue value = other_value(parameter);
            // The choice that names the target of the curves has no control (each target has a
            // list of its own); it is read with the sets below.
            if (starbench::app::test::chooses_curve_target(declaration, parameter)) {
                continue;
            }
            if (value == parameter.default_value()) {
                // A choice listed where the program runs with one option (the sensor curves of
                // a program with no curve imported) has no other value.
                continue;
            }
            const QString name = to_qstring(parameter.identifier);
            with_shown.set(parameter.identifier, value);
            expected.set(parameter.identifier, value);
            ++editable;
            const auto* points = std::get_if<starbench::PointListParameter>(&parameter.kind);
            if (points != nullptr && points->stage) {
                // A target of the curves: its button, then the first example.
                auto* button = qobject_cast<QToolButton*>(
                    starbench::app::test::parameter_widget(form, declaration, parameter));
                REQUIRE(button != nullptr);
                button->click();
                REQUIRE(form.target_editor() != nullptr);
                form.target_editor()->examples_button()->menu()->actions().front()->trigger();
            } else if (auto* curve = form.findChild<starbench::app::CurveEditor*>(name)) {
                // The first example, from the menu of examples.
                curve->examples_button()->menu()->actions().front()->trigger();
            } else if (auto* matrix = form.findChild<starbench::app::MatrixEditor*>(name)) {
                matrix->templates_button()->menu()->actions().front()->trigger();
            } else if (auto* text = form.findChild<starbench::app::ExpressionEditor*>(name)) {
                text->examples_button()->menu()->actions().front()->trigger();
            } else if (auto* list = form.findChild<QListWidget*>(name)) {
                // The names of the value ticked, in the order of the list; each tick notifies,
                // and the parameter counts once.
                const std::vector<std::string> wanted =
                    starbench::field_names(std::get<std::string>(value));
                int ticks = 0;
                for (int i = 0; i < list->count(); ++i) {
                    const std::string item =
                        list->item(i)->data(Qt::UserRole).toString().toStdString();
                    if (std::find(wanted.begin(), wanted.end(), item) != wanted.end()) {
                        list->item(i)->setCheckState(Qt::Checked);
                        ++ticks;
                    }
                }
                makers += std::max(0, ticks - 1);
            } else if (auto* spin = form.findChild<QDoubleSpinBox*>(name)) {
                const bool percent =
                    form.multiscale_editor() && parameter.identifier.ends_with("_reduction");
                spin->setValue(std::get<double>(value) * (percent ? 100.0 : 1.0));
            } else if (auto* integer = form.findChild<QSpinBox*>(name)) {
                integer->setValue(static_cast<int>(std::get<std::int64_t>(value)));
            } else if (auto* box = form.findChild<QCheckBox*>(name)) {
                box->setChecked(std::get<bool>(value));
            } else if (auto* combo = form.findChild<QComboBox*>(name)) {
                const QString wanted = to_qstring(std::get<std::string>(value));
                if (auto* maker = form.findChild<QComboBox*>(name + QStringLiteral("_maker"))) {
                    for (int i = 0; i < maker->count() && combo->findData(wanted) < 0; ++i) {
                        const qsizetype before = changed.count();
                        maker->setCurrentIndex(i);
                        makers += static_cast<int>(changed.count() - before);
                    }
                    if (combo->currentData().toString() == wanted) {
                        // The maker's first model is the value: no second notification.
                        --makers;
                    }
                }
                REQUIRE(combo->findData(wanted) >= 0);
                combo->setCurrentIndex(combo->findData(wanted));
                const auto* choice = std::get_if<starbench::ChoiceParameter>(&parameter.kind);
                for (const auto& option :
                     choice != nullptr ? choice->options : std::vector<starbench::ChoiceOption>{}) {
                    if (option.identifier != std::get<std::string>(value)) {
                        continue;
                    }
                    for (const auto& [identifier, companion] : option.also_sets) {
                        for (const auto& other : declaration.parameters) {
                            if (other.identifier == identifier && companion == other_value(other) &&
                                companion != other.default_value()) {
                                ++preset;
                            }
                        }
                    }
                }
            } else {
                FAIL("no control for " << parameter.identifier);
            }
        }
        CHECK(form.parameters() == expected);
        CHECK(changed.count() == editable + makers - preset);

        // Back to the defaults with one notification, and from a set.
        changed.clear();
        form.reset();
        CHECK(form.parameters() == process->default_parameters());
        CHECK(changed.count() == (editable > 0 ? 1 : 0));
        form.set_parameters(expected);
        CHECK(form.parameters() == expected);
        changed.clear();
        form.set_parameters(with_shown);
        CHECK(form.parameters() == with_shown);
        CHECK(changed.count() == (with_shown == expected ? 0 : 1));
    }
}

TEST_CASE("parameter form: a choice alone set from a set notifies, as values set all at once",
          "[app][form]") {
    const auto& process = starbench::app::test::process("generalised_hyperbolic_stretch");
    ParameterForm form(process.declaration());
    std::vector<bool> all_at_once;
    QObject::connect(&form, &ParameterForm::changed,
                     [&] { all_at_once.push_back(form.setting_all()); });
    starbench::ParameterSet values = process.default_parameters();
    values.set("curve", std::string("linear"));
    form.set_parameters(values);
    CHECK(all_at_once == std::vector<bool>{true});
    // What the choice enables follows it.
    CHECK_FALSE(form.findChild<QWidget*>(QStringLiteral("stretch_factor"))->isEnabled());
    // The same set again changes nothing and says nothing.
    form.set_parameters(values);
    CHECK(all_at_once.size() == 1);
    // A choice of the user is one control changed.
    auto* curve = form.findChild<QComboBox*>(QStringLiteral("curve"));
    REQUIRE(curve != nullptr);
    curve->setCurrentIndex(curve->findData(to_qstring(
        std::get<std::string>(process.declaration().parameters.front().default_value()))));
    CHECK(all_at_once == std::vector<bool>{true, false});
    CHECK_FALSE(form.setting_all());
}

TEST_CASE("parameter form: a section per group, the advanced ones folded at first", "[app][form]") {
    for (const starbench::Process* process : starbench::all_processes()) {
        const auto& declaration = process->declaration();
        INFO("process " << declaration.identifier);
        ParameterForm form(declaration);
        form.show();
        if (form.multiscale_editor()) {
            // These groups are the columns of the scale table.
            CHECK(form.sections().isEmpty());
            for (const auto& parameter : declaration.parameters) {
                const auto* control = form.findChild<QWidget*>(to_qstring(parameter.identifier));
                REQUIRE(control != nullptr);
                CHECK(control->isVisible());
            }
            continue;
        }
        // The groups in their order, and the advanced parameters without one at the end.
        QStringList expected;
        bool ungrouped_advanced = false;
        for (const auto& parameter : declaration.parameters) {
            if (parameter.group.empty()) {
                ungrouped_advanced = ungrouped_advanced || parameter.advanced;
            } else if (expected.isEmpty() || expected.back() != to_qstring(parameter.group)) {
                expected << to_qstring(parameter.group);
            }
        }
        if (ungrouped_advanced) {
            expected << QStringLiteral("Fine tuning");
        }
        CHECK(form.sections() == expected);
        const auto section_of = [](const starbench::ParameterDeclaration& parameter) {
            return parameter.group.empty() && parameter.advanced ? QStringLiteral("Fine tuning")
                                                                 : to_qstring(parameter.group);
        };
        // Folded at first: the sections of advanced parameters and those the declaration names.
        const auto folded_at_first = [&](const starbench::ParameterDeclaration& parameter) {
            return parameter.advanced ||
                   std::find(declaration.folded_groups.begin(), declaration.folded_groups.end(),
                             parameter.group) != declaration.folded_groups.end();
        };
        auto* grid = form.findChild<QGridLayout*>(QStringLiteral("rows"));
        REQUIRE(grid != nullptr);
        const auto row_of = [&](QWidget* widget) {
            int row = 0;
            int column = 0;
            int rows = 0;
            int columns = 0;
            grid->getItemPosition(grid->indexOf(widget), &row, &column, &rows, &columns);
            return row;
        };
        // The headers: named, reachable by the keyboard, below each other in their order.
        int previous_row = -1;
        for (const QString& group : expected) {
            INFO("section " << group.toStdString());
            QAbstractButton* header = form.section_header(group);
            REQUIRE(header != nullptr);
            CHECK(header->objectName().startsWith(QStringLiteral("section_")));
            CHECK(form.findChild<QAbstractButton*>(header->objectName()) == header);
            CHECK(header->accessibleName() == header->text());
            CHECK((header->focusPolicy() & Qt::TabFocus) != 0);
            CHECK(header->isVisible());
            CHECK(row_of(header) > previous_row);
            previous_row = row_of(header);
        }
        const starbench::ParameterSet defaults = process->default_parameters();
        const auto check_visibility = [&](const QString& unfolded) {
            for (const auto& parameter : declaration.parameters) {
                INFO("parameter " << parameter.identifier << ", unfolded "
                                  << unfolded.toStdString());
                const QString name = to_qstring(parameter.identifier);
                if (starbench::app::test::has_no_control(declaration, parameter)) {
                    continue;
                }
                // A target of the curves: its button, in the row of the shared editor.
                QWidget* control =
                    starbench::app::test::parameter_widget(form, declaration, parameter);
                // A choice in two steps: the row's field holds both lists.
                if (auto* maker = form.findChild<QComboBox*>(name + QStringLiteral("_maker"))) {
                    control = maker->parentWidget();
                }
                REQUIRE(control != nullptr);
                const QString section = section_of(parameter);
                // A row that means nothing for the values is not shown (ParameterCondition::
                // hide).
                if (parameter.used_when && parameter.used_when->hide &&
                    !starbench::parameter_used(parameter, defaults)) {
                    CHECK(control->isHidden());
                    continue;
                }
                // Nor is one of a target the stretch editor does not edit.
                if (const StretchEditor* stretch = form.stretch_editor();
                    stretch != nullptr && !stretch->row_shown(parameter.identifier)) {
                    CHECK(control->isHidden());
                    continue;
                }
                CHECK(control->isVisible() ==
                      (!folded_at_first(parameter) || (!section.isEmpty() && section == unfolded)));
                CHECK(form.section_folded(section) == (control->isHidden()));
                if (!section.isEmpty()) {
                    // A row lies below the header of its section.
                    CHECK(row_of(control) > row_of(form.section_header(section)));
                }
            }
        };
        check_visibility(QString());
        for (const QString& group : expected) {
            QAbstractButton* header = form.section_header(group);
            const bool folded = form.section_folded(group);
            if (!folded) {
                continue;
            }
            header->click();
            CHECK_FALSE(form.section_folded(group));
            check_visibility(group);
            header->click();
            CHECK(form.section_folded(group));
        }
        check_visibility(QString());
    }
}

TEST_CASE("parameter form: the rows scroll only where allowed and short of height", "[app][form]") {
    for (const starbench::Process* process : starbench::all_processes()) {
        const auto& declaration = process->declaration();
        INFO("process " << declaration.identifier);
        // In a window, as in a process window: a form of its own would keep its layout's least
        // size.
        QWidget host;
        ParameterForm plain(declaration);
        ParameterForm scrolling(declaration, &host);
        scrolling.allow_scrolling();
        for (ParameterForm* form : {&plain, &scrolling}) {
            form->fold_all_sections(false);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        }
        // The same height where everything fits, and at most a scroll bar wider: the rows at
        // their least width always have room beside the bar, or they would be cut at the sides.
        // A form that may not scroll keeps its least height.
        CHECK(scrolling.sizeHint().height() == plain.sizeHint().height());
        CHECK(scrolling.sizeHint().width() >= plain.sizeHint().width());
        CHECK(scrolling.sizeHint().width() <=
              plain.sizeHint().width() + QScrollBar().sizeHint().width());
        CHECK(plain.minimumSizeHint().height() == plain.layout()->minimumSize().height());
        const int least = scrolling.minimumSizeHint().height();
        CHECK(least <= plain.minimumSizeHint().height());
        CHECK(scrolling.minimumSizeHint().width() >= plain.minimumSizeHint().width());
        host.resize(scrolling.sizeHint() + QSize(0, 100));
        scrolling.resize(scrolling.sizeHint());
        host.show();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        CHECK_FALSE(scrolling.rows_scroll());
        CHECK_FALSE(scrolling.findChild<QScrollBar*>()->isVisible());
        // As low as it goes: the rows scroll where that made it lower, a stretch editor keeps its
        // least height.
        // The least height as shown: a text of a steady height (the clipping line of a stretch
        // editor) knows the lines it keeps once a layout has given it its width (steady_text.h).
        const int least_shown = scrolling.minimumSizeHint().height();
        CHECK(least_shown >= least);
        scrolling.resize(scrolling.sizeHint().width(), least_shown);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        CHECK(scrolling.rows_scroll() == (least_shown < plain.minimumSizeHint().height()));
        // Scrolling or not, the rows are as wide as what is seen of them: nothing is cut at the
        // sides, and the area has nothing to scroll sideways.
        auto* area = scrolling.findChild<QAbstractScrollArea*>(QStringLiteral("rows_area"));
        REQUIRE(area != nullptr);
        CHECK(scrolling.findChild<QWidget*>(QStringLiteral("rows"))->width() <=
              area->viewport()->width());
        CHECK(area->horizontalScrollBar()->maximum() == 0);
        if (QWidget* editor = scrolling.stretch_editor()) {
            CHECK(editor->height() == editor->minimumSizeHint().height());
        }
        host.hide();
    }
}

TEST_CASE("parameter form: the columns of every section line up", "[app][form]") {
    for (const starbench::Process* process : starbench::all_processes()) {
        const auto& declaration = process->declaration();
        INFO("process " << declaration.identifier);
        ParameterForm form(declaration);
        form.fold_all_sections(false);
        form.resize(form.sizeHint());
        form.show();
        auto* grid = form.findChild<QGridLayout*>(QStringLiteral("rows"));
        REQUIRE(grid != nullptr);
        if (form.multiscale_editor()) {
            // One pair of columns per setting, shared by every scale.
            for (const QString& setting : {QStringLiteral("amount"), QStringLiteral("threshold"),
                                           QStringLiteral("reduction")}) {
                const auto field = [&](int scale, const QString& suffix) {
                    const QString name = QStringLiteral("scale_%1_%2").arg(scale).arg(setting);
                    auto* widget = form.findChild<QWidget*>(name + suffix);
                    REQUIRE(widget != nullptr);
                    return widget;
                };
                for (int scale = 2; scale <= 128; scale *= 2) {
                    CHECK(field(scale, {})->x() == field(1, {})->x());
                    CHECK(field(scale, QStringLiteral("_slider"))->x() ==
                          field(1, QStringLiteral("_slider"))->x());
                }
            }
            continue;
        }
        // One grid for all sections: labels in the first column, sliders in the second and
        // number fields in the third, whatever section they are in.
        std::optional<int> label_left;
        std::optional<int> slider_left;
        std::optional<int> field_left;
        for (const auto& parameter : declaration.parameters) {
            INFO("parameter " << parameter.identifier);
            const QString name = to_qstring(parameter.identifier);
            auto* slider = form.findChild<QSlider*>(name + QStringLiteral("_slider"));
            if (slider == nullptr) {
                continue;
            }
            const auto* label = form.findChild<QLabel*>(name + QStringLiteral("_label"));
            const auto* field = form.findChild<QWidget*>(name);
            REQUIRE(label != nullptr);
            REQUIRE(field != nullptr);
            CHECK(label->x() == label_left.value_or(label->x()));
            CHECK(slider->x() == slider_left.value_or(slider->x()));
            CHECK(field->x() == field_left.value_or(field->x()));
            CHECK(field->width() == field->minimumWidth());
            label_left = label->x();
            slider_left = slider->x();
            field_left = field->x();
        }
        // The controls stay where they are while the other sections fold: the labels' column
        // keeps the width of the widest label of any section.
        for (const QString& section : form.sections()) {
            INFO("only " << section.toStdString() << " open");
            form.fold_all_sections(true);
            form.fold_section(section, false);
            QApplication::processEvents();
            for (const auto& parameter : declaration.parameters) {
                const QString name = to_qstring(parameter.identifier);
                auto* slider = form.findChild<QSlider*>(name + QStringLiteral("_slider"));
                if (slider != nullptr && slider->isVisible()) {
                    INFO("parameter " << parameter.identifier);
                    CHECK(slider->x() == slider_left.value_or(slider->x()));
                }
            }
        }
    }
}

namespace {

/// A process of two plain parameters, a group, a group of advanced ones and an advanced
/// parameter without a group.
starbench::ProcessDeclaration grouped_declaration() {
    const auto real = [](std::string identifier, std::string label, std::string group,
                         bool advanced) {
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
            .advanced = advanced,
            .group = std::move(group)};
    };
    starbench::ProcessDeclaration declaration;
    declaration.identifier = "grouped_test";
    declaration.label = "Grouped";
    declaration.summary = "A test.";
    declaration.description = "A test.";
    declaration.parameters = {real("plain", "Plain", "", false),
                              real("first", "First", "Shape", false),
                              real("second", "Second", "Shape", false),
                              real("quiet", "Quiet", "", true),
                              real("third", "Third", "Edges and limits", true),
                              real("fourth", "Fourth", "Edges and limits", true)};
    return declaration;
}

} // namespace

TEST_CASE("parameter form: sections in the order of the declaration", "[app][form]") {
    const starbench::ProcessDeclaration declaration = grouped_declaration();
    ParameterForm form(declaration);
    form.show();
    CHECK(form.sections() == QStringList{QStringLiteral("Shape"),
                                         QStringLiteral("Edges and limits"),
                                         QStringLiteral("Fine tuning")});
    QAbstractButton* shape = form.section_header(QStringLiteral("Shape"));
    QAbstractButton* edges = form.section_header(QStringLiteral("Edges and limits"));
    QAbstractButton* fine = form.section_header(QStringLiteral("Fine tuning"));
    REQUIRE(shape != nullptr);
    REQUIRE(edges != nullptr);
    REQUIRE(fine != nullptr);
    CHECK(shape->objectName() == QStringLiteral("section_shape"));
    CHECK(edges->objectName() == QStringLiteral("section_edges_and_limits"));
    CHECK(fine->objectName() == QStringLiteral("section_fine_tuning"));
    CHECK(shape->text() == QStringLiteral("Shape"));
    CHECK(fine->text() == QStringLiteral("Fine tuning"));
    CHECK(form.section_header(QStringLiteral("Plain")) == nullptr);
    // Plain rows first without a header, then each section below its header; the advanced
    // parameter without a group at the end.
    auto* grid = form.findChild<QGridLayout*>(QStringLiteral("rows"));
    REQUIRE(grid != nullptr);
    const auto row_of = [&](QWidget* widget) {
        REQUIRE(widget != nullptr);
        int row = 0;
        int column = 0;
        int rows = 0;
        int columns = 0;
        grid->getItemPosition(grid->indexOf(widget), &row, &column, &rows, &columns);
        return row;
    };
    const auto control = [&](const char* name) {
        return form.findChild<QWidget*>(QString::fromLatin1(name));
    };
    const std::vector<QWidget*> order{control("plain"),  shape, control("first"),
                                      control("second"), edges, control("third"),
                                      control("fourth"), fine,  control("quiet")};
    for (std::size_t i = 1; i < order.size(); ++i) {
        CHECK(row_of(order[i]) == row_of(order[i - 1]) + 1);
    }
    // The sections of advanced parameters start folded; the others open.
    CHECK_FALSE(form.section_folded(QStringLiteral("Shape")));
    CHECK(form.section_folded(QStringLiteral("Edges and limits")));
    CHECK(form.section_folded(QStringLiteral("Fine tuning")));
    CHECK(control("first")->isVisible());
    CHECK_FALSE(control("third")->isVisible());
    CHECK_FALSE(control("quiet")->isVisible());
    // The chevron of a header points right while folded, down while open.
    CHECK(static_cast<starbench::app::SectionTitle*>(shape)->open());
    CHECK_FALSE(static_cast<starbench::app::SectionTitle*>(edges)->open());
    // The form is as wide folded as unfolded, so that a window keeps its width.
    const int width = form.sizeHint().width();
    form.fold_all_sections(false);
    CHECK(form.sizeHint().width() == width);
    form.fold_all_sections(true);
    CHECK(form.sizeHint().width() == width);
    CHECK(form.section_folded(QStringLiteral("Shape")));
    // Folded, only the header shows.
    CHECK(shape->isVisible());
    CHECK_FALSE(control("first")->isVisible());
    CHECK_FALSE(form.findChild<QWidget*>(QStringLiteral("first_label"))->isVisible());
    CHECK_FALSE(form.findChild<QWidget*>(QStringLiteral("first_slider"))->isVisible());
    CHECK(control("plain")->isVisible());
}

TEST_CASE("parameter form: a section folds by mouse and keyboard", "[app][form]") {
    const starbench::ProcessDeclaration declaration = grouped_declaration();
    ParameterForm form(declaration);
    form.resize(form.sizeHint());
    form.show();
    REQUIRE(QTest::qWaitForWindowExposed(&form));
    QSignalSpy toggled(&form, &ParameterForm::sections_toggled);
    QAbstractButton* shape = form.section_header(QStringLiteral("Shape"));
    REQUIRE(shape != nullptr);
    auto* first = form.findChild<QWidget*>(QStringLiteral("first"));

    // A click on the chevron folds the section, one on the title unfolds it.
    const QPoint chevron(shape->height() / 2, shape->height() / 2);
    QTest::mouseClick(shape, Qt::LeftButton, Qt::NoModifier, chevron);
    CHECK(form.section_folded(QStringLiteral("Shape")));
    CHECK_FALSE(first->isVisible());
    CHECK(toggled.count() == 1);
    const QPoint title(shape->height() + 12, shape->height() / 2);
    QTest::mouseClick(shape, Qt::LeftButton, Qt::NoModifier, title);
    CHECK_FALSE(form.section_folded(QStringLiteral("Shape")));
    CHECK(first->isVisible());
    // The empty rest of the header does nothing.
    QTest::mouseClick(shape, Qt::LeftButton, Qt::NoModifier,
                      QPoint(shape->width() - 4, shape->height() / 2));
    CHECK_FALSE(form.section_folded(QStringLiteral("Shape")));

    // The keyboard reaches the header with Tab from the row above it, before the rows of the
    // section; Space and Enter fold and unfold.
    form.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&form));
    form.findChild<QWidget*>(QStringLiteral("plain"))->setFocus(Qt::TabFocusReason);
    bool reached = false;
    for (int i = 0; i < 4 && !reached && !first->hasFocus(); ++i) {
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        reached = shape->hasFocus();
    }
    CHECK(reached);
    QTest::keyClick(shape, Qt::Key_Space);
    CHECK(form.section_folded(QStringLiteral("Shape")));
    QTest::keyClick(shape, Qt::Key_Return);
    CHECK_FALSE(form.section_folded(QStringLiteral("Shape")));
    QTest::keyClick(shape, Qt::Key_Enter);
    CHECK(form.section_folded(QStringLiteral("Shape")));
    CHECK(shape->accessibleDescription().startsWith(QStringLiteral("Folded")));
    QTest::keyClick(shape, Qt::Key_Space);
    CHECK_FALSE(form.section_folded(QStringLiteral("Shape")));
    CHECK(shape->accessibleDescription().startsWith(QStringLiteral("Open")));
}

TEST_CASE("parameter form: folded sections are remembered per process, also by Reset",
          "[app][form]") {
    starbench::app::test::TestSettings settings(QStringLiteral("form-sections"));
    const starbench::ProcessDeclaration declaration = grouped_declaration();
    {
        starbench::app::SectionMemory memory(&settings.store);
        ParameterForm form(declaration);
        form.remember_sections(memory);
        // As declared, while nothing is remembered.
        CHECK_FALSE(form.section_folded(QStringLiteral("Shape")));
        CHECK(form.section_folded(QStringLiteral("Edges and limits")));
        form.section_header(QStringLiteral("Shape"))->click();
        form.section_header(QStringLiteral("Edges and limits"))->click();
        // Folding by a call is not the user's choice and is not remembered.
        form.fold_section(QStringLiteral("Fine tuning"), false);
        // Reset sets the values, not the sections.
        form.findChild<QDoubleSpinBox*>(QStringLiteral("first"))->setValue(0.25);
        form.reset();
        CHECK(form.section_folded(QStringLiteral("Shape")));
        CHECK_FALSE(form.section_folded(QStringLiteral("Edges and limits")));

        // Another window of the process in the same session folds them so.
        ParameterForm again(declaration);
        again.remember_sections(memory);
        CHECK(again.section_folded(QStringLiteral("Shape")));
        CHECK_FALSE(again.section_folded(QStringLiteral("Edges and limits")));
        CHECK(again.section_folded(QStringLiteral("Fine tuning")));
        // Another process is not touched.
        starbench::ProcessDeclaration other = grouped_declaration();
        other.identifier = "other_grouped_test";
        ParameterForm another(other);
        another.remember_sections(memory);
        CHECK_FALSE(another.section_folded(QStringLiteral("Shape")));
        CHECK(another.section_folded(QStringLiteral("Edges and limits")));
    }
    // At the next start, from the settings.
    starbench::app::SectionMemory memory(&settings.store);
    ParameterForm form(declaration);
    form.remember_sections(memory);
    CHECK(form.section_folded(QStringLiteral("Shape")));
    CHECK_FALSE(form.section_folded(QStringLiteral("Edges and limits")));
    CHECK(form.section_folded(QStringLiteral("Fine tuning")));
    // Unfolded again, it is so the time after.
    form.section_header(QStringLiteral("Shape"))->click();
    starbench::app::SectionMemory restarted(&settings.store);
    ParameterForm last(declaration);
    last.remember_sections(restarted);
    CHECK_FALSE(last.section_folded(QStringLiteral("Shape")));
}

TEST_CASE("parameter form: a row that does not apply stays in its section, disabled",
          "[app][form]") {
    const auto& process = starbench::app::test::process("generalised_hyperbolic_stretch");
    ParameterForm form(process.declaration());
    form.show();
    CHECK(form.sections() == QStringList{QStringLiteral("Stretch"), QStringLiteral("Points"),
                                         QStringLiteral("Colour and inverse")});
    // The points start folded, for room; the histogram has their handles.
    CHECK(form.section_folded(QStringLiteral("Points")));
    form.fold_section(QStringLiteral("Points"), false);
    auto* curve = form.findChild<QComboBox*>(QStringLiteral("curve"));
    REQUIRE(curve != nullptr);
    curve->setCurrentIndex(curve->findData(QStringLiteral("linear")));
    for (const char* name : {"stretch_factor", "local_intensity", "symmetry_point",
                             "shadow_protection", "highlight_protection"}) {
        INFO(name);
        auto* control = form.findChild<QWidget*>(QString::fromLatin1(name));
        REQUIRE(control != nullptr);
        CHECK(control->isVisible());
        CHECK_FALSE(control->isEnabled());
    }
    CHECK(form.findChild<QWidget*>(QStringLiteral("black_point"))->isEnabled());
    // Folded and unfolded, a disabled row stays disabled.
    form.fold_section(QStringLiteral("Stretch"), true);
    form.fold_section(QStringLiteral("Stretch"), false);
    CHECK(form.findChild<QWidget*>(QStringLiteral("stretch_factor"))->isVisible());
    CHECK_FALSE(form.findChild<QWidget*>(QStringLiteral("stretch_factor"))->isEnabled());
    // A step's settings unfold the folded section that holds one other than its default.
    CHECK(form.section_folded(QStringLiteral("Colour and inverse")));
    starbench::ParameterSet values = process.default_parameters();
    form.set_parameters(values);
    form.unfold_changed_sections();
    CHECK(form.section_folded(QStringLiteral("Colour and inverse")));
    values.set("inverse", true);
    form.set_parameters(values);
    form.unfold_changed_sections();
    CHECK_FALSE(form.section_folded(QStringLiteral("Colour and inverse")));
}

TEST_CASE("parameter form: a style chosen sets the values it is meant with, and greys the "
          "rows it leaves unused",
          "[app][form]") {
    const auto& process = starbench::app::test::process("annotate");
    ParameterForm form(process.declaration());
    form.show();
    for (const QString& section : form.sections()) {
        form.fold_section(section, false);
    }
    auto* style = form.findChild<QComboBox*>(QStringLiteral("style"));
    REQUIRE(style != nullptr);
    const auto box = [&](const char* name) {
        auto* check = form.findChild<QAbstractButton*>(QString::fromLatin1(name));
        REQUIRE(check != nullptr);
        return check;
    };
    CHECK_FALSE(box("legend")->isChecked());
    // Chart switches on its legend and the constellations.
    QSignalSpy changed(&form, &ParameterForm::changed);
    style->setCurrentIndex(style->findData(QStringLiteral("chart")));
    CHECK(changed.size() == 1);
    for (const char* name : {"legend", "constellation_borders", "constellation_names"}) {
        INFO(name);
        CHECK(box(name)->isChecked());
        CHECK(box(name)->isEnabled());
    }
    const starbench::ParameterSet chart = form.parameters();
    CHECK(chart.boolean("legend"));
    // Poster greys what it does not use; switched back to Quiet, they are off again.
    style->setCurrentIndex(style->findData(QStringLiteral("poster")));
    for (const char* name : {"colour_by_type", "legend", "constellation_names"}) {
        INFO(name);
        CHECK_FALSE(box(name)->isEnabled());
    }
    CHECK(box("constellation_borders")->isEnabled());
    style->setCurrentIndex(style->findData(QStringLiteral("quiet")));
    CHECK_FALSE(box("legend")->isChecked());
    CHECK(form.parameters() == process.default_parameters());
    // Settings set from a step keep their values: Chart without its legend stays so.
    starbench::ParameterSet kept = process.default_parameters();
    kept.set("style", std::string("chart"));
    kept.set("legend", false);
    form.set_parameters(kept);
    CHECK_FALSE(box("legend")->isChecked());
    CHECK(form.parameters() == kept);
}

TEST_CASE("parameter form: switches govern rows at once, also across folded sections",
          "[app][form]") {
    // Deconvolution (BlurXTerminator): rows greyed by Correct only, lunar/planetary mode and
    // Automatic PSF, which sits in a folded section of its own.
    {
        const auto& process = starbench::app::test::process("rc_astro_deconvolution");
        ParameterForm form(process.declaration());
        form.show();
        CHECK(form.section_folded(QStringLiteral("PSF")));
        const auto box = [&](const char* name) {
            auto* found = form.findChild<QCheckBox*>(QString::fromLatin1(name));
            REQUIRE(found != nullptr);
            return found;
        };
        const std::vector<const char*> names = {"lunar_planetary", "sharpen_stars",
                                                "adjust_halos",    "sharpen_nonstellar",
                                                "automatic_psf",   "psf_diameter"};
        const auto enabled = [&] {
            std::string text;
            for (const char* name : names) {
                auto* control = form.findChild<QWidget*>(QString::fromLatin1(name));
                REQUIRE(control != nullptr);
                text += control->isEnabled() ? '1' : '0';
            }
            return text;
        };
        CHECK(enabled() == "111110");
        box("automatic_psf")->setChecked(false);
        CHECK(enabled() == "111111");
        box("lunar_planetary")->setChecked(true);
        CHECK(enabled() == "100101");
        box("correct_only")->setChecked(true);
        CHECK(enabled() == "000000");
        box("correct_only")->setChecked(false);
        box("automatic_psf")->setChecked(true);
        CHECK(enabled() == "100101");
        box("lunar_planetary")->setChecked(false);
        CHECK(enabled() == "111110");
        // Unfolded, the rows are as they were set while folded.
        form.fold_section(QStringLiteral("PSF"), false);
        CHECK(form.findChild<QWidget*>(QStringLiteral("psf_diameter"))->isVisible());
        CHECK_FALSE(form.findChild<QWidget*>(QStringLiteral("psf_diameter"))->isEnabled());

        // A model version stored earlier, while the program has not said which it has, shows
        // as itself, beside the newest, and stays the value.
        auto* version = form.findChild<QComboBox*>(QStringLiteral("ml_version"));
        REQUIRE(version != nullptr);
        CHECK(version->count() == 1);
        starbench::ParameterSet values = process.default_parameters();
        values.set_from_text("ml_version", "ml_3_1");
        form.set_parameters(values);
        CHECK(version->count() == 2);
        CHECK(version->currentText() == QStringLiteral("ML 3.1"));
        CHECK(form.problems().isEmpty());
        CHECK(form.parameters() == values);
        version->setCurrentIndex(0);
        CHECK(form.parameters().choice("ml_version") == "newest");
    }
    // Noise Reduction (NoiseXTerminator): the strengths of the combinations of its two
    // separations, the rows of the others hidden.
    {
        const auto& process = starbench::app::test::process("rc_astro_noise_reduction");
        ParameterForm form(process.declaration());
        form.show();
        const std::vector<const char*> names = {"denoise",
                                                "denoise_intensity",
                                                "denoise_colour",
                                                "denoise_high",
                                                "denoise_low",
                                                "denoise_intensity_high",
                                                "denoise_intensity_low",
                                                "denoise_colour_high",
                                                "denoise_colour_low",
                                                "frequency_scale",
                                                "iterations"};
        const auto shown = [&] {
            std::string text;
            for (const char* name : names) {
                auto* control = form.findChild<QWidget*>(QString::fromLatin1(name));
                REQUIRE(control != nullptr);
                text += control->isVisible() ? '1' : '0';
            }
            return text;
        };
        auto* colour = form.findChild<QCheckBox*>(QStringLiteral("intensity_colour_separation"));
        auto* frequencies = form.findChild<QCheckBox*>(QStringLiteral("frequency_separation"));
        REQUIRE(colour != nullptr);
        REQUIRE(frequencies != nullptr);
        CHECK(shown() == "10000000001");
        colour->setChecked(true);
        CHECK(shown() == "01100000001");
        frequencies->setChecked(true);
        CHECK(shown() == "00000111111");
        colour->setChecked(false);
        CHECK(shown() == "00011000011");
        // Folded and unfolded, the hidden rows stay hidden.
        form.fold_section(QStringLiteral("Noise reduction"), true);
        CHECK(shown() == "00000000000");
        form.fold_section(QStringLiteral("Noise reduction"), false);
        CHECK(shown() == "00011000011");
        // The values of hidden rows are kept.
        auto* intensity = form.findChild<QDoubleSpinBox*>(QStringLiteral("denoise_intensity"));
        REQUIRE(intensity != nullptr);
        intensity->setValue(0.4);
        CHECK(form.parameters().real("denoise_intensity") == 0.4);
    }
}

TEST_CASE("parameter form: an exact value is gone once its control showed another", "[app][form]") {
    const auto& process = starbench::app::test::process("midtone_stretch");
    ParameterForm form(process.declaration());
    auto* spin = form.findChild<QDoubleSpinBox*>(QStringLiteral("black_point"));
    REQUIRE(spin != nullptr);
    // A value with more decimals than the control shows: kept exactly while it is shown.
    const double shown_step = std::pow(10.0, -spin->decimals());
    const double exact = 0.4 * shown_step;
    starbench::ParameterSet set = process.default_parameters();
    set.set("black_point", exact);
    form.set_parameters(set);
    REQUIRE(spin->value() == 0.0);
    CHECK(form.parameters().real("black_point") == exact);
    // The user moves the control and comes back to the value shown: that is the value now.
    spin->setValue(5.0 * shown_step);
    CHECK(form.parameters().real("black_point") == spin->value());
    spin->setValue(0.0);
    CHECK(form.parameters().real("black_point") == 0.0);
}

TEST_CASE("parameter form: a typed value outside the range is reported by the engine",
          "[app][form]") {
    const auto& process = starbench::app::test::process("midtone_stretch");
    ParameterForm form(process.declaration());
    form.show();
    auto* spin = form.findChild<QDoubleSpinBox*>(QStringLiteral("black_point"));
    REQUIRE(spin != nullptr);
    spin->setFocus();
    spin->selectAll();
    // Typed as the user's language writes numbers; the engine's message writes them its way.
    QTest::keyClicks(spin,
                     QStringLiteral("2") + spin->locale().decimalPoint() + QStringLiteral("5"));
    REQUIRE(form.problems().size() == 1);
    CHECK(form.problems().front() ==
          QStringLiteral("Black point: 2.5 is outside the allowed range 0 to 1"));
    // The last allowed value is still the parameter's value.
    CHECK(form.parameters() == process.default_parameters());
    // Enter puts the last allowed value back.
    QTest::keyClick(spin, Qt::Key_Enter);
    spin->clearFocus();
    QApplication::processEvents();
    CHECK(form.problems().isEmpty());

    // Reset clears a problem too, also when the value is already the default.
    spin->selectAll();
    QTest::keyClicks(spin, QStringLiteral("7"));
    REQUIRE(form.problems().size() == 1);
    form.reset();
    CHECK(form.problems().isEmpty());
}

TEST_CASE("parameter form: the Gaussian blur reaches a radius of 5000 pixels", "[app][form]") {
    const auto& process = starbench::app::test::process("gaussian_blur");
    ParameterForm form(process.declaration());
    form.show();
    auto* spin = form.findChild<QDoubleSpinBox*>(QStringLiteral("radius"));
    auto* slider = form.findChild<QSlider*>(QStringLiteral("radius_slider"));
    REQUIRE(spin != nullptr);
    REQUIRE(slider != nullptr);
    CHECK(spin->minimum() == 0.3);
    CHECK(spin->maximum() == 5000.0);
    // Typed, a wide radius is the parameter's value.
    spin->setFocus();
    spin->selectAll();
    QTest::keyClicks(spin, QStringLiteral("1500"));
    CHECK(form.problems().isEmpty());
    CHECK(form.parameters().real("radius") == 1500.0);
    // The end of the slider is the largest radius, its start the smallest.
    slider->setValue(slider->maximum());
    CHECK(form.parameters().real("radius") == 5000.0);
    slider->setValue(slider->minimum());
    CHECK(form.parameters().real("radius") == spin->minimum());
    // Beyond it the engine refuses.
    spin->selectAll();
    QTest::keyClicks(spin, QStringLiteral("5001"));
    CHECK(form.problems().size() == 1);
}

TEST_CASE("parameter form: a slider of whole numbers keeps to the steps of the parameter",
          "[app][form]") {
    // The region of the adaptive histogram equalisation is a multiple of 4 on a logarithmic
    // slider: every position of the slider gives a size that the process accepts.
    const auto& process = starbench::app::test::process("adaptive_histogram_equalisation");
    ParameterForm form(process.declaration());
    form.show();
    auto* spin = form.findChild<QSpinBox*>(QStringLiteral("region_size"));
    auto* slider = form.findChild<QSlider*>(QStringLiteral("region_size_slider"));
    REQUIRE(spin != nullptr);
    REQUIRE(slider != nullptr);
    std::vector<int> sizes;
    for (int position = slider->minimum(); position <= slider->maximum(); ++position) {
        slider->setValue(position);
        const starbench::ParameterSet set = form.parameters();
        const auto size = set.integer("region_size");
        INFO("position " << position << ", size " << size);
        CHECK(size % 4 == 0);
        CHECK_FALSE(process.check(set).has_value());
        sizes.push_back(static_cast<int>(size));
    }
    CHECK(sizes.front() == 64);
    CHECK(sizes.back() == 4096);
    CHECK(std::is_sorted(sizes.begin(), sizes.end()));
    // Declared freely, as a script may: a grid that stops short of the maximum, a step wider
    // than the range, and bounds far beyond those of the spin box. The first position gives the
    // least value the spin box holds, the last the largest, every other one a value on the grid.
    const auto whole = [](std::string identifier, std::int64_t minimum, std::int64_t maximum,
                          std::int64_t step) {
        return starbench::ParameterDeclaration{
            .identifier = std::move(identifier),
            .label = "Whole",
            .help = "A whole number.",
            .kind = starbench::IntegerParameter{.default_value = minimum,
                                                .minimum = minimum,
                                                .maximum = maximum,
                                                .step = step,
                                                .scale = starbench::ControlScale::linear,
                                                .unit = ""}};
    };
    starbench::ProcessDeclaration free_declaration;
    free_declaration.identifier = "whole_numbers_test";
    free_declaration.label = "Whole numbers";
    free_declaration.summary = "A test.";
    free_declaration.description = "A test.";
    free_declaration.parameters = {
        whole("short_grid", 0, 10, 4), whole("wide_step", 0, 10, 50),
        whole("huge", -5000000000000000000, 5000000000000000000, 2)};
    ParameterForm free_form(free_declaration);
    for (const char* identifier : {"short_grid", "wide_step", "huge"}) {
        auto* free_spin = free_form.findChild<QSpinBox*>(QString::fromLatin1(identifier));
        auto* free_slider = free_form.findChild<QSlider*>(QString::fromLatin1(identifier) +
                                                          QStringLiteral("_slider"));
        REQUIRE(free_spin != nullptr);
        REQUIRE(free_slider != nullptr);
        const std::int64_t step = std::string_view(identifier) == "huge" ? 2 : 4;
        std::int64_t previous = free_spin->minimum();
        for (int position = free_slider->minimum(); position <= free_slider->maximum();
             ++position) {
            free_slider->setValue(position);
            const std::int64_t value = free_spin->value();
            INFO(identifier << ": position " << position << ", value " << value);
            CHECK(value >= previous);
            CHECK(((value - free_spin->minimum()) % step == 0 || value == free_spin->maximum()));
            previous = value;
        }
        free_slider->setValue(free_slider->minimum());
        CHECK(free_spin->value() == free_spin->minimum());
        free_slider->setValue(free_slider->maximum());
        CHECK(free_spin->value() == free_spin->maximum());
    }
    CHECK(free_form.findChild<QSpinBox*>(QStringLiteral("short_grid"))->maximum() == 10);
    // The other whole numbers with steps beyond 1 on a logarithmic slider: the most stars
    // measured or asked for, in steps of 10 from their least value.
    for (const char* identifier :
         {"continuum_subtraction", "flux_calibration", "spectrophotometric_colour_calibration"}) {
        const auto& stars = starbench::app::test::process(identifier);
        ParameterForm stars_form(stars.declaration());
        auto* stars_spin = stars_form.findChild<QSpinBox*>(QStringLiteral("most_stars"));
        auto* stars_slider = stars_form.findChild<QSlider*>(QStringLiteral("most_stars_slider"));
        REQUIRE(stars_spin != nullptr);
        REQUIRE(stars_slider != nullptr);
        for (int position = stars_slider->minimum(); position <= stars_slider->maximum();
             ++position) {
            stars_slider->setValue(position);
            INFO(identifier << ": position " << position << ", value " << stars_spin->value());
            CHECK((stars_spin->value() - stars_spin->minimum()) % 10 == 0);
        }
        CHECK(stars_spin->value() == stars_spin->maximum());
    }
}
