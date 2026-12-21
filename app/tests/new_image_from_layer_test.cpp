// SPDX-License-Identifier: GPL-3.0-or-later

// New Image from Layer: the command in the Layer menu and the layers panel's context menu, a
// pixel layer's own samples without its mask and opacity, a group's own composite over black
// (also inside a hidden group), adjustment layers and empty groups disabled with the reason in
// the tip and the status tip, the name "<image> - <layer>", the image's metadata, an unsaved
// image, the source left as it was without a step, a row of the layers panel dropped on the
// empty workspace, and the MCP tool new_image_from_layer.

#include "app_test_support.h"
#include "image_session.h"
#include "image_window.h"
#include "layer_actions.h"
#include "layers_panel.h"
#include "log.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "status_line.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/layer.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QDrag>
#include <QDropEvent>
#include <QJsonArray>
#include <QJsonObject>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMimeData>
#include <QTest>
#include <QThreadPool>

#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::Document;
using starbench::Image;
using starbench::ImageMetadata;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::LayerActions;
using starbench::app::LayerList;
using starbench::app::MainWindow;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::McpTools;
using starbench::app::StepResult;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t width = 40;
constexpr std::size_t height = 30;

/// A smooth sky from plain formulas, of other brightness in each channel.
Image sky_image(std::size_t w = width, std::size_t h = height, std::size_t channels = 3) {
    Image image(w, h, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < h; ++y) {
            for (std::size_t x = 0; x < w; ++x) {
                image.at(x, y, c) = 0.05F + 0.01F * static_cast<float>(x) +
                                    0.002F * static_cast<float>(y) + 0.1F * static_cast<float>(c);
            }
        }
    }
    return image;
}

bool same_samples(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::memcmp(a.samples().data(), b.samples().data(), a.samples().size_bytes()) == 0;
}

/// Runs one change of the session with an owner of its own and waits until it has ended.
void run(ImageSession& session, const std::function<bool(QObject*)>& start) {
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
    REQUIRE(outcome->kind == StepResult::Kind::applied);
}

/// Adds a layer named Small that shows small (20 x 15) with its top-left pixel at (10, 7) and
/// nothing elsewhere: an image of the document's size with small laid into black, and a mask
/// from a second one that is 1 there and 0 elsewhere. A layer from another image needs the
/// image's size, so the part is laid in here rather than placed by the program. Returns the
/// layer.
LayerId add_small_layer(ImageSession& session, const Image& small) {
    auto placed = std::make_shared<Image>(width, height, 3);
    auto mask = std::make_shared<Image>(width, height, 1);
    for (std::size_t y = 0; y < small.height(); ++y) {
        for (std::size_t x = 0; x < small.width(); ++x) {
            for (std::size_t c = 0; c < 3; ++c) {
                placed->at(x + 10, y + 7, c) = small.at(x, y, c);
            }
            mask->at(x + 10, y + 7) = 1.0F;
        }
    }
    run(session, [&](QObject* owner) {
        return session.add_layer_from_image(owner, placed, ImageMetadata{},
                                            QStringLiteral("Small"));
    });
    const LayerId layer = session.document().active_layer();
    run(session, [&](QObject* owner) {
        return session.set_mask_from_image(owner, layer, mask, QStringLiteral("Small mask"));
    });
    return layer;
}

/// What undo and redo would bring back of a document, to see that it did not change.
struct Kept {
    explicit Kept(const ImageSession& session)
        : steps(session.document().history().size()),
          position(session.document().history_position()), composite(*session.image()),
          layers(session.document().layer_ids()) {
        for (const LayerId id : layers) {
            const starbench::Layer& layer = session.document().layer(id);
            visible.push_back(layer.visible());
            pixels.push_back(layer.pixels() ? std::optional<Image>(*layer.pixels()) : std::nullopt);
        }
    }

    void check(const ImageSession& session) const {
        const Document& document = session.document();
        CHECK(document.history().size() == steps);
        CHECK(document.history_position() == position);
        CHECK(same_samples(*session.image(), composite));
        REQUIRE(document.layer_ids() == layers);
        for (std::size_t i = 0; i < layers.size(); ++i) {
            const starbench::Layer& layer = document.layer(layers[i]);
            CHECK(layer.visible() == visible[i]);
            if (pixels[i]) {
                CHECK(same_samples(*layer.pixels(), *pixels[i]));
            }
        }
    }

