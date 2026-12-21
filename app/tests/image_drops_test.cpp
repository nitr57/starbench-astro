// SPDX-License-Identifier: GPL-3.0-or-later

// Dropping an image's name tab: on the strip or the picture of another image window it becomes a
// layer of that image, on that window's name tab it sets that image's view (View > Match View
// of), and on a layer row of the layers panel it becomes that layer's mask (Layer > Mask from
// Another Image, the MCP tool set_mask_from_image); with Shift held on the strip or the picture
// its grey becomes the selection (Selection from Image). The zones, the marks and words while
// dragging, the refusals (another size or pixel scale among them), and that the other drags (a copy
// on the empty workspace, rows of the layers panel) and the view's own mouse handling go on as
// before. The drags are delivered as Qt delivers them, through the drag runner of the image
// windows.

#include "app_test_support.h"
#include "image_drops.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "image_window_strip.h"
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
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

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
#include <QMenuBar>
#include <QMimeData>
#include <QMouseEvent>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

using starbench::Image;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::app::ImageDrops;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::LayerList;
using starbench::app::LayersPanel;
using starbench::app::MainWindow;
using starbench::app::StepResult;
using starbench::app::StripDropMark;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// An image whose samples follow plain formulas, different per channel and per seed.
Image pattern(std::size_t width, std::size_t height, std::size_t channels, std::size_t seed = 0) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) =
                    static_cast<float>((x * 7 + y * 3 + c * 11 + seed) % 23) / 22.0F;
            }
        }
    }
    return image;
}

/// The image with the keywords of a camera with pixels of size micrometres (after binning)
/// behind a focal length in millimetres: 206.265 * size / focal length arcseconds per pixel.
Image with_camera(Image image, double focal_length, double size, std::int64_t binning = 1) {
    image.metadata().keywords = {{"FOCALLEN", focal_length, ""}, {"XPIXSZ", size, ""}};
    if (binning != 1) {
        image.metadata().keywords.push_back({"XBINNING", binning, ""});
    }
    return image;
}

/// Whether two images have bit-identical samples, whatever their metadata.
bool same_samples(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::memcmp(a.samples().data(), b.samples().data(), a.samples().size_bytes()) == 0;
}

/// A main window of 1366 by 768 on the offscreen platform, with images opened from files.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_image_drops_") + name)),
          settings(QStringLiteral("image-drops-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
    }

    /// Saves the image as name.fits, opens it, places its window and returns it.
    ImageWindow& open(const char* name, const Image& image, QRect frame) {
        const auto file = directory / (std::string(name) + ".fits");
        starbench::save_image(image, file);
        const std::size_t count = window.image_windows().size();
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] {
            return window.files_opening() == 0 && window.image_windows().size() == count + 1;
        }));
        ImageWindow& opened = *window.image_windows().back();
        REQUIRE(opened.sub_window() != nullptr);
        opened.sub_window()->setGeometry(frame);
        settle();
        return opened;
    }

    static void settle() {
        for (int i = 0; i < 3; ++i) {
            QApplication::processEvents();
        }
    }

    /// A point of a widget in the main window's coordinates.
    [[nodiscard]] QPoint at(const QWidget& widget, QPoint point) const {
        return widget.mapTo(&window, point);
    }
    [[nodiscard]] QPoint centre_of(const QWidget& widget) const {
        return at(widget, widget.rect().center());
    }

    [[nodiscard]] QString status() const { return window.status_line().currentMessage(); }
    [[nodiscard]] ImageDrops& drops() const { return window.image_drops(); }
    [[nodiscard]] LayersPanel& panel() const { return window.layers_panel(); }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    mutable MainWindow window{pool, settings.settings};
};

/// The widget under a point of root that takes drops, as Qt finds it: the widget there or the
/// nearest of its parents that accepts drops.
QWidget* drop_target(QWidget& root, QPoint point) {
    QWidget* target = root.childAt(point);
    if (target == nullptr) {
        target = &root;
    }
    while (target != nullptr && !target->acceptDrops()) {
        target = target->parentWidget();
    }
    return target;
}

/// A drag as Qt delivers it to the widgets of one window: entering a widget, moving over it,
/// leaving it for another, dropping.
struct Delivery {
    QDrag& drag;
    QWidget& root;
    QWidget* entered = nullptr;
    /// The keys held, as the events carry them.
    Qt::KeyboardModifiers modifiers = Qt::NoModifier;

    /// Moves the drag to the point; returns whether a drop there would be taken.
    bool move(QPoint point) {
        QWidget* target = drop_target(root, point);
        if (target != entered) {
            leave();
            if (target == nullptr) {
                return false;
            }
            QDragEnterEvent enter(target->mapFrom(&root, point), Qt::CopyAction, drag.mimeData(),
                                  Qt::LeftButton, modifiers);
            QApplication::sendEvent(target, &enter);
            if (!enter.isAccepted()) {
                return false;
            }
            entered = target;
        }
        if (entered == nullptr) {
            return false;
        }
        QDragMoveEvent move(entered->mapFrom(&root, point), Qt::CopyAction, drag.mimeData(),
                            Qt::LeftButton, modifiers);
        QApplication::sendEvent(entered, &move);
        return move.isAccepted();
    }

    void leave() {
        if (entered != nullptr) {
            QDragLeaveEvent leaving;
            QApplication::sendEvent(entered, &leaving);
            entered = nullptr;
        }
    }

    /// Moves to the point and lets go; returns the action of the drop.
    Qt::DropAction drop(QPoint point) {
        if (!move(point)) {
            leave();
            return Qt::IgnoreAction;
        }
        QDropEvent dropped(QPointF(entered->mapFrom(&root, point)), Qt::CopyAction, drag.mimeData(),
                           Qt::LeftButton, modifiers);
        QApplication::sendEvent(entered, &dropped);
        entered = nullptr;
        return dropped.isAccepted() ? dropped.dropAction() : Qt::IgnoreAction;
    }
};

/// Presses the name tab and moves the pointer far enough to start a drag, which the drag runner
/// carries out with what.
void drag_tab(ImageWindow& window, const std::function<Qt::DropAction(QDrag&)>& what) {
    int drags = 0;
    ImageWindow::set_drag_runner([&](QDrag& drag) {
        ++drags;
        return what(drag);
    });
    QWidget& tab = window.strip().tab();
    const QPoint start(tab.width() / 2, std::min(20, tab.height() / 2));
    QMouseEvent press(QEvent::MouseButtonPress, start, tab.mapToGlobal(start), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&tab, &press);
    const QPoint end = start + QPoint(0, QApplication::startDragDistance() + 4);
    QMouseEvent move(QEvent::MouseMove, end, tab.mapToGlobal(end), Qt::NoButton, Qt::LeftButton,
                     Qt::NoModifier);
    QApplication::sendEvent(&tab, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, end, tab.mapToGlobal(end), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&tab, &release);
    ImageWindow::set_drag_runner({});
    CHECK(drags == 1);
}

