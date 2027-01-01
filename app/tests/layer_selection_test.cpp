// SPDX-License-Identifier: GPL-3.0-or-later

// Several layers selected together in the layers panel: Ctrl+click and Shift+click, which layer
// stays active, what the header, the rows and the commands say, duplicating, grouping, merging
// and removing all of them in one step, what is selected after a step, undo and redo, folded
// groups, the context menu, and a selection changed while a step runs.

#include "app_test_support.h"
#include "image_session.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QDrag>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::BlendMode;
using starbench::Document;
using starbench::LayerId;
using starbench::app::ImageSession;
using starbench::app::LayersModel;
using starbench::app::LayersPanel;
using starbench::app::StepResult;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

namespace {

QString text(const char* utf8) { return QString::fromUtf8(utf8); }

/// A panel on an image with the layers, from the bottom: Image, Nebula, Stars, Curves (an
/// adjustment layer) and Top, which is active.
struct Fixture {
    SessionEnvironment environment;
    std::unique_ptr<ImageSession> session =
        environment.session(starbench::app::test::linear_image(64, 48, 3));
    LayersPanel panel;

    Fixture() {
        panel.resize(270, 420);
        panel.show();
        REQUIRE(QTest::qWaitForWindowExposed(&panel));
        panel.set_session(session.get());
        add("Nebula");
        opacity("Nebula", 0.5);
        add("Stars");
        run([&](QObject* owner) {
            return session->set_layer_blend_mode(owner, id("Stars"), BlendMode::screen);
        });
        opacity("Stars", 0.5);
        const starbench::Process& stretch = starbench::app::test::process("midtone_stretch");
        starbench::ParameterSet parameters = stretch.default_parameters();
        parameters.set("midtone", 0.4);
        run([&](QObject* owner) {
            return session->add_adjustment_layer(owner, stretch, parameters, text("Curves"));
        });
        add("Top");
        opacity("Top", 0.5);
    }

    void run(const std::function<bool(QObject*)>& start) {
        QObject owner;
        std::optional<StepResult> outcome;
        QObject::connect(session.get(), &ImageSession::step_finished, &owner,
                         [&](QObject* from, const StepResult& result) {
                             if (from == &owner) {
                                 outcome = result;
                             }
                         });
        REQUIRE(start(&owner));
        REQUIRE(wait_until([&] { return outcome.has_value() && !session->busy(); }));
        REQUIRE(outcome->kind != StepResult::Kind::failed);
    }
    /// Adds a pixel layer of what the image shows above the active one.
    void add(const char* name) {
        run([&](QObject* owner) { return session->add_pixel_layer(owner, true); });
        run([&](QObject* owner) {
            return session->rename_layer(owner, document().active_layer(), text(name));
        });
    }
    void opacity(const char* name, double value) {
        run([&](QObject* owner) { return session->set_layer_opacity(owner, id(name), value); });
    }
    void undo() {
        run([&](QObject* owner) { return session->undo(owner); });
    }
    void redo() {
        run([&](QObject* owner) { return session->redo(owner); });
    }
    /// Triggers a command and waits for its step.
    void trigger(const char* name) {
        QAction* action = panel.actions().action(QString::fromLatin1(name));
        REQUIRE(action != nullptr);
        REQUIRE(action->isEnabled());
        const std::size_t before = document().history_position();
        action->trigger();
        REQUIRE(wait_until([&] { return !session->busy(); }));
        REQUIRE(document().history_position() == before + 1);
    }