    std::size_t steps;
    std::size_t position;
    Image composite;
    std::vector<LayerId> layers;
    std::vector<bool> visible;
    std::vector<std::optional<Image>> pixels;
};

/// A main window shown offscreen, with images opened from files of the given names.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_image_of_layer_") + name)),
          settings(QStringLiteral("image-of-layer-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
    }

    /// Saves the image as name.fits with an OBJECT keyword, opens it and returns its window.
    ImageWindow& open(const char* name, Image image) {
        image.metadata().keywords.push_back({"OBJECT", std::string(name), "the object"});
        const auto file = directory / (std::string(name) + ".fits");
        starbench::save_image(image, file);
        const std::size_t count = window.image_windows().size();
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] {
            return window.files_opening() == 0 && window.image_windows().size() == count + 1;
        }));
        return *window.image_windows().back();
    }

    [[nodiscard]] LayerActions& actions() const { return window.layers_panel().actions(); }
    [[nodiscard]] QAction* command() const {
        return actions().action(QStringLiteral("new_image_from_layer"));
    }
    [[nodiscard]] QString status() const { return window.status_line().currentMessage(); }

    /// Waits until one more image is open and returns it.
    ImageWindow& made(std::size_t before) const {
        REQUIRE(wait_until([&] { return window.image_windows().size() == before + 1; }));
        return *window.image_windows().back();
    }

    /// Triggers the command for the active layer of the active image and returns the new image.
    ImageWindow& trigger() const {
        REQUIRE(command()->isEnabled());
        const std::size_t before = window.image_windows().size();
        command()->trigger();
        return made(before);
    }

    [[nodiscard]] bool logged(const QString& text) const {
        for (const auto& entry : window.log().entries()) {
            if (entry.text.contains(text)) {
                return true;
            }
        }
        return false;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    mutable MainWindow window{pool, settings.settings};
};

/// Checks what a new image of a layer is besides its pixels: one plain pixel layer, unsaved,
/// with the source's metadata.
void check_made(const ImageWindow& made, const ImageSession& source, const QString& name) {
    const ImageSession& session = made.session();
    CHECK(session.name() == name);
    CHECK(session.file_path().isEmpty());
    CHECK(session.modified());
    const Document& document = session.document();
    REQUIRE(document.layer_count() == 1);
    const starbench::Layer& layer = document.layer_at(0);
    CHECK(layer.kind() == LayerKind::pixel);
    CHECK(layer.mask() == nullptr);
    CHECK(layer.opacity() == 1.0);
    CHECK(layer.blend_mode() == starbench::BlendMode::normal);
    CHECK(document.metadata() == source.document().metadata());
    CHECK_FALSE(document.metadata().keywords.empty());
    CHECK(same_samples(*session.image(), *layer.pixels()));
}

} // namespace