/// Drags the name tab of source and drops it at the point of the main window.
Qt::DropAction drop_tab(Fixture& fixture, ImageWindow& source, QPoint point) {
    Qt::DropAction ended = Qt::IgnoreAction;
    drag_tab(source, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        ended = delivery.drop(point);
        return ended;
    });
    return ended;
}

/// Waits until the session has run its steps and has this many in its history.
void wait_for_steps(ImageSession& session, std::size_t steps) {
    REQUIRE(wait_until(
        [&] { return !session.busy() && session.document().history_position() == steps; }));
}

/// Runs one change of the session with an owner of its own and waits for it.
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

/// The point of the image at the centre of the view.
QPointF view_centre(const ImageView& view) {
    return view.image_point_at(QPointF(view.width() / 2.0, view.height() / 2.0));
}

/// The centre of the rest of the strip below the name tab, and of a view button.
QPoint strip_rest(const Fixture& fixture, ImageWindow& window) {
    const QRect rest = window.strip().rest_rect();
    return fixture.at(window.strip(), QPoint(rest.center().x(), rest.top() + 4));
}

} // namespace

TEST_CASE("image drops: the name tab is one zone, the rest of the strip and the picture the other",
          "[app][image_drops]") {
    Fixture fixture("zones");
    ImageWindow& short_name = fixture.open("M31", pattern(300, 200, 1), QRect(10, 10, 340, 300));
    ImageWindow& long_name = fixture.open("NGC7000_North_America_Nebula_HOO_final",
                                          pattern(300, 200, 1), QRect(360, 10, 340, 300));
    for (ImageWindow* window : {&short_name, &long_name}) {
        CAPTURE(window->session().name().toStdString());
        const auto& strip = window->strip();
        const auto& tab = strip.tab();
        REQUIRE(tab.isVisible());
        // How tall the tab is at this size, for the record.
        INFO("strip " << strip.width() << " x " << strip.height() << ", tab " << tab.width()
                      << " x " << tab.height() << " at y " << tab.y() << ", cut " << tab.cut());
        CHECK(tab.height() > 0);
        const auto zone = [&](QPoint point_of_strip) {
            return ImageDrops::zone_at(*window, strip.mapTo(window, point_of_strip));
        };
        // The tab is exactly its rectangle; the pixel below it belongs to the rest.
        const QRect box = tab.geometry();
        CHECK(zone(box.topLeft()) == ImageDrops::Zone::name_tab);
        CHECK(zone(box.bottomRight()) == ImageDrops::Zone::name_tab);
        CHECK(zone(box.center()) == ImageDrops::Zone::name_tab);
        CHECK(zone(QPoint(box.center().x(), box.bottom() + 1)) == ImageDrops::Zone::layer);
        CHECK(zone(QPoint(0, box.center().y())) == ImageDrops::Zone::layer);
        CHECK(strip.rest_rect().top() == box.bottom() + 1);
        // The buttons and the divider are part of the rest, and so is the picture.
        CHECK(zone(strip.button(starbench::app::ViewCommand::actual_pixels)->geometry().center()) ==
              ImageDrops::Zone::layer);
        CHECK(zone(QPoint(strip.width() - 1, strip.height() - 2)) == ImageDrops::Zone::layer);
        CHECK(ImageDrops::zone_at(*window, window->view().geometry().center()) ==
              ImageDrops::Zone::layer);
        CHECK(ImageDrops::zone_at(*window, QPoint(-5, 10)) == ImageDrops::Zone::none);
    }
    // A short name's tab is as long as the name; a long one fills the strip down to the buttons.
    CHECK_FALSE(short_name.strip().tab().cut());
    CHECK(short_name.strip().tab().height() == short_name.strip().tab().whole_height());
    CHECK(long_name.strip().tab().height() < long_name.strip().tab().whole_height());

    // A low window: the tab gives way, and the whole strip takes a layer.
    QMdiSubWindow& sub = *long_name.sub_window();
    sub.resize(sub.width(), sub.minimumSizeHint().height());
    Fixture::settle();
    REQUIRE_FALSE(long_name.strip().tab().isVisible());
    CHECK(long_name.strip().rest_rect().top() == 0);
    CHECK(ImageDrops::zone_at(long_name, long_name.strip().mapTo(&long_name, QPoint(2, 2))) ==
          ImageDrops::Zone::layer);

    // Minimised, a window shows no strip and takes no drop.
    sub.showMinimized();
    Fixture::settle();
    CHECK(ImageDrops::zone_at(long_name, QPoint(4, 4)) == ImageDrops::Zone::none);
}