    [[nodiscard]] const Document& document() const { return session->document(); }
    /// The topmost layer with the name.
    [[nodiscard]] LayerId id(const char* name) const {
        for (std::size_t i = document().layer_count(); i-- > 0;) {
            if (document().layer_at(i).name() == name) {
                return document().layer_at(i).id();
            }
        }
        FAIL("no layer " << name);
        return {};
    }
    [[nodiscard]] QString active() const {
        return QString::fromStdString(document().layer(document().active_layer()).name());
    }
    /// The names of the rows, from the top: all, or those drawn as selected.
    [[nodiscard]] QStringList rows(bool only_selected = false) const {
        QStringList names;
        for (int row = 0; row < panel.model().rowCount(); ++row) {
            const QModelIndex index = panel.model().index(row);
            if (!only_selected || index.data(LayersModel::selected_role).toBool()) {
                names << index.data(Qt::DisplayRole).toString();
            }
        }
        return names;
    }
    [[nodiscard]] QStringList selected() const {
        const QStringList shown = rows(true);
        // The session says the same, from the bottom.
        QStringList names;
        for (const LayerId layer : session->selected_layers()) {
            names.prepend(QString::fromStdString(document().layer(layer).name()));
        }
        CHECK(names == shown);
        CHECK(shown.contains(active()));
        return shown;
    }
    [[nodiscard]] QPoint name_of_row(const char* name) const {
        const QModelIndex index = panel.model().index(panel.model().row_of(id(name)));
        REQUIRE(index.isValid());
        const QRect rect = panel.list()->visualRect(index);
        return {rect.right() - 20, rect.center().y()};
    }
    void click(const char* name, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QTest::mouseClick(panel.list()->viewport(), Qt::LeftButton, modifiers, name_of_row(name));
    }
    /// The second click of a double-click: the first is a click of its own.
    void second_click(const char* name, Qt::KeyboardModifiers modifiers) {
        QWidget* viewport = panel.list()->viewport();
        QTest::mouseDClick(viewport, Qt::LeftButton, modifiers, name_of_row(name));
        // The button goes up again, or the program takes it for held from now on.
        QTest::mouseRelease(viewport, Qt::LeftButton, modifiers, name_of_row(name));
    }
    void mouse(QEvent::Type type, const QPoint& point, Qt::MouseButtons held,
               Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QWidget* viewport = panel.list()->viewport();
        QMouseEvent event(type, QPointF(point), QPointF(viewport->mapToGlobal(point)),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, held,
                          modifiers);
        QApplication::sendEvent(viewport, &event);
    }
    [[nodiscard]] QString words(const char* action) const {
        return panel.actions().action(QString::fromLatin1(action))->text();
    }
    [[nodiscard]] QString tip(const char* action) const {
        return panel.actions().action(QString::fromLatin1(action))->toolTip();
    }
};

} // namespace

TEST_CASE("layer selection: Ctrl+click adds and takes out, one layer stays active",
          "[app][layers][selection]") {
    Fixture f;
    f.click("Stars");
    REQUIRE(f.selected() == QStringList{text("Stars")});
    const QString title = f.panel.title_label()->text();
    CHECK(title.startsWith(text("5 · ")));
    CHECK(f.words("duplicate_layer") == text("&Duplicate Layer"));
    const std::size_t position = f.document().history_position();
    const QImage one = f.panel.list()->viewport()->grab().toImage();
    QSignalSpy active_changed(f.session.get(), &ImageSession::active_layer_changed);
    QSignalSpy selected_changed(f.session.get(), &ImageSession::selected_layers_changed);

    f.click("Nebula", Qt::ControlModifier);
    f.click("Top", Qt::ControlModifier);
    CHECK(f.selected() == QStringList{text("Top"), text("Stars"), text("Nebula")});
    CHECK(f.active() == text("Stars"));
    // Nothing that follows the active layer has to do anything, and it is no step.
    CHECK(active_changed.isEmpty());
    CHECK(selected_changed.size() == 2);
    CHECK(f.document().history_position() == position);
    CHECK(f.panel.title_label()->text() == text("3/") + title);
    CHECK(f.panel.title_label()->toolTip().contains(text("3 of them are selected.")));
    CHECK(f.panel.list()->viewport()->grab().toImage() != one);
    const QModelIndex nebula = f.panel.model().index(f.panel.model().row_of(f.id("Nebula")));
    CHECK(nebula.data(Qt::ToolTipRole)
              .toString()
              .endsWith(text("Selected together with the active layer.")));
    CHECK(nebula.data(Qt::AccessibleDescriptionRole).toString().startsWith(text("Selected · ")));
    CHECK(f.panel.model()
              .index(f.panel.model().active_row())
              .data(Qt::AccessibleDescriptionRole)
              .toString()
              .startsWith(text("Active layer · ")));

    // The commands say on how many they act, the others keep to the active layer.
    CHECK(f.words("duplicate_layer") == text("&Duplicate 3 Layers"));
    CHECK(f.words("remove_layer") == text("&Remove 3 Layers"));
    CHECK(f.words("group_layer") == text("Group 3 La&yers"));
    CHECK(f.words("merge_down") == text("&Merge 3 Layers"));
    CHECK(f.tip("duplicate_layer").contains(text("selected layers")));
    CHECK(f.panel.actions().action(text("merge_down"))->statusTip().contains(text("clipped")));
    CHECK(f.words("rename_layer") == text("Re&name Layer..."));

    // Out again; if it is the active one, the nearest other is, of two as near the upper one.
    f.click("Top", Qt::ControlModifier);
    CHECK(f.selected() == QStringList{text("Stars"), text("Nebula")});
    f.click("Curves", Qt::ControlModifier);
    CHECK(active_changed.isEmpty());
    f.click("Stars", Qt::ControlModifier);
    CHECK(f.active() == text("Curves"));
    CHECK(active_changed.size() == 1);
    CHECK(f.selected() == QStringList{text("Curves"), text("Nebula")});
    f.click("Curves", Qt::ControlModifier);
    CHECK(f.active() == text("Nebula"));
    // The last one stays.
    f.click("Nebula", Qt::ControlModifier);
    CHECK(f.selected() == QStringList{text("Nebula")});

    // A plain click selects one again, also on the active row, and every second Ctrl+click of a
    // quick pair counts as well.
    f.click("Stars", Qt::ControlModifier);
    f.click("Nebula");
    CHECK(f.selected() == QStringList{text("Nebula")});
    CHECK(f.words("merge_down") == text("Merge &Down"));
    f.click("Top", Qt::ControlModifier);
    f.second_click("Top", Qt::ControlModifier);
    CHECK_FALSE(f.panel.list()->editing());
    CHECK(f.selected() == QStringList{text("Nebula")});
    CHECK(f.document().history_position() == position);
}

