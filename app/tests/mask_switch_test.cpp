// SPDX-License-Identifier: GPL-3.0-or-later

// Switching a layer's mask off and on in the program: Shift+click on the mask's picture in the
// layers panel, Disable Mask and Enable Mask in the Layer menu, the panel's mask button and a
// row's context menu, the row's cross, second line, tooltip and accessible text, the mark of the
// image window, the eraser's refusal, the session's change on a worker thread with its console
// line, and the MCP tools change_layer and list_layers.

#include "app_test_support.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "selection_menu.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequence>
#include <QMenu>
#include <QSignalSpy>
#include <QSlider>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

using starbench::Document;
using starbench::Image;
using starbench::LayerId;
using starbench::app::ImageSession;
using starbench::app::LayerActions;
using starbench::app::LayersModel;
using starbench::app::LayersPanel;
using starbench::app::MainWindow;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::McpTools;
using starbench::app::SelectionOverlay;
using starbench::app::StepResult;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr int width = 64;
constexpr int height = 48;

/// Starts one change of the session with an owner of its own and waits until it has ended.
StepResult run(ImageSession& session, const std::function<bool(QObject*)>& start) {
    QObject owner;
    std::optional<StepResult> outcome;
    QObject::connect(&session, &ImageSession::step_finished, &owner,
                     [&](QObject* from, const StepResult& result) {
                         if (from == &owner) {
                             outcome = result;
                         }
                     });
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return outcome.has_value() && !session.busy(); }));
    return *outcome;
}

/// Starts a change that the session must refuse; returns its reason.
QString refused(ImageSession& session, const std::function<bool(QObject*)>& start) {
    QObject owner;
    QString reason;
    QObject::connect(&session, &ImageSession::step_refused, &owner,
                     [&](QObject* from, const QString& text) {
                         if (from == &owner) {
                             reason = text;
                         }
                     });
    CHECK_FALSE(start(&owner));
    CHECK_FALSE(reason.isEmpty());
    return reason;
}

/// A mask that shows the left half of a layer and hides the right half.
std::shared_ptr<const Image> half_mask() {
    auto mask = std::make_shared<Image>(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            mask->at(x, y, 0) = x < width / 2 ? 1.0F : 0.0F;
        }
    }
    return mask;
}

/// The main window with one image open: a black pixel layer above the image, with half_mask.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_mask_switch_") + name)),
          settings(QStringLiteral("mask-switch-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        const auto file = directory / "image.fits";
        starbench::save_image(starbench::app::test::linear_image(width, height, 3), file);
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window() != nullptr);
        image = session().document().active_layer();
        run(session(), [&](QObject* owner) { return session().add_pixel_layer(owner, false); });
        top = session().document().active_layer();
    }

    ImageSession& session() const { return window.active_image_window()->session(); }
    LayersPanel& panel() const { return window.layers_panel(); }
    LayerActions& actions() const { return window.layers_panel().actions(); }

    void add_mask() {
        run(session(), [&](QObject* owner) {
            return session().set_mask_from_image(owner, top, half_mask(), QStringLiteral("half"));
        });
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    mutable MainWindow window{pool, settings.settings};
    LayerId image{};
    LayerId top{};
};

} // namespace