TEST_CASE("new image from layer: a pixel layer's own samples, without its mask and opacity",
          "[app][layers][image_of_layer]") {
    Fixture fixture("pixel");
    ImageWindow& window = fixture.open("M42", sky_image());
    ImageSession& source = window.session();
    fixture.window.activate(&window);

    // In the Layer menu and the context menu, next to Duplicate Layer.
    QAction* command = fixture.command();
    REQUIRE(command != nullptr);
    CHECK(command->text() == QStringLiteral("New Image &from Layer"));
    const QList<QAction*> menu = fixture.window.layer_menu()->actions();
    const auto at = menu.indexOf(command);
    REQUIRE(at > 0);
    CHECK(menu[at - 1] == fixture.actions().action(QStringLiteral("duplicate_layer")));
    QMenu context;
    fixture.actions().fill_context_menu(&context);
    CHECK(context.actions().contains(command));
    CHECK(command->isEnabled());
    CHECK(command->toolTip() == command->statusTip());
    CHECK(command->statusTip().contains(QStringLiteral("without its mask and opacity")));

    // A layer that shows a part of the image through its mask, half transparent, the mask
    // inverted: hidden where it has its pixels, shown where it is black.
    const auto small = std::make_shared<Image>(sky_image(20, 15));
    const LayerId layer = add_small_layer(source, *small);
    run(source, [&](QObject* owner) { return source.set_layer_opacity(owner, layer, 0.5); });
    run(source, [&](QObject* owner) { return source.invert_layer_mask(owner, layer); });
    const Kept kept(source);
    const std::size_t logged = fixture.window.log().entries().size();

    ImageWindow& made = fixture.trigger();
    check_made(made, source, QStringLiteral("M42 - Small"));
    CHECK(same_samples(*made.session().image(), *source.document().layer(layer).pixels()));
    // The samples where the part was laid in, black around it.
    CHECK(made.session().image()->at(10, 7, 1) == small->at(0, 0, 1));
    CHECK(made.session().image()->at(29, 21, 2) == small->at(19, 14, 2));
    CHECK(made.session().image()->at(9, 7, 0) == 0.0F);
    CHECK(made.session().copied_from() == QStringLiteral("the layer 'Small' of M42"));
    kept.check(source);
    CHECK_FALSE(source.busy());
    bool said = false;
    for (std::size_t i = logged; i < fixture.window.log().entries().size(); ++i) {
        said = said || fixture.window.log().entries()[i].text.startsWith(
                           QStringLiteral("Made M42 - Small of the pixels of 'Small' of M42 in "));
    }
    CHECK(said);

    // Again: a name of its own; the new image is the active one, so go back to the source.
    fixture.window.activate(&window);
    ImageWindow& again = fixture.trigger();
    CHECK(again.session().name() == QStringLiteral("M42 - Small [2]"));
    // The bottom layer, named Image: its own pixels, the image as it was opened.
    fixture.window.activate(&window);
    const LayerId bottom = source.document().layer_at(0).id();
    REQUIRE(source.set_active_layer(nullptr, bottom));
    ImageWindow& base = fixture.trigger();
    check_made(base, source, QStringLiteral("M42 - Image"));
    CHECK(same_samples(*base.session().image(), sky_image()));
}

TEST_CASE("new image from layer: a group gives what its layers make over black",
          "[app][layers][image_of_layer]") {
    Fixture fixture("group");
    ImageWindow& window = fixture.open("M42", sky_image());
    ImageSession& source = window.session();
    fixture.window.activate(&window);
    const auto small = std::make_shared<Image>(sky_image(20, 15));
    const LayerId layer = add_small_layer(source, *small);
    run(source, [&](QObject* owner) { return source.set_layer_opacity(owner, layer, 0.5); });
    run(source,
        [&](QObject* owner) { return source.group_layer(owner, layer, QStringLiteral("Glow")); });
    const LayerId group = source.document().active_layer();
    // The group's own opacity is not taken, as when it is merged; the group lies in a hidden
    // one, which does not hide it here.
    run(source, [&](QObject* owner) { return source.set_layer_opacity(owner, group, 0.25); });
    run(source,
        [&](QObject* owner) { return source.group_layer(owner, group, QStringLiteral("Outer")); });
    const LayerId outer = source.document().active_layer();
    run(source, [&](QObject* owner) { return source.set_layer_visible(owner, outer, false); });
    REQUIRE(source.set_active_layer(nullptr, group));
    CHECK(fixture.command()->text() == QStringLiteral("New Image &from Group"));
    const Kept kept(source);

    ImageWindow& made = fixture.trigger();
    check_made(made, source, QStringLiteral("M42 - Glow"));
    CHECK(made.session().copied_from() == QStringLiteral("the group 'Glow' of M42"));
    // The same layer over black in a document of its own, rendered by the engine.
    Document expected(Image(width, height, 3));
    const LayerId alone =
        expected.add_pixel_layer(*source.document().layer(layer).pixels(), "Small", 1);
    expected.set_layer_mask(alone, *source.document().layer(layer).mask());
    expected.set_layer_opacity(alone, 0.5);
    CHECK(same_samples(*made.session().image(), *expected.render()));
    CHECK(made.session().image()->at(15, 10, 0) == 0.5F * small->at(5, 3, 0));
    CHECK(made.session().image()->at(2, 2, 0) == 0.0F);
    kept.check(source);
}