TEST_CASE("layer selection: Shift+click selects from the active row, on a mask it switches it",
          "[app][layers][selection]") {
    Fixture f;
    f.run([&](QObject* owner) { return f.session->add_layer_mask(owner, f.id("Nebula"), false); });
    f.click("Stars");
    f.click("Image", Qt::ShiftModifier);
    CHECK(f.selected() == QStringList{text("Stars"), text("Nebula"), text("Image")});
    CHECK(f.active() == text("Stars"));
    // From the active row again, in the other direction.
    f.click("Top", Qt::ShiftModifier);
    CHECK(f.selected() == QStringList{text("Top"), text("Curves"), text("Stars")});

    const QPoint mask = f.panel.mask_rect(f.panel.model().row_of(f.id("Nebula"))).center();
    QWidget* viewport = f.panel.list()->viewport();
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::ShiftModifier, mask);
    REQUIRE(wait_until([&] { return !f.session->busy(); }));
    CHECK_FALSE(f.document().layer(f.id("Nebula")).mask_enabled());
    CHECK(f.selected() == QStringList{text("Top"), text("Curves"), text("Stars")});
    // Ctrl+click on a mask is one on the row.
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::ControlModifier, mask);
    CHECK(f.selected().contains(text("Nebula")));
    CHECK_FALSE(f.document().mask_selected());

    // What processes act on stays what it was: the mask of the active layer.
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, mask);
    REQUIRE(f.document().mask_selected());
    CHECK(f.selected() == QStringList{text("Nebula")});
    f.click("Stars", Qt::ControlModifier);
    f.click("Top", Qt::ShiftModifier);
    CHECK(f.document().mask_selected());
    CHECK(f.active() == text("Nebula"));
    // On double-click no name is edited.
    f.second_click("Stars", Qt::ShiftModifier);
    CHECK_FALSE(f.panel.list()->editing());
}

TEST_CASE("layer selection: background and stars become one layer of copies",
          "[app][layers][selection]") {
    Fixture f;
    f.click("Image");
    f.click("Stars", Qt::ControlModifier);
    const auto shown = f.session->image();
    // Not directly above each other: merging them would change the picture, and the tip says so.
    CHECK_FALSE(f.panel.actions().action(text("merge_down"))->isEnabled());
    CHECK(f.tip("merge_down").contains(text("'Nebula' lies between")));

    f.trigger("duplicate_layer");
    CHECK(f.rows() == QStringList{text("Top"), text("Curves"), text("Stars copy"),
                                  text("Image copy"), text("Stars"), text("Nebula"),
                                  text("Image")});
    CHECK(f.selected() == QStringList{text("Stars copy"), text("Image copy")});
    CHECK(f.active() == text("Stars copy"));
    f.trigger("merge_down");
    CHECK(f.rows() == QStringList{text("Top"), text("Curves"), text("Image copy"), text("Stars"),
                                  text("Nebula"), text("Image")});
    CHECK(f.selected() == QStringList{text("Image copy")});

    // Undo brings back what was selected in each state, and redo too.
    f.undo();
    CHECK(f.selected() == QStringList{text("Stars copy"), text("Image copy")});
    f.undo();
    CHECK(f.selected() == QStringList{text("Stars"), text("Image")});
    CHECK(f.active() == text("Image"));
    f.redo();
    CHECK(f.selected() == QStringList{text("Stars copy"), text("Image copy")});
    f.undo();
    REQUIRE(f.session->image() != nullptr);
    CHECK(starbench::test::identical(*f.session->image(), *shown));
}