TEST_CASE("mask switch: Hide Mask affects only the overlay of the chosen layer",
          "[app][layers][mask_switch]") {
    Fixture fixture("overlay");
    auto& session = fixture.session();
    auto& view = fixture.window.active_image_window()->view();
    auto& selection = fixture.window.selection_menu();
    auto& panel = fixture.panel();
    auto* overlay = fixture.actions().action(QStringLiteral("hide_mask"));
    auto* edit = fixture.actions().action(QStringLiteral("act_on_mask"));
    REQUIRE(overlay);
    REQUIRE(edit);
    CHECK_FALSE(overlay->isEnabled());
    fixture.add_mask();
    run(session, [&](QObject* owner) { return session.duplicate_layer(owner, fixture.top); });
    const auto& document = session.document();
    const auto copy = document.active_layer();
    const auto position = document.history_position();
    const auto picture = session.image();
    const auto tinted = view.converted();
    const auto menu = panel.context_menu(panel.model().row_of(copy));
    const auto* button = panel.findChild<QToolButton*>(QStringLiteral("layers_mask"));
    REQUIRE(button);
    for (const auto* entries : {menu.get(), button->menu(), fixture.window.layer_menu()}) {
        CHECK(entries->actions().contains(overlay));
        CHECK(entries->actions().contains(edit));
    }
    CHECK(edit->text() == QStringLiteral("Edit Mas&k"));
    CHECK_FALSE(edit->isChecked());
    REQUIRE(overlay->isEnabled());
    CHECK(overlay->text() == QStringLiteral("Hide Mask"));
    CHECK(overlay->shortcut() == QKeySequence(Qt::Key_M));
    CHECK_FALSE(overlay->autoRepeat());
    panel.tint_slider()->setValue(0);
    const auto untinted = view.converted();
    CHECK(untinted != tinted);
    panel.tint_slider()->setValue(25);
    CHECK(view.converted() == tinted);
    QTest::keyClick(&view, Qt::Key_M);
    CHECK(overlay->text() == QStringLiteral("Show Mask"));
    CHECK(view.converted() == untinted);
    CHECK(view.overlay_in_use() == SelectionOverlay::hidden);
    CHECK(selection.overlay() == SelectionOverlay::tint);
    CHECK(view.converted() != tinted);
    CHECK(document.layer(copy).mask_enabled());
    CHECK_FALSE(document.mask_selected());
    CHECK(session.image() == picture);

    // Right-clicking another masked layer uses its own visibility.
    const auto other = panel.context_menu(panel.model().row_of(fixture.top));
    CHECK(document.active_layer() == fixture.top);
    CHECK(view.overlay_in_use() == SelectionOverlay::tint);
    CHECK(overlay->text() == QStringLiteral("Hide Mask"));
    REQUIRE(session.set_active_layer(nullptr, copy, true));
    CHECK(edit->isChecked());
    CHECK(view.overlay_in_use() == SelectionOverlay::hidden);
    QTest::keyClick(&view, Qt::Key_M);
    CHECK(document.mask_selected());
    CHECK(view.converted() == tinted);

    // An explicit choice in Selection applies to every layer, even when reselected.
    selection.set_overlay(SelectionOverlay::hidden);
    CHECK(overlay->text() == QStringLiteral("Show Mask"));
    overlay->trigger();
    CHECK(view.overlay_in_use() == SelectionOverlay::tint);
    CHECK(selection.overlay() == SelectionOverlay::hidden);
    selection.set_overlay(SelectionOverlay::hidden);
    CHECK(view.overlay_in_use() == SelectionOverlay::hidden);
    selection.set_overlay(SelectionOverlay::selection_only);
    overlay->trigger();
    CHECK(view.overlay_in_use() == SelectionOverlay::hidden);
    overlay->trigger();
    CHECK(view.overlay_in_use() == SelectionOverlay::selection_only);
    CHECK(document.history_position() == position);

    // A selection on the pixels has its own overlay. Hide Mask must never hide it.
    REQUIRE(session.set_active_layer(nullptr, copy, false));
    run(session, [&](QObject* owner) {
        return session.select_shape(owner, starbench::SelectionShape::rectangle(2, 2, 12, 12), 0.0,
                                    starbench::SelectionCombination::replace);
    });
    CHECK_FALSE(overlay->isEnabled());
    CHECK(view.overlay_in_use() == SelectionOverlay::selection_only);
    edit->trigger();
    REQUIRE(document.mask_selected());
    CHECK(overlay->isEnabled());
    overlay->trigger();
    CHECK(view.overlay_in_use() == SelectionOverlay::hidden);
    edit->trigger();
    CHECK_FALSE(document.mask_selected());
    CHECK(view.overlay_in_use() == SelectionOverlay::selection_only);
}