TEST_CASE("image drops: a name tab dropped on another image's strip or picture adds a layer",
          "[app][image_drops]") {
    Fixture fixture("layer");
    ImageWindow& starless = fixture.open("Starless", pattern(160, 120, 3), QRect(10, 10, 340, 300));
    ImageWindow& stars = fixture.open("Stars", pattern(160, 120, 1, 5), QRect(360, 10, 340, 300));
    ImageSession& session = starless.session();
    const LayerId base = session.document().active_layer();
    REQUIRE(fixture.window.active_image_window() == &stars);

    drag_tab(stars, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        // Over the rest of the strip: the rest marked, the picture framed, the words.
        CHECK(delivery.move(strip_rest(fixture, starless)));
        CHECK(fixture.drops().marked_window() == &starless);
        CHECK(fixture.drops().marked_zone() == ImageDrops::Zone::layer);
        CHECK(starless.strip().drop_mark() == StripDropMark::rest);
        CHECK_FALSE(starless.strip().tab().drop_marked());
        auto* frame = starless.findChild<QWidget*>(QStringLiteral("image_drop_frame"));
        REQUIRE(frame != nullptr);
        CHECK(frame->isVisible());
        CHECK(frame->geometry() == starless.view().geometry());
        CHECK(frame->testAttribute(Qt::WA_TransparentForMouseEvents));
        CHECK(fixture.status() == QStringLiteral("Drop to add 'Stars' as a layer of 'Starless'. "
                                                 "With Shift held, it becomes the selection "
                                                 "instead."));
        // Over a view button, and over the picture: the same.
        CHECK(delivery.move(
            fixture.centre_of(*starless.strip().button(starbench::app::ViewCommand::zoom_to_fit))));
        CHECK(starless.strip().drop_mark() == StripDropMark::rest);
        CHECK(delivery.move(fixture.centre_of(starless.view())));
        CHECK(starless.strip().drop_mark() == StripDropMark::rest);
        // The frame lets the pointer through to the view.
        CHECK(starless.childAt(starless.view().geometry().center()) != frame);
        // Over the name tab: the tab marked, the other words.
        CHECK(delivery.move(fixture.centre_of(starless.strip().tab())));
        CHECK(starless.strip().drop_mark() == StripDropMark::name_tab);
        CHECK(starless.strip().tab().drop_marked());
        CHECK(starless.findChild<QWidget*>(QStringLiteral("image_drop_frame")) == nullptr);
        CHECK(fixture.status() ==
              QStringLiteral("Drop to show 'Starless' at the zoom and position of 'Stars'."));
        // Over its own window: nothing to drop, and on its own tab nothing to say.
        CHECK_FALSE(delivery.move(strip_rest(fixture, stars)));
        CHECK(starless.strip().drop_mark() == StripDropMark::none);
        CHECK(stars.strip().drop_mark() == StripDropMark::none);
        CHECK(fixture.status() ==
              QStringLiteral("'Stars' cannot be a layer of itself; drop it on another image."));
        CHECK_FALSE(delivery.move(fixture.centre_of(stars.strip().tab())));
        CHECK(fixture.status().isEmpty());
        // Leaving takes the marks away; then the drop on the strip.
        CHECK(delivery.move(fixture.centre_of(starless.view())));
        delivery.leave();
        CHECK(starless.strip().drop_mark() == StripDropMark::none);
        CHECK(fixture.status().isEmpty());
        return delivery.drop(strip_rest(fixture, starless));
    });
    wait_for_steps(session, 1);
    const starbench::Document& document = session.document();
    CHECK(fixture.window.active_image_window() == &starless);
    REQUIRE(document.layer_count() == 2);
    // Above the active layer, named after the source, normal and opaque; the grey in every
    // channel; one step that names the source.
    const starbench::Layer& layer = document.layer_at(1);
    CHECK(document.active_layer() == layer.id());
    CHECK(layer.name() == "Stars");
    CHECK(layer.blend_mode() == starbench::BlendMode::normal);
    CHECK(layer.opacity() == 1.0);
    const Image& grey = *stars.session().image();
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(std::memcmp(layer.pixels()->plane(c).data(), grey.plane(0).data(),
                          grey.plane(0).size_bytes()) == 0);
    }
    CHECK(document.history().back().description == "Add the pixel layer 'Stars' from 'Stars'");
    CHECK(fixture.status().contains(QStringLiteral("Add the pixel layer 'Stars' from 'Stars'")));
    CHECK(starless.strip().drop_mark() == StripDropMark::none);
    CHECK(starless.findChild<QWidget*>(QStringLiteral("image_drop_frame")) == nullptr);

    // On the picture: one more layer, above the active one. Undo takes each back.
    session.set_active_layer(nullptr, base);
    Fixture::settle();
    CHECK(drop_tab(fixture, stars, fixture.centre_of(starless.view())) == Qt::CopyAction);
    wait_for_steps(session, 2);
    REQUIRE(document.layer_count() == 3);
    CHECK(document.layer_at(1).name() == "Stars 2");
    CHECK(document.active_layer() == document.layer_at(1).id());
    session.undo(nullptr);
    wait_for_steps(session, 1);
    session.undo(nullptr);
    wait_for_steps(session, 0);
    CHECK(document.layer_count() == 1);
    CHECK(document.history_position() == 0);

    // The view's own mouse handling is as before: the middle button pans.
    ImageView& view = starless.view();
    view.set_scale_at_centre(3.0);
    const QPointF origin = view.origin();
    const auto send = [&](QEvent::Type type, QPointF at, Qt::MouseButton button,
                          Qt::MouseButtons buttons) {
        QMouseEvent event(type, at, view.mapToGlobal(at), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(&view, &event);
    };
    send(QEvent::MouseButtonPress, QPointF(200.0, 150.0), Qt::MiddleButton, Qt::MiddleButton);
    send(QEvent::MouseMove, QPointF(150.0, 120.0), Qt::NoButton, Qt::MiddleButton);
    send(QEvent::MouseButtonRelease, QPointF(150.0, 120.0), Qt::MiddleButton, Qt::NoButton);
    CHECK(view.origin() != origin);
    CHECK_FALSE(view.acceptDrops());
}