TEST_CASE("new image from layer: adjustment layers and empty groups are disabled, saying why",
          "[app][layers][image_of_layer]") {
    Fixture fixture("refused");
    ImageWindow& window = fixture.open("M42", sky_image());
    ImageSession& source = window.session();
    fixture.window.activate(&window);
    const starbench::Process& stretch = starbench::app::test::process("midtone_stretch");
    run(source, [&](QObject* owner) {
        return source.add_adjustment_layer(owner, stretch, stretch.default_parameters(),
                                           QStringLiteral("Stretch"));
    });
    const LayerId adjustment = source.document().active_layer();
    QAction* command = fixture.command();
    const QString reason =
        QStringLiteral("The adjustment layer 'Stretch' has no pixels of its own: it changes what "
                       "lies below it. Flatten it into the layer below, or put it into a group "
                       "and make an image of the group.");
    CHECK_FALSE(command->isEnabled());
    CHECK(command->toolTip() == reason);
    CHECK(command->statusTip() == reason);

    // Asked anyway, as a dropped row or a script would: said in the status line and the
    // console, nothing opened.
    const Kept kept(source);
    const std::size_t open = fixture.window.image_windows().size();
    std::optional<QString> problem;
    CHECK_FALSE(fixture.window.new_image_from_layer(&window, adjustment,
                                                    [&](ImageWindow* made, const QString& text) {
                                                        CHECK(made == nullptr);
                                                        problem = text;
                                                    }));
    REQUIRE(problem.has_value());
    CHECK(*problem == QStringLiteral("No image was made. ") + reason);
    CHECK(fixture.status() == *problem);
    CHECK(fixture.window.log().entries().back().text == *problem);
    CHECK(fixture.window.log().entries().back().level == starbench::app::LogLevel::warning);
    CHECK(fixture.window.image_windows().size() == open);
    kept.check(source);

    // In a group it can be taken with what lies in the group: the group is enabled.
    run(source, [&](QObject* owner) {
        return source.group_layer(owner, adjustment, QStringLiteral("Stretched"));
    });
    CHECK(fixture.command()->isEnabled());
    CHECK(command->statusTip().contains(QStringLiteral("what its layers make on their own")));

    // An empty group.
    run(source, [&](QObject* owner) { return source.add_group(owner, QStringLiteral("Void")); });
    CHECK_FALSE(command->isEnabled());
    CHECK(command->toolTip() ==
          QStringLiteral("The group 'Void' is empty: it has nothing to show."));
    CHECK(command->statusTip() == command->toolTip());
}

TEST_CASE("new image from layer: a row of the layers panel dropped on the empty workspace",
          "[app][layers][image_of_layer]") {
    Fixture fixture("drop");
    ImageWindow& window = fixture.open("M42", sky_image());
    ImageSession& source = window.session();
    fixture.window.activate(&window);
    const auto small = std::make_shared<Image>(sky_image(20, 15));
    const LayerId layer = add_small_layer(source, *small);
    const starbench::Process& stretch = starbench::app::test::process("midtone_stretch");
    run(source, [&](QObject* owner) {
        return source.add_adjustment_layer(owner, stretch, stretch.default_parameters());
    });
    const LayerId adjustment = source.document().active_layer();
    QApplication::processEvents();

    // A point of the workspace that no image window covers, and what takes a drop there.
    QWidget& viewport = *fixture.window.workspace().viewport();
    const QPoint empty =
        viewport.mapTo(&fixture.window, viewport.rect().bottomRight() - QPoint(30, 30));
    QWidget* target = fixture.window.childAt(empty);
    while (target != nullptr && !target->acceptDrops()) {
        target = target->parentWidget();
    }
    REQUIRE(target != nullptr);
    for (QWidget* up = target; up != nullptr; up = up->parentWidget()) {
        REQUIRE(qobject_cast<QMdiSubWindow*>(up) == nullptr);
    }
    const QPoint point = target->mapFrom(&fixture.window, empty);
    // Enters, moves and drops the row of the layer, as Qt delivers a drag from the panel.
    const auto drop = [&](LayerId row) {
        QMimeData data;
        data.setData(QString::fromLatin1(LayerList::mime_type),
                     QByteArray::number(static_cast<qulonglong>(row)));
        const Qt::DropActions offered = Qt::MoveAction | Qt::CopyAction;
        QDragEnterEvent enter(point, offered, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &enter);
        if (!enter.isAccepted()) {
            QDragLeaveEvent leave;
            QApplication::sendEvent(target, &leave);
            return Qt::IgnoreAction;
        }
        QDragMoveEvent move(point, offered, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &move);
        REQUIRE(move.isAccepted());
        CHECK(move.dropAction() == Qt::CopyAction);
        QDropEvent dropped(QPointF(point), offered, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &dropped);
        return dropped.isAccepted() ? dropped.dropAction() : Qt::IgnoreAction;
    };

    const Kept kept(source);
    const std::size_t open = fixture.window.image_windows().size();
    CHECK(drop(adjustment) == Qt::IgnoreAction);
    QApplication::processEvents();
    CHECK(fixture.window.image_windows().size() == open);
    CHECK(drop(layer) == Qt::CopyAction);
    ImageWindow& made = fixture.made(open);
    check_made(made, source, QStringLiteral("M42 - Small"));
    CHECK(same_samples(*made.session().image(), *source.document().layer(layer).pixels()));
    kept.check(source);
}