TEST_CASE("layer selection: grouping and removing act on all of them in one step",
          "[app][layers][selection]") {
    Fixture f;
    f.click("Nebula");
    f.click("Curves", Qt::ShiftModifier);
    const auto shown = f.session->image();
    f.trigger("group_layer");
    CHECK(f.rows() == QStringList{text("Top"), text("Group"), text("Curves"), text("Stars"),
                                  text("Nebula"), text("Image")});
    CHECK(f.selected() == QStringList{text("Group")});
    CHECK(starbench::test::identical(*f.session->image(), *shown));
    f.undo();
    CHECK(f.selected() == QStringList{text("Curves"), text("Stars"), text("Nebula")});

    // A step on the active layer keeps them selected.
    f.opacity("Nebula", 0.25);
    CHECK(f.selected() == QStringList{text("Curves"), text("Stars"), text("Nebula")});

    // Delete in the list.
    f.panel.list()->setFocus();
    const std::size_t position = f.document().history_position();
    QTest::keyClick(f.panel.list(), Qt::Key_Delete);
    REQUIRE(wait_until([&] { return !f.session->busy(); }));
    CHECK(f.document().history_position() == position + 1);
    CHECK(f.rows() == QStringList{text("Top"), text("Image")});
    CHECK(f.selected() == QStringList{text("Image")});
    f.undo();
    CHECK(f.selected() == QStringList{text("Curves"), text("Stars"), text("Nebula")});

    // A pixel layer has to stay.
    f.click("Image");
    f.click("Top", Qt::ShiftModifier);
    CHECK_FALSE(f.panel.actions().action(text("remove_layer"))->isEnabled());
    f.click("Nebula", Qt::ControlModifier);
    CHECK(f.panel.actions().action(text("remove_layer"))->isEnabled());

    // The session refuses what the disabled command would do.
    QSignalSpy refused(f.session.get(), &ImageSession::step_refused);
    QObject owner;
    CHECK_FALSE(f.session->remove_layers(&owner, f.document().layer_ids()));
    CHECK_FALSE(f.session->merge_layers(&owner, {f.id("Image"), f.id("Stars")}));
    CHECK_FALSE(f.session->duplicate_layers(&owner, {f.id("Image"), LayerId{999}}));
    CHECK(refused.size() == 3);
    CHECK_FALSE(f.session->busy());
}

TEST_CASE("layer selection: what is selected is always listed", "[app][layers][selection]") {
    Fixture f;
    f.click("Nebula");
    f.click("Stars", Qt::ControlModifier);
    f.trigger("group_layer");
    const auto fold = [&f](bool expanded) {
        f.panel.set_row_expanded(f.panel.model().row_of(f.id("Group")), expanded);
    };

    // Folding takes the layers in the group out of the selection.
    f.click("Image");
    f.click("Stars", Qt::ControlModifier);
    f.click("Top", Qt::ControlModifier);
    fold(false);
    CHECK(f.rows() == QStringList{text("Top"), text("Curves"), text("Group"), text("Image")});
    CHECK(f.selected() == QStringList{text("Top"), text("Image")});
    CHECK(f.active() == text("Image"));
    // If the active layer was among them, the group is active and selected with the others.
    fold(true);
    f.click("Stars");
    f.click("Nebula", Qt::ControlModifier);
    f.click("Top", Qt::ControlModifier);
    fold(false);
    CHECK(f.selected() == QStringList{text("Top"), text("Group")});
    CHECK(f.active() == text("Group"));

    // A selection that undo brings back unfolds the group it is in.
    fold(true);
    f.click("Image");
    f.click("Stars", Qt::ControlModifier);
    f.trigger("new_pixel_layer");
    fold(false);
    REQUIRE_FALSE(f.rows().contains(text("Stars")));
    f.undo();
    CHECK(f.selected() == QStringList{text("Stars"), text("Image")});
}

TEST_CASE("layer selection: the context menu of a selected row is for all of them",
          "[app][layers][selection]") {
    Fixture f;
    f.click("Nebula");
    f.click("Stars", Qt::ControlModifier);
    const auto menu_words = [&f](const char* name) {
        const std::unique_ptr<QMenu> menu =
            f.panel.context_menu(f.panel.model().row_of(f.id(name)));
        QStringList words;
        for (const QAction* action : menu->actions()) {
            words << action->text();
        }
        return words;
    };
    CHECK(menu_words("Stars").contains(text("&Duplicate 2 Layers")));
    CHECK(f.selected() == QStringList{text("Stars"), text("Nebula")});
    CHECK(f.active() == text("Stars"));
    // On another row it is for that one.
    CHECK(menu_words("Top").contains(text("&Duplicate Layer")));
    CHECK(f.selected() == QStringList{text("Top")});
}