TEST_CASE("image drops: with Shift a name tab dropped on another image makes its selection",
          "[app][image_drops]") {
    Fixture fixture("selection");
    ImageWindow& starless = fixture.open("Starless", pattern(160, 120, 3), QRect(10, 10, 340, 300));
    ImageWindow& mask =
        fixture.open("Starless_star_mask", pattern(160, 120, 1, 5), QRect(360, 10, 340, 300));
    ImageWindow& small = fixture.open("Small", pattern(80, 60, 1), QRect(10, 320, 340, 300));
    ImageSession& session = starless.session();
    const QString shift = QStringLiteral(" With Shift held, it becomes the selection instead.");

    drag_tab(mask, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        // Without Shift a layer, and the words say what Shift does.
        CHECK(delivery.move(fixture.centre_of(starless.view())));
        CHECK(fixture.drops().marked_zone() == ImageDrops::Zone::layer);
        CHECK(fixture.status() ==
              QStringLiteral("Drop to add 'Starless_star_mask' as a layer of 'Starless'.") + shift);
        // With Shift the selection, on the picture and on the strip alike; the tab stays the
        // tab.
        delivery.modifiers = Qt::ShiftModifier;
        CHECK(delivery.move(fixture.centre_of(starless.view())));
        CHECK(fixture.drops().marked_zone() == ImageDrops::Zone::selection);
        CHECK(fixture.status() == QStringLiteral("Drop to make the grey of 'Starless_star_mask' "
                                                 "the selection of 'Starless'."));
        auto* frame = starless.findChild<QWidget*>(QStringLiteral("image_drop_frame"));
        REQUIRE(frame != nullptr);
        CHECK(frame->isVisible());
        CHECK(delivery.move(strip_rest(fixture, starless)));
        CHECK(fixture.drops().marked_zone() == ImageDrops::Zone::selection);
        CHECK(delivery.move(fixture.centre_of(starless.strip().tab())));
        CHECK(fixture.drops().marked_zone() == ImageDrops::Zone::name_tab);
        // Of another size: refused, saying what to do.
        CHECK_FALSE(delivery.move(fixture.centre_of(small.view())));
        CHECK(fixture.status() ==
              QStringLiteral("Starless_star_mask is 160 × 120 pixels and Small is 80 × 60; a "
                             "selection from another image needs the same size. If Small was "
                             "cropped, rotated or resampled after Starless_star_mask was made "
                             "from it, make Starless_star_mask again from Small as it is now."));
        // On itself: nothing.
        CHECK_FALSE(delivery.move(fixture.centre_of(mask.view())));
        CHECK(fixture.status() == QStringLiteral("'Starless_star_mask' cannot be its own "
                                                 "selection; drop it on another image."));
        return delivery.drop(fixture.centre_of(starless.view()));
    });
    wait_for_steps(session, 1);
    CHECK(fixture.window.active_image_window() == &starless);
    REQUIRE(session.document().selection().has_value());
    CHECK(same_samples(*session.document().selection()->image(),
                       starbench::grey_weights(*mask.session().image())));
    CHECK(session.document().layer_count() == 1);
    CHECK(starless.findChild<QWidget*>(QStringLiteral("image_drop_frame")) == nullptr);

    // With a selection there, the words say it is replaced; undo takes the step back.
    drag_tab(mask, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window, nullptr, Qt::ShiftModifier};
        CHECK(delivery.move(fixture.centre_of(starless.view())));
        CHECK(fixture.status().endsWith(QStringLiteral("It replaces the selection there is.")));
        delivery.leave();
        return Qt::IgnoreAction;
    });
    session.undo(nullptr);
    wait_for_steps(session, 0);
    CHECK_FALSE(session.document().selection().has_value());

    // The smaller image is refused at the drop as well, and no step is made.
    CHECK(drop_tab(fixture, small, fixture.centre_of(starless.view())) == Qt::IgnoreAction);
    CHECK(session.document().history_position() == 0);
}

TEST_CASE("image drops: a layer drop that cannot work is refused with the reason",
          "[app][image_drops]") {
    Fixture fixture("refused");
    ImageWindow& grey = fixture.open("Grey", pattern(160, 120, 1), QRect(10, 10, 280, 220));
    ImageWindow& colour = fixture.open("Colour", pattern(160, 120, 3, 2), QRect(300, 10, 280, 220));
    ImageWindow& pair = fixture.open("Pair", pattern(160, 120, 2), QRect(10, 240, 280, 220));
    const starbench::app::Log& log = fixture.window.log();
    // The reason while dragging, and after letting go in the status line and the console, once.
    const auto said_after = [&](std::size_t logged, const QString& reason) {
        const QString text = QStringLiteral("Not dropped: ") + reason;
        CHECK(fixture.status() == text);
        REQUIRE(log.entries().size() == logged + 1);
        CHECK(log.entries().back().text == text);
        CHECK(log.entries().back().level == starbench::app::LogLevel::warning);
    };
    const auto refused = [&](ImageWindow& source, ImageWindow& target) {
        QString text;
        bool taken = true;
        Qt::DropAction ended = Qt::CopyAction;
        const std::size_t logged = log.entries().size();
        drag_tab(source, [&](QDrag& drag) {
            Delivery delivery{drag, fixture.window};
            taken = delivery.move(strip_rest(fixture, target));
            text = fixture.status();
            CHECK(target.strip().drop_mark() == StripDropMark::none);
            ended = delivery.drop(strip_rest(fixture, target));
            return ended;
        });
        CHECK_FALSE(taken);
        CHECK(ended == Qt::IgnoreAction);
        CHECK(target.session().document().history_position() == 0);
        said_after(logged, text);
        return text;
    };
    // Two channels have no rule, into colour and into grey. The drag ends without a drop, as
    // some systems end it over a window that refused it. Of the same size, the image can be the
    // selection: the words say how.
    const QString shift = QStringLiteral(" With Shift held, it becomes the selection instead.");
    const QString pair_text =
        QStringLiteral("Pair has 2 channels and Colour has 3; a layer from another image needs "
                       "the same number of channels, or a single one.") +
        shift;
    CHECK(refused(pair, colour) == pair_text);
    CHECK(refused(pair, grey) ==
          QStringLiteral("Pair has 2 channels and Grey is a grey image: only a colour image of "
                         "three channels has a luminance to take as grey.") +
              shift);
    // Where the system delivers the drop after a refused move, the drop says it, once.
    std::size_t logged = log.entries().size();
    drag_tab(pair, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        CHECK_FALSE(delivery.move(fixture.centre_of(colour.view())));
        REQUIRE(delivery.entered != nullptr);
        QDropEvent dropped(
            QPointF(delivery.entered->mapFrom(&fixture.window, fixture.centre_of(colour.view()))),
            Qt::CopyAction, drag.mimeData(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(delivery.entered, &dropped);
        CHECK_FALSE(dropped.isAccepted());
        return Qt::IgnoreAction;
    });
    said_after(logged, pair_text);
    // A refusal is forgotten once the drag has moved on: let go on nothing, nothing is said.
    logged = log.entries().size();
    fixture.window.status_line().clearMessage();
    drag_tab(pair, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        CHECK_FALSE(delivery.move(fixture.centre_of(colour.view())));
        delivery.leave();
        Fixture::settle();
        return Qt::IgnoreAction;
    });
    CHECK(fixture.status().isEmpty());
    CHECK(log.entries().size() == logged);
    // Colour into grey works, as its luminance, which the words say.
    drag_tab(colour, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        CHECK(delivery.move(strip_rest(fixture, grey)));
        CHECK(fixture.status() == QStringLiteral("Drop to add 'Colour' as a layer of 'Grey': as "
                                                 "grey by its luminance.") +
                                      shift);
        delivery.leave();
        return Qt::IgnoreAction;
    });
    // A running step: refused until it has ended. The step started here has not ended before
    // the events of its end are processed.
    ImageSession& session = colour.session();
    QObject owner;
    const starbench::Process& stretch = starbench::app::test::process("arcsinh_stretch");
    REQUIRE(session.apply(&owner, stretch, stretch.default_parameters(), {}));
    REQUIRE(session.busy());
    QString busy_text;
    drag_tab(grey, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        CHECK_FALSE(delivery.move(strip_rest(fixture, colour)));
        busy_text = fixture.status();
        // Matching the view is looking: it works while a step runs.
        CHECK(delivery.move(fixture.centre_of(colour.strip().tab())));
        delivery.leave();
        return Qt::IgnoreAction;
    });
    CHECK(busy_text ==
          QStringLiteral("A step is running on 'Colour'; drop again when it has finished."));
    // Let go there while the step runs (no events were processed, so it has not ended): said
    // after the drop.
    REQUIRE(session.busy());
    logged = log.entries().size();
    CHECK(drop_tab(fixture, grey, strip_rest(fixture, colour)) == Qt::IgnoreAction);
    said_after(logged, busy_text);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    // On its own window, nothing, and why.
    logged = log.entries().size();
    CHECK(drop_tab(fixture, grey, fixture.centre_of(grey.view())) == Qt::IgnoreAction);
    CHECK(grey.session().document().layer_count() == 1);
    said_after(logged, QStringLiteral("'Grey' cannot be a layer of itself; drop it on another "
                                      "image."));

    // On the empty workspace the drag still makes a copy.
    const QPoint empty = fixture.at(*fixture.window.workspace().viewport(), QPoint(300, 500));
    REQUIRE(qobject_cast<QMdiSubWindow*>(drop_target(fixture.window, empty)) == nullptr);
    CHECK(drop_tab(fixture, grey, empty) == Qt::CopyAction);
    Fixture::settle();
    REQUIRE(fixture.window.image_windows().size() == 4);
    CHECK(fixture.window.image_windows().back()->session().name() == QStringLiteral("Grey copy"));
}