TEST_CASE("mask switch: Shift+click on the mask and Disable Mask switch it, no step of the "
          "history",
          "[app][layers][mask_switch]") {
    Fixture fixture("panel");
    ImageSession& session = fixture.session();
    LayersPanel& panel = fixture.panel();
    const LayersModel& model = panel.model();
    const Document& document = session.document();
    QAction* disable = fixture.actions().action(QStringLiteral("disable_mask"));
    REQUIRE(disable != nullptr);

    // Without a mask the action is disabled and the row has no mask to click.
    CHECK_FALSE(disable->isEnabled());
    CHECK(disable->text() == QStringLiteral("Disa&ble Mask"));
    CHECK_FALSE(disable->statusTip().isEmpty());
    CHECK(panel.mask_rect(0).isNull());
    CHECK(refused(session, [&](QObject* owner) {
              return session.set_layer_mask_enabled(owner, fixture.top, false);
          }).contains(QStringLiteral("has no mask")));

    // In the Layer menu, the row's context menu and the menu of the panel's mask button.
    const auto in_menu = [&](const QMenu* menu) {
        const QList<QAction*> actions = menu->actions();
        return std::find(actions.begin(), actions.end(), disable) != actions.end();
    };
    CHECK(in_menu(fixture.window.layer_menu()));
    const auto* mask_button = panel.findChild<QToolButton*>(QStringLiteral("layers_mask"));
    REQUIRE(mask_button != nullptr);
    CHECK(in_menu(mask_button->menu()));

    fixture.add_mask();
    REQUIRE(model.row_of(fixture.top) == 0);
    const std::unique_ptr<QMenu> menu = panel.context_menu(0);
    REQUIRE(menu != nullptr);
    CHECK(in_menu(menu.get()));
    CHECK(disable->isEnabled());
    CHECK(disable->text() == QStringLiteral("Disa&ble Mask"));
    CHECK(model.index(0).data(LayersModel::mask_enabled_role).toBool());
    CHECK(model.index(0).data(LayersModel::kind_role).toString().isEmpty());
    CHECK(model.index(0).data(LayersModel::editing_role).toString() ==
          QStringLiteral("Editing pixels"));
    const Image masked = *session.shown().image;
    const auto history = document.history().size();
    const auto position = document.history_position();

    // Shift+click on the mask's picture switches it off: the black layer covers all of the
    // image, the row says so and draws a cross over the mask.
    QWidget* viewport = panel.list()->viewport();
    const QRect row_rect = panel.list()->visualRect(model.index(0));
    panel.list()->viewport()->repaint();
    const QImage row_on = viewport->grab(row_rect).toImage();
    const QRect mask = panel.mask_rect(0);
    REQUIRE_FALSE(mask.isNull());
    // The label to the right of both thumbnails changes as well as the frame.
    const auto target_label = [&] {
        QRect label = row_rect;
        label.setLeft(mask.right() + 5);
        label.setTop(row_rect.center().y() + 1);
        return viewport->grab(label).toImage();
    };
    const auto pixels = target_label();
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, mask.center());
    REQUIRE(document.mask_selected());
    CHECK(target_label() != pixels);
    REQUIRE(session.set_active_layer(nullptr, fixture.top, false));
    CHECK(target_label() == pixels);
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::ShiftModifier, mask.center());
    REQUIRE(
        wait_until([&] { return !session.busy() && !document.layer(fixture.top).mask_enabled(); }));
    CHECK(document.history().size() == history);
    CHECK(document.history_position() == position);
    CHECK_FALSE(document.mask_selected());
    CHECK(document.layer(fixture.top).mask() != nullptr);
    CHECK(std::all_of(session.shown().image->samples().begin(),
                      session.shown().image->samples().end(),
                      [](float sample) { return sample == 0.0F; }));
    CHECK_FALSE(model.index(0).data(LayersModel::mask_enabled_role).toBool());
    CHECK(model.index(0).data(LayersModel::kind_role).toString() == QStringLiteral("Mask off"));
    CHECK(model.index(0).data(LayersModel::editing_role).toString() ==
          QStringLiteral("Editing pixels"));
    CHECK(model.index(0)
              .data(LayersModel::details_role)
              .toString()
              .contains(QStringLiteral("mask off")));
    CHECK(model.index(0).data(Qt::ToolTipRole).toString().contains(QStringLiteral("mask off")));
    CHECK(model.index(0)
              .data(Qt::AccessibleDescriptionRole)
              .toString()
              .contains(QStringLiteral("mask off")));
    CHECK(disable->text() == QStringLiteral("Ena&ble Mask"));
    panel.list()->viewport()->repaint();
    CHECK(viewport->grab(row_rect).toImage() != row_on);

    // A plain click still chooses the mask, which stays off; the image window says it is off.
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, panel.mask_rect(0).center());
    REQUIRE(wait_until([&] { return document.mask_selected(); }));
    CHECK(model.index(0).data(LayersModel::editing_role).toString() ==
          QStringLiteral("Editing mask"));
    CHECK(model.index(0)
              .data(Qt::AccessibleDescriptionRole)
              .toString()
              .contains(QStringLiteral("Editing mask")));
    CHECK_FALSE(document.layer(fixture.top).mask_enabled());
    CHECK(session.shown().mask_off);
    const QString name = session.shown().mask_layer;
    auto& view = fixture.window.active_image_window()->view();
    CHECK(view.selection_mark_text() ==
          QStringLiteral("Mask of '%1', switched off, shown as a tint").arg(name));

    // Shift+click again switches it on; the mark and the picture follow.
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::ShiftModifier, panel.mask_rect(0).center());
    REQUIRE(
        wait_until([&] { return !session.busy() && document.layer(fixture.top).mask_enabled(); }));
    CHECK(starbench::test::identical(*session.shown().image, masked));
    CHECK_FALSE(session.shown().mask_off);
    CHECK(view.selection_mark_text() == QStringLiteral("Mask of '%1' shown as a tint").arg(name));
    CHECK(document.history().size() == history);

    // The action, on a worker thread, with a line in the console.
    const auto lines = [&](const QString& text) {
        qsizetype count = 0;
        for (const auto& line : fixture.window.log().entries()) {
            count += line.text.contains(text) ? 1 : 0;
        }
        return count;
    };
    const QString off_line = QStringLiteral("was switched off");
    const qsizetype off_lines = lines(off_line);
    QSignalSpy finished(&session, &ImageSession::step_finished);
    disable->trigger();
    CHECK(session.busy());
    REQUIRE(wait_until([&] { return !finished.isEmpty() && !session.busy(); }));
    CHECK_FALSE(document.layer(fixture.top).mask_enabled());
    CHECK(lines(off_line) == off_lines + 1);
    CHECK(document.history().size() == history);
    CHECK(disable->text() == QStringLiteral("Ena&ble Mask"));

    // Switched off already: refused with the reason.
    CHECK(refused(session, [&](QObject* owner) {
              return session.set_layer_mask_enabled(owner, fixture.top, false);
          }).contains(QStringLiteral("switched off already")));

    // The eraser on the pixels says why it cannot erase; the mask itself can be painted on.
    QObject owner;
    REQUIRE(session.set_active_layer(&owner, fixture.top, false));
    CHECK(starbench::app::paint_problem(document, true).contains(QStringLiteral("switched off")));
    CHECK(starbench::app::paint_problem(document, false).isEmpty());
    REQUIRE(session.set_active_layer(&owner, fixture.top, true));
    CHECK(starbench::app::paint_problem(document, true).isEmpty());

    // Invert Mask inverts a mask that is off and leaves it off, as one step; undone, it is off
    // too.
    const Image inverted_from = *document.layer(fixture.top).mask();
    run(session,
        [&](QObject* step_owner) { return session.invert_layer_mask(step_owner, fixture.top); });
    CHECK(document.history().size() == history + 1);
    CHECK_FALSE(document.layer(fixture.top).mask_enabled());
    CHECK(document.layer(fixture.top).mask()->at(0, 0, 0) == 0.0F);
    run(session, [&](QObject* step_owner) { return session.undo(step_owner); });
    CHECK_FALSE(document.layer(fixture.top).mask_enabled());
    CHECK(starbench::test::identical(*document.layer(fixture.top).mask(), inverted_from));

    // Undo and redo leave the switch as it is.
    run(session, [&](QObject* step_owner) {
        return session.set_layer_opacity(step_owner, fixture.image, 0.5);
    });
    run(session, [&](QObject* step_owner) { return session.undo(step_owner); });
    CHECK_FALSE(document.layer(fixture.top).mask_enabled());
    run(session, [&](QObject* step_owner) { return session.redo(step_owner); });
    CHECK_FALSE(document.layer(fixture.top).mask_enabled());
    CHECK_FALSE(model.index(0).data(LayersModel::mask_enabled_role).toBool());
}