TEST_CASE("layer selection: a running step keeps only the active layer from changing",
          "[app][layers][selection]") {
    Fixture f;
    f.click("Nebula");
    QObject owner;
    REQUIRE(f.session->rename_layer(&owner, f.id("Nebula"), text("Dust")));
    REQUIRE(f.session->busy());
    f.click("Stars", Qt::ControlModifier);
    CHECK(f.selected() == QStringList{text("Stars"), text("Nebula")});
    // Taking the active one out would make another active.
    f.click("Nebula", Qt::ControlModifier);
    CHECK(f.selected() == QStringList{text("Stars"), text("Nebula")});
    REQUIRE(wait_until([&] { return !f.session->busy(); }));
    CHECK(f.selected() == QStringList{text("Stars"), text("Dust")});
    REQUIRE(f.session->rename_layer(&owner, f.id("Dust"), text("Nebula")));
    f.click("Dust");
    CHECK(f.selected() == QStringList{text("Dust")});
    REQUIRE(wait_until([&] { return !f.session->busy(); }));
    CHECK(f.selected() == QStringList{text("Nebula")});
}

TEST_CASE("layer selection: a choice from elsewhere, a copy of the image and another image",
          "[app][layers][selection]") {
    Fixture f;
    f.click("Nebula");
    f.click("Stars", Qt::ControlModifier);

    const std::unique_ptr<ImageSession> copy(f.session->make_copy(text("copy"), true));
    CHECK(copy->selected_layers() == f.session->selected_layers());
    f.panel.set_session(copy.get());
    f.click("Top", Qt::ControlModifier);
    CHECK(copy->selected_layers().size() == 3);
    CHECK(f.session->selected_layers().size() == 2);
    f.panel.set_session(f.session.get());
    CHECK(f.selected() == QStringList{text("Stars"), text("Nebula")});

    // A snapshot is another history: what was selected in this one means nothing there.
    f.session->save_snapshot(text("before"));
    f.click("Top", Qt::ControlModifier);
    REQUIRE(f.selected().size() == 3);
    f.session->restore_snapshot(0);
    REQUIRE(wait_until([&] { return !f.session->busy() && f.selected().size() == 1; }));
    f.click("Nebula");
    f.click("Stars", Qt::ControlModifier);

    // An assistant or a lesson that chooses a layer, also the active one, means that one alone.
    QObject owner;
    REQUIRE(f.session->set_active_layer(&owner, f.id("Nebula")));
    CHECK(f.selected() == QStringList{text("Nebula")});
}

TEST_CASE("layer selection: Ctrl+click drags nothing and leaves the list where it is",
          "[app][layers][selection]") {
    Fixture f;
    // A click on one row, then Ctrl+click on another with a movement while the button is held:
    // the row clicked before must not be dragged.
    f.click("Stars");
    bool dragged = false;
    QTimer stop;
    stop.setSingleShot(true);
    QObject::connect(&stop, &QTimer::timeout, &stop, [&] {
        dragged = f.panel.findChild<QDrag*>() != nullptr;
        QDrag::cancel();
    });
    stop.start(200);
    const QPoint at = f.name_of_row("Nebula");
    f.mouse(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::ControlModifier);
    for (int step = 1; step <= 4; ++step) {
        f.mouse(QEvent::MouseMove, at + QPoint(0, step * QApplication::startDragDistance()),
                Qt::LeftButton, Qt::ControlModifier);
    }
    f.mouse(QEvent::MouseButtonRelease, at, Qt::NoButton, Qt::ControlModifier);
    REQUIRE(wait_until([&] { return !stop.isActive(); }));
    CHECK_FALSE(dragged);
    CHECK(f.selected() == QStringList{text("Stars"), text("Nebula")});

    // The list stays where it was scrolled to.
    f.panel.resize(270, 260);
    f.click("Top");
    QScrollBar* bar = f.panel.list()->verticalScrollBar();
    REQUIRE(wait_until([&] { return bar->maximum() > 0; }));
    bar->setValue(bar->maximum());
    const int place = bar->value();
    f.click("Image", Qt::ControlModifier);
    CHECK(f.selected() == QStringList{text("Top"), text("Image")});
    CHECK(bar->value() == place);
}