TEST_CASE("image drops: an image of another size or pixel scale is refused, saying both",
          "[app][image_drops]") {
    Fixture fixture("other_size");
    // 206.265 * 3.76 / 500 = 1.551 arcseconds per pixel.
    ImageWindow& target = fixture.open("M42", with_camera(pattern(160, 120, 3), 500.0, 3.76),
                                       QRect(10, 10, 280, 220));
    ImageWindow& smaller =
        fixture.open("Smaller", pattern(151, 100, 3, 1), QRect(300, 10, 280, 220));
    // The same camera binned 2 x 2: binned pixels of 7.52 micrometres, twice the scale.
    ImageWindow& binned = fixture.open(
        "Binned", with_camera(pattern(160, 120, 1, 2), 500.0, 7.52, 2), QRect(10, 240, 280, 220));
    // Solved at nearly the target's scale, whatever its acquisition keywords say.
    Image solved = with_camera(pattern(160, 120, 3, 3), 250.0, 3.76);
    starbench::write_world_coordinates(
        solved.metadata(),
        starbench::WorldCoordinates::from_pointing({83.8, -5.4}, 160, 120, 1.556, 10.0, false));
    ImageWindow& same = fixture.open("Solved", solved, QRect(300, 240, 280, 220));
    ImageSession& session = target.session();
    const starbench::app::Log& log = fixture.window.log();

    // While dragging the reason shows and nothing is marked; letting go there says it once
    // more, in the status line and the console, whether the system delivers the drop or ends
    // the drag without one.
    const auto refused = [&](ImageWindow& source, const QString& reason) {
        for (const bool delivered : {false, true}) {
            CAPTURE(delivered);
            const std::size_t logged = log.entries().size();
            QString hint;
            bool taken = true;
            drag_tab(source, [&](QDrag& drag) {
                Delivery delivery{drag, fixture.window};
                taken = delivery.move(fixture.centre_of(target.view()));
                hint = fixture.status();
                CHECK(target.strip().drop_mark() == StripDropMark::none);
                if (!delivered) {
                    return delivery.drop(fixture.centre_of(target.view()));
                }
                REQUIRE(delivery.entered != nullptr);
                QDropEvent dropped(QPointF(delivery.entered->mapFrom(
                                       &fixture.window, fixture.centre_of(target.view()))),
                                   Qt::CopyAction, drag.mimeData(), Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(delivery.entered, &dropped);
                CHECK_FALSE(dropped.isAccepted());
                return Qt::IgnoreAction;
            });
            CHECK_FALSE(taken);
            CHECK(hint == reason);
            CHECK(fixture.status() == QStringLiteral("Not dropped: ") + reason);
            REQUIRE(log.entries().size() == logged + 1);
            CHECK(log.entries().back().text == QStringLiteral("Not dropped: ") + reason);
            CHECK(log.entries().back().level == starbench::app::LogLevel::warning);
            CHECK(session.document().history_position() == 0);
        }
    };
    refused(smaller, QStringLiteral("Smaller is 151 × 100 pixels and M42 is 160 × 120; a layer "
                                    "from another image needs the same size."));
    // Of the same size, it can be the selection: the words say how.
    refused(binned, QStringLiteral("Binned has 3.102″ per pixel and M42 has 1.551″; a layer from "
                                   "another image needs the same pixel scale: register the two "
                                   "images to each other first. With Shift held, it becomes the "
                                   "selection instead."));
    // The other way round as well: the larger image into the smaller one.
    std::size_t logged = log.entries().size();
    CHECK(drop_tab(fixture, target, fixture.centre_of(smaller.view())) == Qt::IgnoreAction);
    CHECK(fixture.status() ==
          QStringLiteral("Not dropped: M42 is 160 × 120 pixels and Smaller is 151 × 100; a layer "
                         "from another image needs the same size."));
    CHECK(log.entries().size() == logged + 1);
    CHECK(smaller.session().document().history_position() == 0);

    // Within 1 % of the scale: dropped, a layer of its pixels as they are.
    QString hint;
    drag_tab(same, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        CHECK(delivery.move(fixture.centre_of(target.view())));
        hint = fixture.status();
        return delivery.drop(fixture.centre_of(target.view()));
    });
    CHECK(hint == QStringLiteral("Drop to add 'Solved' as a layer of 'M42'. With Shift held, it "
                                 "becomes the selection instead."));
    wait_for_steps(session, 1);
    const starbench::Document& document = session.document();
    REQUIRE(document.layer_count() == 2);
    const starbench::Layer& layer = document.layer(document.active_layer());
    CHECK(layer.mask() == nullptr);
    CHECK(same_samples(*layer.pixels(), *same.session().image()));
    CHECK(document.history().back().description == "Add the pixel layer 'Solved' from 'Solved'");
}