TEST_CASE("mask switch: the MCP tools switch a mask and list the switch",
          "[app][layers][mask_switch][mcp]") {
    Fixture fixture("mcp");
    fixture.add_mask();
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QString& name, const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(name, arguments, client, [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const int id = workspace.images().front().id;
    const auto change = [&](const char* action, LayerId layer) {
        return call(QStringLiteral("change_layer"),
                    {{QStringLiteral("image"), id},
                     {QStringLiteral("layer"), static_cast<qint64>(layer)},
                     {QStringLiteral("action"), QString::fromLatin1(action)}});
    };
    const auto switch_of = [](const QJsonObject& answer, LayerId layer) {
        for (const auto entry : answer.value(QStringLiteral("layers")).toArray()) {
            const QJsonObject object = entry.toObject();
            if (object.value(QStringLiteral("id")).toInteger() == static_cast<qint64>(layer)) {
                REQUIRE(object.contains(QStringLiteral("mask_enabled")));
                return object.value(QStringLiteral("mask_enabled")).toBool();
            }
        }
        FAIL("no such layer");
        return false;
    };
    const Document& document = fixture.session().document();
    const auto steps = document.history().size();

    // The actions are offered beside show and hide.
    QJsonArray definitions = tools.definitions();
    QStringList actions;
    for (const auto definition : definitions) {
        const QJsonObject tool = definition.toObject();
        if (tool.value(QStringLiteral("name")) == QStringLiteral("change_layer")) {
            for (const auto action : tool.value(QStringLiteral("inputSchema"))
                                         .toObject()
                                         .value(QStringLiteral("properties"))
                                         .toObject()
                                         .value(QStringLiteral("action"))
                                         .toObject()
                                         .value(QStringLiteral("enum"))
                                         .toArray()) {
                actions << action.toString();
            }
        }
    }
    CHECK(actions.indexOf(QStringLiteral("disable_mask")) ==
          actions.indexOf(QStringLiteral("hide")) + 1);
    CHECK(actions.indexOf(QStringLiteral("enable_mask")) ==
          actions.indexOf(QStringLiteral("hide")) + 2);

    const McpToolResult listed =
        call(QStringLiteral("list_layers"), {{QStringLiteral("image"), id}});
    REQUIRE_FALSE(listed.error);
    CHECK(switch_of(listed.structured.toObject(), fixture.top));
    CHECK(switch_of(listed.structured.toObject(), fixture.image));

    const McpToolResult off = change("disable_mask", fixture.top);
    REQUIRE_FALSE(off.error);
    CHECK_FALSE(switch_of(off.structured.toObject(), fixture.top));
    CHECK_FALSE(document.layer(fixture.top).mask_enabled());
    CHECK(document.history().size() == steps);
    CHECK(fixture.panel().model().index(0).data(LayersModel::kind_role).toString() ==
          QStringLiteral("Mask off"));

    // Refused where it changes nothing and for a layer without a mask, with the reason.
    const McpToolResult again = change("disable_mask", fixture.top);
    CHECK(again.error);
    const McpToolResult without = change("enable_mask", fixture.image);
    CHECK(without.error);
    CHECK(without.content.last()
              .toObject()
              .value(QStringLiteral("text"))
              .toString()
              .contains(QStringLiteral("has no mask")));

    const McpToolResult on = change("enable_mask", fixture.top);
    REQUIRE_FALSE(on.error);
    CHECK(switch_of(on.structured.toObject(), fixture.top));
    CHECK(document.layer(fixture.top).mask_enabled());
    CHECK(document.history().size() == steps);
}