TEST_CASE("new image from layer: the MCP tool", "[app][layers][image_of_layer][mcp]") {
    Fixture fixture("mcp");
    ImageWindow& window = fixture.open("M42", sky_image());
    ImageSession& source = window.session();
    const auto small = std::make_shared<Image>(sky_image(20, 15));
    const LayerId layer = add_small_layer(source, *small);
    const LayerId bottom = source.document().layer_at(0).id();
    const starbench::Process& stretch = starbench::app::test::process("midtone_stretch");
    run(source, [&](QObject* owner) {
        return source.add_adjustment_layer(owner, stretch, stretch.default_parameters(),
                                           QStringLiteral("Stretch"));
    });
    const LayerId adjustment = source.document().active_layer();
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(QStringLiteral("new_image_from_layer"), arguments, client,
                   [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const auto text = [](const McpToolResult& result) {
        return result.content.last().toObject().value(QStringLiteral("text")).toString();
    };
    const Kept kept(source);

    const McpToolResult made = call({{QStringLiteral("image"), QStringLiteral("M42")},
                                     {QStringLiteral("layer"), static_cast<qint64>(layer)}});
    INFO(text(made).toStdString());
    REQUIRE_FALSE(made.error);
    const QJsonObject info = made.structured.toObject();
    CHECK(info.value(QStringLiteral("name")) == QStringLiteral("M42 - Small"));
    CHECK(info.value(QStringLiteral("layers")) == 1);
    CHECK(info.value(QStringLiteral("width")) == static_cast<qint64>(width));
    CHECK(info.value(QStringLiteral("modified")) == true);
    CHECK(text(made).startsWith(
        QStringLiteral("Made an image of the pixels of 'Small' of M42. Opened "
                       "image %1 (M42 - Small).")
            .arg(info.value(QStringLiteral("id")).toInt())));
    CHECK(info.value(QStringLiteral("opened_images")).toArray() ==
          QJsonArray{QJsonObject{{QStringLiteral("id"), info.value(QStringLiteral("id"))},
                                 {QStringLiteral("name"), QStringLiteral("M42 - Small")}}});
    ImageWindow& opened = *fixture.window.image_windows().back();
    check_made(opened, source, QStringLiteral("M42 - Small"));
    CHECK(same_samples(*opened.session().image(), *source.document().layer(layer).pixels()));

    // The active layer by default: the adjustment layer, refused with the reason.
    const McpToolResult refused = call({{QStringLiteral("image"), QStringLiteral("M42")}});
    CHECK(refused.error);
    CHECK(text(refused).startsWith(
        QStringLiteral("No image was made: The adjustment layer 'Stretch' has no pixels")));
    CHECK(call({{QStringLiteral("image"), QStringLiteral("M42")},
                {QStringLiteral("layer"), static_cast<qint64>(adjustment)}})
              .error);
    const McpToolResult missing =
        call({{QStringLiteral("image"), QStringLiteral("M42")}, {QStringLiteral("layer"), 999}});
    CHECK(missing.error);
    CHECK(text(missing) == QStringLiteral("M42 has no layer 999 (list_layers)."));
    const McpToolResult base = call({{QStringLiteral("image"), QStringLiteral("M42")},
                                     {QStringLiteral("layer"), static_cast<qint64>(bottom)}});
    INFO(text(base).toStdString());
    REQUIRE_FALSE(base.error);
    CHECK(base.structured.toObject().value(QStringLiteral("name")) ==
          QStringLiteral("M42 - Image"));
    kept.check(source);
}