TEST_CASE("image drops: a name tab dropped on another name tab shows that image as it is shown",
          "[app][image_drops]") {
    Fixture fixture("match");
    ImageWindow& first = fixture.open("First", pattern(400, 300, 1), QRect(10, 10, 320, 270));
    ImageWindow& second = fixture.open("Second", pattern(400, 300, 3), QRect(340, 10, 300, 250));
    ImageWindow& small = fixture.open("Small", pattern(200, 150, 1), QRect(10, 290, 300, 250));
    first.view().set_scale_at_centre(2.0);
    first.view().center_on(QPointF(123.5, 77.25));
    Fixture::settle();
    const QPointF centre = view_centre(first.view());
    REQUIRE(std::abs(centre.x() - 123.5) < 1e-9);
    REQUIRE(std::abs(centre.y() - 77.25) < 1e-9);
    const QSize second_size = second.sub_window()->size();

    // Equal sizes: the same zoom and the same point at the centre; the window keeps its size,
    // and nothing in the image changes.
    drag_tab(first, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        CHECK(delivery.move(fixture.centre_of(second.strip().tab())));
        CHECK(fixture.status() ==
              QStringLiteral("Drop to show 'Second' at the zoom and position of 'First'."));
        return delivery.drop(fixture.centre_of(second.strip().tab()));
    });
    Fixture::settle();
    CHECK(second.view().scale() == first.view().scale());
    CHECK(std::abs(view_centre(second.view()).x() - 123.5) < 1e-9);
    CHECK(std::abs(view_centre(second.view()).y() - 77.25) < 1e-9);
    CHECK(second.sub_window()->size() == second_size);
    CHECK(second.session().document().history().empty());
    CHECK_FALSE(second.session().modified());
    CHECK_FALSE(second.isWindowModified());
    CHECK(fixture.status() ==
          QStringLiteral("'Second' is shown at the zoom and position of 'First'."));

    // Another size: the same pixel where it lies inside the smaller image ...
    CHECK(drop_tab(fixture, first, fixture.centre_of(small.strip().tab())) == Qt::CopyAction);
    Fixture::settle();
    CHECK(small.view().scale() == 2.0);
    CHECK(std::abs(view_centre(small.view()).x() - 123.5) < 1e-9);
    CHECK(std::abs(view_centre(small.view()).y() - 77.25) < 1e-9);
    // ... and the same place relative to the size where it does not.
    first.view().center_on(QPointF(240.0, 180.0));
    CHECK(drop_tab(fixture, first, fixture.centre_of(small.strip().tab())) == Qt::CopyAction);
    Fixture::settle();
    CHECK(std::abs(view_centre(small.view()).x() - 120.0) < 1e-9);
    CHECK(std::abs(view_centre(small.view()).y() - 90.0) < 1e-9);
    CHECK(small.session().document().history().empty());

    // View > Match View of: the other open images, on the active image.
    fixture.window.activate(&second);
    Fixture::settle();
    QMenu* menu = fixture.drops().match_view_menu();
    REQUIRE(menu != nullptr);
    CHECK(fixture.window.menuBar() != nullptr);
    bool in_view_menu = false;
    for (QAction* top : fixture.window.menuBar()->actions()) {
        if (top->menu() != nullptr && top->menu()->actions().contains(menu->menuAction())) {
            in_view_menu = top->text() == QStringLiteral("&View");
        }
    }
    CHECK(in_view_menu);
    CHECK(menu->menuAction()->isEnabled());
    fixture.drops().fill_match_view_menu();
    QStringList names;
    QAction* small_entry = nullptr;
    for (QAction* entry : menu->actions()) {
        names << entry->text();
        if (entry->text() == QStringLiteral("Small")) {
            small_entry = entry;
        }
    }
    CHECK(names == QStringList{QStringLiteral("First"), QStringLiteral("Small")});
    REQUIRE(small_entry != nullptr);
    small.view().set_scale_at_centre(3.0);
    small.view().center_on(QPointF(100.0, 75.0));
    small_entry->trigger();
    Fixture::settle();
    CHECK(second.view().scale() == 3.0);
    CHECK(std::abs(view_centre(second.view()).x() - 100.0) < 1e-9);
    CHECK(std::abs(view_centre(second.view()).y() - 75.0) < 1e-9);
    CHECK(second.session().document().history().empty());
}

TEST_CASE("image drops: a name tab dropped on a layer in the layers panel makes its mask",
          "[app][image_drops][layers]") {
    Fixture fixture("mask");
    ImageWindow& target = fixture.open("Starless", pattern(160, 120, 3), QRect(10, 10, 280, 220));
    ImageWindow& lum = fixture.open("Lum", pattern(160, 120, 3, 4), QRect(300, 10, 280, 220));
    ImageWindow& stars = fixture.open("Stars", pattern(160, 120, 1, 9), QRect(10, 240, 280, 220));
    ImageWindow& small = fixture.open("Small", pattern(80, 60, 1), QRect(300, 240, 280, 220));
    ImageSession& session = target.session();
    const LayerId base = session.document().active_layer();
    const QString base_name = QString::fromStdString(session.document().layer(base).name());
    run(session, [&](QObject* owner) { return session.add_group(owner, QStringLiteral("Group")); });
    const starbench::Process& stretch = starbench::app::test::process("arcsinh_stretch");
    run(session, [&](QObject* owner) {
        return session.add_adjustment_layer(owner, stretch, stretch.default_parameters());
    });
    const LayerId adjustment = session.document().active_layer();
    fixture.window.activate(&target);
    Fixture::settle();
    LayersPanel& panel = fixture.panel();
    REQUIRE(panel.session() == &session);
    LayerList& list = *panel.list();
    REQUIRE(list.isVisible());
    const auto row_point = [&](LayerId layer) {
        const int row = panel.model().row_of(layer);
        REQUIRE(row >= 0);
        return fixture.at(*list.viewport(), list.visualRect(panel.model().index(row, 0)).center());
    };
    const LayerId group = [&] {
        for (const LayerId id : session.document().layer_ids()) {
            if (session.document().layer(id).kind() == LayerKind::group) {
                return id;
            }
        }
        return LayerId{};
    }();
    REQUIRE(group != LayerId{});
    const std::size_t steps = session.document().history_position();

    // Pressing another window's name tab to drag it leaves the active image, whose layers the
    // panel shows, as it is.
    drag_tab(lum, [&](QDrag& drag) {
        CHECK(fixture.window.active_image_window() == &target);
        Delivery delivery{drag, fixture.window};
        CHECK(delivery.move(row_point(base)));
        CHECK(list.data_drop_row() == panel.model().row_of(base));
        CHECK(fixture.status() ==
              QStringLiteral("Drop to make 'Lum' the mask of the layer '%1'.").arg(base_name));
        // Adjustment layers and groups have masks too.
        CHECK(delivery.move(row_point(group)));
        CHECK(fixture.status() ==
              QStringLiteral("Drop to make 'Lum' the mask of the group 'Group'."));
        CHECK(delivery.move(row_point(adjustment)));
        CHECK(list.data_drop_row() == panel.model().row_of(adjustment));
        // Below the rows: nothing to drop on.
        const QPoint below =
            fixture.at(*list.viewport(), QPoint(20, list.viewport()->height() - 3));
        CHECK_FALSE(delivery.move(below));
        CHECK(list.data_drop_row() == -1);
        CHECK(fixture.status() ==
              QStringLiteral("Drop 'Lum' on a layer of 'Starless' to make it that layer's mask."));
        return delivery.drop(row_point(base));
    });
    wait_for_steps(session, steps + 1);
    const starbench::Document& document = session.document();
    REQUIRE(document.layer(base).mask() != nullptr);
    Image expected = starbench::grey_weights(*lum.session().image());
    CHECK(same_samples(*document.layer(base).mask(), expected));
    CHECK(document.history().back().description ==
          "Add a mask from 'Lum' to the layer '" + base_name.toStdString() + "'");
    CHECK(document.history().back().kind == starbench::StepKind::set_mask);
    CHECK(list.data_drop_row() == -1);
    // Undo takes it back, redo brings it again.
    session.undo(nullptr);
    wait_for_steps(session, steps);
    CHECK(document.layer(base).mask() == nullptr);
    session.redo(nullptr);
    wait_for_steps(session, steps + 1);
    CHECK(same_samples(*document.layer(base).mask(), expected));

    // A layer with a mask: the drop replaces it, and says so before and after.
    drag_tab(stars, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        CHECK(delivery.move(row_point(base)));
        CHECK(fixture.status() ==
              QStringLiteral("Drop to make 'Stars' the mask of the layer '%1'. It replaces the "
                             "mask it has.")
                  .arg(base_name));
        return delivery.drop(row_point(base));
    });
    wait_for_steps(session, steps + 2);
    CHECK(same_samples(*document.layer(base).mask(),
                       starbench::grey_weights(*stars.session().image())));
    CHECK(document.history().back().description ==
          "Replace the mask of the layer '" + base_name.toStdString() + "' with one from 'Stars'");
    // Onto the group.
    CHECK(drop_tab(fixture, lum, row_point(group)) == Qt::CopyAction);
    wait_for_steps(session, steps + 3);
    CHECK(same_samples(*document.layer(group).mask(), expected));

    // Refusals: another size, and the image's own layers.
    QString small_text;
    drag_tab(small, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        CHECK_FALSE(delivery.move(row_point(base)));
        CHECK(list.data_drop_row() == -1);
        small_text = fixture.status();
        return delivery.drop(row_point(base));
    });
    CHECK(small_text == QStringLiteral("Small is 80 × 60 pixels and Starless is 160 × 120; a mask "
                                       "from another image needs the same size. If Starless was "
                                       "cropped, rotated or resampled after Small was made from "
                                       "it, make Small again from Starless as it is now."));
    QString own_text;
    drag_tab(target, [&](QDrag& drag) {
        Delivery delivery{drag, fixture.window};
        CHECK_FALSE(delivery.move(row_point(base)));
        own_text = fixture.status();
        return delivery.drop(row_point(base));
    });
    CHECK(own_text == QStringLiteral("The layers panel shows the layers of 'Starless' itself. Make "
                                     "another image the active one to give one of its layers a "
                                     "mask from 'Starless'."));
    Fixture::settle();
    CHECK(document.history_position() == steps + 3);

    // The rows are still moved by dragging them.
    const std::size_t before = document.position_of(base);
    QDrag row_drag(&list);
    auto* moved = new QMimeData;
    moved->setData(QString::fromLatin1(LayerList::mime_type),
                   QByteArray::number(static_cast<qulonglong>(base)));
    row_drag.setMimeData(moved);
    Delivery rows{row_drag, fixture.window};
    const int top = panel.model().row_of(adjustment);
    const QRect top_row = list.visualRect(panel.model().index(top, 0));
    CHECK(rows.drop(fixture.at(*list.viewport(), QPoint(top_row.center().x(),
                                                        top_row.top() + 2))) != Qt::IgnoreAction);
    wait_for_steps(session, steps + 4);
    CHECK(document.position_of(base) != before);
}

TEST_CASE("image drops: Mask from Another Image in the Layer menu and the layers panel",
          "[app][image_drops][layers]") {
    Fixture fixture("mask_menu");
    ImageWindow& target = fixture.open("Starless", pattern(160, 120, 3), QRect(10, 10, 280, 220));
    ImageWindow& lum = fixture.open("Lum", pattern(160, 120, 3, 4), QRect(300, 10, 280, 220));
    fixture.open("Small", pattern(80, 60, 1), QRect(10, 240, 280, 220));
    fixture.window.activate(&target);
    Fixture::settle();
    starbench::app::LayerActions& actions = fixture.panel().actions();
    QMenu* menu = actions.mask_image_menu();
    REQUIRE(menu != nullptr);
    CHECK(fixture.window.layer_menu()->actions().contains(menu->menuAction()));
    auto* mask_button = fixture.panel().findChild<QToolButton*>(QStringLiteral("layers_mask"));
    REQUIRE(mask_button != nullptr);
    CHECK(mask_button->menu()->actions().contains(menu->menuAction()));
    CHECK(menu->menuAction()->isEnabled());
    actions.fill_mask_image_menu();
    QStringList texts;
    for (QAction* entry : menu->actions()) {
        texts << entry->text();
    }
    CHECK(texts ==
          QStringList{QStringLiteral("Lum"), QStringLiteral("Small (80 × 60: another size)")});
    QAction* small_entry = menu->actions().at(1);
    CHECK_FALSE(small_entry->isEnabled());
    CHECK(small_entry->toolTip() ==
          QStringLiteral("Small is 80 × 60 pixels and Starless is 160 × 120; a mask from another "
                         "image needs the same size. If Starless was cropped, rotated or "
                         "resampled after Small was made from it, make Small again from "
                         "Starless as it is now."));
    QAction* lum_entry = menu->actions().at(0);
    REQUIRE(lum_entry->isEnabled());
    ImageSession& session = target.session();
    const LayerId layer = session.document().active_layer();
    lum_entry->trigger();
    wait_for_steps(session, 1);
    CHECK(same_samples(*session.document().layer(layer).mask(),
                       starbench::grey_weights(*lum.session().image())));
    CHECK(fixture.status().contains(QStringLiteral("Add a mask from 'Lum' to the layer")));

    // With no image of the size open, the submenu says why.
    fixture.window.close_image_window(&lum);
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == 2; }));
    fixture.window.activate(&target);
    Fixture::settle();
    CHECK_FALSE(menu->menuAction()->isEnabled());
    CHECK(menu->menuAction()->toolTip() ==
          QStringLiteral("Small is 80 × 60 pixels and Starless is 160 × 120; a mask from another "
                         "image needs the same size. If Starless was cropped, rotated or "
                         "resampled after Small was made from it, make Small again from "
                         "Starless as it is now."));
}

TEST_CASE("image drops: the MCP tool set_mask_from_image", "[app][image_drops][mcp]") {
    Fixture fixture("mcp");
    ImageWindow& target = fixture.open("Starless", pattern(160, 120, 3), QRect(10, 10, 280, 220));
    ImageWindow& lum = fixture.open("Lum", pattern(160, 120, 3, 4), QRect(300, 10, 280, 220));
    fixture.open("Small", pattern(80, 60, 1), QRect(10, 240, 280, 220));
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    starbench::app::McpTools tools{workspace};
    const starbench::app::McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<starbench::app::McpToolResult>>();
        tools.call(QStringLiteral("set_mask_from_image"), arguments, client,
                   [result](starbench::app::McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const auto text = [](const starbench::app::McpToolResult& result) {
        return result.content.last().toObject().value(QStringLiteral("text")).toString();
    };
    ImageSession& session = target.session();
    const LayerId layer = session.document().active_layer();
    const auto made = call({{QStringLiteral("image"), QStringLiteral("Starless")},
                            {QStringLiteral("source"), QStringLiteral("Lum")}});
    INFO(text(made).toStdString());
    REQUIRE_FALSE(made.error);
    CHECK(made.structured.toObject().value(QStringLiteral("action")) ==
          QStringLiteral("set_mask_from_image"));
    CHECK(same_samples(*session.document().layer(layer).mask(),
                       starbench::grey_weights(*lum.session().image())));
    CHECK(session.document().history().size() == 1);
    // A layer by its id; replacing says so.
    const auto replaced = call({{QStringLiteral("image"), QStringLiteral("Starless")},
                                {QStringLiteral("source"), QStringLiteral("Lum")},
                                {QStringLiteral("layer"), static_cast<qint64>(layer)}});
    REQUIRE_FALSE(replaced.error);
    CHECK(session.document().history().back().description.starts_with("Replace the mask of"));
    const auto small = call({{QStringLiteral("image"), QStringLiteral("Starless")},
                             {QStringLiteral("source"), QStringLiteral("Small")}});
    CHECK(small.error);
    CHECK(text(small).contains(QStringLiteral("needs the same size")));
    const auto unknown = call({{QStringLiteral("image"), QStringLiteral("Starless")},
                               {QStringLiteral("source"), QStringLiteral("nowhere")}});
    CHECK(unknown.error);
    CHECK(text(unknown).contains(QStringLiteral("No mask can be taken from it")));
    const auto no_layer = call({{QStringLiteral("image"), QStringLiteral("Starless")},
                                {QStringLiteral("source"), QStringLiteral("Lum")},
                                {QStringLiteral("layer"), 999}});
    CHECK(no_layer.error);
    CHECK(text(no_layer).contains(QStringLiteral("has no layer 999")));
    CHECK(session.document().history().size() == 2);
}

TEST_CASE("image drops: a drag of a name tab leaves the active image as it was",
          "[app][image_drops][layers]") {
    Fixture fixture("active");
    ImageWindow& lum = fixture.open("Lum", pattern(160, 120, 3, 4), QRect(10, 10, 280, 220));
    ImageWindow& target = fixture.open("Starless", pattern(160, 120, 3), QRect(300, 10, 280, 220));
    fixture.window.activate(&target);
    Fixture::settle();
    REQUIRE(fixture.window.active_image_window() == &target);
    QWidget& tab = lum.strip().tab();
    const QPoint start(tab.width() / 2, std::min(20, tab.height() / 2));

    // A press as the system delivers it makes the window active, as anywhere in a window; a
    // click on the tab leaves it so.
    QTest::mouseClick(&tab, Qt::LeftButton, {}, start);
    Fixture::settle();
    CHECK(fixture.window.active_image_window() == &lum);
    fixture.window.activate(&target);
    Fixture::settle();

    // A press that goes on into a drag: the image active before the press is active again while
    // the drag runs, and the layers panel shows its layers, which take the mask.
    ImageSession& session = target.session();
    const LayerId layer = session.document().active_layer();
    QTest::mousePress(&tab, Qt::LeftButton, {}, start);
    CHECK(fixture.window.active_image_window() == &lum);
    ImageWindow* active_while_dragging = nullptr;
    const ImageSession* panel_while_dragging = nullptr;
    ImageWindow::set_drag_runner([&](QDrag& drag) {
        active_while_dragging = fixture.window.active_image_window();
        panel_while_dragging = fixture.panel().session();
        Delivery delivery{drag, fixture.window};
        LayerList& list = *fixture.panel().list();
        const QRect row = list.visualRect(
            fixture.panel().model().index(fixture.panel().model().row_of(layer), 0));
        return delivery.drop(fixture.at(*list.viewport(), row.center()));
    });
    const QPoint end = start + QPoint(0, QApplication::startDragDistance() + 4);
    QMouseEvent move(QEvent::MouseMove, end, tab.mapToGlobal(end), Qt::NoButton, Qt::LeftButton,
                     Qt::NoModifier);
    QApplication::sendEvent(&tab, &move);
    ImageWindow::set_drag_runner({});
    QTest::mouseRelease(&tab, Qt::LeftButton, {}, end);
    CHECK(active_while_dragging == &target);
    CHECK(panel_while_dragging == &session);
    wait_for_steps(session, 1);
    CHECK(session.document().layer(layer).mask() != nullptr);
    CHECK(fixture.window.active_image_window() == &target);
}
